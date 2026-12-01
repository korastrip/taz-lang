/* tzfuzz: feeds random and mutated sources to `taz check` and reports crashes.
 *
 * usage: tzfuzz [-n iterations] [-s seed] [-t timeout_sec] [-o crash_dir] [-x] [-r]
 *               <taz> <corpus.tz>...
 *
 * Each iteration builds one input, either token soup (random sequences of Taz tokens
 * and nasty bytes) or a mutation of a corpus file (byte flips, deletions, insertions
 * of keywords/brackets/quotes/bidi characters/invalid UTF-8, splices between files,
 * truncation, deep nesting). It writes the input to a temporary .tz file and runs
 * `taz check` on it. A run fails when the process
 *   - is killed by a signal (crash, abort, sanitizer with abort_on_error=1),
 *   - exits with a code other than 0 (ok) or 1 (diagnostics),
 *   - prints a sanitizer report ("Sanitizer" / "runtime error:") on stderr,
 *   - does not finish within the timeout (hang).
 * Failing inputs are saved as <crash_dir>/crash-<seed>-<iter>.tz with a .txt reason.
 * -x stops at the first failure. -r replays the corpus files unmodified (one run each,
 * used to re-check saved crashes) instead of generating inputs.
 * Exit status: 0 if no failure, 1 otherwise, 2 on usage error.
 *
 * Portable C99 plus POSIX (fork/exec/waitpid); not built on Windows.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

typedef struct {
    char *data;
    size_t len;
} Blob;

static uint64_t rng_state[4];

static uint64_t rotl(uint64_t x, int k) {
    return (x << k) | (x >> (64 - k));
}

/* xoshiro256** */
static uint64_t rng_next(void) {
    uint64_t result = rotl(rng_state[1] * 5u, 7) * 9u;
    uint64_t t = rng_state[1] << 17;
    rng_state[2] ^= rng_state[0];
    rng_state[3] ^= rng_state[1];
    rng_state[1] ^= rng_state[2];
    rng_state[0] ^= rng_state[3];
    rng_state[2] ^= t;
    rng_state[3] = rotl(rng_state[3], 45);
    return result;
}

static void rng_seed(uint64_t seed) {
    int i;
    for (i = 0; i < 4; i++) {
        /* splitmix64 */
        uint64_t z = (seed += 0x9e3779b97f4a7c15u);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
        rng_state[i] = z ^ (z >> 31);
    }
}

/* Uniform-ish integer in [0, n). n must be > 0. */
static size_t rnd(size_t n) {
    return (size_t)(rng_next() % (uint64_t)n);
}

static void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n == 0 ? 1 : n);
    if (q == NULL) {
        fprintf(stderr, "tzfuzz: out of memory\n");
        exit(2);
    }
    return q;
}

static void buf_reserve(Buf *b, size_t extra) {
    if (b->len + extra > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + extra) {
            cap *= 2;
        }
        b->data = xrealloc(b->data, cap);
        b->cap = cap;
    }
}

static void buf_add(Buf *b, const char *s, size_t n) {
    buf_reserve(b, n);
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
    }
    b->len += n;
}

static void buf_adds(Buf *b, const char *s) {
    buf_add(b, s, strlen(s));
}

static void buf_insert(Buf *b, size_t at, const char *s, size_t n) {
    buf_reserve(b, n);
    memmove(b->data + at + n, b->data + at, b->len - at);
    memcpy(b->data + at, s, n);
    b->len += n;
}

static void buf_delete(Buf *b, size_t at, size_t n) {
    if (at + n > b->len) {
        n = b->len - at;
    }
    memmove(b->data + at, b->data + at + n, b->len - at - n);
    b->len -= n;
}

/* Tokens and fragments used for soup and insertions. */
static const char *const VOCAB[] = {
    /* keywords */
    "fn", "let", "if", "else", "while", "for", "in", "break", "continue", "return",
    "match", "struct", "enum", "pub", "extern", "type", "unsafe", "try", "true",
    "false", "none", "self",
    /* builtins and types */
    "int", "float", "bool", "str", "void", "ptr", "len", "ok", "err", "print",
    "range", "[int]", "{str: int}", "int?", "int!", "ptr[int]", "Box[T]", "[T]",
    /* directives */
    "@imp \"tz/io\"", "@imp \"./nope\"", "@impc \"stdio.h\"", "@", "@imp", "@impc",
    /* identifiers */
    "x", "y", "main", "io", "io.print", "Point", "Shape.circle", ".circle", "_",
    "a_very_long_identifier_name_that_goes_on_and_on_and_on_and_on_and_on",
    /* numbers */
    "0", "1", "42", "-1", "9223372036854775807", "9223372036854775808",
    "99999999999999999999999999", "0x", "0xff", "0b", "0b102", "1_000", "1__0", "1.",
    "1.0", ".5", "1e", "1e309", "1.0e-400", "0x_", "1_",
    /* operators */
    "+", "-", "*", "/", "%", "+%", "-%", "*%", "==", "!=", "<", "<=", ">", ">=",
    "&&", "||", "!", "&", "|", "^", "<<", ">>", "~", "=", "+=", "-=", "*=", "/=",
    "%=", "...", "..<", "..", ".", "?", "->", "=>", ",", ":", ";", "$", "#", "`",
    /* brackets */
    "(", ")", "[", "]", "{", "}", "((", "))", "{{", "}}",
    /* strings */
    "\"", "\"\"", "\"abc\"", "\"{x}\"", "\"{\"", "\"}\"", "\"\\{\"", "\"\\\"",
    "\"\\u{1F600}\"", "\"\\u{110000}\"", "\"\\u{D800}\"", "\"\\u{\"", "\"\\q\"",
    "\"{\"nested {\"deeper\"}\"}\"", "\"{1 +}\"", "\"{}\"", "'", "\\",
    /* comments */
    "//", "/*", "*/", "/* /* */", "/* */ */", "// comment\n",
    /* whitespace */
    "\n", "\n\n", " ", "\t", "\r", "\r\n", "\f", "\v",
    /* bidi controls (Trojan Source) */
    "\xe2\x80\xaa", "\xe2\x80\xab", "\xe2\x80\xac", "\xe2\x80\xad", "\xe2\x80\xae",
    "\xe2\x81\xa6", "\xe2\x81\xa7", "\xe2\x81\xa8", "\xe2\x81\xa9", "\xe2\x80\x8f",
    /* other unicode */
    "\xc3\xa9", "\xe2\x98\x83", "\xf0\x9f\x98\x80", "\xef\xbb\xbf", "\xe2\x80\x8b",
    /* invalid UTF-8 */
    "\xff", "\xfe", "\x80", "\xc0\x80", "\xc3", "\xe2\x82", "\xed\xa0\x80",
    "\xf4\x90\x80\x80", "\xf8\x88\x80\x80\x80",
    /* control bytes */
    "\x01", "\x1b", "\x7f",
    /* shebang */
    "#!/usr/bin/env taz\n",
    /* bigger fragments */
    "fn main() {\n", "fn f(x: int) -> int {\n  x\n}\n", "struct P {\n  x: int\n}\n",
    "enum E {\n  a\n  b(v: int)\n}\n", "match (x) {\n  _ => 1\n}\n",
    "for (i in 1...10) {\n", "while (true) {\n", "unsafe {\n", "x = try f()\n",
    "fn g[T](l: [T]) -> T? {\n", "P{x: 1}", "E.b(1)", "[1, \"deux\"]", "[]",
    "fn P.m(self) {\n", "return\n", "x = 1\nx = \"s\"\n", "let z = 1\nz = 2\n",
};
#define VOCAB_N (sizeof(VOCAB) / sizeof(VOCAB[0]))

static const char *pick_token(void) {
    return VOCAB[rnd(VOCAB_N)];
}

static void gen_soup(Buf *out) {
    size_t n = 1 + rnd(300);
    size_t i;
    for (i = 0; i < n; i++) {
        buf_adds(out, pick_token());
        if (rnd(3) == 0) {
            buf_adds(out, " ");
        }
    }
}

static void gen_deep(Buf *out) {
    static const char *const opens[] = {"(", "[", "{", "/*", "\"{", "-", "!", "if (x) {\n"};
    size_t which = rnd(sizeof(opens) / sizeof(opens[0]));
    size_t depth = 50 + rnd(rnd(4) == 0 ? 200000 : 5000);
    size_t i;
    buf_adds(out, "fn main() {\n  x = ");
    for (i = 0; i < depth; i++) {
        buf_adds(out, opens[which]);
    }
    buf_adds(out, "1");
    if (rnd(2) == 0) {
        static const char *const closes[] = {")", "]", "}", "*/", "}\"", "", "", "}\n"};
        for (i = 0; i < depth; i++) {
            buf_adds(out, closes[which]);
        }
    }
    buf_adds(out, "\n}\n");
}

static void mutate(Buf *b, const Blob *corpus, size_t ncorpus) {
    size_t n = 1 + rnd(8);
    size_t i;
    for (i = 0; i < n; i++) {
        size_t op = rnd(9);
        size_t at = b->len ? rnd(b->len + 1) : 0;
        switch (op) {
        case 0: /* flip a bit */
            if (b->len) {
                size_t p = rnd(b->len);
                b->data[p] = (char)((unsigned char)b->data[p] ^ (1u << rnd(8)));
            }
            break;
        case 1: /* random byte */
            if (b->len) {
                b->data[rnd(b->len)] = (char)rnd(256);
            }
            break;
        case 2: /* delete a range */
            if (b->len) {
                size_t p = rnd(b->len);
                buf_delete(b, p, 1 + rnd(rnd(4) == 0 ? 200 : 8));
            }
            break;
        case 3:
        case 4: { /* insert a token */
            const char *t = pick_token();
            buf_insert(b, at, t, strlen(t));
            break;
        }
        case 5: { /* duplicate a chunk of itself */
            if (b->len) {
                size_t p = rnd(b->len);
                size_t len = 1 + rnd(b->len - p);
                char *tmp = xrealloc(NULL, len);
                memcpy(tmp, b->data + p, len);
                buf_insert(b, at, tmp, len);
                free(tmp);
            }
            break;
        }
        case 6: { /* splice a chunk of another corpus file */
            const Blob *o = &corpus[rnd(ncorpus)];
            if (o->len) {
                size_t p = rnd(o->len);
                size_t len = 1 + rnd(o->len - p);
                buf_insert(b, at, o->data + p, len);
            }
            break;
        }
        case 7: /* truncate */
            if (b->len) {
                b->len = rnd(b->len);
            }
            break;
        default: { /* swap two lines' worth of bytes: move a chunk */
            if (b->len > 2) {
                size_t p = rnd(b->len - 1);
                size_t len = 1 + rnd(b->len - p - 1);
                char *tmp = xrealloc(NULL, len);
                memcpy(tmp, b->data + p, len);
                buf_delete(b, p, len);
                buf_insert(b, b->len ? rnd(b->len + 1) : 0, tmp, len);
                free(tmp);
            }
            break;
        }
        }
    }
}

static int read_file(const char *path, Blob *out) {
    FILE *f = fopen(path, "rb");
    Buf b = {NULL, 0, 0};
    char tmp[4096];
    size_t n;
    if (f == NULL) {
        return -1;
    }
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) {
        buf_add(&b, tmp, n);
    }
    fclose(f);
    out->data = b.data;
    out->len = b.len;
    return 0;
}

static int write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return -1;
    }
    if (len > 0 && fwrite(data, 1, len, f) != len) {
        fclose(f);
        return -1;
    }
    return fclose(f);
}

static void sleep_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* Runs `taz check input`. Returns a malloc'd failure reason, or NULL if fine. */
static char *run_check(const char *taz, const char *input, const char *errpath, long timeout_ms) {
    pid_t pid;
    int status = 0;
    long start;
    char *reason = NULL;
    Blob err = {NULL, 0};

    pid = fork();
    if (pid < 0) {
        perror("tzfuzz: fork");
        exit(2);
    }
    if (pid == 0) {
        int fd = open(errpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        int nul = open("/dev/null", O_RDWR);
        if (fd >= 0) {
            dup2(fd, 2);
            close(fd);
        }
        if (nul >= 0) {
            dup2(nul, 0);
            dup2(nul, 1);
            close(nul);
        }
        execl(taz, taz, "check", input, (char *)NULL);
        _exit(127);
    }
    start = now_ms();
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            break;
        }
        if (r < 0 && errno != EINTR) {
            perror("tzfuzz: waitpid");
            exit(2);
        }
        if (now_ms() - start > timeout_ms) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            reason = xrealloc(NULL, 64);
            snprintf(reason, 64, "hang (no exit after %ld ms)", timeout_ms);
            return reason;
        }
        sleep_ms(now_ms() - start < 50 ? 1 : 5);
    }

    reason = xrealloc(NULL, 128);
    reason[0] = '\0';
    if (WIFSIGNALED(status)) {
        snprintf(reason, 128, "killed by signal %d", WTERMSIG(status));
    } else if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        fprintf(stderr, "tzfuzz: cannot execute %s\n", taz);
        exit(2);
    } else if (WIFEXITED(status) && WEXITSTATUS(status) != 0 && WEXITSTATUS(status) != 1) {
        snprintf(reason, 128, "exit code %d (expected 0 or 1)", WEXITSTATUS(status));
    }
    if (read_file(errpath, &err) == 0 && err.len > 0) {
        Buf z = {NULL, 0, 0};
        buf_add(&z, err.data, err.len);
        buf_add(&z, "", 1);
        if (strstr(z.data, "Sanitizer") != NULL || strstr(z.data, "runtime error:") != NULL) {
            if (reason[0] == '\0') {
                snprintf(reason, 128, "sanitizer report on stderr");
            }
        }
        free(z.data);
    }
    free(err.data);
    if (reason[0] == '\0') {
        free(reason);
        return NULL;
    }
    return reason;
}

static void usage(void) {
    fprintf(stderr, "usage: tzfuzz [-n iterations] [-s seed] [-t timeout_sec] [-o crash_dir] [-x] [-r] "
                    "<taz> <corpus.tz>...\n");
    exit(2);
}

int main(int argc, char **argv) {
    long iterations = 1000;
    uint64_t seed = (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 16);
    long timeout_ms = 10000;
    const char *crash_dir = "fuzz/crashes";
    int keep_going = 1;
    int replay = 0;
    int argi = 1;
    const char *taz;
    Blob *corpus;
    const char **paths;
    size_t ncorpus = 0;
    char dir[512];
    char input[600];
    char errpath[600];
    const char *tmpdir = getenv("TMPDIR");
    long it;
    long failures = 0;

    while (argi < argc && argv[argi][0] == '-') {
        const char *o = argv[argi];
        if (strcmp(o, "-r") == 0) {
            replay = 1;
            argi++;
            continue;
        }
        if (strcmp(o, "-x") == 0) {
            keep_going = 0;
            argi++;
            continue;
        }
        if (argi + 1 >= argc) {
            usage();
        }
        if (strcmp(o, "-n") == 0) {
            iterations = strtol(argv[argi + 1], NULL, 10);
        } else if (strcmp(o, "-s") == 0) {
            seed = (uint64_t)strtoull(argv[argi + 1], NULL, 10);
        } else if (strcmp(o, "-t") == 0) {
            timeout_ms = strtol(argv[argi + 1], NULL, 10) * 1000L;
        } else if (strcmp(o, "-o") == 0) {
            crash_dir = argv[argi + 1];
        } else {
            usage();
        }
        argi += 2;
    }
    if (argi >= argc) {
        usage();
    }
    taz = argv[argi++];
    corpus = xrealloc(NULL, sizeof(Blob) * (size_t)(argc - argi + 1));
    paths = xrealloc(NULL, sizeof(char *) * (size_t)(argc - argi + 1));
    for (; argi < argc; argi++) {
        if (read_file(argv[argi], &corpus[ncorpus]) == 0) {
            paths[ncorpus] = argv[argi];
            ncorpus++;
        } else {
            fprintf(stderr, "tzfuzz: cannot read %s (skipped)\n", argv[argi]);
        }
    }
    if (replay) {
        size_t k;
        int bad = 0;
        if (tmpdir == NULL || tmpdir[0] == '\0') {
            tmpdir = "/tmp";
        }
        snprintf(errpath, sizeof errpath, "%s/tzfuzz-replay.%ld.txt", tmpdir, (long)getpid());
        for (k = 0; k < ncorpus; k++) {
            /* run on the original path so diagnostics name the real file */
            char *reason = run_check(taz, paths[k], errpath, timeout_ms);
            if (reason != NULL) {
                printf("FAIL %s: %s\n", paths[k], reason);
                free(reason);
                bad = 1;
            }
        }
        unlink(errpath);
        printf("tzfuzz: replayed %zu files, %s\n", ncorpus, bad ? "failures" : "all fine");
        return bad;
    }
    if (ncorpus == 0) {
        static char fallback[] = "fn main() {\n  x = 1\n}\n";
        corpus[0].data = fallback;
        corpus[0].len = sizeof fallback - 1;
        ncorpus = 1;
    }
    if (tmpdir == NULL || tmpdir[0] == '\0') {
        tmpdir = "/tmp";
    }
    snprintf(dir, sizeof dir, "%s/tzfuzz.%ld.%llu", tmpdir, (long)getpid(), (unsigned long long)seed);
    if (mkdir(dir, 0700) != 0) {
        perror("tzfuzz: mkdir");
        return 2;
    }
    snprintf(input, sizeof input, "%s/input.tz", dir);
    snprintf(errpath, sizeof errpath, "%s/stderr.txt", dir);
    rng_seed(seed);
    printf("tzfuzz: seed %llu, %ld iterations, %zu corpus files\n", (unsigned long long)seed,
           iterations, ncorpus);
    fflush(stdout);

    for (it = 0; it < iterations; it++) {
        Buf b = {NULL, 0, 0};
        size_t kind = rnd(10);
        char *reason;
        if (kind < 2) {
            gen_soup(&b);
        } else if (kind == 2 && rnd(4) == 0) {
            gen_deep(&b);
        } else {
            const Blob *src = &corpus[rnd(ncorpus)];
            buf_add(&b, src->data, src->len);
            mutate(&b, corpus, ncorpus);
        }
        if (write_file(input, b.data, b.len) != 0) {
            perror("tzfuzz: write input");
            return 2;
        }
        reason = run_check(taz, input, errpath, timeout_ms);
        if (reason != NULL) {
            char path[1024];
            Blob err = {NULL, 0};
            failures++;
            mkdir(crash_dir, 0755);
            snprintf(path, sizeof path, "%s/crash-%llu-%ld.tz", crash_dir, (unsigned long long)seed, it);
            write_file(path, b.data, b.len);
            printf("FAIL iteration %ld: %s -> %s\n", it, reason, path);
            snprintf(path, sizeof path, "%s/crash-%llu-%ld.txt", crash_dir, (unsigned long long)seed, it);
            if (read_file(errpath, &err) == 0) {
                Buf r = {NULL, 0, 0};
                buf_adds(&r, reason);
                buf_adds(&r, "\n--- stderr ---\n");
                buf_add(&r, err.data, err.len);
                write_file(path, r.data, r.len);
                free(r.data);
                free(err.data);
            }
            free(reason);
            if (!keep_going) {
                free(b.data);
                break;
            }
        }
        free(b.data);
        if ((it + 1) % 500 == 0) {
            printf("tzfuzz: %ld/%ld, %ld failures\n", it + 1, iterations, failures);
            fflush(stdout);
        }
    }
    unlink(input);
    unlink(errpath);
    rmdir(dir);
    printf("tzfuzz: done, %ld inputs, %ld failures\n", it, failures);
    return failures ? 1 : 0;
}
