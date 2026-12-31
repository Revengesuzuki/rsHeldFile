// Opens every new file under the watched folders and keeps it open for a moment,
// the way another program on the machine might.
#pragma once
#include "blocked.hpp"
#include "stopped.hpp"
#include "windows_util.hpp"

#include <winioctl.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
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
    // With "tell" it also learns which calls of other programs its handles stop, see listen().
    Holder(bool allowDelete, int holdMs, std::vector<std::wstring> skip = {}, bool tell = false);
    ~Holder() { stop(); }

    bool start(const std::vector<std::wstring>& folders, std::string& error);
    void stop();   // closes every handle
    size_t heldSoFar();
    std::vector<StoppedCall> newCalls();   // since the last time; stop() must be called to get all of them

    // Valid after stop().
    std::vector<HeldFile> files;
    std::vector<FileEvent> events;
    int missed = 0;       // gone, or shut to us, before we could open it
    int letThrough = 0;   // similar names in quick succession, see tooMany()
    int lostEvents = 0;   // Windows dropped change notices
    int unheard = 0;              // held files about which Windows would not tell us anything in the end,
    std::map<DWORD, int> refused; // and why
    std::vector<std::unordered_set<std::wstring>> skipped;   // for each name in "skip", the new files it left out

private:
    struct Moment { long long ms; unsigned long long order; };   // see FileEvent
    struct Told {   // a held file that Windows tells us about. In use as long as a request is pending or the handle is open.
        OVERLAPPED o{};
        HANDLE handle = nullptr;
        bool pending = false;
        REQUEST_OPLOCK_INPUT_BUFFER in{};
        REQUEST_OPLOCK_OUTPUT_BUFFER out{};
        std::string path;
        Moment from{};
        ULONGLONG again = 0;   // when to ask again, 0 if not
        DWORD error = 0;       // why Windows does not tell us at the moment
    };
    struct Open { HANDLE handle; ULONGLONG until; Told* told; };
    struct Waiting { std::wstring path; bool renamed; ULONGLONG until; };
    struct Shape { int count = 0; ULONGLONG last = 0; };

    Moment moment();
    bool watchFolder(const std::wstring& root, bool folderNames, std::string& error);
    void watch(HANDLE folder, std::wstring root, bool folderNames, HANDLE ready);
    int skippedBy(const std::wstring& path) const;   // index into skip, or -1
    void work();
    void found(const std::wstring& path, bool renamed);
    void keep(HANDLE h, const std::wstring& path, bool renamed);
    bool tooMany(const std::wstring& path);
    void release(const Open& o);
    bool ask(Told& t, bool answer);
    void askLater(Told& t, int ms);
    void listen();
    bool heard(Told& t, bool ok);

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

    std::mutex clock;        // only for moment()
    unsigned long long moments = 0;

    HANDLE port = nullptr;   // only with "tell"
    std::thread listener;
    std::mutex mt;           // for all below; never taken before m
    std::unordered_set<Told*> told;
    std::vector<StoppedCall> calls;
};
