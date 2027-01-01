#include "holder.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include "text.hpp"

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

// A link is held itself. The file it leads to may be anywhere and is none of our business.
const DWORD noFollow = FILE_FLAG_OPEN_REPARSE_POINT;

// How long ago the file was made
double sinceCreation(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info;
    FILETIME now;
    GetSystemTimePreciseAsFileTime(&now);
    if (!GetFileInformationByHandle(h, &info)) return -1;
    auto ticks = [](FILETIME f) { return (long long)((unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime); };
    return (ticks(now) - ticks(info.ftCreationTime)) / 1e4;
}

// A file that is being deleted goes on until its last handle is closed. Nothing more can happen to it.
bool goneSoon(HANDLE h) {
    FILE_STANDARD_INFO info{};
    return GetFileInformationByHandleEx(h, FileStandardInfo, &info, sizeof info) && (info.DeletePending || info.NumberOfLinks == 0);
}

}   // namespace

Holder::Holder(bool allowDelete, int holdMs, std::vector<std::wstring> names, bool tell)
    : share(FILE_SHARE_READ | FILE_SHARE_WRITE | (allowDelete ? FILE_SHARE_DELETE : 0)), holdMs(holdMs), skip(std::move(names)) {
    for (std::wstring& s : skip) CharLowerBuffW(s.data(), (DWORD)s.size());
    skipped.resize(skip.size());
    if (tell) port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
}

Holder::Moment Holder::moment() {
    std::lock_guard g(clock);
    return {(long long)GetTickCount64(), ++moments};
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
    if (port) listener = std::thread(&Holder::listen, this);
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
    {
        std::lock_guard g(m);   // or work() could look at "stopping" before this and go to sleep after it
        stopping = true;
    }
    wake.notify_all();
    for (std::thread& t : threads) t.join();
    threads.clear();
    // Each folder has a thread and a list of its own. What happened first has to stand first.
    std::stable_sort(events.begin(), events.end(), [](const FileEvent& a, const FileEvent& b) { return a.order < b.order; });
    for (Open& o : open) release(o);
    open.clear();
    if (listener.joinable()) {
        PostQueuedCompletionStatus(port, 0, 0, nullptr);
        listener.join();
    }
    if (port) CloseHandle(port);
    port = nullptr;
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
    // More than 64 KB is refused on a network drive, and only after the call has seemed to work.
    FILE_REMOTE_PROTOCOL_INFO remote{};
    const bool network = GetFileInformationByHandleEx(folder, FileRemoteProtocolInfo, &remote, sizeof(remote));
    std::vector<DWORD> buffer((network ? 64 : 256) * 1024 / sizeof(DWORD));
    OVERLAPPED o{};
    o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool first = true;
    std::wstring oldName;
    std::vector<FileEvent> seen;
    ULONGLONG end = 0;   // when to stop at the latest
    auto leftAlone = [&](const std::wstring& path) { return runnerFile(path) || skippedBy(path) >= 0; };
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
        // After the program has ended, wait until nothing new comes in. Another program may never be done.
        if (stopping && !end) end = GetTickCount64() + 2000;
        bool last = end && GetTickCount64() > end;
        for (bool ending = stopping; !last && WaitForSingleObject(o.hEvent, 50) == WAIT_TIMEOUT; ending = stopping) last = ending;   // 50 ms from the end on
        if (last) {
            CancelIoEx(folder, &o);
            GetOverlappedResult(folder, &o, &bytes, TRUE);
            break;
        }
        const bool failed = !GetOverlappedResult(folder, &o, &bytes, FALSE);
        if (failed || bytes == 0) {
            {
                std::lock_guard g(m);
                lostEvents++;
            }
            if (failed) Sleep(50);   // it may fail every time, and this thread comes before all others
            continue;
        }
        const Moment now = moment();   // before the files are held, so that no call to them is older
        if (holdMs && !folderNames && !stopping)
            each([&](DWORD action, const std::wstring& path) {
                if (action == FILE_ACTION_ADDED || action == FILE_ACTION_RENAMED_NEW_NAME) found(path, action == FILE_ACTION_RENAMED_NEW_NAME);
            });
        each([&](DWORD action, const std::wstring& path) {
            if (action == FILE_ACTION_RENAMED_OLD_NAME) oldName = path;
            // Without a second run to compare with, a rename to such a name has to be known too. The file is not where it was.
            else if (leftAlone(path) && (!port || action != FILE_ACTION_RENAMED_NEW_NAME || leftAlone(oldName))) return;
            else if (action == FILE_ACTION_ADDED) seen.push_back({FileEvent::Added, now.ms, utf8(path), {}, folderNames, now.order});
            else if (action == FILE_ACTION_REMOVED) seen.push_back({FileEvent::Removed, now.ms, utf8(path), {}, folderNames, now.order});
            else if (action == FILE_ACTION_RENAMED_NEW_NAME) seen.push_back({FileEvent::Renamed, now.ms, utf8(oldName), utf8(path), folderNames, now.order});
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
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, port ? noFollow | FILE_FLAG_OVERLAPPED : noFollow, nullptr);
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
    Told* t = nullptr;
    const Moment now = moment();
    if (port) {   // first of all, because the program may be about to rename the file
        t = new Told;
        t->handle = h;
        t->path = utf8(path);
        t->from = now;
        std::lock_guard g(mt);
        told.insert(t);
        SetFileCompletionNotificationModes(h, FILE_SKIP_COMPLETION_PORT_ON_SUCCESS);
        if (!CreateIoCompletionPort(h, port, 0, 0)) t->error = GetLastError();
        else if (!ask(*t, false)) askLater(*t, 5);
    }
    double delay = sinceCreation(h);
    std::lock_guard g(m);
    files.push_back({utf8(path), delay, renamed, now.ms});
    open.push_back({h, (ULONGLONG)now.ms + holdMs, t});
    active.erase(path);
    wake.notify_all();
}

// Releases old handles and keeps trying the files that were shut to us.
void Holder::work() {
    std::unique_lock lock(m);
    while (!stopping) {
        ULONGLONG now = GetTickCount64();
        while (!open.empty() && open.front().until <= now) {
            Open o = open.front();
            open.pop_front();
            lock.unlock();
            release(o);
            lock.lock();
        }
        for (size_t n = waiting.size(); n-- > 0;) {
            Waiting w = waiting.front();
            waiting.pop_front();
            lock.unlock();
            HANDLE h = CreateFileW(w.path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, port ? noFollow | FILE_FLAG_OVERLAPPED : noFollow, nullptr);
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

// What Windows calls an oplock tells the holder of a file that a call of somebody else would fail because of
// its handle, and what that call wanted. The call waits for our answer, so there has to be one every time, and
// at once. A closed handle is an answer too, but then the call would go through.

void Holder::release(const Open& o) {
    if (!o.told) {
        CloseHandle(o.handle);
        return;
    }
    std::lock_guard g(mt);
    if (o.told->error && (!o.told->handle || !goneSoon(o.told->handle))) unheard++, refused[o.told->error]++;
    if (o.told->handle) CloseHandle(o.told->handle);
    o.told->handle = nullptr;
    if (!o.told->pending) told.erase(o.told), delete o.told;   // otherwise the end of the request is still to come
}

// Asks to be told, or answers that the other call may go on. Needs mt.
bool Holder::ask(Told& t, bool answer) {
    t.o = {};
    t.in = {REQUEST_OPLOCK_CURRENT_VERSION, sizeof t.in, answer ? 0u : DWORD(OPLOCK_LEVEL_CACHE_READ | OPLOCK_LEVEL_CACHE_HANDLE), DWORD(answer ? REQUEST_OPLOCK_INPUT_FLAG_ACK : REQUEST_OPLOCK_INPUT_FLAG_REQUEST)};
    t.out = {};
    const bool now = DeviceIoControl(t.handle, FSCTL_REQUEST_OPLOCK, &t.in, sizeof t.in, &t.out, sizeof t.out, nullptr, &t.o);
    const DWORD e = now ? 0 : GetLastError();
    t.pending = e == ERROR_IO_PENDING;
    t.error = t.pending ? 0 : e;
    return now || t.pending;
}

void Holder::askLater(Told& t, int ms) {
    t.again = GetTickCount64() + ms;
    PostQueuedCompletionStatus(port, 0, 1, nullptr);   // listen() may be asleep
}

// Returns true if the program writes to the file at the moment.
bool Holder::heard(Told& t, bool ok) {
    t.pending = false;
    if (!t.handle) {
        told.erase(&t);
        delete &t;
        return false;
    }
    if (!ok) {
        t.error = GetLastError();
        askLater(t, 5);
        return false;
    }
    const Moment now = moment();
    const REQUEST_OPLOCK_OUTPUT_BUFFER out = t.out;
    // A write takes the right to read ahead as well. If only the right to keep the handle is asked back, the
    // handle is in the way of the call.
    const bool stopped = (out.OriginalOplockLevel & OPLOCK_LEVEL_CACHE_HANDLE) && (out.NewOplockLevel & (OPLOCK_LEVEL_CACHE_HANDLE | OPLOCK_LEVEL_CACHE_READ)) == OPLOCK_LEVEL_CACHE_READ;
    if ((out.Flags & REQUEST_OPLOCK_OUTPUT_FLAG_ACK_REQUIRED) && !ask(t, true)) {
        CloseHandle(t.handle);   // or the program would wait forever
        t.handle = nullptr;
        return false;
    }
    if (stopped) {
        const bool said = out.Flags & REQUEST_OPLOCK_OUTPUT_FLAG_MODES_PROVIDED;
        const DWORD a = said ? out.AccessMode : 0;
        const StoppedCall::Kind kind = !said ? StoppedCall::Replace
                                       : a & DELETE ? (a & SYNCHRONIZE ? StoppedCall::Rename : StoppedCall::Delete)
                                       : a & (FILE_WRITE_DATA | FILE_APPEND_DATA) ? StoppedCall::Write : StoppedCall::Read;
        BY_HANDLE_FILE_INFORMATION info{};
        GetFileInformationByHandle(t.handle, &info);
        calls.push_back({kind, now.ms, t.from.ms, t.from.ms + holdMs, t.path, now.order, t.from.order, (ULONGLONG)info.ftLastWriteTime.dwHighDateTime << 32 | info.ftLastWriteTime.dwLowDateTime});
        // The call looks at the handles once more after our answer. If we asked at once, it could find us in its
        // way again, and so on without an end.
        t.again = now.ms + 1;
        return false;
    }
    if (!t.pending && !ask(t, false)) askLater(t, 5);
    return true;
}

void Holder::listen() {
    using Clock = std::chrono::steady_clock;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    // Every write ends the request, and the last write may be followed by the rename at once. To be asked again
    // in time this thread stays awake for a moment after each of them.
    Clock::time_point awake{};
    for (bool last = false;;) {
        bool waits = false;
        const bool busy = Clock::now() < awake;
        if (!busy) {
            std::lock_guard g(mt);
            const ULONGLONG now = GetTickCount64();
            for (Told* t : told) {
                if (!t->again) continue;
                if (t->handle && t->again > now) { waits = true; continue; }
                t->again = 0;
                if (t->handle && !t->pending && !ask(*t, false)) t->again = now + 5, waits = true;
            }
            if (last && told.empty()) return;
        }
        DWORD n;
        ULONG_PTR key = 0;
        OVERLAPPED* o = nullptr;
        const BOOL ok = GetQueuedCompletionStatus(port, &n, &key, &o, busy ? 0 : waits ? 1 : last ? 5000 : INFINITE);
        if (!o) {
            if (ok && key == 0) last = true;   // stop() has closed all handles
            else if (!ok && last && !waits && !busy) return;
            continue;
        }
        std::lock_guard g(mt);
        if (heard(*CONTAINING_RECORD(o, Told, o), ok)) awake = Clock::now() + std::chrono::microseconds(300);
    }
}

std::vector<StoppedCall> Holder::newCalls() {
    std::lock_guard g(mt);
    return std::exchange(calls, {});
}
