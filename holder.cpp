// holder.exe [--hold ms] [--log file] [--share-delete] [--renamed] --dir D [--dir D2] -- command...
// Runs the command while holding every new file under the given folders open for a short time.
#include <windows.h>
#include <algorithm>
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
static atomic<int> nHeld, nGone, nBusy, nOther, nOverflow, nEvents, nSkipped, nWaited;
static atomic<bool> stop;

struct Hold { HANDLE h; wstring path; double t; };
static mutex seenM; static map<wstring, double> seen; static map<wstring, int> tries;

static void forget(const wstring& path) { lock_guard g(seenM); seen.erase(path); }
static mutex lagM; static vector<double> lags;

static void keep(HANDLE h, wstring path, const wchar_t* why, double t) {
    BY_HANDLE_FILE_INFORMATION fi; FILETIME now; GetSystemTimePreciseAsFileTime(&now);
    if (GetFileInformationByHandle(h, &fi)) {
        auto q = [](FILETIME f) { return (long long)f.dwHighDateTime << 32 | f.dwLowDateTime; };
        lock_guard g(lagM); lags.push_back((q(now) - q(fi.ftCreationTime)) / 1e4);
    }
    nHeld++;
    double got = nowMs();
    auto* H = new Hold{h, path, got};
    thread([H, why, t] {
        double left = H->t + holdMs - nowMs(); if (left > 0) Sleep((DWORD)left);
        CloseHandle(H->h);
        { lock_guard g(logM); fprintf(logf_, "held\t%.2f\t%.2f\t%ls\t%s\n", H->t, H->t - t, why, utf8(H->path).c_str()); }
        delete H;
    }).detach();
}

static void hold(wstring path, const wchar_t* why) {
    { lock_guard g(seenM); auto [it, fresh] = seen.emplace(path, nowMs());
      if (!fresh) return;
      // a program that retries with a new random name must get through in the end
      size_t cut = path.rfind(L'\\'), dot = path.rfind(L'.');
      wstring shape = path.substr(0, cut) + L"|" + to_wstring(path.size() - cut) + L"|" + (dot != wstring::npos && dot > cut ? path.substr(dot) : L"");
      if (++tries[shape] > 3) { nSkipped++; return; } }
    double t = nowMs(); DWORD e = 0;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, shareMode, 0, OPEN_EXISTING, 0, 0);
    if (h != INVALID_HANDLE_VALUE) { keep(h, path, why, t); return; }
    e = GetLastError();
    if (e == ERROR_SHARING_VIOLATION) {
        // someone has it open in a way that shuts us out; wait elsewhere so the watcher keeps up
        nWaited++;
        thread([path, why, t] {
            for (int i = 0; i < 2000 && !stop; i++) {
                HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, shareMode, 0, OPEN_EXISTING, 0, 0);
                if (h != INVALID_HANDLE_VALUE) { keep(h, path, why, t); return; }
                if (GetLastError() != ERROR_SHARING_VIOLATION) { nGone++; forget(path); return; }
                Sleep(1);
            }
            nBusy++; forget(path);
        }).detach();
        return;
    }
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) nGone++;
    else if (!(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) nOther++;   // folders are skipped
    forget(path);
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
    lock_guard lg(lagM); sort(lags.begin(), lags.end());
    auto pct = [](int p) { return lags.empty() ? 0.0 : lags[(lags.size() - 1) * p / 100]; };
    fprintf(stderr, "[holder] exit=%lu events=%d held=%d gone=%d busy=%d other=%d overflow=%d skipped=%d waited=%d lag_ms p50=%.2f p95=%.2f\n", code, +nEvents, +nHeld, +nGone, +nBusy, +nOther, +nOverflow, +nSkipped, +nWaited, pct(50), pct(95));
    return (int)code;
}
