// The kernel can tell a program about chosen system calls of another one (seccomp, "user notification", Linux 5.19).
// That needs no rights, works for programs without a C library such as those of Go, and is inherited by all that the
// command starts. The call waits for an answer, and the answer here is always "go on".
//
// A process keeps the filter for its whole life. If nobody listens any more, its deletes and renames fail. So a helper
// process of its own does the listening. It goes on until the last process with the filter has ended, also if the
// tool itself was stopped before.
#include "linux_watch.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "text.hpp"

// Newer than the headers of some systems
#ifndef SECCOMP_FILTER_FLAG_WAIT_KILLABLE_RECV
#define SECCOMP_FILTER_FLAG_WAIT_KILLABLE_RECV (1UL << 5)
#endif
#ifndef SECCOMP_IOCTL_NOTIF_SET_FLAGS
#define SECCOMP_IOCTL_NOTIF_SET_FLAGS SECCOMP_IOW(4, __u64)
#endif

using std::string;

namespace {

#if defined(__x86_64__)
const unsigned machine = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
const unsigned machine = AUDIT_ARCH_AARCH64;
#else
const unsigned machine = 0;
#endif

int listenToMyself() {
    std::vector<sock_filter> f = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, machine, 1, 0),   // 32-bit programs have other numbers
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
    };   // x32 programs have numbers above these, and pass
    for (unsigned nr : {
#ifdef SYS_unlink
             (unsigned)SYS_unlink, (unsigned)SYS_rename, (unsigned)SYS_rmdir,
#endif
#ifdef SYS_renameat
             (unsigned)SYS_renameat,
#endif
             (unsigned)SYS_unlinkat, (unsigned)SYS_renameat2}) {
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, nr, 0, 1));
        f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF));
    }
    f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    sock_fprog p{(unsigned short)f.size(), f.data()};
    // The kernel wants this of programs without rights. With it, sudo does not work in the command.
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) return -1;
    // Without the second flag (Linux 5.19) a signal could end a call that waits for the answer, which then fails with EINTR.
    return (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER | SECCOMP_FILTER_FLAG_WAIT_KILLABLE_RECV, &p);
}

bool sendHandle(int socket, int fd) {
    char c = 0;
    alignas(cmsghdr) char b[CMSG_SPACE(sizeof fd)] = {};
    iovec v{&c, 1};
    msghdr m{};
    m.msg_iov = &v, m.msg_iovlen = 1, m.msg_control = b, m.msg_controllen = sizeof b;
    cmsghdr* h = CMSG_FIRSTHDR(&m);
    h->cmsg_level = SOL_SOCKET, h->cmsg_type = SCM_RIGHTS, h->cmsg_len = CMSG_LEN(sizeof fd);
    memcpy(CMSG_DATA(h), &fd, sizeof fd);
    return sendmsg(socket, &m, 0) == 1;
}

int receiveHandle(int socket) {
    char c;
    alignas(cmsghdr) char b[CMSG_SPACE(sizeof(int))];
    iovec v{&c, 1};
    msghdr m{};
    m.msg_iov = &v, m.msg_iovlen = 1, m.msg_control = b, m.msg_controllen = sizeof b;
    if (recvmsg(socket, &m, MSG_CMSG_CLOEXEC) <= 0 || !CMSG_FIRSTHDR(&m)) return -1;
    int fd;
    memcpy(&fd, CMSG_DATA(CMSG_FIRSTHDR(&m)), sizeof fd);
    return fd;
}

string readFile(const string& path, size_t limit) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    string out;
    char b[65536];
    for (ssize_t n; fd >= 0 && out.size() < limit && (n = read(fd, b, sizeof b)) > 0;) out.append(b, n);
    if (fd >= 0) close(fd);
    return out;
}

// Which of these does a file have in it? Programs can be very large, so only a part of it is in memory.
std::vector<bool> marksIn(const string& path, const std::vector<string>& marks) {
    std::vector<bool> found(marks.size());
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    string part;
    std::vector<char> b(1 << 20);
    for (ssize_t n; fd >= 0 && (n = read(fd, b.data(), b.size())) > 0;) {
        part.append(b.data(), n);
        for (size_t i = 0; i < marks.size(); i++) found[i] = found[i] || contains(part, marks[i]);
        part.erase(0, part.size() > 64 ? part.size() - 64 : 0);   // a mark may lie across the border
    }
    if (fd >= 0) close(fd);
    return found;
}

// Handles that the caller of the tool left open for us, such as a pipe whose end somebody waits for
void closeOthers(int a, int b) {
    std::vector<int> all;
    if (DIR* d = opendir("/proc/self/fd")) {
        while (dirent* e = readdir(d)) all.push_back(atoi(e->d_name));
        closedir(d);
    }
    for (int fd : all)
        if (fd > 2 && fd != a && fd != b) close(fd);
}

string linkTo(const string& path) {
    char b[PATH_MAX];
    const ssize_t n = readlink(path.c_str(), b, sizeof b);
    return n > 0 ? string(b, n) : string();
}

class Helper {
public:
    Helper(int listener, int out, pid_t command) : listener(listener), out(out), command(command) {}

    void run() {
        seccomp_notif_sizes sizes{};
        syscall(SYS_seccomp, SECCOMP_GET_NOTIF_SIZES, 0, &sizes);
        in.resize(std::max<size_t>(sizes.seccomp_notif, sizeof(seccomp_notif)) / 8 + 1);
        answerSize = std::max<size_t>(sizes.seccomp_notif_resp, sizeof(seccomp_notif_resp)) / 8 + 1;
        ioctl(listener, SECCOMP_IOCTL_NOTIF_SET_FLAGS, 1ULL);   // Linux 6.6: hand over to this process at once
        // A signal can end a call until it was received here, and no longer after that. If more than one thread of the
        // command makes calls, this thread does nothing but receive them, and another one looks at the files. If only
        // one does, the next call cannot come before the answer. Then it is quicker to look at the files right here.
        std::thread looking;
        try {
            looking = std::thread(&Helper::answerAll, this);
        } catch (const std::exception&) {   // too many threads already: this one does all of it, more slowly
        }
        sigset_t none;
        sigemptyset(&none);
        while (true) {
            reap(WNOHANG);
            pollfd p{listener, POLLIN, 0};
            if (ppoll(&p, 1, nullptr, &none) < 0) {   // SIGCHLD can only come in here
                if (errno == EINTR) continue;
                break;
            }
            if (!(p.revents & POLLIN)) break;   // nobody has the filter any more
            if (!receive()) continue;
            std::unique_lock lock(m);
            if (received.size() > 1 || busy) together = afterOverlap;
            else if (together > 0) together--;
            if (!looking.joinable()) {
                while (!received.empty()) {
                    const seccomp_notif n = received.front();
                    received.pop_front();
                    lock.unlock();
                    lookAndGoOn(n);
                    lock.lock();
                }
                continue;
            }
            if (together > 0 || received.empty()) {
                lock.unlock();
                wake.notify_one();
                continue;
            }
            busy = true;   // so the other thread leaves the queue alone
            const seccomp_notif n = received.front();
            received.pop_front();
            lock.unlock();
            lookAndGoOn(n);
            lock.lock();
            if (received.empty()) continue;
            together = afterOverlap;
            lock.unlock();
            wake.notify_one();
        }
        reap(0);
        {
            std::lock_guard g(m);
            over = true;
        }
        wake.notify_one();
        if (looking.joinable()) looking.join();
    }

private:
    static constexpr int afterOverlap = 1000;   // so many calls without another one at the same time, and one thread does it all again

    bool receive() {
        std::fill(in.begin(), in.end(), 0);
        auto* n = (seccomp_notif*)in.data();
        if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, n)) return false;   // the process was killed meanwhile
        try {
            std::lock_guard g(m);
            received.push_back(*n);
            return true;
        } catch (const std::exception&) {   // out of memory: the call still has to go on
        }
        goOn(n->id);
        return false;
    }

    // Did others come while the first thread looks at files itself?
    void receiveWaiting() {
        if (std::this_thread::get_id() != receiver) return;
        for (pollfd p{listener, POLLIN, 0}; poll(&p, 1, 0) > 0 && (p.revents & POLLIN);) receive();
    }

    void lookAndGoOn(const seccomp_notif& n) {
        try {
            look(n);
        } catch (const std::exception&) {
        }
        {
            std::lock_guard g(m);   // before the answer: the next call of the same thread is not one at the same time
            busy = false;
        }
        goOn(n.id);
    }

    void answerAll() {
        for (std::unique_lock lock(m);;) {
            wake.wait(lock, [this] { return !busy && (over || !received.empty()); });
            if (received.empty()) return;
            busy = true;
            const seccomp_notif n = received.front();
            received.pop_front();
            lock.unlock();
            lookAndGoOn(n);
            lock.lock();
        }
    }

    void goOn(unsigned long long id) {
        alignas(8) char space[256] = {};   // the kernel may know a longer answer than we do
        if (answerSize * 8 > sizeof space) return;
        auto* a = (seccomp_notif_resp*)space;
        *a = {id, 0, 0, SECCOMP_USER_NOTIF_FLAG_CONTINUE};
        ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, a);
    }

    // What the command leaves behind belongs to us
    void reap(int how) {
        int status;
        for (pid_t p; (p = waitpid(-1, &status, how)) > 0;)
            if (p == command) {
                tell("end", std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status)));
                std::lock_guard g(writing);
                close(out), out = -1;
            }
    }

    struct Process { string program, kind; };

    string textAt(int pid, unsigned long long address) {
        const int fd = open(("/proc/" + std::to_string(pid) + "/mem").c_str(), O_RDONLY | O_CLOEXEC);
        string s;
        char b[256];
        while (fd >= 0 && s.size() < PATH_MAX) {   // not over the end of a page, the next one may not be there
            const ssize_t got = pread(fd, b, sizeof b - address % sizeof b, (off_t)address);
            if (got <= 0) break;
            const size_t end = strnlen(b, got);
            s.append(b, end);
            if (end < (size_t)got) break;
            address += got;
        }
        if (fd >= 0) close(fd);
        return s;
    }

    // As we can open it, and as the program would call it
    static string from(int pid, int folder, const string& name, string& shown) {
        const string proc = "/proc/" + std::to_string(pid), start = folder == AT_FDCWD ? proc + "/cwd" : proc + "/fd/" + std::to_string(folder);
        if (name.starts_with("/")) return shown = name, proc + "/root" + name;
        shown = linkTo(start) + "/" + name;
        return start + "/" + name;
    }

    const Process& process(int pid) {
        const string exe = "/proc/" + std::to_string(pid) + "/exe", program = linkTo(exe);
        struct stat s{};
        stat(exe.c_str(), &s);
        auto [it, fresh] = programs.try_emplace(std::to_string(s.st_dev) + ":" + std::to_string(s.st_ino) + ":" + program);
        if (fresh) {
            const std::vector<bool> has = marksIn(exe, {"\xff Go buildinf:", "rustc version "});
            it->second = {program, programKind(program, has[0], has[1])};
        }
        return it->second;
    }

    // The command and all that it started
    void tree(int pid, std::vector<int>& out) const {
        const string threads = "/proc/" + std::to_string(pid) + "/task";
        DIR* d = opendir(threads.c_str());
        if (!d) return;
        std::vector<int> next;
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            std::istringstream children(readFile(threads + "/" + e->d_name + "/children", 1 << 20));
            for (int child; children >> child;) next.push_back(child);
        }
        closedir(d);
        for (int child : next) out.push_back(child), tree(child, out);
    }

    void look(const seccomp_notif& n) {
        const int nr = n.data.nr, pid = (int)n.pid;
        const auto* arg = n.data.args;
        bool at = true, removes = nr == SYS_unlinkat, removesFolder = nr == SYS_unlinkat && (arg[2] & AT_REMOVEDIR);
#ifdef SYS_unlink
        if (nr == SYS_unlink || nr == SYS_rename || nr == SYS_rmdir) at = false, removes = nr != SYS_rename, removesFolder = nr == SYS_rmdir;
#endif
        calls++;
        tell("calls", std::to_string(calls));
        string shown, shownTo;
        const string name = textAt(pid, arg[at ? 1 : 0]);
        if (name.empty()) return;   // the call will fail
        const string path = from(pid, at ? (int)arg[0] : AT_FDCWD, name, shown);
        struct stat what{}, onto{};
        if (lstat(path.c_str(), &what)) return;   // the call will fail
        const bool folder = S_ISDIR(what.st_mode);
        // Go tries to delete each folder as a file first. That and the next one will fail.
        if (removes && (folder != removesFolder || (folder && !emptyFolder(path)))) return;
        if (!folder && !S_ISREG(what.st_mode)) return;
        bool replaces = false;
        string to;
        if (!removes) {
            const string target = textAt(pid, arg[at ? 3 : 1]);
            to = from(pid, at ? (int)arg[2] : AT_FDCWD, target, shownTo);
            if (target.empty() || !sameDrive(path, to)) return;   // the call will fail. Then most programs copy the file and delete it
            if (!lstat(to.c_str(), &onto)) {
                if (nr == SYS_renameat2 && (arg[4] & 1)) return;                            // RENAME_NOREPLACE
                if (onto.st_ino == what.st_ino && onto.st_dev == what.st_dev) return;       // two names of one file: nothing happens
                if (folder != S_ISDIR(onto.st_mode) || (folder && !emptyFolder(to))) return;   // the call will fail
                replaces = S_ISREG(onto.st_mode);
            }
        }
        char real[PATH_MAX];   // /proc shows open files by their real path
        const string inside = folder && realpath(path.c_str(), real) ? string(real) + "/" : string();
        std::vector<int> all;
        tree(getpid(), all);
        for (int p : all) {
            receiveWaiting();
            const string proc = "/proc/" + std::to_string(p), fds = proc + "/fd/";
            std::map<string, bool> once;
            auto found = [&](OpenedFile::Call call, OpenedFile::Use use, const string& file) {
                if (leaveOut(file) || !once.try_emplace(file, true).second) return;
                const Process opener = process(p), caller = process(pid);
                const bool own = sameProcess(p, pid);
                tell("file", std::to_string(call), file, call == OpenedFile::Replace ? string() : shownTo, opener.program, opener.kind, caller.program, caller.kind + (own ? "*" : ""), std::to_string(use));
            };
            struct stat now{};
            if (folder && !stat((proc + "/cwd").c_str(), &now)) {
                if (now.st_ino == what.st_ino && now.st_dev == what.st_dev) found(removes ? OpenedFile::Delete : OpenedFile::Rename, OpenedFile::Current, shown);
                else if (const string current = linkTo(proc + "/cwd"); !removes && current.starts_with(inside)) found(OpenedFile::Folder, OpenedFile::Current, current);
            }
            if (folder && removes) continue;
            DIR* d = opendir(fds.c_str());
            if (!d) continue;
            while (dirent* e = readdir(d)) {
                receiveWaiting();
                struct stat s{};
                if (e->d_name[0] == '.' || stat((fds + e->d_name).c_str(), &s) || !S_ISREG(s.st_mode) || (folder && s.st_nlink == 0)) continue;
                // Windows only minds the name that a file was opened with, not another one of the same file.
                auto same = [&](const struct stat& x, const string& name) { return s.st_ino == x.st_ino && s.st_dev == x.st_dev && (s.st_nlink == 1 || linkTo(fds + e->d_name) == inFull(name)); };
                if (!folder && same(what, path)) found(removes ? OpenedFile::Delete : OpenedFile::Rename, locked(proc, e->d_name) ? OpenedFile::Locked : OpenedFile::Open, shown);
                else if (replaces && same(onto, to)) found(OpenedFile::Replace, locked(proc, e->d_name) ? OpenedFile::Locked : OpenedFile::Open, shownTo);
                else if (const string open = folder ? linkTo(fds + e->d_name) : string(); folder && open.starts_with(inside)) found(OpenedFile::Folder, OpenedFile::Open, open);
            }
            closedir(d);
            // Programs, libraries and views of a file. Windows only minds if they are deleted or replaced. If a program has
            // more than one name, nobody has measured what happens to one of them.
            if (folder || (!removes && !replaces)) continue;
            if (const int use = mapped(proc, removes ? what : onto, removes ? path : to); use >= 0 && (use != OpenedFile::Runs || (removes ? what : onto).st_nlink == 1)) found(removes ? OpenedFile::Delete : OpenedFile::Replace, (OpenedFile::Use)use, removes ? shown : shownTo);
        }
    }

    static bool locked(const string& proc, const string& fd) { return contains(readFile(proc + "/fdinfo/" + fd, 1 << 16), "\nlock:"); }

    // How is this file in the memory of a process? -1 if it is not. The numbers of drives are not the same there on every file system.
    static int mapped(const string& proc, const struct stat& file, const string& path) {
        const string all = readFile(proc + "/maps", 64 << 20), number = " " + std::to_string(file.st_ino) + " ", name = baseName(path);
        int use = -1;
        for (size_t at = 0; (at = all.find(number, at)) != string::npos; at++) {   // "7f00-7f10 r-xp 00000000 08:01 1234   /tmp/a.so"
            const size_t start = all.rfind('\n', at) + 1, end = std::min(all.find('\n', at), all.size());
            const string line = all.substr(start, end - start);
            if (!contains(line, "/" + name)) continue;
            const size_t rights = line.find(' ') + 1;
            if (line.compare(rights + 2, 1, "x") == 0) return OpenedFile::Runs;
            use = OpenedFile::Mapped;
        }
        return use;
    }

    // Are the folders of the two on the same file system? The files themselves may say otherwise in a container.
    static bool sameDrive(const string& a, const string& b) {
        struct stat x{}, y{};
        auto folder = [](string p) {
            while (p.size() > 1 && p.back() == '/') p.pop_back();
            return p.substr(0, p.rfind('/') + 1);
        };
        return !stat(folder(a).c_str(), &x) && !stat(folder(b).c_str(), &y) && x.st_dev == y.st_dev;
    }

    // The folder without links in it, and the name as it is: the file itself may be a link.
    static string inFull(const string& path) {
        char real[PATH_MAX];
        const size_t cut = path.rfind('/');
        return realpath(path.substr(0, cut + 1).c_str(), real) ? (strcmp(real, "/") ? string(real) : string()) + path.substr(cut) : string();
    }

    static bool emptyFolder(const string& path) {
        DIR* d = opendir(path.c_str());
        if (!d) return false;
        bool empty = true;
        while (dirent* e = readdir(d)) empty = empty && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."));
        closedir(d);
        return empty;
    }

    static bool sameProcess(int process, int thread) { return process == thread || !access(("/proc/" + std::to_string(process) + "/task/" + std::to_string(thread)).c_str(), F_OK); }

    // One record: its fields end with a zero byte, and the record with another one
    template <class... S>
    void tell(const S&... fields) {
        string s;
        ((s += string(fields) + '\0'), ...);
        s += '\0';
        std::lock_guard g(writing);
        if (out < 0) return;
        for (size_t done = 0; done < s.size();) {
            const ssize_t w = write(out, s.data() + done, s.size() - done);
            if (w <= 0) return;   // the tool has its answer already
            done += w;
        }
    }

    int listener, out, calls = 0;
    pid_t command;
    size_t answerSize = 0;
    std::vector<long long> in;
    const std::thread::id receiver = std::this_thread::get_id();
    int together = 0;                     // more than 0: calls came at the same time, so the other thread looks
    std::map<string, Process> programs;   // only for look(), which runs in one thread at a time
    std::mutex m, writing;                // for the next four, and for "out"
    std::condition_variable wake;
    std::deque<seccomp_notif> received;
    bool busy = false, over = false;
};

}   // namespace

string watchCommand(const std::vector<string>& command, Watched& result) {
    if (!machine) return "this kind of processor is not supported";
    int records[2], sockets[2];
    if (pipe2(records, O_CLOEXEC) || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets)) return "no pipe: " + string(strerror(errno));
    fflush(stdout);
    const pid_t helper = fork();
    if (helper < 0) return "cannot start a process: " + string(strerror(errno));
    if (helper == 0) {
        prctl(PR_SET_CHILD_SUBREAPER, 1);   // so that whatever the command leaves behind stays below us
        sigset_t every, before;   // Ctrl+C must not end this process between the next two steps
        sigfillset(&every);
        sigprocmask(SIG_BLOCK, &every, &before);
        const pid_t child = fork();
        if (child == 0) {
            sigprocmask(SIG_SETMASK, &before, nullptr);
            const int l = listenToMyself();
            if (l < 0 || !sendHandle(sockets[1], l)) _exit(125);
            close(l);
            const char* flags = getenv("GOFLAGS");   // no cached results
            if (const string old = flags ? flags : ""; !contains(old, "-count")) setenv("GOFLAGS", (old + (old.empty() ? "" : " ") + "-count=1").c_str(), 1);
            std::vector<char*> args;
            for (const string& a : command) args.push_back((char*)a.c_str());
            args.push_back(nullptr);
            execvp(args[0], args.data());
            const string why = "rsheldfile: cannot start " + command[0] + ": " + strerror(errno) + "\n";
            (void)!write(2, why.data(), why.size());
            _exit(127);
        }
        for (int s : {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGPIPE, SIGTSTP}) signal(s, SIG_IGN);
        signal(SIGCHLD, [](int) {});   // only to wake up
        sigset_t ended;
        sigemptyset(&ended);
        sigaddset(&ended, SIGCHLD);
        sigprocmask(SIG_SETMASK, &ended, nullptr);
        close(sockets[1]), close(records[0]);
        const int l = child < 0 ? -1 : receiveHandle(sockets[0]);
        // This process may outlive the tool. Nobody should wait for it, or find its folder in use.
        const int null = open("/dev/null", O_RDWR | O_CLOEXEC);
        for (int fd : {0, 1, 2}) dup2(null, fd);
        closeOthers(l, records[1]);
        (void)!chdir("/");
        if (l >= 0) Helper(l, records[1], child).run();
        _exit(0);
    }
    close(records[1]), close(sockets[0]), close(sockets[1]);
    string text;
    bool ended = false;
    char b[65536];
    for (ssize_t n; (n = read(records[0], b, sizeof b)) > 0 || (n < 0 && errno == EINTR);) {
        if (n < 0) continue;
        text.append(b, n);
        size_t from = 0;
        for (size_t to; (to = text.find(string(2, '\0'), from)) != string::npos;) {
            // A field may be empty, so two zero bytes do not always end a record. Count the fields.
            std::vector<string> fields;
            const size_t need = text.compare(from, 5, "file\0", 5) == 0 ? 9 : 2;
            size_t at = from;
            for (size_t end; fields.size() < need && (end = text.find('\0', at)) != string::npos; at = end + 1) fields.push_back(text.substr(at, end - at));
            if (fields.size() < need || at >= text.size()) break;
            from = at + 1;
            if (fields[0] == "calls") result.calls = atoi(fields[1].c_str());
            else if (fields[0] == "end") result.exitCode = atoi(fields[1].c_str()), ended = true;
            else result.files.push_back({(OpenedFile::Call)atoi(fields[1].c_str()), fields[2], fields[3], fields[4], fields[5], fields[6], fields[7], false, (OpenedFile::Use)atoi(fields[8].c_str())});
            if (fields[0] == "file" && fields[7].ends_with("*")) result.files.back().own = true, result.files.back().callerKind.pop_back();
        }
        text.erase(0, from);
    }
    close(records[0]);
    int status = 0;
    if (!ended && waitpid(helper, &status, 0) == helper && WIFSIGNALED(status)) return "the second rsheldfile process was killed. From then on all deletes and renames of the command fail";
    if (!ended) return "the kernel does not let this program watch another one (it needs Linux 5.19 or later, and no other watcher)";
    return {};
}
