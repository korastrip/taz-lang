/* Taz core runtime: implementation of tz_runtime.h.
   Portable C99, libc only (plus <math.h> for fmod). */
#include "tz_runtime.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

/* ------------------------------------------------------------ process */

static int g_argc = 0;
static char **g_argv = NULL;

void tz_rt_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
#ifdef _WIN32
    /* Write exactly the bytes the program asks for ("\n", not "\r\n"), so
       output is the same on every OS. The one OS call outside platform_*.c:
       builtin print writes through stdio here. */
    (void)_setmode(_fileno(stdout), _O_BINARY);
    (void)_setmode(_fileno(stderr), _O_BINARY);
#endif
}

void tz_rt_exit(void) {
    fflush(stdout);
}

int64_t tz_rt_argc(void) {
    return (int64_t)g_argc;
}

const char *tz_rt_argv(int64_t i) {
    if (i < 0 || i >= (int64_t)g_argc || g_argv == NULL) {
        return "";
    }
    return g_argv[i];
}

static void (*g_panic_hook)(void) = NULL;

void tz_rt_panic_hook(void (*fn)(void)) {
    g_panic_hook = fn;
}

static void rt_run_panic_hook(void) {
    void (*fn)(void) = g_panic_hook;
    g_panic_hook = NULL; /* a panic inside the hook must not loop */
    if (fn != NULL) {
        fn();
    }
}

void tz_panic(const char *file, int64_t line, const char *msg) {
    fflush(stdout);
    rt_run_panic_hook();
    fprintf(stderr, "%s:%lld: panic: %s\n", file, (long long)line, msg);
    fflush(stderr);
    _Exit(101);
}

void tz_panic_str(const char *file, int64_t line, const char *prefix, tz_str msg) {
    fflush(stdout);
    rt_run_panic_hook();
    fprintf(stderr, "%s:%lld: panic: %s", file, (long long)line, prefix);
    if (msg.len > 0) {
        fwrite(msg.ptr, 1, (size_t)msg.len, stderr);
    }
    fputc('\n', stderr);
    fflush(stderr);
    _Exit(101);
}

/* ------------------------------------------------------------ allocation */

void *tz_alloc(size_t size) {
    void *p = malloc(size == 0 ? 1 : size);
    if (p == NULL) {
        tz_panic("taz", 0, "out of memory");
    }
    return p;
}

void *tz_realloc(void *p, size_t size) {
    void *q = realloc(p, size == 0 ? 1 : size);
    if (q == NULL) {
        tz_panic("taz", 0, "out of memory");
    }
    return q;
}

void tz_free(void *p) {
    free(p);
}

size_t tz_size_mul(int64_t n, size_t size) {
    if (n < 0) {
        tz_panic("taz", 0, "negative allocation size");
    }
    if (size != 0 && (uint64_t)n > (uint64_t)SIZE_MAX / size) {
        tz_panic("taz", 0, "out of memory");
    }
    return (size_t)n * size;
}

/* ------------------------------------------------------------ integers */

int64_t tz_float_to_int(double x, const char *file, int64_t line) {
    /* -2^63 is exact as a double; 2^63 is the first value out of range. */
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) {
        tz_panic(file, line, "float to int conversion out of range");
    }
    return (int64_t)x;
}

double tz_fmod(double a, double b) {
    return fmod(a, b);
}

int64_t tz_c_range(int64_t v, int64_t lo, int64_t hi, const char *file, int64_t line) {
    if (v < lo || v > hi) {
        tz_panic(file, line, "integer out of range for C type");
    }
    return v;
}

int64_t tz_c_from_u64(uint64_t v, const char *file, int64_t line) {
    if (v > (uint64_t)INT64_MAX) {
        tz_panic(file, line, "integer out of range for int");
    }
    return (int64_t)v;
}

uint64_t tz_hash_int(int64_t v) {
    /* splitmix64 finalizer */
    uint64_t x = (uint64_t)v;
    x ^= x >> 30;
    x *= UINT64_C(0xbf58476d1ce4e5b9);
    x ^= x >> 27;
    x *= UINT64_C(0x94d049bb133111eb);
    x ^= x >> 31;
    return x;
}

tz_range tz_range_new(int64_t start, int64_t end, bool inclusive) {
    tz_range r;
    r.start = start;
    r.end = end;
    r.inclusive = inclusive;
    return r;
}

/* ------------------------------------------------------------ strings */

struct tz_strobj {
    int64_t rc;
    char data[1];
};

tz_str tz_str_lit(const char *s, int64_t len) {
    tz_str r;
    r.ptr = s;
    r.len = len;
    r.obj = NULL;
    return r;
}

static tz_str str_alloc(int64_t len, char **data) {
    tz_str r;
    struct tz_strobj *o;
    if (len < 0 || (uint64_t)len > (uint64_t)SIZE_MAX - sizeof(struct tz_strobj)) {
        tz_panic("taz", 0, "out of memory");
    }
    o = (struct tz_strobj *)tz_alloc(sizeof(struct tz_strobj) + (size_t)len);
    o->rc = 1;
    o->data[len] = '\0';
    r.ptr = o->data;
    r.len = len;
    r.obj = o;
    *data = o->data;
    return r;
}

tz_str tz_str_from_bytes(const char *p, int64_t len) {
    char *d;
    tz_str r;
    if (len <= 0) {
        return tz_str_lit("", 0);
    }
    r = str_alloc(len, &d);
    memcpy(d, p, (size_t)len);
    return r;
}

tz_str tz_str_from_cstr(const char *s) {
    return tz_str_from_bytes(s, (int64_t)strlen(s));
}

void tz_str_retain(tz_str s) {
    if (s.obj != NULL) {
        s.obj->rc++;
    }
}

void tz_str_release(tz_str s) {
    if (s.obj != NULL && --s.obj->rc == 0) {
        tz_free(s.obj);
    }
}

tz_str tz_str_concat(tz_str a, tz_str b) {
    char *d;
    tz_str r;
    if (a.len == 0) {
        tz_str_retain(b);
        return b;
    }
    if (b.len == 0) {
        tz_str_retain(a);
        return a;
    }
    if (a.len > INT64_MAX - b.len) {
        tz_panic("taz", 0, "out of memory");
    }
    r = str_alloc(a.len + b.len, &d);
    memcpy(d, a.ptr, (size_t)a.len);
    memcpy(d + a.len, b.ptr, (size_t)b.len);
    return r;
}

bool tz_str_eq(tz_str a, tz_str b) {
    return a.len == b.len && (a.len == 0 || memcmp(a.ptr, b.ptr, (size_t)a.len) == 0);
}

int64_t tz_str_cmp(tz_str a, tz_str b) {
    int64_t n = a.len < b.len ? a.len : b.len;
    int c = n > 0 ? memcmp(a.ptr, b.ptr, (size_t)n) : 0;
    if (c != 0) {
        return c < 0 ? -1 : 1;
    }
    return a.len < b.len ? -1 : (a.len > b.len ? 1 : 0);
}

tz_str tz_str_slice(tz_str s, int64_t start, int64_t end, const char *file, int64_t line) {
    if (start < 0 || end < start || end > s.len) {
        tz_panic(file, line, "slice out of bounds");
    }
    if (start == 0 && end == s.len) {
        tz_str_retain(s);
        return s;
    }
    return tz_str_from_bytes(s.ptr + start, end - start);
}

tz_str tz_str_from_int(int64_t v) {
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%lld", (long long)v);
    return tz_str_from_bytes(buf, (int64_t)n);
}

/* Shortest decimal digits that round-trip; returns the decimal exponent
   (value = 0.d1d2d3... * 10^exp10) and writes the digits into out. */
static int shortest_digits(double v, char *out, int *ndigits) {
    char buf[40];
    int prec;
    for (prec = 1; prec <= 17; prec++) {
        snprintf(buf, sizeof buf, "%.*e", prec - 1, v);
        if (strtod(buf, NULL) == v) {
            break;
        }
    }
    {
        /* buf: d[.ddd]e[+-]xx */
        char *p = buf;
        int n = 0;
        int e;
        while (*p && *p != 'e') {
            if (*p >= '0' && *p <= '9') {
                out[n++] = *p;
            }
            p++;
        }
        e = atoi(p + 1);
        while (n > 1 && out[n - 1] == '0') {
            n--;
        }
        out[n] = '\0';
        *ndigits = n;
        return e + 1;
    }
}

/* JavaScript-like formatting, always with a decimal point or exponent:
   2.5, 3.0, 0.1, 1e+21, 1.5e-7, inf, -inf, nan. */
static int format_float(double v, char *buf, size_t cap) {
    char digits[24];
    int nd;
    int e;
    int pos = 0;
    int i;
    if (v != v) {
        return snprintf(buf, cap, "nan");
    }
    if (v == HUGE_VAL) {
        return snprintf(buf, cap, "inf");
    }
    if (v == -HUGE_VAL) {
        return snprintf(buf, cap, "-inf");
    }
    if (v == 0.0) {
        return snprintf(buf, cap, "%s", tz_signbit(v) ? "-0.0" : "0.0");
    }
    if (v < 0) {
        buf[pos++] = '-';
        v = -v;
    }
    e = shortest_digits(v, digits, &nd);
    if (e > 21 || e < -5) {
        /* exponent form d.ddde+xx */
        buf[pos++] = digits[0];
        if (nd > 1) {
            buf[pos++] = '.';
            for (i = 1; i < nd; i++) {
                buf[pos++] = digits[i];
            }
        }
        pos += snprintf(buf + pos, cap - (size_t)pos, "e%c%d", e - 1 >= 0 ? '+' : '-', e - 1 >= 0 ? e - 1 : 1 - e);
        return pos;
    }
    if (e <= 0) {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -e; i++) {
            buf[pos++] = '0';
        }
        for (i = 0; i < nd; i++) {
            buf[pos++] = digits[i];
        }
    } else {
        for (i = 0; i < e; i++) {
            buf[pos++] = i < nd ? digits[i] : '0';
        }
        buf[pos++] = '.';
        if (nd > e) {
            for (i = e; i < nd; i++) {
                buf[pos++] = digits[i];
            }
        } else {
            buf[pos++] = '0';
        }
    }
    buf[pos] = '\0';
    return pos;
}

tz_str tz_str_from_float(double v) {
    char buf[64];
    int n = format_float(v, buf, sizeof buf);
    return tz_str_from_bytes(buf, (int64_t)n);
}

tz_str tz_str_from_bool(bool v) {
    return v ? tz_str_lit("true", 4) : tz_str_lit("false", 5);
}

uint64_t tz_str_hash(tz_str s) {
    uint64_t h = UINT64_C(1469598103934665603);
    int64_t i;
    for (i = 0; i < s.len; i++) {
        h = (h ^ (unsigned char)s.ptr[i]) * UINT64_C(1099511628211);
    }
    return h;
}

tz_str tz_err_cstr(const char *msg) {
    return tz_str_from_cstr(msg);
}

/* ------------------------------------------------------------ string builder */

/* The buffer is allocated as a string object (refcount header followed by
   the bytes), so tz_strbuf_finish hands it over without copying. b->data
   points at the bytes; the object starts STROBJ_HEAD bytes before. */
#define STROBJ_HEAD offsetof(struct tz_strobj, data)

static struct tz_strobj *strbuf_obj(tz_strbuf *b) {
    return (struct tz_strobj *)(void *)(b->data - STROBJ_HEAD);
}

void tz_strbuf_init(tz_strbuf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void tz_strbuf_add_cstr(tz_strbuf *b, const char *s, int64_t len) {
    if (len <= 0) {
        return;
    }
    if (b->len + len + 1 > b->cap) {
        int64_t cap = b->cap < 32 ? 32 : b->cap;
        struct tz_strobj *o;
        while (cap < b->len + len + 1) {
            cap *= 2;
        }
        o = (struct tz_strobj *)tz_realloc(b->data ? strbuf_obj(b) : NULL, STROBJ_HEAD + (size_t)cap);
        b->data = o->data;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, (size_t)len);
    b->len += len;
}

void tz_strbuf_add_str(tz_strbuf *b, tz_str s) {
    tz_strbuf_add_cstr(b, s.ptr, s.len);
}

void tz_strbuf_add_int(tz_strbuf *b, int64_t v) {
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%lld", (long long)v);
    tz_strbuf_add_cstr(b, buf, (int64_t)n);
}

void tz_strbuf_add_float(tz_strbuf *b, double v) {
    char buf[64];
    int n = format_float(v, buf, sizeof buf);
    tz_strbuf_add_cstr(b, buf, (int64_t)n);
}

void tz_strbuf_add_bool(tz_strbuf *b, bool v) {
    if (v) {
        tz_strbuf_add_cstr(b, "true", 4);
    } else {
        tz_strbuf_add_cstr(b, "false", 5);
    }
}

tz_str tz_strbuf_finish(tz_strbuf *b) {
    tz_str r;
    struct tz_strobj *o;
    if (b->len == 0) {
        if (b->data) {
            tz_free(strbuf_obj(b));
        }
        tz_strbuf_init(b);
        return tz_str_lit("", 0);
    }
    o = strbuf_obj(b);
    if (b->cap > 2 * (b->len + 1) && b->cap > 64) {
        o = (struct tz_strobj *)tz_realloc(o, STROBJ_HEAD + (size_t)b->len + 1);
    }
    o->rc = 1;
    o->data[b->len] = '\0';
    r.ptr = o->data;
    r.len = b->len;
    r.obj = o;
    tz_strbuf_init(b);
    return r;
}

/* ------------------------------------------------------------ output */

void tz_rt_println(tz_str s) {
    if (s.len > 0) {
        fwrite(s.ptr, 1, (size_t)s.len, stdout);
    }
    fputc('\n', stdout);
}

void tz_rt_write(tz_str s, int64_t fd) {
    if (fd == 2) {
        fflush(stdout);
        if (s.len > 0) {
            fwrite(s.ptr, 1, (size_t)s.len, stderr);
        }
        return;
    }
    if (s.len > 0) {
        fwrite(s.ptr, 1, (size_t)s.len, stdout);
    }
}

/* "%" flags width "." prec, into spec (at least 32 bytes). */
static void fmt_spec(char *spec, const char *flags, int64_t width, int64_t prec) {
    int n = 0;
    spec[n++] = '%';
    while (*flags && n < 6) {
        spec[n++] = *flags++;
    }
    if (width > 0) {
        n += snprintf(spec + n, 12, "%d", (int)(width > 4096 ? 4096 : width));
    }
    if (prec >= 0) {
        n += snprintf(spec + n, 12, ".%d", (int)(prec > 4096 ? 4096 : prec));
    }
    spec[n] = '\0';
}

static tz_str fmt_render(const char *spec, bool is_float, long long i, double d) {
    char small[128];
    int n = is_float ? snprintf(small, sizeof small, spec, d) : snprintf(small, sizeof small, spec, i);
    char *big;
    tz_str r;
    if (n < 0) {
        return tz_str_lit("", 0);
    }
    if ((size_t)n < sizeof small) {
        return tz_str_from_bytes(small, (int64_t)n);
    }
    big = (char *)malloc((size_t)n + 1);
    if (!big) {
        tz_panic("taz", 0, "out of memory");
    }
    if (is_float) {
        snprintf(big, (size_t)n + 1, spec, d);
    } else {
        snprintf(big, (size_t)n + 1, spec, i);
    }
    r = tz_str_from_bytes(big, (int64_t)n);
    free(big);
    return r;
}

tz_str tz_fmt_int(int64_t v, const char *flags, int64_t width, int64_t prec, int64_t conv) {
    char spec[40];
    size_t n;
    fmt_spec(spec, flags, width, prec);
    n = strlen(spec);
    spec[n++] = 'l';
    spec[n++] = 'l';
    spec[n++] = conv == 'x' ? 'x' : conv == 'X' ? 'X' : conv == 'o' ? 'o' : 'd';
    spec[n] = '\0';
    return fmt_render(spec, false, (long long)v, 0.0);
}

tz_str tz_fmt_float(double v, const char *flags, int64_t width, int64_t prec, int64_t conv) {
    char spec[40];
    size_t n;
    fmt_spec(spec, flags, width, prec);
    n = strlen(spec);
    spec[n++] = conv == 'e' ? 'e' : conv == 'g' ? 'g' : 'f';
    spec[n] = '\0';
    return fmt_render(spec, true, 0, v);
}

/* %s: prec keeps at most prec characters, width pads to width characters
   (UTF-8 code points), on the left unless flags has '-'. */
tz_str tz_fmt_str(tz_str s, const char *flags, int64_t width, int64_t prec) {
    int64_t bytes = s.len;
    int64_t chars = 0;
    int64_t i;
    int64_t pad;
    bool left = strchr(flags, '-') != NULL;
    tz_strbuf b;
    for (i = 0; i < s.len; i++) {
        if (((unsigned char)s.ptr[i] & 0xC0) != 0x80) {
            if (prec >= 0 && chars == prec) {
                bytes = i;
                break;
            }
            chars++;
        }
    }
    pad = width > chars ? width - chars : 0;
    if (pad == 0 && bytes == s.len) {
        tz_str_retain(s);
        return s;
    }
    tz_strbuf_init(&b);
    if (!left) {
        for (i = 0; i < pad; i++) {
            tz_strbuf_add_cstr(&b, " ", 1);
        }
    }
    tz_strbuf_add_cstr(&b, s.ptr, bytes);
    if (left) {
        for (i = 0; i < pad; i++) {
            tz_strbuf_add_cstr(&b, " ", 1);
        }
    }
    return tz_strbuf_finish(&b);
}

int tz_rt_main_result(bool ok, tz_str err) {
    if (ok) {
        return 0;
    }
    fflush(stdout);
    fputs("error: ", stderr);
    if (err.len > 0) {
        fwrite(err.ptr, 1, (size_t)err.len, stderr);
    }
    fputc('\n', stderr);
    tz_str_release(err);
    return 1;
}

int tz_rt_exit_code(int64_t code) {
    return (int)(code & 255);
}

/* ------------------------------------------------------------ builtin instantiations */

/* The builtin list/map/option/result instantiations are static inline in
   tz_runtime.h; only res_void is implemented here. */

tz_res_void tz_res_void_ok(void) {
    tz_res_void r;
    r.ok = true;
    r.err = tz_str_lit("", 0);
    return r;
}

tz_res_void tz_res_void_err(tz_str msg) {
    tz_res_void r;
    r.ok = false;
    r.err = msg;
    return r;
}

void tz_res_void_retain(tz_res_void r) {
    if (!r.ok) {
        tz_str_retain(r.err);
    }
}

void tz_res_void_release(tz_res_void r) {
    if (!r.ok) {
        tz_str_release(r.err);
    }
}
