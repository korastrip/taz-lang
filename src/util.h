/* Small utilities shared by the whole compiler: allocation, growable
   buffers and vectors, string maps, hashing. Portable C99, libc only. */
#ifndef TAZ_UTIL_H
#define TAZ_UTIL_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAZ_VERSION "0.1.0"

/* Every allocation stays reachable from a global list until exit, so the
   compiler itself never shows up as a leak under LeakSanitizer. */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t n);
void xfree(void *p);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xfmt(const char *fmt, ...);
char *xvfmt(const char *fmt, va_list ap);
bool str_eq(const char *a, const char *b);
bool str_starts(const char *s, const char *prefix);
bool str_ends(const char *s, const char *suffix);

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

void buf_init(Buf *b);
void buf_reserve(Buf *b, size_t extra);
void buf_add(Buf *b, const char *s, size_t n);
void buf_puts(Buf *b, const char *s);
void buf_putc(Buf *b, char c);
void buf_printf(Buf *b, const char *fmt, ...);
void buf_vprintf(Buf *b, const char *fmt, va_list ap);
char *buf_cstr(Buf *b); /* NUL-terminated view, stays owned by b */
char *buf_take(Buf *b); /* returns the string, resets b */
void buf_free(Buf *b);

typedef struct {
    void **items;
    int len;
    int cap;
} Vec;

void vec_push(Vec *v, void *item);
void *vec_pop(Vec *v);
void *vec_last(Vec *v);

/* String -> pointer map (open addressing, insertion order kept in keys). */
typedef struct {
    const char **keys;
    void **vals;
    int cap;
    int len;
    Vec order;
} StrMap;

void *strmap_get(StrMap *m, const char *key);
bool strmap_has(StrMap *m, const char *key);
void strmap_set(StrMap *m, const char *key, void *val);

uint64_t hash_fnv(uint64_t h, const void *data, size_t n);
#define HASH_INIT 1469598103934665603ULL

char *read_file(const char *path, size_t *len_out); /* NULL if unreadable */
bool write_file(const char *path, const char *data, size_t len);

#endif
