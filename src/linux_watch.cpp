// The kernel can tell a program about chosen system calls of another one (seccomp, "user notification", Linux 5.5).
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

#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>

#include "text.hpp"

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
             (unsigned)SYS_unlink, (unsigned)SYS_rename,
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
    return (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, &p);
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
        std::vector<long long> in(std::max<size_t>(sizes.seccomp_notif, sizeof(seccomp_notif)) / 8 + 1), answer(std::max<size_t>(sizes.seccomp_notif_resp, sizeof(seccomp_notif_resp)) / 8 + 1);
        auto* n = (seccomp_notif*)in.data();
        auto* a = (seccomp_notif_resp*)answer.data();
        sigset_t none;
        sigemptyset(&none);
        for (;;) {
            reap(WNOHANG);
            pollfd p{listener, POLLIN, 0};
            if (ppoll(&p, 1, nullptr, &none) < 0) {   // SIGCHLD can only come in here
                if (errno == EINTR) continue;
                return;
            }
            if (!(p.revents & POLLIN)) return reap(0);   // nobody has the filter any more
            std::fill(in.begin(), in.end(), 0);
            if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, n)) continue;   // the process was killed meanwhile
            const unsigned long long id = n->id;
            try {
                look(*n);
            } catch (const std::exception&) {   // out of memory: the call still has to go on
            }
            *a = {id, 0, 0, SECCOMP_USER_NOTIF_FLAG_CONTINUE};
            ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, a);
        }
    }

private:
    // What the command leaves behind belongs to us
    void reap(int how) {
        int status;
        for (pid_t p; (p = waitpid(-1, &status, how)) > 0;)
            if (p == command) tell("end", std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status))), close(out), out = -1;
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
            const string all = readFile(exe, 64 << 20);
            it->second = {program, programKind(program, contains(all, "\xff Go buildinf:"), contains(all, "rustc version "))};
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
        bool at = true, removes = nr == SYS_unlinkat;
#ifdef SYS_unlink
        if (nr == SYS_unlink || nr == SYS_rename) at = false, removes = nr == SYS_unlink;
#endif
        calls++;
        tell("calls", std::to_string(calls));
        if (removes && at && (arg[2] & AT_REMOVEDIR)) return;
        string shown, shownTo;
        const string path = from(pid, at ? (int)arg[0] : AT_FDCWD, textAt(pid, arg[at ? 1 : 0]), shown);
        struct stat what{}, onto{};
        if (lstat(path.c_str(), &what)) return;   // the call will fail
        const bool folder = S_ISDIR(what.st_mode);
        if (folder && removes) return;   // Go tries this first with every folder, and the call will fail
        if (!folder && !S_ISREG(what.st_mode)) return;
        bool replaces = false;
        if (!removes) {
            const string to = from(pid, at ? (int)arg[2] : AT_FDCWD, textAt(pid, arg[at ? 3 : 1]), shownTo);
            replaces = !lstat(to.c_str(), &onto) && S_ISREG(onto.st_mode) && (onto.st_ino != what.st_ino || onto.st_dev != what.st_dev);
        }
        char real[PATH_MAX];   // /proc shows open files by their real path
        const string inside = folder && realpath(path.c_str(), real) ? string(real) + "/" : string();
        std::vector<int> all;
        tree(getpid(), all);
        for (int p : all) {
            const string fds = "/proc/" + std::to_string(p) + "/fd/";
            DIR* d = opendir(fds.c_str());
            if (!d) continue;
            std::map<string, bool> once;
            while (dirent* e = readdir(d)) {
                struct stat s{};
                if (e->d_name[0] == '.' || stat((fds + e->d_name).c_str(), &s) || !S_ISREG(s.st_mode)) continue;
                auto same = [&](const struct stat& x) { return s.st_ino == x.st_ino && s.st_dev == x.st_dev; };
                OpenedFile f{OpenedFile::Delete, shown, shownTo, {}, {}, {}, {}, false};
                if (!folder && same(what)) f.call = removes ? OpenedFile::Delete : OpenedFile::Rename;
                else if (replaces && same(onto)) f.call = OpenedFile::Replace, f.path = shownTo, f.target.clear();
                else if (const string open = folder ? linkTo(fds + e->d_name) : string(); folder && open.starts_with(inside)) f.call = OpenedFile::Folder, f.path = open;
                else continue;
                if (leaveOut(f.path) || !once.try_emplace(f.path, true).second) continue;
                const Process &opener = process(p), &caller = process(pid);
                f.own = sameProcess(p, pid);
                f.opener = opener.program, f.openerKind = opener.kind, f.caller = caller.program, f.callerKind = caller.kind;
                tell("file", std::to_string(f.call), f.path, f.target, f.opener, f.openerKind, f.caller, f.callerKind + (f.own ? "*" : ""));
            }
            closedir(d);
        }
    }

    static bool sameProcess(int process, int thread) { return process == thread || !access(("/proc/" + std::to_string(process) + "/task/" + std::to_string(thread)).c_str(), F_OK); }

    // One record: its fields end with a zero byte, and the record with another one
    template <class... S>
    void tell(const S&... fields) {
        if (out < 0) return;
        string s;
        ((s += string(fields) + '\0'), ...);
        s += '\0';
        for (size_t done = 0; done < s.size();) {
            const ssize_t w = write(out, s.data() + done, s.size() - done);
            if (w <= 0) return;   // the tool has its answer already
            done += w;
        }
    }

    int listener, out, calls = 0;
    pid_t command;
    std::map<string, Process> programs;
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
        const pid_t child = fork();
        if (child == 0) {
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
        sigprocmask(SIG_BLOCK, &ended, nullptr);
        close(sockets[1]), close(records[0]);
        const int l = child < 0 ? -1 : receiveHandle(sockets[0]);
        // This process may outlive the tool. Nobody should wait for it, or find its folder in use.
        const int null = open("/dev/null", O_RDWR | O_CLOEXEC);
        for (int fd : {0, 1, 2}) dup2(null, fd);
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
            const size_t need = text.compare(from, 5, "file\0", 5) == 0 ? 8 : 2;
            size_t at = from;
            for (size_t end; fields.size() < need && (end = text.find('\0', at)) != string::npos; at = end + 1) fields.push_back(text.substr(at, end - at));
            if (fields.size() < need || at >= text.size()) break;
            from = at + 1;
            if (fields[0] == "calls") result.calls = atoi(fields[1].c_str());
            else if (fields[0] == "end") result.exitCode = atoi(fields[1].c_str()), ended = true;
            else result.files.push_back({(OpenedFile::Call)atoi(fields[1].c_str()), fields[2], fields[3], fields[4], fields[5], fields[6], fields[7], false});
            if (fields[0] == "file" && fields[7].ends_with("*")) result.files.back().own = true, result.files.back().callerKind.pop_back();
        }
        text.erase(0, from);
    }
    close(records[0]);
    if (!ended) return "the kernel does not let this program watch another one (it needs Linux 5.5 or later, and no other watcher)";
    return {};
}
