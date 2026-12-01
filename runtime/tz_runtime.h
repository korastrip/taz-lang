#ifndef TZ_RUNTIME_H
#define TZ_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Process lifecycle */
void tz_rt_init(int argc, char **argv);
void tz_rt_exit(void);
int64_t tz_rt_argc(void);
const char *tz_rt_argv(int64_t i);

/* Panics: flush stdout, print "file:line: panic: msg" to stderr, _Exit(101). */
void tz_panic(const char *file, int64_t line, const char *msg);

/* Checked integer arithmetic (portable C, no builtins). */
int64_t tz_add_i64(int64_t a, int64_t b, const char *file, int64_t line);
int64_t tz_sub_i64(int64_t a, int64_t b, const char *file, int64_t line);
int64_t tz_mul_i64(int64_t a, int64_t b, const char *file, int64_t line);
int64_t tz_div_i64(int64_t a, int64_t b, const char *file, int64_t line);
int64_t tz_mod_i64(int64_t a, int64_t b, const char *file, int64_t line);
int64_t tz_neg_i64(int64_t a, const char *file, int64_t line);
int64_t tz_shl_i64(int64_t a, int64_t b, const char *file, int64_t line);
int64_t tz_shr_i64(int64_t a, int64_t b, const char *file, int64_t line);

/* Wrapping arithmetic (+% -% *%), computed through uint64_t. */
int64_t tz_wadd_i64(int64_t a, int64_t b);
int64_t tz_wsub_i64(int64_t a, int64_t b);
int64_t tz_wmul_i64(int64_t a, int64_t b);

/* Conversions */
int64_t tz_float_to_int(double x, const char *file, int64_t line);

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
int64_t tz_str_byte(tz_str s, int64_t i, const char *file, int64_t line);
tz_str tz_str_slice(tz_str s, int64_t start, int64_t end, const char *file, int64_t line);
tz_str tz_str_from_int(int64_t v);
tz_str tz_str_from_float(double v);
tz_str tz_str_from_bool(bool v);
uint64_t tz_str_hash(tz_str s);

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

/* Allocation: aborts with a panic on out-of-memory. */
void *tz_alloc(size_t size);
void *tz_realloc(void *p, size_t size);
void tz_free(void *p);

/* Ranges */
typedef struct {
    int64_t start;
    int64_t end;
    bool inclusive;
} tz_range;

/* Builtin list instantiations: tz_list_<M>_{new,len,get,set,push,pop,retain,release}.
   get returns a borrowed element; pop returns an owned opt. */
#define TZ_LIST_DECL(M, T)                                                             \
    typedef struct tz_list_##M##_obj {                                                 \
        int64_t rc;                                                                    \
        int64_t len;                                                                   \
        int64_t cap;                                                                   \
        T *data;                                                                       \
    } *tz_list_##M;                                                                    \
    tz_list_##M tz_list_##M##_new(void);                                               \
    int64_t tz_list_##M##_len(tz_list_##M l);                                          \
    T tz_list_##M##_get(tz_list_##M l, int64_t i, const char *file, int64_t line);     \
    void tz_list_##M##_set(tz_list_##M l, int64_t i, T v, const char *file, int64_t line); \
    void tz_list_##M##_push(tz_list_##M l, T v);                                       \
    void tz_list_##M##_retain(tz_list_##M l);                                          \
    void tz_list_##M##_release(tz_list_##M l);

#define TZ_OPT_DECL(M, T) \
    typedef struct {      \
        bool has;         \
        T value;          \
    } tz_opt_##M;

#define TZ_RES_DECL(M, T) \
    typedef struct {      \
        bool ok;          \
        T value;          \
        tz_str err;       \
    } tz_res_##M;

#ifndef TZ_DEF_list_str
#define TZ_DEF_list_str
TZ_LIST_DECL(str, tz_str)
#endif
#ifndef TZ_DEF_list_int
#define TZ_DEF_list_int
TZ_LIST_DECL(int, int64_t)
#endif
#ifndef TZ_DEF_list_float
#define TZ_DEF_list_float
TZ_LIST_DECL(float, double)
#endif
#ifndef TZ_DEF_list_bool
#define TZ_DEF_list_bool
TZ_LIST_DECL(bool, bool)
#endif

#ifndef TZ_DEF_opt_int
#define TZ_DEF_opt_int
TZ_OPT_DECL(int, int64_t)
#endif
#ifndef TZ_DEF_opt_float
#define TZ_DEF_opt_float
TZ_OPT_DECL(float, double)
#endif
#ifndef TZ_DEF_opt_bool
#define TZ_DEF_opt_bool
TZ_OPT_DECL(bool, bool)
#endif
#ifndef TZ_DEF_opt_str
#define TZ_DEF_opt_str
TZ_OPT_DECL(str, tz_str)
#endif

#ifndef TZ_DEF_res_void
#define TZ_DEF_res_void
typedef struct {
    bool ok;
    tz_str err;
} tz_res_void;
#endif
#ifndef TZ_DEF_res_int
#define TZ_DEF_res_int
TZ_RES_DECL(int, int64_t)
#endif
#ifndef TZ_DEF_res_float
#define TZ_DEF_res_float
TZ_RES_DECL(float, double)
#endif
#ifndef TZ_DEF_res_bool
#define TZ_DEF_res_bool
TZ_RES_DECL(bool, bool)
#endif
#ifndef TZ_DEF_res_str
#define TZ_DEF_res_str
TZ_RES_DECL(str, tz_str)
#endif
#ifndef TZ_DEF_res_list_str
#define TZ_DEF_res_list_str
TZ_RES_DECL(list_str, tz_list_str)
#endif

/* Result helpers for C code in runtime/tz_<mod>.c. err takes ownership of msg. */
tz_res_void tz_res_void_ok(void);
tz_res_void tz_res_void_err(tz_str msg);
tz_str tz_err_cstr(const char *msg);

#endif
