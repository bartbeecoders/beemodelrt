// A socket that only programs of the same user can open: its folder is closed to others, and who
// connects is asked for by the kernel as well. It keeps no pointer that it is given.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static bool named(struct sockaddr_un *a, const uint8_t *path, size_t n) {
    *a = (struct sockaddr_un){.sun_family = AF_UNIX};
    if (!n || n + 6 > sizeof a->sun_path || memchr(path, 0, n)) return false;
    memcpy(a->sun_path, path, n);
    return true;
}
static bool ours(int fd) {
    struct ucred who; socklen_t n = sizeof who;
    return !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &n) && who.uid == geteuid();
}
// `out`: the socket, and the lock that says it is in use. 1 fine; 0 another program has it; -1 it can't.
int32_t bee_link_listen(const uint8_t *path, size_t n, int32_t *out, size_t on) {
    struct sockaddr_un a;
    if (on < 2 || !named(&a, path, n)) return -1;
    char dir[sizeof a.sun_path], lock[sizeof a.sun_path];
    memcpy(dir, a.sun_path, sizeof dir);
    char *end = strrchr(dir, '/'); if (!end || end == dir) return -1;
    *end = 0;
    struct stat s;
    if (mkdir(dir, 0700) && errno != EEXIST) return -1;
    if (lstat(dir, &s) || !S_ISDIR(s.st_mode) || s.st_uid != geteuid() || (s.st_mode & 077)) return -1;
    snprintf(lock, sizeof lock, "%s.lock", a.sun_path);
    int l = open(lock, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (l < 0) return -1;
    if (flock(l, LOCK_EX | LOCK_NB)) { bool busy = errno == EWOULDBLOCK; close(l); return busy ? 0 : -1; }
    int f = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    unlink(a.sun_path); // of one that ended badly: we have the lock
    if (f < 0 || bind(f, (struct sockaddr *)&a, sizeof a) || listen(f, 16)) { if (f >= 0) close(f); close(l); return -1; }
    out[0] = f; out[1] = l;
    return 1;
}
static void patience(int f, int seconds) {
    struct timeval t = {.tv_sec = seconds};
    setsockopt(f, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t); setsockopt(f, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
}
// Waits. -1: the socket is closed; -2: try again.
int32_t bee_link_accept(int32_t f) {
    int c = accept4(f, 0, 0, SOCK_CLOEXEC);
    if (c < 0) { if (errno == EINVAL || errno == EBADF || errno == ENOTSOCK) return -1; if (errno == EMFILE || errno == ENFILE || errno == ENOMEM) usleep(50000); return -2; }
    if (!ours(c)) { close(c); return -2; }
    patience(c, 5); // it has its line ready
    return c;
}
// Which process is at the other side; 0 if that isn't known.
int32_t bee_link_peer(int32_t f) { struct ucred who; socklen_t n = sizeof who; return getsockopt(f, SOL_SOCKET, SO_PEERCRED, &who, &n) ? 0 : who.pid; }
int32_t bee_link_connect(const uint8_t *path, size_t n) {
    struct sockaddr_un a;
    if (!named(&a, path, n)) return -1;
    int f = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (f < 0) return -1;
    if (connect(f, (struct sockaddr *)&a, sizeof a) || !ours(f)) { close(f); return -1; }
    patience(f, 100); // longer than the other side waits for its user
    return f;
}
// How many bytes; 0 at the end, -1 if it failed or took too long.
int64_t bee_link_read(int32_t f, uint8_t *out, size_t n) { ssize_t r; do r = recv(f, out, n, 0); while (r < 0 && errno == EINTR); return r; }
int64_t bee_link_write(int32_t f, const uint8_t *in, size_t n) { ssize_t r; do r = send(f, in, n, MSG_NOSIGNAL); while (r < 0 && errno == EINTR); return r; }
// The other side has gone, so nobody waits for an answer.
int32_t bee_link_gone(int32_t f) { char c; ssize_t r = recv(f, &c, 1, MSG_PEEK | MSG_DONTWAIT); return !r || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR); }
// Whether there is something to read, after waiting for so long at most.
int32_t bee_link_ready(int32_t f, int32_t ms) { struct pollfd p = {f, POLLIN, 0}; return poll(&p, 1, ms) > 0; }
void bee_link_stop(int32_t f) { shutdown(f, SHUT_RDWR); } // who waits in accept wakes
void bee_link_close(int32_t f) { if (f >= 0) close(f); }
