/* POSIX implementation of platform.h (Linux, macOS, BSDs). */
#ifndef _WIN32

#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1 /* TIOCGWINSZ */
#endif

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "platform.h"

extern char **environ;

static const char *pf_reason(int e) {
    switch (e) {
    case ENOENT: return "no such file or directory";
    case EACCES: return "permission denied";
    case EPERM: return "operation not permitted";
    case EEXIST: return "file exists";
    case ENOTDIR: return "not a directory";
    case EISDIR: return "is a directory";
    case ENOTEMPTY: return "directory not empty";
    case ENOSPC: return "no space left on device";
    case EROFS: return "read-only file system";
    case ENAMETOOLONG: return "file name too long";
    case EINVAL: return "invalid argument";
    default: return strerror(e);
    }
}

static bool pf_fail(const char *op, tz_str subject, int e, tz_str *err) {
    *err = tz_pf_errmsg(op, subject, pf_reason(e));
    return false;
}

static bool pf_check_path(const char *op, tz_str path, tz_str *err) {
    if (path.len == 0) {
        *err = tz_pf_errmsg(op, path, "empty path");
        return false;
    }
    if (tz_pf_has_nul(path)) {
        *err = tz_pf_errmsg(op, path, "path contains a NUL byte");
        return false;
    }
    return true;
}

bool tz_pf_read_file(tz_str path, tz_str *out, tz_str *err) {
    char chunk[65536];
    struct stat st;
    tz_strbuf b;
    int fd;
    if (!pf_check_path("read", path, err)) {
        return false;
    }
    do {
        fd = open(path.ptr, O_RDONLY);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return pf_fail("read", path, errno, err);
    }
    if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
        close(fd);
        return pf_fail("read", path, EISDIR, err);
    }
    tz_strbuf_init(&b);
    for (;;) {
        ssize_t n = read(fd, chunk, sizeof chunk);
        if (n < 0) {
            int e = errno;
            if (e == EINTR) {
                continue;
            }
            close(fd);
            tz_str_release(tz_strbuf_finish(&b));
            return pf_fail("read", path, e, err);
        }
        if (n == 0) {
            break;
        }
        tz_strbuf_add_cstr(&b, chunk, (int64_t)n);
    }
    close(fd);
    *out = tz_strbuf_finish(&b);
    return true;
}

bool tz_pf_write_file(tz_str path, tz_str data, bool append, tz_str *err) {
    const char *op = append ? "append" : "write";
    int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
    const char *p = data.ptr;
    int64_t left = data.len;
    int fd;
    if (!pf_check_path(op, path, err)) {
        return false;
    }
    do {
        fd = open(path.ptr, flags, 0666);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return pf_fail(op, path, errno, err);
    }
    while (left > 0) {
        size_t want = left > (int64_t)1 << 30 ? (size_t)1 << 30 : (size_t)left;
        ssize_t n = write(fd, p, want);
        if (n < 0) {
            int e = errno;
            if (e == EINTR) {
                continue;
            }
            close(fd);
            return pf_fail(op, path, e, err);
        }
        p += n;
        left -= (int64_t)n;
    }
    if (close(fd) != 0 && errno != EINTR) {
        return pf_fail(op, path, errno, err);
    }
    return true;
}

int64_t tz_pf_kind(tz_str path) {
    struct stat st;
    if (path.len == 0 || tz_pf_has_nul(path) || stat(path.ptr, &st) != 0) {
        return 0;
    }
    if (S_ISREG(st.st_mode)) {
        return 1;
    }
    if (S_ISDIR(st.st_mode)) {
        return 2;
    }
    return 3;
}

bool tz_pf_list_dir(tz_str path, tz_list_str out, tz_str *err) {
    DIR *d;
    if (!pf_check_path("list", path, err)) {
        return false;
    }
    d = opendir(path.ptr);
    if (d == NULL) {
        return pf_fail("list", path, errno, err);
    }
    for (;;) {
        struct dirent *ent;
        errno = 0;
        ent = readdir(d);
        if (ent == NULL) {
            int e = errno;
            closedir(d);
            if (e != 0) {
                return pf_fail("list", path, e, err);
            }
            return true;
        }
        if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) {
            tz_str name = tz_str_from_cstr(ent->d_name);
            tz_list_str_push(out, name);
            tz_str_release(name);
        }
    }
}

bool tz_pf_remove(tz_str path, tz_str *err) {
    struct stat st;
    if (!pf_check_path("remove", path, err)) {
        return false;
    }
    if (lstat(path.ptr, &st) != 0) {
        return pf_fail("remove", path, errno, err);
    }
    if (S_ISDIR(st.st_mode) ? rmdir(path.ptr) != 0 : unlink(path.ptr) != 0) {
        int e = errno;
        if (e == EEXIST) {
            e = ENOTEMPTY;
        }
        return pf_fail("remove", path, e, err);
    }
    return true;
}

bool tz_pf_mkdir(tz_str path, tz_str *err) {
    if (!pf_check_path("mkdir", path, err)) {
        return false;
    }
    if (mkdir(path.ptr, 0777) != 0) {
        return pf_fail("mkdir", path, errno, err);
    }
    return true;
}

bool tz_pf_rename(tz_str from, tz_str to, tz_str *err) {
    if (!pf_check_path("rename", from, err) || !pf_check_path("rename", to, err)) {
        return false;
    }
    if (rename(from.ptr, to.ptr) != 0) {
        return pf_fail("rename", from, errno, err);
    }
    return true;
}

bool tz_pf_cwd(tz_str *out, tz_str *err) {
    size_t cap = 256;
    for (;;) {
        char *buf = (char *)tz_alloc(cap);
        if (getcwd(buf, cap) != NULL) {
            *out = tz_str_from_cstr(buf);
            tz_free(buf);
            return true;
        }
        tz_free(buf);
        if (errno != ERANGE || cap > ((size_t)1 << 20)) {
            tz_str empty = tz_str_lit("", 0);
            return pf_fail("cwd", empty, errno, err);
        }
        cap *= 2;
    }
}

bool tz_pf_chdir(tz_str path, tz_str *err) {
    if (!pf_check_path("chdir", path, err)) {
        return false;
    }
    if (chdir(path.ptr) != 0) {
        return pf_fail("chdir", path, errno, err);
    }
    return true;
}

bool tz_pf_is_windows(void) {
    return false;
}

bool tz_pf_isatty(int64_t stream) {
    return isatty(stream == 0 ? 0 : stream == 2 ? 2 : 1) == 1;
}

int64_t tz_pf_term_width(void) {
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        return (int64_t)ws.ws_col;
    }
    if (ioctl(2, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        return (int64_t)ws.ws_col;
    }
    return 0;
}

int64_t tz_pf_term_height(void) {
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) {
        return (int64_t)ws.ws_row;
    }
    if (ioctl(2, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) {
        return (int64_t)ws.ws_row;
    }
    return 0;
}

bool tz_pf_set_echo(bool on) {
    struct termios t;
    tz_pf_raw_input(false);
    if (!isatty(0) || tcgetattr(0, &t) != 0) {
        return false;
    }
    if (on) {
        t.c_lflag |= (tcflag_t)ECHO;
    } else {
        t.c_lflag &= ~(tcflag_t)ECHO;
    }
    return tcsetattr(0, TCSANOW, &t) == 0;
}

static volatile sig_atomic_t pf_interrupted = 0;

static void pf_on_interrupt(int sig) {
    (void)sig;
    pf_interrupted = 1;
}

void tz_pf_catch_interrupt(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = pf_on_interrupt;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
}

bool tz_pf_interrupted(void) {
    return pf_interrupted != 0;
}

/* ---- raw input and cursor (tz/term readkey) ----
   The terminal state changed here is put back by pf_term_restore, which runs
   at exit (atexit, tz_pf_exit, panics) and from the handlers of the signals
   that would otherwise kill or stop the process with the terminal raw. Only
   async-signal-safe calls (tcsetattr, write) are made from the handlers. */

static struct termios pf_cooked;           /* stdin settings before raw input */
static struct termios pf_rawios;           /* settings while raw */
static volatile sig_atomic_t pf_raw = 0;   /* raw input is on */
static volatile sig_atomic_t pf_hidden = 0; /* the cursor is hidden */
static bool pf_hooks = false;

static void pf_term_restore(void) {
    if (pf_raw) {
        tcsetattr(0, TCSANOW, &pf_cooked);
    }
    if (pf_hidden) {
        static const char show[] = "\033[?25h";
        ssize_t w = write(2, show, sizeof show - 1);
        (void)w;
    }
}

static void pf_term_reapply(void) {
    if (pf_raw) {
        tcsetattr(0, TCSANOW, &pf_rawios);
    }
    if (pf_hidden) {
        static const char hide[] = "\033[?25l";
        ssize_t w = write(2, hide, sizeof hide - 1);
        (void)w;
    }
}

static void pf_on_fatal(int sig) {
    pf_term_restore();
    signal(sig, SIG_DFL);
    raise(sig);
}

static void pf_on_stop(int sig) {
    int saved = errno;
    sigset_t set;
    pf_term_restore();
    signal(sig, SIG_DFL);
    sigemptyset(&set);
    sigaddset(&set, sig);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    raise(sig); /* stops here until fg */
    signal(sig, pf_on_stop);
    pf_term_reapply();
    errno = saved;
}

/* Installs handler for sig unless the program set its own (catchinterrupt). */
static void pf_hook_signal(int sig, void (*handler)(int)) {
    struct sigaction old, sa;
    if (sigaction(sig, NULL, &old) != 0 || old.sa_handler != SIG_DFL) {
        return;
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

static void pf_term_hooks(void) {
    if (pf_hooks) {
        return;
    }
    pf_hooks = true;
    atexit(pf_term_restore);
    tz_rt_panic_hook(pf_term_restore);
    pf_hook_signal(SIGINT, pf_on_fatal);
    pf_hook_signal(SIGTERM, pf_on_fatal);
    pf_hook_signal(SIGHUP, pf_on_fatal);
    pf_hook_signal(SIGQUIT, pf_on_fatal);
    pf_hook_signal(SIGTSTP, pf_on_stop);
}

bool tz_pf_raw_input(bool on) {
    if (!on) {
        if (pf_raw) {
            tcsetattr(0, TCSANOW, &pf_cooked);
            pf_raw = 0;
        }
        return true;
    }
    if (pf_raw) {
        return true;
    }
    if (!isatty(0) || tcgetattr(0, &pf_cooked) != 0) {
        return false;
    }
    pf_rawios = pf_cooked;
    /* No line editing, no echo, bytes as typed (Enter is \r, Ctrl-S/Ctrl-V
       are plain keys); ISIG stays on so Ctrl-C and Ctrl-Z keep working, and
       output processing stays on so "\n" still starts a new line. */
    pf_rawios.c_lflag &= ~(tcflag_t)(ICANON | ECHO | IEXTEN);
    pf_rawios.c_iflag &= ~(tcflag_t)(IXON | ICRNL | INLCR | IGNCR);
    pf_rawios.c_cc[VMIN] = 1;
    pf_rawios.c_cc[VTIME] = 0;
    pf_term_hooks();
    if (tcsetattr(0, TCSANOW, &pf_rawios) != 0) {
        return false;
    }
    pf_raw = 1;
    return true;
}

int tz_pf_read_byte(int64_t timeout_ms) {
    unsigned char c;
    if (!isatty(0)) {
        int r = getc(stdin);
        return r == EOF ? -1 : r;
    }
    for (;;) {
        ssize_t n;
        if (timeout_ms >= 0) {
            struct pollfd p;
            int r;
            p.fd = 0;
            p.events = POLLIN;
            p.revents = 0;
            r = poll(&p, 1, timeout_ms > 60000 ? 60000 : (int)timeout_ms);
            if (r == 0) {
                return -2;
            }
            if (r < 0 && errno == EINTR) {
                if (pf_interrupted) {
                    return 3;
                }
                continue;
            }
        }
        n = read(0, &c, 1);
        if (n == 1) {
            return (int)c;
        }
        if (n < 0 && errno == EINTR) {
            if (pf_interrupted) {
                return 3;
            }
            continue;
        }
        return -1;
    }
}

void tz_pf_cursor(bool visible) {
    if (!tz_pf_ansi_terminal(2) || (visible ? !pf_hidden : pf_hidden)) {
        return;
    }
    fflush(stderr);
    pf_term_hooks();
    if (visible) {
        static const char show[] = "\033[?25h";
        ssize_t w = write(2, show, sizeof show - 1);
        (void)w;
        pf_hidden = 0;
    } else {
        static const char hide[] = "\033[?25l";
        ssize_t w = write(2, hide, sizeof hide - 1);
        (void)w;
        pf_hidden = 1;
    }
}

bool tz_pf_ansi_terminal(int64_t stream) {
    const char *term = getenv("TERM");
    if (!isatty(stream == 2 ? 2 : 1)) {
        return false;
    }
    return term == NULL || strcmp(term, "dumb") != 0;
}

tz_list_str tz_pf_args(void) {
    tz_list_str l = tz_list_str_new();
    int64_t n = tz_rt_argc();
    int64_t i;
    for (i = 1; i < n; i++) {
        tz_str a = tz_str_from_cstr(tz_rt_argv(i));
        tz_list_str_push(l, a);
        tz_str_release(a);
    }
    return l;
}

bool tz_pf_getenv(tz_str name, tz_str *out) {
    const char *v;
    if (name.len == 0 || tz_pf_has_nul(name)) {
        return false;
    }
    v = getenv(name.ptr);
    if (v == NULL) {
        return false;
    }
    *out = tz_str_from_cstr(v);
    return true;
}

static bool pf_check_env_name(const char *op, tz_str name, tz_str *err) {
    if (name.len == 0 || tz_pf_has_nul(name) || memchr(name.ptr, '=', (size_t)name.len) != NULL) {
        *err = tz_pf_errmsg(op, name, "invalid variable name");
        return false;
    }
    return true;
}

bool tz_pf_setenv(tz_str name, tz_str value, tz_str *err) {
    if (!pf_check_env_name("setenv", name, err)) {
        return false;
    }
    if (tz_pf_has_nul(value)) {
        *err = tz_pf_errmsg("setenv", name, "value contains a NUL byte");
        return false;
    }
    if (setenv(name.ptr, value.ptr, 1) != 0) {
        return pf_fail("setenv", name, errno, err);
    }
    return true;
}

bool tz_pf_unsetenv(tz_str name, tz_str *err) {
    if (!pf_check_env_name("unsetenv", name, err)) {
        return false;
    }
    if (unsetenv(name.ptr) != 0) {
        return pf_fail("unsetenv", name, errno, err);
    }
    return true;
}

void tz_pf_exit(int64_t code) {
    fflush(stdout);
    fflush(stderr);
    pf_term_restore();
    _Exit(code >= 0 && code <= 255 ? (int)code : 1);
}

static void pf_close(int fd) {
    if (fd >= 0) {
        close(fd);
    }
}

/* Reads both pipes to the end without deadlocking on a full pipe. */
static bool pf_drain(int fdo, int fde, tz_strbuf *bo, tz_strbuf *be) {
    char chunk[16384];
    struct pollfd fds[2];
    int open_count = 2;
    fds[0].fd = fdo;
    fds[0].events = POLLIN;
    fds[1].fd = fde;
    fds[1].events = POLLIN;
    while (open_count > 0) {
        int k;
        int r = poll(fds, 2, -1);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        for (k = 0; k < 2; k++) {
            if (fds[k].fd >= 0 && fds[k].revents != 0) {
                ssize_t n = read(fds[k].fd, chunk, sizeof chunk);
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                if (n <= 0) {
                    fds[k].fd = -1;
                    open_count--;
                } else {
                    tz_strbuf_add_cstr(k == 0 ? bo : be, chunk, (int64_t)n);
                }
            }
        }
    }
    return true;
}

/* posix_spawnp cannot always report that exec failed (glibc before 2.24,
   emulated systems): the child just exits with 127. Look the command up in
   PATH first so a missing command is always the error ENOENT. Returns 0 or
   an errno value. */
static int pf_find_command(const char *cmd) {
    const char *path;
    const char *p;
    if (strchr(cmd, '/')) {
        return access(cmd, X_OK) == 0 ? 0 : errno;
    }
    path = getenv("PATH");
    if (path == NULL || path[0] == '\0') {
        path = "/usr/bin:/bin";
    }
    p = path;
    for (;;) {
        const char *e = strchr(p, ':');
        size_t dl = e ? (size_t)(e - p) : strlen(p);
        size_t cl = strlen(cmd);
        char *full = (char *)tz_alloc(dl + cl + 3);
        bool ok;
        if (dl == 0) {
            full[0] = '.';
            dl = 1;
        } else {
            memcpy(full, p, dl);
        }
        full[dl] = '/';
        memcpy(full + dl + 1, cmd, cl + 1);
        ok = access(full, X_OK) == 0;
        tz_free(full);
        if (ok) {
            return 0;
        }
        if (!e) {
            return ENOENT;
        }
        p = e + 1;
    }
}

bool tz_pf_run(tz_list_str argv, tz_pf_proc *res, tz_str *err) {
    int64_t argc = tz_list_str_len(argv);
    int po[2] = {-1, -1};
    int pe[2] = {-1, -1};
    int devnull = -1;
    char **cargv;
    tz_str cmd;
    posix_spawn_file_actions_t fa;
    pid_t pid;
    int rc;
    int status = 0;
    int64_t i;
    tz_strbuf bo;
    tz_strbuf be;
    bool drained;

    if (argc == 0) {
        *err = tz_err_cstr("run: empty command");
        return false;
    }
    cmd = tz_list_str_get(argv, 0, "platform_posix.c", __LINE__);
    for (i = 0; i < argc; i++) {
        if (tz_pf_has_nul(tz_list_str_get(argv, i, "platform_posix.c", __LINE__))) {
            *err = tz_pf_errmsg("run", cmd, "argument contains a NUL byte");
            return false;
        }
    }
    if (cmd.len == 0) {
        *err = tz_err_cstr("run: empty command");
        return false;
    }
    rc = pf_find_command(cmd.ptr);
    if (rc != 0) {
        return pf_fail("run", cmd, rc, err);
    }
    if (pipe(po) != 0 || pipe(pe) != 0) {
        int e = errno;
        pf_close(po[0]);
        pf_close(po[1]);
        return pf_fail("run", cmd, e, err);
    }
    devnull = open("/dev/null", O_RDONLY);
    for (i = 0; i < 2; i++) {
        fcntl(po[i], F_SETFD, FD_CLOEXEC);
        fcntl(pe[i], F_SETFD, FD_CLOEXEC);
    }
    if (devnull >= 0) {
        fcntl(devnull, F_SETFD, FD_CLOEXEC);
    }

    cargv = (char **)tz_alloc(sizeof(char *) * (size_t)(argc + 1));
    for (i = 0; i < argc; i++) {
        /* posix_spawnp takes char *const[] but never writes through it. */
        cargv[i] = (char *)(uintptr_t)tz_list_str_get(argv, i, "platform_posix.c", __LINE__).ptr;
    }
    cargv[argc] = NULL;

    posix_spawn_file_actions_init(&fa);
    if (devnull >= 0) {
        posix_spawn_file_actions_adddup2(&fa, devnull, 0);
    }
    posix_spawn_file_actions_adddup2(&fa, po[1], 1);
    posix_spawn_file_actions_adddup2(&fa, pe[1], 2);
    rc = posix_spawnp(&pid, cmd.ptr, &fa, NULL, cargv, environ);
    posix_spawn_file_actions_destroy(&fa);
    tz_free(cargv);
    pf_close(devnull);
    pf_close(po[1]);
    pf_close(pe[1]);
    if (rc != 0) {
        pf_close(po[0]);
        pf_close(pe[0]);
        return pf_fail("run", cmd, rc, err);
    }

    tz_strbuf_init(&bo);
    tz_strbuf_init(&be);
    drained = pf_drain(po[0], pe[0], &bo, &be);
    pf_close(po[0]);
    pf_close(pe[0]);
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            int e = errno;
            tz_str_release(tz_strbuf_finish(&bo));
            tz_str_release(tz_strbuf_finish(&be));
            return pf_fail("run", cmd, e, err);
        }
    }
    if (!drained) {
        tz_str_release(tz_strbuf_finish(&bo));
        tz_str_release(tz_strbuf_finish(&be));
        *err = tz_pf_errmsg("run", cmd, "failed to read output");
        return false;
    }
    if (WIFEXITED(status)) {
        res->code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        res->code = 128 + (int64_t)WTERMSIG(status);
    } else {
        res->code = 1;
    }
    res->out = tz_strbuf_finish(&bo);
    res->err = tz_strbuf_finish(&be);
    return true;
}

int64_t tz_pf_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + (int64_t)ts.tv_nsec;
}

void tz_pf_sleep_ms(int64_t ms) {
    struct timespec req;
    struct timespec rem;
    if (ms <= 0) {
        return;
    }
    req.tv_sec = (time_t)(ms / 1000);
    req.tv_nsec = (long)((ms % 1000) * 1000000);
    while (nanosleep(&req, &rem) != 0 && errno == EINTR) {
        req = rem;
    }
}

void tz_pf_wall(int64_t *sec, int64_t *nsec) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    *sec = (int64_t)ts.tv_sec;
    *nsec = (int64_t)ts.tv_nsec;
}

/* Days since 1970-01-01 of a proleptic Gregorian date (H. Hinnant). */
static int64_t pf_days_from_civil(int64_t y, int64_t m, int64_t d) {
    int64_t era;
    int64_t yoe;
    int64_t doy;
    int64_t doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

int64_t tz_pf_utc_offset(int64_t unix_sec) {
    struct tm tm;
    time_t t = (time_t)unix_sec;
    int64_t local;
    tzset();
    if (localtime_r(&t, &tm) == NULL) {
        return 0;
    }
    local = pf_days_from_civil((int64_t)tm.tm_year + 1900, (int64_t)tm.tm_mon + 1, (int64_t)tm.tm_mday) * 86400 +
            (int64_t)tm.tm_hour * 3600 + (int64_t)tm.tm_min * 60 + (int64_t)tm.tm_sec;
    return local - unix_sec;
}

void tz_pf_entropy(uint8_t *buf, size_t n) {
    size_t got = 0;
    int fd;
    do {
        fd = open("/dev/urandom", O_RDONLY);
    } while (fd < 0 && errno == EINTR);
    if (fd >= 0) {
        while (got < n) {
            ssize_t r = read(fd, buf + got, n - got);
            if (r < 0 && errno == EINTR) {
                continue;
            }
            if (r <= 0) {
                break;
            }
            got += (size_t)r;
        }
        close(fd);
    }
    if (got < n) {
        uint64_t x = (uint64_t)tz_pf_mono_ns() ^ ((uint64_t)time(NULL) << 32) ^ (uint64_t)(uintptr_t)buf ^
                     ((uint64_t)getpid() << 16);
        for (; got < n; got++) {
            uint64_t z;
            x += UINT64_C(0x9E3779B97F4A7C15);
            z = x;
            z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
            z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
            buf[got] = (uint8_t)(z ^ (z >> 31));
        }
    }
}

void tz_pf_write(int64_t stream, tz_str s) {
    FILE *f = stream == 2 ? stderr : stdout;
    if (s.len > 0) {
        fwrite(s.ptr, 1, (size_t)s.len, f);
    }
}

int tz_pf_read_line(tz_str *out) {
    char chunk[4096];
    int64_t n = 0;
    bool any = false;
    bool cr = false;
    tz_strbuf b;
    tz_strbuf_init(&b);
    tz_pf_raw_input(false);
    for (;;) {
        int c = getc(stdin);
        if (c == EOF) {
            if (ferror(stdin)) {
                tz_str_release(tz_strbuf_finish(&b));
                return -1;
            }
            if (cr) {
                chunk[n++] = '\r';
            }
            break;
        }
        any = true;
        if (c == '\n') {
            break;
        }
        if (cr) {
            chunk[n++] = '\r';
            cr = false;
        }
        if (c == '\r') {
            cr = true;
        } else {
            chunk[n++] = (char)c;
        }
        if (n >= (int64_t)sizeof chunk - 1) {
            tz_strbuf_add_cstr(&b, chunk, n);
            n = 0;
        }
    }
    if (!any) {
        tz_str_release(tz_strbuf_finish(&b));
        return 0;
    }
    tz_strbuf_add_cstr(&b, chunk, n);
    *out = tz_strbuf_finish(&b);
    return 1;
}

bool tz_pf_read_stdin(tz_str *out, tz_str *err) {
    char chunk[65536];
    tz_strbuf b;
    tz_strbuf_init(&b);
    tz_pf_raw_input(false);
    for (;;) {
        size_t n = fread(chunk, 1, sizeof chunk, stdin);
        if (n > 0) {
            tz_strbuf_add_cstr(&b, chunk, (int64_t)n);
        }
        if (n < sizeof chunk) {
            if (ferror(stdin)) {
                tz_str_release(tz_strbuf_finish(&b));
                *err = tz_err_cstr("read stdin: input error");
                return false;
            }
            break;
        }
    }
    *out = tz_strbuf_finish(&b);
    return true;
}

#else
typedef int tz_platform_posix_unused;
#endif
