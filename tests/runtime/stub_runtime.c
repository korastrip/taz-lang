/* Private stand-in for runtime/tz_runtime.c, used only by the stdlib C unit
   tests. Implements tz_runtime.h and counts live heap objects so tests can
   assert that the stdlib code releases everything it allocates. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tz_runtime.h"
#include "stub_runtime.h"

int64_t tz_stub_live = 0;
static int g_argc = 0;
static char **g_argv = NULL;

struct tz_strobj {
    int64_t rc;
    char data[1];
};

void tz_rt_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
}

void tz_rt_exit(void) {
    fflush(stdout);
}

int64_t tz_rt_argc(void) {
    return (int64_t)g_argc;
}

const char *tz_rt_argv(int64_t i) {
    if (i < 0 || i >= (int64_t)g_argc) {
        return "";
    }
    return g_argv[i];
}

void tz_panic(const char *file, int64_t line, const char *msg) {
    fflush(stdout);
    fprintf(stderr, "%s:%lld: panic: %s\n", file, (long long)line, msg);
    _Exit(101);
}

void *tz_alloc(size_t size) {
    void *p = malloc(size == 0 ? 1 : size);
    if (p == NULL) {
        tz_panic("stub", 0, "out of memory");
    }
    tz_stub_live++;
    return p;
}

void *tz_realloc(void *p, size_t size) {
    void *q;
    if (p == NULL) {
        return tz_alloc(size);
    }
    q = realloc(p, size == 0 ? 1 : size);
    if (q == NULL) {
        tz_panic("stub", 0, "out of memory");
    }
    return q;
}

void tz_free(void *p) {
    if (p != NULL) {
        tz_stub_live--;
        free(p);
    }
}

tz_str tz_str_lit(const char *s, int64_t len) {
    tz_str r;
    r.ptr = s;
    r.len = len;
    r.obj = NULL;
    return r;
}

tz_str tz_str_from_bytes(const char *p, int64_t len) {
    tz_str r;
    struct tz_strobj *o;
    if (len == 0) {
        return tz_str_lit("", 0);
    }
    o = (struct tz_strobj *)tz_alloc(sizeof(struct tz_strobj) + (size_t)len);
    o->rc = 1;
    memcpy(o->data, p, (size_t)len);
    o->data[len] = '\0';
    r.ptr = o->data;
    r.len = len;
    r.obj = o;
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
    tz_strbuf buf;
    tz_strbuf_init(&buf);
    tz_strbuf_add_str(&buf, a);
    tz_strbuf_add_str(&buf, b);
    return tz_strbuf_finish(&buf);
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

int64_t tz_str_byte(tz_str s, int64_t i, const char *file, int64_t line) {
    if (i < 0 || i >= s.len) {
        tz_panic(file, line, "string index out of range");
    }
    return (int64_t)(unsigned char)s.ptr[i];
}

tz_str tz_str_slice(tz_str s, int64_t start, int64_t end, const char *file, int64_t line) {
    if (start < 0 || end < start || end > s.len) {
        tz_panic(file, line, "string slice out of range");
    }
    return tz_str_from_bytes(s.ptr + start, end - start);
}

tz_str tz_str_from_int(int64_t v) {
    char buf[32];
    snprintf(buf, sizeof buf, "%lld", (long long)v);
    return tz_str_from_cstr(buf);
}

tz_str tz_str_from_float(double v) {
    char buf[64];
    snprintf(buf, sizeof buf, "%.17g", v);
    return tz_str_from_cstr(buf);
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
        int64_t cap = b->cap < 16 ? 16 : b->cap;
        while (cap < b->len + len + 1) {
            cap *= 2;
        }
        b->data = (char *)tz_realloc(b->data, (size_t)cap);
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, (size_t)len);
    b->len += len;
}

void tz_strbuf_add_str(tz_strbuf *b, tz_str s) {
    tz_strbuf_add_cstr(b, s.ptr, s.len);
}

void tz_strbuf_add_int(tz_strbuf *b, int64_t v) {
    tz_str s = tz_str_from_int(v);
    tz_strbuf_add_str(b, s);
    tz_str_release(s);
}

void tz_strbuf_add_float(tz_strbuf *b, double v) {
    tz_str s = tz_str_from_float(v);
    tz_strbuf_add_str(b, s);
    tz_str_release(s);
}

void tz_strbuf_add_bool(tz_strbuf *b, bool v) {
    tz_strbuf_add_str(b, tz_str_from_bool(v));
}

tz_str tz_strbuf_finish(tz_strbuf *b) {
    tz_str r = tz_str_from_bytes(b->data == NULL ? "" : b->data, b->len);
    tz_free(b->data);
    tz_strbuf_init(b);
    return r;
}

#define STUB_LIST(M, T, RETAIN, RELEASE)                                                  \
    tz_list_##M tz_list_##M##_new(void) {                                                 \
        tz_list_##M l = (tz_list_##M)tz_alloc(sizeof *l);                                 \
        l->rc = 1;                                                                        \
        l->len = 0;                                                                       \
        l->cap = 0;                                                                       \
        l->data = NULL;                                                                   \
        return l;                                                                         \
    }                                                                                     \
    int64_t tz_list_##M##_len(tz_list_##M l) {                                            \
        return l->len;                                                                    \
    }                                                                                     \
    T tz_list_##M##_get(tz_list_##M l, int64_t i, const char *file, int64_t line) {       \
        if (i < 0 || i >= l->len) {                                                       \
            tz_panic(file, line, "list index out of range");                              \
        }                                                                                 \
        return l->data[i];                                                                \
    }                                                                                     \
    void tz_list_##M##_set(tz_list_##M l, int64_t i, T v, const char *file, int64_t line) { \
        if (i < 0 || i >= l->len) {                                                       \
            tz_panic(file, line, "list index out of range");                              \
        }                                                                                 \
        RETAIN(v);                                                                        \
        RELEASE(l->data[i]);                                                              \
        l->data[i] = v;                                                                   \
    }                                                                                     \
    void tz_list_##M##_push(tz_list_##M l, T v) {                                         \
        if (l->len == l->cap) {                                                           \
            l->cap = l->cap < 4 ? 4 : l->cap * 2;                                         \
            l->data = (T *)tz_realloc(l->data, sizeof(T) * (size_t)l->cap);               \
        }                                                                                 \
        RETAIN(v);                                                                        \
        l->data[l->len++] = v;                                                            \
    }                                                                                     \
    void tz_list_##M##_retain(tz_list_##M l) {                                            \
        l->rc++;                                                                          \
    }                                                                                     \
    void tz_list_##M##_release(tz_list_##M l) {                                           \
        int64_t i;                                                                        \
        if (--l->rc > 0) {                                                                \
            return;                                                                       \
        }                                                                                 \
        for (i = 0; i < l->len; i++) {                                                   \
            RELEASE(l->data[i]);                                                          \
        }                                                                                 \
        tz_free(l->data);                                                                 \
        tz_free(l);                                                                       \
    }

#define STUB_NOP(x) (void)(x)

STUB_LIST(str, tz_str, tz_str_retain, tz_str_release)
STUB_LIST(int, int64_t, STUB_NOP, STUB_NOP)
STUB_LIST(float, double, STUB_NOP, STUB_NOP)
STUB_LIST(bool, bool, STUB_NOP, STUB_NOP)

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

tz_str tz_err_cstr(const char *msg) {
    return tz_str_from_cstr(msg);
}
