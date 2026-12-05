/* Taz core runtime: panics, checked arithmetic, strings, generic containers.
   Portable C99, libc only. See DESIGN.md section 4 for the ABI contract. */
#ifndef TZ_RUNTIME_H
#define TZ_RUNTIME_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_MSC_VER) && !defined(__cplusplus)
#define TZ_INLINE static __inline
#else
#define TZ_INLINE static inline
#endif

#define TZ_NOP(x) ((void)(x))

/* Panic from an inline check. tz_panic never returns; the empty loop tells the
   C compiler so in standard C99 (no noreturn attribute): the failing path never
   joins the hot one, so values such as a list's len need not be reloaded after
   the check. */
#define TZ_FAIL(file, line, msg) \
    do {                         \
        tz_panic(file, line, msg); \
        for (;;) {               \
        }                        \
    } while (0)

/* C scalar types of @impc declarations, named so that generated code never
   spells a plain C integer type. */
typedef char tz_c_char;
typedef signed char tz_c_schar;
typedef unsigned char tz_c_uchar;
typedef short tz_c_short;
typedef unsigned short tz_c_ushort;
typedef int tz_c_int;
typedef unsigned int tz_c_uint;
typedef long tz_c_long;
typedef unsigned long tz_c_ulong;
typedef long long tz_c_longlong;
typedef unsigned long long tz_c_ulonglong;
typedef size_t tz_c_size;
typedef int8_t tz_c_int8;
typedef uint8_t tz_c_uint8;
typedef int16_t tz_c_int16;
typedef uint16_t tz_c_uint16;
typedef int32_t tz_c_int32;
typedef uint32_t tz_c_uint32;
typedef int64_t tz_c_int64;
typedef uint64_t tz_c_uint64;
typedef float tz_c_float;
typedef double tz_c_double;

/* Process lifecycle */
void tz_rt_init(int argc, char **argv);
void tz_rt_exit(void);
int64_t tz_rt_argc(void);
const char *tz_rt_argv(int64_t i);

/* Panics: flush stdout, print "file:line: panic: msg" to stderr, _Exit(101). */
void tz_panic(const char *file, int64_t line, const char *msg);
/* A function tz_panic runs before exiting (platform_*.c restores the terminal
   with it); a later call replaces the previous one. */
void tz_rt_panic_hook(void (*fn)(void));


/* Float classification without the <math.h> macros (some C libraries, e.g.
   mingw, define them in a way that trips -Wconversion). */
TZ_INLINE bool tz_isnan(double x) {
    return x != x;
}

TZ_INLINE bool tz_isfinite(double x) {
    return x - x == 0.0; /* inf - inf and nan - nan are nan */
}

TZ_INLINE bool tz_signbit(double x) {
    uint64_t bits;
    memcpy(&bits, &x, sizeof bits);
    return (bits >> 63) != 0;
}

/* Checked integer arithmetic (portable C, no builtins), inline so that the
   C compiler sees through it. */
/* uint64_t -> int64_t two's complement reinterpretation without
   implementation-defined conversions. */
TZ_INLINE int64_t tz_from_u64(uint64_t u) {
    if (u <= (uint64_t)INT64_MAX) {
        return (int64_t)u;
    }
    return -(int64_t)(~u) - 1;
}

TZ_INLINE int64_t tz_add_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    uint64_t ua = (uint64_t)a;
    uint64_t ub = (uint64_t)b;
    uint64_t ur = ua + ub;
    /* overflow iff a and b have the same sign and the result does not */
    if (((ua ^ ur) & (ub ^ ur)) >> 63) {
        TZ_FAIL(file, line, "integer overflow");
    }
    return tz_from_u64(ur);
}

TZ_INLINE int64_t tz_sub_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    uint64_t ua = (uint64_t)a;
    uint64_t ub = (uint64_t)b;
    uint64_t ur = ua - ub;
    /* overflow iff a and b have different signs and the result's sign is not a's */
    if (((ua ^ ub) & (ua ^ ur)) >> 63) {
        TZ_FAIL(file, line, "integer overflow");
    }
    return tz_from_u64(ur);
}

TZ_INLINE int64_t tz_mul_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    /* fast path: both operands in [-2^31, 2^31) cannot overflow */
    if ((uint64_t)a + UINT64_C(0x80000000) < UINT64_C(0x100000000) &&
        (uint64_t)b + UINT64_C(0x80000000) < UINT64_C(0x100000000)) {
        return a * b;
    }
    if (a > 0) {
        if (b > 0) {
            if (a > INT64_MAX / b) {
                TZ_FAIL(file, line, "integer overflow");
            }
        } else if (b < INT64_MIN / a) {
            TZ_FAIL(file, line, "integer overflow");
        }
    } else if (a < 0) {
        if (b > 0) {
            if (a < INT64_MIN / b) {
                TZ_FAIL(file, line, "integer overflow");
            }
        } else if (b < 0 && a < INT64_MAX / b) {
            TZ_FAIL(file, line, "integer overflow");
        }
    }
    return a * b;
}

TZ_INLINE int64_t tz_div_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    if (b == 0) {
        TZ_FAIL(file, line, "division by zero");
    }
    if (a == INT64_MIN && b == -1) {
        TZ_FAIL(file, line, "integer overflow");
    }
    return a / b;
}

TZ_INLINE int64_t tz_mod_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    if (b == 0) {
        TZ_FAIL(file, line, "division by zero");
    }
    if (a == INT64_MIN && b == -1) {
        TZ_FAIL(file, line, "integer overflow");
    }
    return a % b;
}

TZ_INLINE int64_t tz_neg_i64(int64_t a, const char *file, int64_t line) {
    if (a == INT64_MIN) {
        TZ_FAIL(file, line, "integer overflow");
    }
    return -a;
}

TZ_INLINE int64_t tz_shl_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    if (b < 0 || b > 63) {
        TZ_FAIL(file, line, "shift count out of range");
    }
    return tz_from_u64((uint64_t)a << b);
}

TZ_INLINE int64_t tz_shr_i64(int64_t a, int64_t b, const char *file, int64_t line) {
    if (b < 0 || b > 63) {
        TZ_FAIL(file, line, "shift count out of range");
    }
    if (a < 0) {
        return ~(~a >> b); /* arithmetic shift, portable */
    }
    return a >> b;
}

TZ_INLINE int64_t tz_wadd_i64(int64_t a, int64_t b) {
    return tz_from_u64((uint64_t)a + (uint64_t)b);
}

TZ_INLINE int64_t tz_wsub_i64(int64_t a, int64_t b) {
    return tz_from_u64((uint64_t)a - (uint64_t)b);
}

TZ_INLINE int64_t tz_wmul_i64(int64_t a, int64_t b) {
    return tz_from_u64((uint64_t)a * (uint64_t)b);
}

/* Bounds check for indexing: returns i, panics when out of range. */
TZ_INLINE int64_t tz_index(int64_t i, int64_t len, const char *file, int64_t line) {
    if ((uint64_t)i >= (uint64_t)len) {
        TZ_FAIL(file, line, "index out of bounds");
    }
    return i;
}

/* Conversions */
int64_t tz_float_to_int(double x, const char *file, int64_t line);
double tz_fmod(double a, double b);
/* a / b, out of line of constant folding: the code generator uses it when b is
   the literal 0.0, which MSVC refuses to fold. */
TZ_INLINE double tz_fdiv(double a, double b) {
    return a / b;
}
/* C interop: range-checked narrowing of int to a C integer type. */
int64_t tz_c_range(int64_t v, int64_t lo, int64_t hi, const char *file, int64_t line);
int64_t tz_c_from_u64(uint64_t v, const char *file, int64_t line);

/* Strings: immutable, UTF-8, refcounted. ptr[len] == '\0' always. obj == NULL for literals. */
struct tz_strobj;
typedef struct {
    const char *ptr;
    int64_t len;
    struct tz_strobj *obj;
} tz_str;

tz_str tz_str_lit(const char *s, int64_t len);
tz_str tz_str_from_cstr(const char *s);
tz_str tz_str_from_bytes(const char *p, int64_t len);
void tz_str_retain(tz_str s);
void tz_str_release(tz_str s);
tz_str tz_str_concat(tz_str a, tz_str b);
bool tz_str_eq(tz_str a, tz_str b);
int64_t tz_str_cmp(tz_str a, tz_str b);
tz_str tz_str_slice(tz_str s, int64_t start, int64_t end, const char *file, int64_t line);
tz_str tz_str_from_int(int64_t v);
tz_str tz_str_from_float(double v);
tz_str tz_str_from_bool(bool v);
uint64_t tz_str_hash(tz_str s);

/* s[i]: the i-th byte, bounds-checked. */
TZ_INLINE int64_t tz_str_byte(tz_str s, int64_t i, const char *file, int64_t line) {
    if (i < 0 || i >= s.len) {
        TZ_FAIL(file, line, "index out of bounds");
    }
    return (int64_t)(unsigned char)s.ptr[i];
}

/* Panic whose message is prefix followed by the bytes of msg (panic(s), assert, unwrap). */
void tz_panic_str(const char *file, int64_t line, const char *prefix, tz_str msg);

/* String builder (used by interpolation). */
typedef struct {
    char *data;
    int64_t len;
    int64_t cap;
} tz_strbuf;

void tz_strbuf_init(tz_strbuf *b);
void tz_strbuf_add_str(tz_strbuf *b, tz_str s);
void tz_strbuf_add_cstr(tz_strbuf *b, const char *s, int64_t len);
void tz_strbuf_add_int(tz_strbuf *b, int64_t v);
void tz_strbuf_add_float(tz_strbuf *b, double v);
void tz_strbuf_add_bool(tz_strbuf *b, bool v);
tz_str tz_strbuf_finish(tz_strbuf *b);

/* Builtin print(x): writes s and a newline to stdout. */
void tz_rt_println(tz_str s);
void tz_rt_write(tz_str s, int64_t fd); /* io.printf (fd 1) and io.eprintf (fd 2) */

/* One %-specifier of io.printf / string.format, checked by the compiler.
   flags is a subset of "-0+ ", width and prec are -1 when absent. */
tz_str tz_fmt_int(int64_t v, const char *flags, int64_t width, int64_t prec, int64_t conv);
tz_str tz_fmt_float(double v, const char *flags, int64_t width, int64_t prec, int64_t conv);
tz_str tz_fmt_str(tz_str s, const char *flags, int64_t width, int64_t prec);
/* Exit code of a `fn main() -> void!`: prints "error: <msg>" on failure and
   releases err. */
int tz_rt_main_result(bool ok, tz_str err);
/* Exit code of a `fn main() -> int` (truncated to 0..255 like the shell). */
int tz_rt_exit_code(int64_t code);

/* Allocation: aborts with a panic on out-of-memory. */
void *tz_alloc(size_t size);
void *tz_realloc(void *p, size_t size);
void tz_free(void *p);
/* n * size with overflow check (panics). */
size_t tz_size_mul(int64_t n, size_t size);

/* Ranges */
typedef struct {
    int64_t start;
    int64_t end;
    bool inclusive;
} tz_range;

tz_range tz_range_new(int64_t start, int64_t end, bool inclusive);

/* Hashing and equality helpers used by maps. */
uint64_t tz_hash_int(int64_t v);
#define TZ_HASH_BOOL(v) ((uint64_t)((v) ? 1u : 2u))
#define TZ_EQ_SCALAR(a, b) ((a) == (b))

/* ------------------------------------------------------------------
   Generic instantiations. For every Taz type the compiler (and this
   header, for the builtin ones) uses up to four guarded sections:
     TZ_FWD_<M>   forward typedef        TZ_DEF_<M>   full type
     TZ_PROTO_<M> function prototypes    TZ_IMPL_<M>  function bodies
   Lists: tz_list_<M>_{new,len,get,at,set,push,pop,insert,remove,clear,
   slice,retain,release}. get/at return borrowed elements; pop/remove
   return owned values; push/set/insert retain what they store.
   Options/results: tz_opt_<M>_{some,none}, tz_res_<M>_{ok,err} take
   ownership of their argument; retain/release exist for all of them.
   ------------------------------------------------------------------ */

#define TZ_OPT_FWD(M) typedef struct tz_opt_##M tz_opt_##M;
#define TZ_OPT_BODY(M, T) \
    struct tz_opt_##M {   \
        bool has;         \
        T value;          \
    };
#define TZ_OPT_DECL(M, T) TZ_OPT_FWD(M) TZ_OPT_BODY(M, T)

#define TZ_RES_FWD(M) typedef struct tz_res_##M tz_res_##M;
#define TZ_RES_BODY(M, T) \
    struct tz_res_##M {   \
        bool ok;          \
        T value;          \
        tz_str err;       \
    };
#define TZ_RES_DECL(M, T) TZ_RES_FWD(M) TZ_RES_BODY(M, T)

#define TZ_OPT_PROTOS(M, T, SC)                   \
    SC tz_opt_##M tz_opt_##M##_some(T v);         \
    SC tz_opt_##M tz_opt_##M##_none(void);        \
    SC void tz_opt_##M##_retain(tz_opt_##M o);    \
    SC void tz_opt_##M##_release(tz_opt_##M o);

#define TZ_OPT_IMPL(M, T, RET, REL, SC)          \
    SC tz_opt_##M tz_opt_##M##_some(T v) {       \
        tz_opt_##M o;                            \
        memset(&o, 0, sizeof o);                 \
        o.has = true;                            \
        o.value = v;                             \
        return o;                                \
    }                                            \
    SC tz_opt_##M tz_opt_##M##_none(void) {      \
        tz_opt_##M o;                            \
        memset(&o, 0, sizeof o);                 \
        o.has = false;                           \
        return o;                                \
    }                                            \
    SC void tz_opt_##M##_retain(tz_opt_##M o) {  \
        if (o.has) {                             \
            RET(o.value);                        \
        }                                        \
    }                                            \
    SC void tz_opt_##M##_release(tz_opt_##M o) { \
        if (o.has) {                             \
            REL(o.value);                        \
        }                                        \
    }

#define TZ_RES_PROTOS(M, T, SC)                   \
    SC tz_res_##M tz_res_##M##_ok(T v);           \
    SC tz_res_##M tz_res_##M##_err(tz_str msg);   \
    SC void tz_res_##M##_retain(tz_res_##M r);    \
    SC void tz_res_##M##_release(tz_res_##M r);

#define TZ_RES_IMPL(M, T, RET, REL, SC)          \
    SC tz_res_##M tz_res_##M##_ok(T v) {         \
        tz_res_##M r;                            \
        memset(&r, 0, sizeof r);                 \
        r.ok = true;                             \
        r.value = v;                             \
        r.err = tz_str_lit("", 0);               \
        return r;                                \
    }                                            \
    SC tz_res_##M tz_res_##M##_err(tz_str msg) { \
        tz_res_##M r;                            \
        memset(&r, 0, sizeof r);                 \
        r.ok = false;                            \
        r.err = msg;                             \
        return r;                                \
    }                                            \
    SC void tz_res_##M##_retain(tz_res_##M r) {  \
        if (r.ok) {                              \
            RET(r.value);                        \
        } else {                                 \
            tz_str_retain(r.err);                \
        }                                        \
    }                                            \
    SC void tz_res_##M##_release(tz_res_##M r) { \
        if (r.ok) {                              \
            REL(r.value);                        \
        } else {                                 \
            tz_str_release(r.err);               \
        }                                        \
    }

#define TZ_LIST_TYPE(M, T)                 \
    typedef struct tz_list_##M##_obj {     \
        int64_t rc;                        \
        int64_t len;                       \
        int64_t cap;                       \
        T *data;                           \
    } *tz_list_##M;

#define TZ_LIST_PROTOS(M, T, SC)                                                                    \
    SC tz_list_##M tz_list_##M##_new(void);                                                         \
    SC int64_t tz_list_##M##_len(tz_list_##M l);                                                    \
    SC T tz_list_##M##_get(tz_list_##M l, int64_t i, const char *file, int64_t line);               \
    SC T *tz_list_##M##_at(tz_list_##M l, int64_t i, const char *file, int64_t line);               \
    SC void tz_list_##M##_set(tz_list_##M l, int64_t i, T v, const char *file, int64_t line);       \
    SC void tz_list_##M##_push(tz_list_##M l, T v);                                                 \
    SC tz_opt_##M tz_list_##M##_pop(tz_list_##M l);                                                 \
    SC void tz_list_##M##_insert(tz_list_##M l, int64_t i, T v, const char *file, int64_t line);    \
    SC T tz_list_##M##_remove(tz_list_##M l, int64_t i, const char *file, int64_t line);            \
    SC void tz_list_##M##_clear(tz_list_##M l);                                                     \
    SC tz_list_##M tz_list_##M##_slice(tz_list_##M l, int64_t a, int64_t b, const char *file,       \
                                       int64_t line);                                              \
    SC void tz_list_##M##_retain(tz_list_##M l);                                                    \
    SC void tz_list_##M##_release(tz_list_##M l);

#define TZ_LIST_DECL(M, T) TZ_LIST_TYPE(M, T) TZ_LIST_PROTOS(M, T, )

#define TZ_LIST_IMPL(M, T, RET, REL, SC)                                                            \
    SC tz_list_##M tz_list_##M##_new(void) {                                                        \
        tz_list_##M l = (tz_list_##M)tz_alloc(sizeof *l);                                           \
        l->rc = 1;                                                                                  \
        l->len = 0;                                                                                 \
        l->cap = 0;                                                                                 \
        l->data = NULL;                                                                             \
        return l;                                                                                   \
    }                                                                                               \
    SC int64_t tz_list_##M##_len(tz_list_##M l) {                                                   \
        return l->len;                                                                              \
    }                                                                                               \
    SC T *tz_list_##M##_at(tz_list_##M l, int64_t i, const char *file, int64_t line) {              \
        if (i < 0 || i >= l->len) {                                                                 \
            TZ_FAIL(file, line, "index out of bounds");                                            \
        }                                                                                           \
        return &l->data[i];                                                                         \
    }                                                                                               \
    SC T tz_list_##M##_get(tz_list_##M l, int64_t i, const char *file, int64_t line) {              \
        return *tz_list_##M##_at(l, i, file, line);                                                 \
    }                                                                                               \
    SC void tz_list_##M##_set(tz_list_##M l, int64_t i, T v, const char *file, int64_t line) {      \
        T *slot = tz_list_##M##_at(l, i, file, line);                                               \
        T old = *slot;                                                                              \
        RET(v);                                                                                     \
        *slot = v;                                                                                  \
        REL(old);                                                                                   \
    }                                                                                               \
    SC void tz_list_##M##_push(tz_list_##M l, T v) {                                                \
        if (l->len == l->cap) {                                                                     \
            int64_t nc = l->cap ? l->cap * 2 : 4;                                                   \
            l->data = (T *)tz_realloc(l->data, tz_size_mul(nc, sizeof(T)));                         \
            l->cap = nc;                                                                            \
        }                                                                                           \
        RET(v);                                                                                     \
        l->data[l->len] = v;                                                                        \
        l->len++;                                                                                   \
    }                                                                                               \
    SC tz_opt_##M tz_list_##M##_pop(tz_list_##M l) {                                                \
        tz_opt_##M o;                                                                               \
        memset(&o, 0, sizeof o);                                                                    \
        if (l->len > 0) {                                                                           \
            l->len--;                                                                               \
            o.has = true;                                                                           \
            o.value = l->data[l->len];                                                              \
        }                                                                                           \
        return o;                                                                                   \
    }                                                                                               \
    SC void tz_list_##M##_insert(tz_list_##M l, int64_t i, T v, const char *file, int64_t line) {   \
        if (i < 0 || i > l->len) {                                                                  \
            TZ_FAIL(file, line, "index out of bounds");                                            \
        }                                                                                           \
        tz_list_##M##_push(l, v);                                                                   \
        memmove(&l->data[i + 1], &l->data[i], tz_size_mul(l->len - 1 - i, sizeof(T)));              \
        l->data[i] = v;                                                                             \
    }                                                                                               \
    SC T tz_list_##M##_remove(tz_list_##M l, int64_t i, const char *file, int64_t line) {           \
        T v = *tz_list_##M##_at(l, i, file, line);                                                  \
        memmove(&l->data[i], &l->data[i + 1], tz_size_mul(l->len - 1 - i, sizeof(T)));              \
        l->len--;                                                                                   \
        return v;                                                                                   \
    }                                                                                               \
    SC void tz_list_##M##_clear(tz_list_##M l) {                                                    \
        int64_t i;                                                                                  \
        for (i = 0; i < l->len; i++) {                                                              \
            REL(l->data[i]);                                                                        \
        }                                                                                           \
        l->len = 0;                                                                                 \
    }                                                                                               \
    SC tz_list_##M tz_list_##M##_slice(tz_list_##M l, int64_t a, int64_t b, const char *file,       \
                                       int64_t line) {                                              \
        tz_list_##M r;                                                                              \
        int64_t i;                                                                                  \
        if (a < 0 || b > l->len || a > b) {                                                         \
            TZ_FAIL(file, line, "slice out of bounds");                                            \
        }                                                                                           \
        r = tz_list_##M##_new();                                                                    \
        for (i = a; i < b; i++) {                                                                   \
            tz_list_##M##_push(r, l->data[i]);                                                      \
        }                                                                                           \
        return r;                                                                                   \
    }                                                                                               \
    SC void tz_list_##M##_retain(tz_list_##M l) {                                                   \
        l->rc++;                                                                                    \
    }                                                                                               \
    SC void tz_list_##M##_release(tz_list_##M l) {                                                  \
        int64_t i;                                                                                  \
        if (--l->rc > 0) {                                                                          \
            return;                                                                                 \
        }                                                                                           \
        for (i = 0; i < l->len; i++) {                                                              \
            REL(l->data[i]);                                                                        \
        }                                                                                           \
        tz_free(l->data);                                                                           \
        tz_free(l);                                                                                 \
    }

/* contains() exists for lists of int, float, bool and str. */
#define TZ_LIST_CONTAINS_PROTO(M, T, SC) SC bool tz_list_##M##_contains(tz_list_##M l, T v);
#define TZ_LIST_CONTAINS_IMPL(M, T, EQ, SC)                     \
    SC bool tz_list_##M##_contains(tz_list_##M l, T v) {        \
        int64_t i;                                              \
        for (i = 0; i < l->len; i++) {                          \
            if (EQ(l->data[i], v)) {                            \
                return true;                                    \
            }                                                   \
        }                                                       \
        return false;                                           \
    }

/* Maps: insertion-ordered hash maps. KL/VL are the C list types of keys and
   values (keys(), values()), VO the C option type of values (get()). Entries live in keys/vals/live
   (0..used-1, live[i] false for removed entries); slots is an open
   addressing index (entry index + 1, 0 = empty), nslots a power of two. */
#define TZ_MAP_TYPE(M, K, V)              \
    typedef struct tz_map_##M##_obj {     \
        int64_t rc;                       \
        int64_t len;                      \
        int64_t used;                     \
        int64_t cap;                      \
        K *keys;                          \
        V *vals;                          \
        bool *live;                       \
        int64_t *slots;                   \
        int64_t nslots;                   \
    } *tz_map_##M;

#define TZ_MAP_PROTOS(M, K, V, KL, VL, VO, SC)                       \
    SC tz_map_##M tz_map_##M##_new(void);                        \
    SC int64_t tz_map_##M##_len(tz_map_##M m);                   \
    SC VO tz_map_##M##_get(tz_map_##M m, K k);          \
    SC bool tz_map_##M##_has(tz_map_##M m, K k);                 \
    SC void tz_map_##M##_set(tz_map_##M m, K k, V v);            \
    SC bool tz_map_##M##_remove(tz_map_##M m, K k);              \
    SC void tz_map_##M##_clear(tz_map_##M m);                    \
    SC KL tz_map_##M##_keys(tz_map_##M m);             \
    SC VL tz_map_##M##_values(tz_map_##M m);           \
    SC void tz_map_##M##_retain(tz_map_##M m);                   \
    SC void tz_map_##M##_release(tz_map_##M m);

#define TZ_MAP_IMPL(M, K, V, KL, VL, VO, HASH, EQ, KRET, KREL, VRET, VREL, SC)                         \
    SC tz_map_##M tz_map_##M##_new(void) {                                                         \
        tz_map_##M m = (tz_map_##M)tz_alloc(sizeof *m);                                            \
        memset(m, 0, sizeof *m);                                                                   \
        m->rc = 1;                                                                                 \
        return m;                                                                                  \
    }                                                                                              \
    SC int64_t tz_map_##M##_len(tz_map_##M m) {                                                    \
        return m->len;                                                                             \
    }                                                                                              \
    TZ_INLINE int64_t tz_map_##M##_find(tz_map_##M m, K k) {                                          \
        uint64_t mask;                                                                             \
        uint64_t i;                                                                                \
        if (m->nslots == 0) {                                                                      \
            return -1;                                                                             \
        }                                                                                          \
        mask = (uint64_t)m->nslots - 1u;                                                           \
        i = HASH(k) & mask;                                                                        \
        for (;;) {                                                                                 \
            int64_t e = m->slots[i];                                                               \
            if (e == 0) {                                                                          \
                return -1;                                                                         \
            }                                                                                      \
            if (m->live[e - 1] && EQ(m->keys[e - 1], k)) {                                         \
                return e - 1;                                                                      \
            }                                                                                      \
            i = (i + 1u) & mask;                                                                   \
        }                                                                                          \
    }                                                                                              \
    TZ_INLINE void tz_map_##M##_reindex(tz_map_##M m, int64_t need) {                                 \
        int64_t i;                                                                                 \
        int64_t j = 0;                                                                             \
        int64_t ns = 8;                                                                            \
        for (i = 0; i < m->used; i++) {                                                            \
            if (m->live[i]) {                                                                      \
                m->keys[j] = m->keys[i];                                                           \
                m->vals[j] = m->vals[i];                                                           \
                m->live[j] = true;                                                                 \
                j++;                                                                               \
            }                                                                                      \
        }                                                                                          \
        m->used = j;                                                                               \
        if (need > m->cap) {                                                                       \
            int64_t nc = m->cap ? m->cap * 2 : 8;                                                  \
            while (nc < need) {                                                                    \
                nc *= 2;                                                                           \
            }                                                                                      \
            m->keys = (K *)tz_realloc(m->keys, tz_size_mul(nc, sizeof(K)));                        \
            m->vals = (V *)tz_realloc(m->vals, tz_size_mul(nc, sizeof(V)));                        \
            m->live = (bool *)tz_realloc(m->live, tz_size_mul(nc, sizeof(bool)));                  \
            m->cap = nc;                                                                           \
        }                                                                                          \
        while (ns < m->cap * 2) {                                                                  \
            ns *= 2;                                                                               \
        }                                                                                          \
        tz_free(m->slots);                                                                         \
        m->slots = (int64_t *)tz_alloc(tz_size_mul(ns, sizeof(int64_t)));                          \
        memset(m->slots, 0, tz_size_mul(ns, sizeof(int64_t)));                                     \
        m->nslots = ns;                                                                            \
        for (i = 0; i < m->used; i++) {                                                            \
            uint64_t h = HASH(m->keys[i]) & ((uint64_t)ns - 1u);                                   \
            while (m->slots[h] != 0) {                                                             \
                h = (h + 1u) & ((uint64_t)ns - 1u);                                                \
            }                                                                                      \
            m->slots[h] = i + 1;                                                                   \
        }                                                                                          \
    }                                                                                              \
    SC VO tz_map_##M##_get(tz_map_##M m, K k) {                                           \
        int64_t e = tz_map_##M##_find(m, k);                                                       \
        VO o;                                                                             \
        memset(&o, 0, sizeof o);                                                                   \
        if (e >= 0) {                                                                              \
            o.has = true;                                                                          \
            o.value = m->vals[e];                                                                  \
            VRET(o.value);                                                                         \
        }                                                                                          \
        return o;                                                                                  \
    }                                                                                              \
    SC bool tz_map_##M##_has(tz_map_##M m, K k) {                                                  \
        return tz_map_##M##_find(m, k) >= 0;                                                       \
    }                                                                                              \
    SC void tz_map_##M##_set(tz_map_##M m, K k, V v) {                                             \
        int64_t e = tz_map_##M##_find(m, k);                                                       \
        uint64_t h;                                                                                \
        VRET(v);                                                                                   \
        if (e >= 0) {                                                                              \
            V old = m->vals[e];                                                                    \
            m->vals[e] = v;                                                                        \
            VREL(old);                                                                             \
            return;                                                                                \
        }                                                                                          \
        if (m->used == m->cap) {                                                                   \
            tz_map_##M##_reindex(m, m->len * 2 >= m->used ? m->cap + 1 : m->cap);                  \
        }                                                                                          \
        KRET(k);                                                                                   \
        e = m->used;                                                                               \
        m->keys[e] = k;                                                                            \
        m->vals[e] = v;                                                                            \
        m->live[e] = true;                                                                         \
        m->used++;                                                                                 \
        m->len++;                                                                                  \
        h = HASH(k) & ((uint64_t)m->nslots - 1u);                                                  \
        while (m->slots[h] != 0) {                                                                 \
            h = (h + 1u) & ((uint64_t)m->nslots - 1u);                                             \
        }                                                                                          \
        m->slots[h] = e + 1;                                                                       \
    }                                                                                              \
    SC bool tz_map_##M##_remove(tz_map_##M m, K k) {                                               \
        int64_t e = tz_map_##M##_find(m, k);                                                       \
        if (e < 0) {                                                                               \
            return false;                                                                          \
        }                                                                                          \
        m->live[e] = false;                                                                        \
        m->len--;                                                                                  \
        KREL(m->keys[e]);                                                                          \
        VREL(m->vals[e]);                                                                          \
        return true;                                                                               \
    }                                                                                              \
    SC void tz_map_##M##_clear(tz_map_##M m) {                                                     \
        int64_t i;                                                                                 \
        for (i = 0; i < m->used; i++) {                                                            \
            if (m->live[i]) {                                                                      \
                KREL(m->keys[i]);                                                                  \
                VREL(m->vals[i]);                                                                  \
                m->live[i] = false;                                                                \
            }                                                                                      \
        }                                                                                          \
        m->len = 0;                                                                                \
        if (m->nslots) {                                                                           \
            memset(m->slots, 0, tz_size_mul(m->nslots, sizeof(int64_t)));                          \
        }                                                                                          \
        m->used = 0;                                                                               \
    }                                                                                              \
    SC KL tz_map_##M##_keys(tz_map_##M m) {                                              \
        KL l = KL##_new();                                                     \
        int64_t i;                                                                                 \
        for (i = 0; i < m->used; i++) {                                                            \
            if (m->live[i]) {                                                                      \
                KL##_push(l, m->keys[i]);                                                \
            }                                                                                      \
        }                                                                                          \
        return l;                                                                                  \
    }                                                                                              \
    SC VL tz_map_##M##_values(tz_map_##M m) {                                            \
        VL l = VL##_new();                                                     \
        int64_t i;                                                                                 \
        for (i = 0; i < m->used; i++) {                                                            \
            if (m->live[i]) {                                                                      \
                VL##_push(l, m->vals[i]);                                                \
            }                                                                                      \
        }                                                                                          \
        return l;                                                                                  \
    }                                                                                              \
    SC void tz_map_##M##_retain(tz_map_##M m) {                                                    \
        m->rc++;                                                                                   \
    }                                                                                              \
    SC void tz_map_##M##_release(tz_map_##M m) {                                                   \
        if (--m->rc > 0) {                                                                         \
            return;                                                                                \
        }                                                                                          \
        tz_map_##M##_clear(m);                                                                     \
        tz_free(m->keys);                                                                          \
        tz_free(m->vals);                                                                          \
        tz_free(m->live);                                                                          \
        tz_free(m->slots);                                                                         \
        tz_free(m);                                                                                \
    }

/* ---------------- builtin instantiations (implemented in tz_runtime.c) ---------------- */

/* `bool` is a macro (stdbool.h): a mangled name M must only be pasted with
   ## by the leaf macros above, never passed through another macro (it
   would expand to _Bool). The *_DECL helpers are for non-bool names only. */

#ifndef TZ_DEF_opt_int
#define TZ_FWD_opt_int
#define TZ_DEF_opt_int
#define TZ_PROTO_opt_int
#define TZ_IMPL_opt_int
TZ_OPT_FWD(int) TZ_OPT_BODY(int, int64_t) TZ_OPT_PROTOS(int, int64_t, TZ_INLINE)
#endif
#ifndef TZ_DEF_opt_float
#define TZ_FWD_opt_float
#define TZ_DEF_opt_float
#define TZ_PROTO_opt_float
#define TZ_IMPL_opt_float
TZ_OPT_FWD(float) TZ_OPT_BODY(float, double) TZ_OPT_PROTOS(float, double, TZ_INLINE)
#endif
#ifndef TZ_DEF_opt_bool
#define TZ_FWD_opt_bool
#define TZ_DEF_opt_bool
#define TZ_PROTO_opt_bool
#define TZ_IMPL_opt_bool
TZ_OPT_FWD(bool) TZ_OPT_BODY(bool, bool) TZ_OPT_PROTOS(bool, bool, TZ_INLINE)
#endif
#ifndef TZ_DEF_opt_str
#define TZ_FWD_opt_str
#define TZ_DEF_opt_str
#define TZ_PROTO_opt_str
#define TZ_IMPL_opt_str
TZ_OPT_FWD(str) TZ_OPT_BODY(str, tz_str) TZ_OPT_PROTOS(str, tz_str, TZ_INLINE)
#endif

#ifndef TZ_DEF_list_str
#define TZ_FWD_list_str
#define TZ_DEF_list_str
#define TZ_PROTO_list_str
#define TZ_IMPL_list_str
TZ_LIST_TYPE(str, tz_str) TZ_LIST_PROTOS(str, tz_str, TZ_INLINE)
TZ_LIST_CONTAINS_PROTO(str, tz_str, TZ_INLINE)
#endif
#ifndef TZ_DEF_list_int
#define TZ_FWD_list_int
#define TZ_DEF_list_int
#define TZ_PROTO_list_int
#define TZ_IMPL_list_int
TZ_LIST_TYPE(int, int64_t) TZ_LIST_PROTOS(int, int64_t, TZ_INLINE)
TZ_LIST_CONTAINS_PROTO(int, int64_t, TZ_INLINE)
#endif
#ifndef TZ_DEF_list_float
#define TZ_FWD_list_float
#define TZ_DEF_list_float
#define TZ_PROTO_list_float
#define TZ_IMPL_list_float
TZ_LIST_TYPE(float, double) TZ_LIST_PROTOS(float, double, TZ_INLINE)
TZ_LIST_CONTAINS_PROTO(float, double, TZ_INLINE)
#endif
#ifndef TZ_DEF_list_bool
#define TZ_FWD_list_bool
#define TZ_DEF_list_bool
#define TZ_PROTO_list_bool
#define TZ_IMPL_list_bool
TZ_LIST_TYPE(bool, bool) TZ_LIST_PROTOS(bool, bool, TZ_INLINE)
TZ_LIST_CONTAINS_PROTO(bool, bool, TZ_INLINE)
#endif

#ifndef TZ_DEF_opt_list_str
#define TZ_FWD_opt_list_str
#define TZ_DEF_opt_list_str
#define TZ_PROTO_opt_list_str
#define TZ_IMPL_opt_list_str
TZ_OPT_FWD(list_str) TZ_OPT_BODY(list_str, tz_list_str) TZ_OPT_PROTOS(list_str, tz_list_str, TZ_INLINE)
#endif

#ifndef TZ_DEF_res_void
#define TZ_FWD_res_void
#define TZ_DEF_res_void
#define TZ_PROTO_res_void
#define TZ_IMPL_res_void
typedef struct tz_res_void {
    bool ok;
    tz_str err;
} tz_res_void;
tz_res_void tz_res_void_ok(void);
tz_res_void tz_res_void_err(tz_str msg);
void tz_res_void_retain(tz_res_void r);
void tz_res_void_release(tz_res_void r);
#endif
#ifndef TZ_DEF_res_int
#define TZ_FWD_res_int
#define TZ_DEF_res_int
#define TZ_PROTO_res_int
#define TZ_IMPL_res_int
TZ_RES_FWD(int) TZ_RES_BODY(int, int64_t) TZ_RES_PROTOS(int, int64_t, TZ_INLINE)
#endif
#ifndef TZ_DEF_res_float
#define TZ_FWD_res_float
#define TZ_DEF_res_float
#define TZ_PROTO_res_float
#define TZ_IMPL_res_float
TZ_RES_FWD(float) TZ_RES_BODY(float, double) TZ_RES_PROTOS(float, double, TZ_INLINE)
#endif
#ifndef TZ_DEF_res_bool
#define TZ_FWD_res_bool
#define TZ_DEF_res_bool
#define TZ_PROTO_res_bool
#define TZ_IMPL_res_bool
TZ_RES_FWD(bool) TZ_RES_BODY(bool, bool) TZ_RES_PROTOS(bool, bool, TZ_INLINE)
#endif
#ifndef TZ_DEF_res_str
#define TZ_FWD_res_str
#define TZ_DEF_res_str
#define TZ_PROTO_res_str
#define TZ_IMPL_res_str
TZ_RES_FWD(str) TZ_RES_BODY(str, tz_str) TZ_RES_PROTOS(str, tz_str, TZ_INLINE)
#endif
#ifndef TZ_DEF_res_list_str
#define TZ_FWD_res_list_str
#define TZ_DEF_res_list_str
#define TZ_PROTO_res_list_str
#define TZ_IMPL_res_list_str
TZ_RES_FWD(list_str) TZ_RES_BODY(list_str, tz_list_str) TZ_RES_PROTOS(list_str, tz_list_str, TZ_INLINE)
#endif

#ifndef TZ_DEF_map_str_str
#define TZ_FWD_map_str_str
#define TZ_DEF_map_str_str
#define TZ_PROTO_map_str_str
#define TZ_IMPL_map_str_str
TZ_MAP_TYPE(str_str, tz_str, tz_str)
TZ_MAP_PROTOS(str_str, tz_str, tz_str, tz_list_str, tz_list_str, tz_opt_str, TZ_INLINE)
#endif


/* Bodies of the builtin instantiations: static inline, so that C compilers
   inline push/get/set on [int], [str]... like on generated instantiations. */
#define TZ_STR_RET(x) tz_str_retain(x)
#define TZ_STR_REL(x) tz_str_release(x)
#define TZ_LSTR_RET(x) tz_list_str_retain(x)
#define TZ_LSTR_REL(x) tz_list_str_release(x)

TZ_OPT_IMPL(int, int64_t, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_OPT_IMPL(float, double, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_OPT_IMPL(bool, bool, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_OPT_IMPL(str, tz_str, TZ_STR_RET, TZ_STR_REL, TZ_INLINE)
TZ_LIST_IMPL(str, tz_str, TZ_STR_RET, TZ_STR_REL, TZ_INLINE)
TZ_LIST_CONTAINS_IMPL(str, tz_str, tz_str_eq, TZ_INLINE)
TZ_LIST_IMPL(int, int64_t, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_LIST_CONTAINS_IMPL(int, int64_t, TZ_EQ_SCALAR, TZ_INLINE)
TZ_LIST_IMPL(float, double, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_LIST_CONTAINS_IMPL(float, double, TZ_EQ_SCALAR, TZ_INLINE)
TZ_LIST_IMPL(bool, bool, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_LIST_CONTAINS_IMPL(bool, bool, TZ_EQ_SCALAR, TZ_INLINE)
TZ_OPT_IMPL(list_str, tz_list_str, TZ_LSTR_RET, TZ_LSTR_REL, TZ_INLINE)
TZ_RES_IMPL(int, int64_t, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_RES_IMPL(float, double, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_RES_IMPL(bool, bool, TZ_NOP, TZ_NOP, TZ_INLINE)
TZ_RES_IMPL(str, tz_str, TZ_STR_RET, TZ_STR_REL, TZ_INLINE)
TZ_RES_IMPL(list_str, tz_list_str, TZ_LSTR_RET, TZ_LSTR_REL, TZ_INLINE)
TZ_MAP_IMPL(str_str, tz_str, tz_str, tz_list_str, tz_list_str, tz_opt_str, tz_str_hash, tz_str_eq, TZ_STR_RET,
            TZ_STR_REL, TZ_STR_RET, TZ_STR_REL, TZ_INLINE)

/* Result helpers for C code in runtime/tz_<mod>.c. err takes ownership of msg. */
tz_str tz_err_cstr(const char *msg);

#endif
