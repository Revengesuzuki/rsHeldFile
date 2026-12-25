#include "holder.hpp"

#include <algorithm>
#include <chrono>

namespace {

// Does a name match a pattern with * and ?
bool matches(const wchar_t* p, const wchar_t* s) {
    for (; *p; p++, s++) {
        if (*p == L'*') {
            for (;; s++) {
                if (matches(p + 1, s)) return true;
                if (!*s) return false;
            }
        }
        if (!*s || (*p != L'?' && *p != *s)) return false;
    }
    return !*s;
}

// How long ago the file was made
double sinceCreation(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info;
    FILETIME now;
    GetSystemTimePreciseAsFileTime(&now);
    if (!GetFileInformationByHandle(h, &info)) return -1;
    auto ticks = [](FILETIME f) { return (long long)((unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime); };
    return (ticks(now) - ticks(info.ftCreationTime)) / 1e4;
}

// Caches and build folders of the test runners. The project's own code does not write these.
bool runnerFile(const std::wstring& path) {
    size_t build = path.find(L"\\go-build");
    if (build != std::wstring::npos && build + 9 < path.size() && iswdigit(path[build + 9])) return true;
    for (const wchar_t* part : {L"\\.git\\", L"\\__pycache__\\", L"\\.pytest_cache\\", L"\\node-compile-cache\\", L"\\rustdoctest", L"\\jest\\haste-map-",
                                L"\\jest\\jest-transform-cache-", L"\\jest\\perf-cache-"})
        if (path.find(part) != std::wstring::npos) return true;
    return false;
}

}   // namespace

Holder::Holder(bool allowDelete, int holdMs, std::vector<std::wstring> names)
    : share(FILE_SHARE_READ | FILE_SHARE_WRITE | (allowDelete ? FILE_SHARE_DELETE : 0)), holdMs(holdMs), skip(std::move(names)) {
    for (std::wstring& s : skip) CharLowerBuffW(s.data(), (DWORD)s.size());
    skipped.resize(skip.size());
}

int Holder::skippedBy(const std::wstring& path) const {
    if (skip.empty()) return -1;
    std::wstring p = path;   // every part of the path is compared, so a folder name covers all in it
    CharLowerBuffW(p.data(), (DWORD)p.size());
    for (size_t from = 0, end; from <= p.size(); from = end + 1) {
        end = std::min(p.find(L'\\', from), p.size());
        std::wstring name = p.substr(from, end - from);
        for (size_t i = 0; i < skip.size(); i++)
            if (matches(skip[i].c_str(), name.c_str())) return (int)i;
    }
    return -1;
}

bool Holder::start(const std::vector<std::wstring>& folders, std::string& error) {
    for (const std::wstring& root : folders)
        for (bool folderNames : {false, true})   // apart, so that folders never delay the files
            if (!watchFolder(root, folderNames, error)) {
                stop();
                return false;
            }
    threads.emplace_back(&Holder::work, this);
    return true;
}

bool Holder::watchFolder(const std::wstring& root, bool folderNames, std::string& error) {
    HANDLE d = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (d == INVALID_HANDLE_VALUE) {
        error = "cannot watch " + utf8(root) + ": error " + std::to_string(GetLastError());
        return false;
    }
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    threads.emplace_back(&Holder::watch, this, d, root, folderNames, ready);
    bool ok = WaitForSingleObject(ready, 10000) == WAIT_OBJECT_0;
    if (ok) CloseHandle(ready);
    if (ok && !stopping) return true;
    error = "Windows does not report file changes in " + utf8(root);
    return false;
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

void Holder::watch(HANDLE folder, std::wstring root, bool folderNames, HANDLE ready) {
    // Every microsecond here is a chance for the program to rename the file first.
    if (holdMs && !folderNames) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    if (root.back() != L'\\') root += L'\\';
    std::vector<DWORD> buffer(64 * 1024);
    OVERLAPPED o{};
    o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool first = true;
    std::wstring oldName;
    std::vector<FileEvent> seen;
    auto each = [&](auto&& f) {
        for (char* p = (char*)buffer.data();;) {
            auto* n = (FILE_NOTIFY_INFORMATION*)p;
            f(n->Action, root + std::wstring(n->FileName, n->FileNameLength / sizeof(wchar_t)));
            if (!n->NextEntryOffset) break;
            p += n->NextEntryOffset;
        }
    };
    for (;;) {
        ResetEvent(o.hEvent);
        if (!ReadDirectoryChangesW(folder, buffer.data(), (DWORD)(buffer.size() * sizeof(DWORD)), TRUE, folderNames ? FILE_NOTIFY_CHANGE_DIR_NAME : FILE_NOTIFY_CHANGE_FILE_NAME, nullptr, &o, nullptr)) {
            if (first) stopping = true;
            if (first) SetEvent(ready);
            break;
        }
        if (first) SetEvent(ready);
        first = false;
        DWORD bytes = 0;
        bool last = false;   // after the program has ended, wait until nothing new comes in
        while (WaitForSingleObject(o.hEvent, 50) == WAIT_TIMEOUT && !(last = stopping)) {}
        if (last) {
            CancelIoEx(folder, &o);
            GetOverlappedResult(folder, &o, &bytes, TRUE);
            break;
        }
        if (!GetOverlappedResult(folder, &o, &bytes, FALSE) || bytes == 0) {
            std::lock_guard g(m);
            lostEvents++;
            continue;
        }
        if (holdMs && !folderNames && !stopping)
            each([&](DWORD action, const std::wstring& path) {
                if (action == FILE_ACTION_ADDED || action == FILE_ACTION_RENAMED_NEW_NAME) found(path, action == FILE_ACTION_RENAMED_NEW_NAME);
            });
        long long now = (long long)GetTickCount64();
        each([&](DWORD action, const std::wstring& path) {
            if (action == FILE_ACTION_RENAMED_OLD_NAME) oldName = path;
            else if (runnerFile(path) || skippedBy(path) >= 0) return;
            else if (action == FILE_ACTION_ADDED) seen.push_back({FileEvent::Added, now, utf8(path), {}, folderNames});
            else if (action == FILE_ACTION_REMOVED) seen.push_back({FileEvent::Removed, now, utf8(path), {}, folderNames});
            else if (action == FILE_ACTION_RENAMED_NEW_NAME) seen.push_back({FileEvent::Renamed, now, utf8(oldName), utf8(path), folderNames});
        });
    }
    {
        std::lock_guard g(m);
        events.insert(events.end(), seen.begin(), seen.end());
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
    if (runnerFile(path)) return;
    if (int by = skippedBy(path); by >= 0) {
        std::lock_guard g(m);
        skipped[by].insert(path);
        return;
    }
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
    files.push_back({utf8(path), delay, renamed, (long long)GetTickCount64()});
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
