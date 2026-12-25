#include "holder.hpp"

#include <chrono>

namespace {

// Caches and build folders of the test runners. The project's own code does not write these.
bool ignored(const std::wstring& path) {
    size_t build = path.find(L"\\go-build");
    if (build != std::wstring::npos && build + 9 < path.size() && iswdigit(path[build + 9])) return true;
    for (const wchar_t* part : {L"\\.git\\", L"\\__pycache__\\", L"\\.pytest_cache\\", L"\\node-compile-cache\\", L"\\rustdoctest", L"\\jest\\haste-map-",
                                L"\\jest\\jest-transform-cache-", L"\\jest\\perf-cache-"})
        if (path.find(part) != std::wstring::npos) return true;
    return false;
}

double sinceCreation(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info;
    FILETIME now;
    GetSystemTimePreciseAsFileTime(&now);
    if (!GetFileInformationByHandle(h, &info)) return -1;
    auto ticks = [](FILETIME f) { return (long long)((unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime); };
    return (ticks(now) - ticks(info.ftCreationTime)) / 1e4;
}

}   // namespace

bool Holder::start(const std::vector<std::wstring>& folders, std::string& error) {
    for (const std::wstring& root : folders) {
        HANDLE d = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (d == INVALID_HANDLE_VALUE) {
            error = "cannot watch " + utf8(root) + ": error " + std::to_string(GetLastError());
            stop();
            return false;
        }
        HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        threads.emplace_back(&Holder::watch, this, d, root, ready);
        bool ok = WaitForSingleObject(ready, 10000) == WAIT_OBJECT_0;
        if (ok) CloseHandle(ready);
        if (!ok || stopping) {
            error = "Windows does not report file changes in " + utf8(root);
            stop();
            return false;
        }
    }
    threads.emplace_back(&Holder::work, this);
    return true;
}

void Holder::stop() {
    stopping = true;
    wake.notify_all();
    for (std::thread& t : threads) t.join();
    threads.clear();
    for (Open& o : open) CloseHandle(o.handle);
    open.clear();
    missed += (int)waiting.size();
    waiting.clear();
}

size_t Holder::heldSoFar() {
    std::lock_guard g(m);
    return files.size();
}

void Holder::watch(HANDLE folder, std::wstring root, HANDLE ready) {
    // Every microsecond here is a chance for the program to rename the file first.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    if (root.back() != L'\\') root += L'\\';
    std::vector<DWORD> buffer(64 * 1024);
    OVERLAPPED o{};
    o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool first = true;
    while (!stopping) {
        ResetEvent(o.hEvent);
        if (!ReadDirectoryChangesW(folder, buffer.data(), (DWORD)(buffer.size() * sizeof(DWORD)), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME, nullptr, &o, nullptr)) {
            if (first) stopping = true;
            if (first) SetEvent(ready);
            break;
        }
        if (first) SetEvent(ready);
        first = false;
        DWORD bytes = 0;
        while (WaitForSingleObject(o.hEvent, 50) == WAIT_TIMEOUT && !stopping) {}
        if (stopping) {
            CancelIoEx(folder, &o);
            GetOverlappedResult(folder, &o, &bytes, TRUE);
            break;
        }
        if (!GetOverlappedResult(folder, &o, &bytes, FALSE) || bytes == 0) {
            std::lock_guard g(m);
            lostEvents++;
            continue;
        }
        for (char* p = (char*)buffer.data();;) {
            auto* n = (FILE_NOTIFY_INFORMATION*)p;
            if (n->Action == FILE_ACTION_ADDED || n->Action == FILE_ACTION_RENAMED_NEW_NAME)
                found(root + std::wstring(n->FileName, n->FileNameLength / sizeof(wchar_t)), n->Action == FILE_ACTION_RENAMED_NEW_NAME);
            if (!n->NextEntryOffset) break;
            p += n->NextEntryOffset;
        }
    }
    CloseHandle(o.hEvent);
    CloseHandle(folder);
}

// A program may answer a failed rename by trying again with a new random name. If every new
// name were held it could never succeed, so after three in quick succession the rest pass.
bool Holder::tooMany(const std::wstring& path) {
    size_t slash = path.rfind(L'\\'), dot = path.rfind(L'.');
    std::wstring key = path.substr(0, slash) + L"|" + std::to_wstring(path.size() - slash);
    if (dot != std::wstring::npos && dot > slash) key += path.substr(dot);
    Shape& s = shapes[key];
    ULONGLONG now = GetTickCount64();
    if (now - s.last > 1000ULL + 5ULL * holdMs) s.count = 0;
    if (s.count >= 3) return true;
    s.count++;
    s.last = now;
    return false;
}

void Holder::found(const std::wstring& path, bool renamed) {
    if (ignored(path)) return;
    {
        std::lock_guard g(m);
        if (active.contains(path)) return;
        if (tooMany(path)) { letThrough++; return; }
        active[path] = true;
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { keep(h, path, renamed); return; }
    DWORD e = GetLastError();
    std::lock_guard g(m);
    if (e == ERROR_SHARING_VIOLATION) {
        // Someone has it open in a way that shuts us out. Never wait on this thread:
        // the next files would be renamed before we got to them.
        waiting.push_back({path, renamed, GetTickCount64() + 2000});
        wake.notify_all();
        return;
    }
    active.erase(path);
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) missed++;
}

void Holder::keep(HANDLE h, const std::wstring& path, bool renamed) {
    double delay = sinceCreation(h);
    std::lock_guard g(m);
    files.push_back({utf8(path), delay, renamed});
    open.push_back({h, GetTickCount64() + holdMs});
    active.erase(path);
    wake.notify_all();
}

// Releases old handles and keeps trying the files that were shut to us.
void Holder::work() {
    std::unique_lock lock(m);
    while (!stopping) {
        ULONGLONG now = GetTickCount64();
        while (!open.empty() && open.front().until <= now) {
            HANDLE h = open.front().handle;
            open.pop_front();
            lock.unlock();
            CloseHandle(h);
            lock.lock();
        }
        for (size_t n = waiting.size(); n-- > 0;) {
            Waiting w = waiting.front();
            waiting.pop_front();
            lock.unlock();
            HANDLE h = CreateFileW(w.path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr);
            DWORD e = GetLastError();
            if (h != INVALID_HANDLE_VALUE) keep(h, w.path, w.renamed);
            lock.lock();
            if (h != INVALID_HANDLE_VALUE) continue;
            if (e == ERROR_SHARING_VIOLATION && w.until > now) {
                waiting.push_back(w);
            } else {
                active.erase(w.path);
                missed++;
            }
        }
        if (!waiting.empty()) wake.wait_for(lock, std::chrono::milliseconds(1));
        else if (!open.empty()) wake.wait_for(lock, std::chrono::milliseconds(open.front().until > now ? open.front().until - now : 0));
        else wake.wait(lock, [this] { return stopping || !open.empty() || !waiting.empty(); });
    }
}
