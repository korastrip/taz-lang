/* OS services for the driver (see sys.h). */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "sys.h"

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

void sys_init(void) {
#ifdef _WIN32
    /* diagnostics and emitted files are byte for byte the same on every OS */
    (void)_setmode(_fileno(stdout), _O_BINARY);
    (void)_setmode(_fileno(stderr), _O_BINARY);
#endif
}

bool sys_color(int fd) {
    const char *nc = getenv("NO_COLOR");
    const char *term = getenv("TERM");
    if (nc && nc[0]) {
        return false;
    }
    if (getenv("FORCE_COLOR") && getenv("FORCE_COLOR")[0]) {
        return true;
    }
#ifdef _WIN32
    (void)term;
    {
        HANDLE h = GetStdHandle(fd == 1 ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE);
        DWORD mode = 0;
        if (!_isatty(fd == 1 ? 1 : 2) || !GetConsoleMode(h, &mode)) {
            return false;
        }
        /* 0x0004: ENABLE_VIRTUAL_TERMINAL_PROCESSING (Windows 10 and later) */
        return SetConsoleMode(h, mode | 0x0004) != 0;
    }
#else
    if (term && str_eq(term, "dumb")) {
        return false;
    }
    return isatty(fd == 1 ? 1 : 2) != 0;
#endif
}

char *sys_cwd(void) {
    char buf[4096];
#ifdef _WIN32
    if (_getcwd(buf, (int)sizeof buf)) {
        return xstrdup(buf);
    }
#else
    if (getcwd(buf, sizeof buf)) {
        return xstrdup(buf);
    }
#endif
    return xstrdup(".");
}

void sys_binary_stdin(void) {
#ifdef _WIN32
    (void)_setmode(_fileno(stdin), _O_BINARY);
#endif
}

static bool mkdir1(const char *p) {
#ifdef _WIN32
    return _mkdir(p) == 0 || sys_exists(p);
#else
    return mkdir(p, 0777) == 0 || errno == EEXIST;
#endif
}

bool sys_mkdirs(const char *path) {
    char *p = xstrdup(path);
    char *s;
    for (s = p + 1; *s; s++) {
        if (*s == '/' || *s == '\\') {
            char c = *s;
            *s = '\0';
            if (!(s > p && s[-1] == ':')) {
                mkdir1(p);
            }
            *s = c;
        }
    }
    return mkdir1(p);
}

bool sys_exists(const char *path) {
#ifdef _WIN32
    return _access(path, 0) == 0;
#else
    return access(path, F_OK) == 0;
#endif
}

bool sys_rename(const char *from, const char *to) {
#ifdef _WIN32
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(from, to) == 0;
#endif
}

long sys_pid(void) {
#ifdef _WIN32
    return (long)_getpid();
#else
    return (long)getpid();
#endif
}

const char *sys_exe_suffix(void) {
#ifdef _WIN32
    return ".exe";
#else
    return "";
#endif
}

bool sys_which(const char *prog) {
    const char *path = getenv("PATH");
    const char *s;
#ifdef _WIN32
    const char sep = ';';
#else
    const char sep = ':';
#endif
    if (strchr(prog, '/')) {
        return sys_exists(prog);
    }
    if (!path) {
        return false;
    }
    s = path;
    while (*s) {
        const char *e = strchr(s, sep);
        size_t n = e ? (size_t)(e - s) : strlen(s);
        if (n > 0) {
            char *dir = xstrndup(s, n);
#ifdef _WIN32
            if (sys_exists(xfmt("%s\\%s.exe", dir, prog))) {
                return true;
            }
#else
            char *f = xfmt("%s/%s", dir, prog);
            if (access(f, X_OK) == 0) {
                return true;
            }
#endif
        }
        if (!e) {
            break;
        }
        s = e + 1;
    }
    return false;
}

char *sys_default_cache_dir(void) {
#ifdef _WIN32
    const char *l = getenv("LOCALAPPDATA");
    return xfmt("%s\\taz", l ? l : ".");
#else
    const char *x = getenv("XDG_CACHE_HOME");
    const char *h = getenv("HOME");
    if (x && x[0]) {
        return xfmt("%s/taz", x);
    }
#ifdef __APPLE__
    return xfmt("%s/Library/Caches/taz", h ? h : "/tmp");
#else
    return xfmt("%s/.cache/taz", h ? h : "/tmp");
#endif
#endif
}

char *sys_self_path(void) {
#ifdef _WIN32
    char buf[4096];
    DWORD n = GetModuleFileNameA(NULL, buf, sizeof buf);
    return n ? xstrndup(buf, (size_t)n) : NULL;
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) {
        return xstrndup(buf, (size_t)n);
    }
    return NULL;
#endif
}

#ifdef _WIN32
static char *win_quote(const char *a) {
    Buf b;
    const char *p;
    if (*a && !strpbrk(a, " \t\"")) {
        return xstrdup(a);
    }
    buf_init(&b);
    buf_putc(&b, '"');
    for (p = a;; p++) {
        int bs = 0;
        while (*p == '\\') {
            p++;
            bs++;
        }
        if (!*p) {
            while (bs-- > 0) {
                buf_puts(&b, "\\\\");
            }
            break;
        }
        if (*p == '"') {
            while (bs-- > 0) {
                buf_puts(&b, "\\\\");
            }
            buf_puts(&b, "\\\"");
        } else {
            while (bs-- > 0) {
                buf_putc(&b, '\\');
            }
            buf_putc(&b, *p);
        }
    }
    buf_putc(&b, '"');
    return buf_take(&b);
}

static int win_spawn(const char *path, char **argv) {
    Vec q;
    int i;
    intptr_t rc;
    memset(&q, 0, sizeof q);
    for (i = 0; argv[i]; i++) {
        vec_push(&q, win_quote(argv[i]));
    }
    vec_push(&q, NULL);
    rc = _spawnvp(_P_WAIT, path, (const char *const *)q.items);
    return rc < 0 ? -1 : (int)rc;
}
#endif

int sys_run(char **argv) {
#ifdef _WIN32
    return win_spawn(argv[0], argv);
#else
    pid_t pid;
    int st;
    fflush(stdout);
    fflush(stderr);
    pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execvp(argv[0], argv);
        fprintf(stderr, "taz: cannot run %s\n", argv[0]);
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    if (WIFEXITED(st)) {
        return WEXITSTATUS(st);
    }
    if (WIFSIGNALED(st)) {
        return 128 + WTERMSIG(st);
    }
    return -1;
#endif
}

int sys_exec(const char *path, char **argv) {
#ifdef _WIN32
    int rc = win_spawn(path, argv);
    return rc < 0 ? 1 : rc;
#else
    execv(path, argv);
    fprintf(stderr, "taz: cannot run %s\n", path);
    return 1;
#endif
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

void sys_find_files(const char *dir, const char *suffix, Vec *out) {
#ifdef _WIN32
    struct _finddata_t fd;
    intptr_t h = _findfirst(xfmt("%s\\*", dir), &fd);
    int start = out->len;
    if (h == -1) {
        return;
    }
    do {
        char *p;
        if (fd.name[0] == '.') {
            continue;
        }
        p = xfmt("%s/%s", dir, fd.name);
        if (fd.attrib & _A_SUBDIR) {
            sys_find_files(p, suffix, out);
        } else if (str_ends(fd.name, suffix)) {
            vec_push(out, p);
        }
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
    qsort(out->items + start, (size_t)(out->len - start), sizeof(void *), cmp_str);
#else
    DIR *d = opendir(dir);
    struct dirent *e;
    Vec subs;
    int start = out->len;
    int i;
    if (!d) {
        return;
    }
    memset(&subs, 0, sizeof subs);
    while ((e = readdir(d)) != NULL) {
        struct stat st;
        char *p;
        if (e->d_name[0] == '.') {
            continue;
        }
        p = str_eq(dir, ".") ? xstrdup(e->d_name) : xfmt("%s/%s", dir, e->d_name);
        if (stat(p, &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            vec_push(&subs, p);
        } else if (str_ends(e->d_name, suffix)) {
            vec_push(out, p);
        }
    }
    closedir(d);
    qsort(out->items + start, (size_t)(out->len - start), sizeof(void *), cmp_str);
    qsort(subs.items, (size_t)subs.len, sizeof(void *), cmp_str);
    for (i = 0; i < subs.len; i++) {
        sys_find_files((char *)subs.items[i], suffix, out);
    }
#endif
}
