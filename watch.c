// Spike: does a seccomp listener see every delete and rename of a test program, and can it read who has the file open?
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#define TRAP(nr) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, nr, 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF)
static int install(void) {
    struct sock_filter f[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
#ifdef SYS_unlink
        TRAP(SYS_unlink), TRAP(SYS_rename), TRAP(SYS_rmdir),
#endif
#ifdef SYS_renameat
        TRAP(SYS_renameat),
#endif
        TRAP(SYS_unlinkat), TRAP(SYS_renameat2),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)};
    struct sock_fprog p = {sizeof f / sizeof *f, f};
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    return syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, &p);
}
static void sendfd(int s, int fd) {
    char c = 0, b[CMSG_SPACE(sizeof fd)] = {0}; struct iovec v = {&c, 1};
    struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = b, .msg_controllen = sizeof b};
    struct cmsghdr *h = CMSG_FIRSTHDR(&m); h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(sizeof fd);
    memcpy(CMSG_DATA(h), &fd, sizeof fd); sendmsg(s, &m, 0);
}
static int recvfd(int s) {
    char c, b[CMSG_SPACE(sizeof(int))]; struct iovec v = {&c, 1};
    struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = b, .msg_controllen = sizeof b};
    if (recvmsg(s, &m, 0) <= 0 || !CMSG_FIRSTHDR(&m)) return -1;
    int fd; memcpy(&fd, CMSG_DATA(CMSG_FIRSTHDR(&m)), sizeof fd); return fd;
}
static void readstr(int pid, unsigned long at, char *out, size_t n) {
    char p[64]; snprintf(p, sizeof p, "/proc/%d/mem", pid); int fd = open(p, O_RDONLY); out[0] = 0;
    ssize_t r = fd < 0 ? -1 : pread(fd, out, n - 1, at); if (fd >= 0) close(fd); out[r > 0 ? r : 0] = 0;
}
int main(int argc, char **argv) {
    int sp[2]; socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sp);
    int pid = fork();
    if (!pid) { int l = install(); if (l < 0) { perror("seccomp"); _exit(99); } sendfd(sp[1], l); close(l); execvp(argv[1], argv + 1); _exit(98); }
    close(sp[1]); int l = recvfd(sp[0]); if (l < 0) { puts("no listener"); return 1; }
    struct seccomp_notif_sizes z; syscall(SYS_seccomp, SECCOMP_GET_NOTIF_SIZES, 0, &z);
    struct seccomp_notif *q = calloc(1, z.seccomp_notif + 64); struct seccomp_notif_resp *a = calloc(1, z.seccomp_notif_resp + 64);
    int calls = 0, open_ = 0; double spent = 0; int status = 0;
    for (;;) {
        struct pollfd pf = {l, POLLIN, 0}; int n = poll(&pf, 1, 200);
        if (n == 0) { if (waitpid(pid, &status, WNOHANG) == pid) break; continue; }
        if (pf.revents & POLLHUP) break;
        memset(q, 0, z.seccomp_notif); if (ioctl(l, SECCOMP_IOCTL_NOTIF_RECV, q)) continue;
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0); calls++;
        int nr = q->data.nr, at = nr == SYS_unlinkat || nr == SYS_renameat2
#ifdef SYS_renameat
            || nr == SYS_renameat
#endif
            ;
        char name[4096], path[4200]; readstr(q->pid, q->data.args[at ? 1 : 0], name, sizeof name);
        int dir = at ? (int)q->data.args[0] : AT_FDCWD;
        if (name[0] == '/') snprintf(path, sizeof path, "/proc/%d/root%s", q->pid, name);
        else if (dir == AT_FDCWD) snprintf(path, sizeof path, "/proc/%d/cwd/%s", q->pid, name);
        else snprintf(path, sizeof path, "/proc/%d/fd/%d/%s", q->pid, dir, name);
        struct stat want, have;
        if (!lstat(path, &want) && S_ISREG(want.st_mode)) {
            DIR *ps = opendir("/proc"); struct dirent *e;
            while ((e = readdir(ps))) { if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
                char d[300]; snprintf(d, sizeof d, "/proc/%s/fd", e->d_name); DIR *fs = opendir(d); struct dirent *x; if (!fs) continue;
                while ((x = readdir(fs))) { if (x->d_name[0] == '.') continue; char g[600]; snprintf(g, sizeof g, "%s/%s", d, x->d_name);
                    if (!stat(g, &have) && have.st_ino == want.st_ino && have.st_dev == want.st_dev) {
                        char exe[300], to[4096]; snprintf(exe, sizeof exe, "/proc/%s/exe", e->d_name); ssize_t k = readlink(exe, to, sizeof to - 1); to[k > 0 ? k : 0] = 0;
                        open_++; fprintf(stderr, "OPEN %s %s by %s %s(caller %d)\n", nr == SYS_unlinkat && (q->data.args[2] & AT_REMOVEDIR) ? "rmdir" : at && nr != SYS_unlinkat ? "rename" : "delete", name, e->d_name, to, q->pid); } }
                closedir(fs); }
            closedir(ps);
        }
        a->id = q->id; a->error = 0; a->val = 0; a->flags = SECCOMP_USER_NOTIF_FLAG_CONTINUE; ioctl(l, SECCOMP_IOCTL_NOTIF_SEND, a);
        clock_gettime(CLOCK_MONOTONIC, &t1); spent += (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    }
    waitpid(pid, &status, 0);
    fprintf(stderr, "calls %d, open %d, %.3f ms each, exit %d\n", calls, open_, calls ? spent / calls : 0, WEXITSTATUS(status));
}
