// Another program, started by this one, which talks over its input and output. It keeps no pointer that it is given.
// It ends with this one: its input ends then, and `bee_run_stop` ends it and all that it started.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
enum { MOST_WORDS = 64 };

// `words`: each with a 0 behind it, the program first; `dir`: where it starts. `out`: its number, its input, its output, and
// what it says is wrong. 1, or the negative errno.
int32_t bee_run_start(const uint8_t *words, size_t n, const uint8_t *dir, size_t dn, int32_t *out, size_t on) {
    if (on < 4 || !n || words[n - 1] || !dn || dir[dn - 1]) return -EINVAL;
    char *copy = malloc(n), *args[MOST_WORDS + 1]; int count = 0;
    if (!copy) return -ENOMEM;
    memcpy(copy, words, n);
    for (size_t i = 0; i < n; i += strlen(copy + i) + 1) { if (count == MOST_WORDS) { free(copy); return -E2BIG; } args[count++] = copy + i; }
    args[count] = 0;
    int p[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}}, r = 0;
    for (int i = 0; i < 3 && !r; i++) if (pipe2(p[i], O_CLOEXEC)) r = errno;
    posix_spawn_file_actions_t files; posix_spawnattr_t how;
    posix_spawn_file_actions_init(&files); posix_spawnattr_init(&how);
    sigset_t none, usual; sigemptyset(&none); sigemptyset(&usual); sigaddset(&usual, SIGPIPE);
    pid_t pid = -1;
    if (!r) r = posix_spawn_file_actions_adddup2(&files, p[0][0], 0);
    if (!r) r = posix_spawn_file_actions_adddup2(&files, p[1][1], 1);
    if (!r) r = posix_spawn_file_actions_adddup2(&files, p[2][1], 2);
    if (!r) r = posix_spawn_file_actions_addchdir_np(&files, (const char *)dir);
    posix_spawnattr_setpgroup(&how, 0); posix_spawnattr_setsigmask(&how, &none); posix_spawnattr_setsigdefault(&how, &usual);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    if (!r) r = posix_spawnp(&pid, args[0], &files, &how, args, environ);
    posix_spawn_file_actions_destroy(&files); posix_spawnattr_destroy(&how); free(copy);
    int theirs[] = {p[0][0], p[1][1], p[2][1]}, ours[] = {p[0][1], p[1][0], p[2][0]};
    for (int i = 0; i < 3; i++) { if (theirs[i] >= 0) close(theirs[i]); if (r && ours[i] >= 0) close(ours[i]); }
    if (r) return -r;
    out[0] = pid; out[1] = ours[0]; out[2] = ours[1]; out[3] = ours[2];
    return 1;
}
// 0 at the end, -1 if it failed.
int64_t bee_run_read(int32_t f, uint8_t *out, size_t n) { ssize_t r; do r = read(f, out, n); while (r < 0 && errno == EINTR); return r; }
// A program that has gone must not end this one.
int64_t bee_run_write(int32_t f, const uint8_t *in, size_t n) {
    sigset_t pipe, was; sigemptyset(&pipe); sigaddset(&pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe, &was);
    ssize_t r; do r = write(f, in, n); while (r < 0 && errno == EINTR);
    if (r < 0 && errno == EPIPE && !sigismember(&was, SIGPIPE)) { const struct timespec now = {}; sigtimedwait(&pipe, 0, &now); }
    pthread_sigmask(SIG_SETMASK, &was, 0);
    return r;
}
void bee_run_close(int32_t f) { if (f >= 0) close(f); }
// 1: it has ended well; 2: it has ended otherwise, or nobody knows. Its number is free again. What it started and left behind ends too, while the number is still its own.
int32_t bee_run_ended(int32_t pid) {
    if (pid <= 1) return 2;
    siginfo_t i = {}; int s;
    if (waitid(P_PID, (id_t)pid, &i, WEXITED | WNOHANG | WNOWAIT)) { if (errno == ECHILD) return 2; } else if (i.si_pid != pid) return 0;
    kill(-pid, SIGKILL);
    pid_t r = waitpid(pid, &s, WNOHANG); 
    return r == pid ? (WIFEXITED(s) && WEXITSTATUS(s) == 0 ? 1 : 2) : r < 0 && errno == ECHILD ? 2 : 0;
}
// Asks it to end; `now`: ends it. Only while bee_run_ended says no.
void bee_run_stop(int32_t pid, int32_t now) { if (pid > 1) kill(-pid, now ? SIGKILL : SIGTERM); }
