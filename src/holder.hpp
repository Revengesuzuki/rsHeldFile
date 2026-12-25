// Opens every new file under the watched folders and keeps it open for a moment,
// the way another program on the machine might.
#pragma once
#include "blocked.hpp"
#include "windows_util.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct HeldFile {
    std::string path;
    double delayMs;   // from the file's creation to our open
    bool renamed;     // caught under a name it was renamed to
    long long from;   // GetTickCount64
};

class Holder {
public:
    // allowDelete decides whether others may rename and delete the file while it is held.
    // With a hold time of 0 files are only watched. "skip" has names with * and ?.
    Holder(bool allowDelete, int holdMs, std::vector<std::wstring> skip = {});
    ~Holder() { stop(); }

    bool start(const std::vector<std::wstring>& folders, std::string& error);
    void stop();   // closes every handle
    size_t heldSoFar();

    // Valid after stop().
    std::vector<HeldFile> files;
    std::vector<FileEvent> events;
    int missed = 0;       // gone, or shut to us, before we could open it
    int letThrough = 0;   // similar names in quick succession, see tooMany()
    int lostEvents = 0;   // Windows dropped change notices
    std::vector<std::unordered_set<std::wstring>> skipped;   // for each name in "skip", the new files it left out

private:
    struct Open { HANDLE handle; ULONGLONG until; };
    struct Waiting { std::wstring path; bool renamed; ULONGLONG until; };
    struct Shape { int count = 0; ULONGLONG last = 0; };

    bool watchFolder(const std::wstring& root, bool folderNames, std::string& error);
    void watch(HANDLE folder, std::wstring root, bool folderNames, HANDLE ready);
    int skippedBy(const std::wstring& path) const;   // index into skip, or -1
    void work();
    void found(const std::wstring& path, bool renamed);
    void keep(HANDLE h, const std::wstring& path, bool renamed);
    bool tooMany(const std::wstring& path);

    DWORD share;
    int holdMs;
    std::vector<std::wstring> skip;
    std::atomic<bool> stopping{false};
    std::vector<std::thread> threads;
    std::mutex m;
    std::condition_variable wake;
    std::deque<Open> open;        // oldest first, all are held equally long
    std::deque<Waiting> waiting;
    std::unordered_map<std::wstring, bool> active;   // paths held or waited for right now
    std::unordered_map<std::wstring, Shape> shapes;
};
