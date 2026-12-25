// holder.exe [--hold ms] [--log file] [--share-delete] [--renamed] --dir D [--dir D2] -- command...
// Runs the command while holding every new file under the given folders open for a short time.
#include <windows.h>
#include <winioctl.h>
#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using namespace std;

static LARGE_INTEGER freq, t0;
static double nowMs() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (t.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart; }
static string utf8(const wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), 0, 0, 0, 0);
    string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, 0, 0); return s;
}
static FILE* logf_ = stderr;
static mutex logM;
static int holdMs = 200;
static DWORD shareMode = FILE_SHARE_READ | FILE_SHARE_WRITE;
static bool holdRenamed = false;
static atomic<int> nHeld, nGone, nBusy, nOther, nConflict, nNoOplock, nOverflow, nEvents;
static atomic<bool> stop;

struct Hold {
    HANDLE h; wstring path; double t; OVERLAPPED ov{};
    REQUEST_OPLOCK_INPUT_BUFFER in{}; REQUEST_OPLOCK_OUTPUT_BUFFER out{};
};
static mutex seenM; static map<wstring, double> seen;

static void hold(wstring path, const wchar_t* why) {
    { lock_guard g(seenM); auto [it, fresh] = seen.emplace(path, nowMs());
      if (!fresh) return; }
    HANDLE h; DWORD e = 0; double t = nowMs();
    for (int i = 0;; i++) {
        h = CreateFileW(path.c_str(), GENERIC_READ, shareMode, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0);
        if (h != INVALID_HANDLE_VALUE) break;
        e = GetLastError();
        if (e != ERROR_SHARING_VIOLATION || i > 2000) break;   // the writer may forbid sharing until it closes
        if (i > 50) Sleep(1); else YieldProcessor();
    }
    if (h == INVALID_HANDLE_VALUE) {
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) nGone++;
        else if (e == ERROR_SHARING_VIOLATION) nBusy++;
        else if (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) {}   // folders are skipped
        else nOther++;
        lock_guard g(seenM); seen.erase(path); return;
    }
    nHeld++;
    double got = nowMs();
    auto* H = new Hold{h, path, got};
    thread([H, why, t] {
        H->ov.hEvent = CreateEventW(0, 1, 0, 0);
        H->in.StructureVersion = REQUEST_OPLOCK_CURRENT_VERSION; H->in.StructureLength = sizeof(H->in);
        H->in.RequestedOplockLevel = OPLOCK_LEVEL_CACHE_READ | OPLOCK_LEVEL_CACHE_HANDLE; H->in.Flags = REQUEST_OPLOCK_INPUT_FLAG_REQUEST;
        H->out.StructureVersion = REQUEST_OPLOCK_CURRENT_VERSION; H->out.StructureLength = sizeof(H->out);
        double end = H->t + holdMs; int conflicts = 0; double first = 0; DWORD lastErr = 0; bool armed = false;
        while (nowMs() < end) {
            if (!armed) {
                ResetEvent(H->ov.hEvent);
                DWORD n; BOOL ok = DeviceIoControl(H->h, FSCTL_REQUEST_OPLOCK, &H->in, sizeof H->in, &H->out, sizeof H->out, &n, &H->ov);
                lastErr = ok ? 0 : GetLastError();
                if (!ok && lastErr != ERROR_IO_PENDING) { Sleep(1); continue; }   // refused while a writer is open: ask again
                armed = !ok;
                if (ok) { Sleep(1); continue; }
            }
            double left = end - nowMs();
            if (WaitForSingleObject(H->ov.hEvent, left > 1 ? (DWORD)left : 1) == WAIT_OBJECT_0) {
                DWORD n; armed = false;
                if (!GetOverlappedResult(H->h, &H->ov, &n, 0)) { lastErr = GetLastError(); break; }
                bool wantsHandle = !(H->out.NewOplockLevel & OPLOCK_LEVEL_CACHE_HANDLE);
                bool ackNeeded = H->out.Flags & REQUEST_OPLOCK_OUTPUT_FLAG_ACK_REQUIRED;
                if (wantsHandle && ackNeeded) { if (!conflicts++) first = nowMs(); }
                if (ackNeeded) {
                    // answer "keeping it open", so the other side gets its sharing violation
                    auto in = H->in; in.Flags = REQUEST_OPLOCK_INPUT_FLAG_ACK; in.RequestedOplockLevel = H->out.NewOplockLevel;
                    OVERLAPPED o{}; o.hEvent = CreateEventW(0, 1, 0, 0); REQUEST_OPLOCK_OUTPUT_BUFFER ob = H->out;
                    if (!DeviceIoControl(H->h, FSCTL_REQUEST_OPLOCK, &in, sizeof in, &ob, sizeof ob, &n, &o) && GetLastError() == ERROR_IO_PENDING) {
                        CancelIoEx(H->h, &o); GetOverlappedResult(H->h, &o, &n, 1);
                    }
                    CloseHandle(o.hEvent);
                }
            }
        }
        if (armed) { CancelIoEx(H->h, &H->ov); DWORD n; GetOverlappedResult(H->h, &H->ov, &n, 1); }
        CloseHandle(H->h);
        if (conflicts) nConflict++; else if (!armed) nNoOplock++;
        { lock_guard g(logM);
          fprintf(logf_, "%s\t%.2f\t%.2f\t%ls\t%d\t%.2f\t%lu\t%s\n", conflicts ? "CONFLICT" : "held", H->t, H->t - t, why, conflicts, first, lastErr, utf8(H->path).c_str()); }
        CloseHandle(H->ov.hEvent); delete H;
    }).detach();
}

static void watch(wstring dir, HANDLE ready) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HANDLE d = CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY, 7, 0, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, 0);
    if (d == INVALID_HANDLE_VALUE) { fprintf(stderr, "cannot watch %ls: %lu\n", dir.c_str(), GetLastError()); ExitProcess(2); }
    vector<DWORD> buf(256 * 1024); OVERLAPPED ov{}; ov.hEvent = CreateEventW(0, 1, 0, 0); bool first = true;
    while (!stop) {
        ResetEvent(ov.hEvent);
        ReadDirectoryChangesW(d, buf.data(), (DWORD)(buf.size() * 4), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE, 0, &ov, 0);
        if (first) { SetEvent(ready); first = false; }
        while (WaitForSingleObject(ov.hEvent, 100) != WAIT_OBJECT_0) if (stop) { CancelIo(d); return; }
        DWORD n = 0; if (!GetOverlappedResult(d, &ov, &n, 0) || !n) { nOverflow++; continue; }
        for (char* p = (char*)buf.data();;) {
            auto* f = (FILE_NOTIFY_INFORMATION*)p; nEvents++;
            wstring name = dir + L"\\" + wstring(f->FileName, f->FileNameLength / 2);
            if (f->Action == FILE_ACTION_ADDED) hold(name, L"new");
            else if (f->Action == FILE_ACTION_RENAMED_NEW_NAME && holdRenamed) hold(name, L"renamed");
            else if (f->Action == FILE_ACTION_REMOVED || f->Action == FILE_ACTION_RENAMED_OLD_NAME) { lock_guard g(seenM); seen.erase(name); }
            if (!f->NextEntryOffset) break; p += f->NextEntryOffset;
        }
    }
}

int wmain(int argc, wchar_t** argv) {
    QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&t0);
    vector<wstring> dirs; int i = 1; bool noHold = false;
    for (; i < argc; i++) {
        wstring a = argv[i];
        if (a == L"--") { i++; break; }
        if (a == L"--hold") holdMs = _wtoi(argv[++i]);
        else if (a == L"--log") logf_ = _wfopen(argv[++i], L"wb");
        else if (a == L"--share-delete") shareMode |= FILE_SHARE_DELETE;
        else if (a == L"--renamed") holdRenamed = true;
        else if (a == L"--off") noHold = true;
        else if (a == L"--dir") { wchar_t b[4096]; GetFullPathNameW(argv[++i], 4096, b, 0); dirs.push_back(b); }
    }
    wstring cmd;
    for (; i < argc; i++) { wstring a = argv[i]; bool q = a.find_first_of(L" \t") != wstring::npos; cmd += (cmd.empty() ? L"" : L" ") + (q ? L"\"" + a + L"\"" : a); }
    vector<thread> ts;
    if (!noHold) for (auto& d : dirs) { HANDLE r = CreateEventW(0, 1, 0, 0); ts.emplace_back(watch, d, r); WaitForSingleObject(r, 5000); }
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(0, cmd.data(), 0, 0, TRUE, 0, 0, 0, &si, &pi)) { fprintf(stderr, "cannot start: %lu\n", GetLastError()); return 2; }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code; GetExitCodeProcess(pi.hProcess, &code);
    stop = true; for (auto& t : ts) t.join(); Sleep(holdMs + 50);
    { lock_guard g(logM); fflush(logf_); }
    fprintf(stderr, "[holder] exit=%lu events=%d held=%d gone=%d busy=%d other=%d conflict=%d no_oplock=%d overflow=%d\n", code, +nEvents, +nHeld, +nGone, +nBusy, +nOther, +nConflict, +nNoOplock, +nOverflow);
    return (int)code;
}
