#include "util.h"

typedef struct Block {
    struct Block *prev;
    struct Block *next;
    /* keep the payload maximally aligned */
    union {
        long double ld;
        void *p;
        int64_t i;
    } align;
} Block;

static Block alloc_head = {&alloc_head, &alloc_head, {0}};

static void oom(void) {
    fputs("taz: out of memory\n", stderr);
    exit(2);
}

void *xmalloc(size_t n) {
    Block *b = (Block *)malloc(sizeof(Block) + (n ? n : 1));
    if (!b) {
        oom();
    }
    b->next = alloc_head.next;
    b->prev = &alloc_head;
    alloc_head.next->prev = b;
    alloc_head.next = b;
    return (void *)(b + 1);
}

void *xcalloc(size_t n, size_t size) {
    void *p;
    if (size && n > ((size_t)-1) / size) {
        oom();
    }
    p = xmalloc(n * size);
    memset(p, 0, n * size);
    return p;
}

void *xrealloc(void *p, size_t n) {
    Block *b;
    Block *nb;
    if (!p) {
        return xmalloc(n);
    }
    b = (Block *)p - 1;
    b->prev->next = b->next;
    b->next->prev = b->prev;
    nb = (Block *)realloc(b, sizeof(Block) + (n ? n : 1));
    if (!nb) {
        oom();
    }
    nb->next = alloc_head.next;
    nb->prev = &alloc_head;
    alloc_head.next->prev = nb;
    alloc_head.next = nb;
    return (void *)(nb + 1);
}

void xfree(void *p) {
    Block *b;
    if (!p) {
        return;
    }
    b = (Block *)p - 1;
    b->prev->next = b->next;
    b->next->prev = b->prev;
    free(b);
}

char *xstrdup(const char *s) {
    return xstrndup(s, strlen(s));
}

char *xstrndup(const char *s, size_t n) {
    char *r = (char *)xmalloc(n + 1);
    memcpy(r, s, n);
    r[n] = '\0';
    return r;
}

char *xvfmt(const char *fmt, va_list ap) {
    Buf b;
    buf_init(&b);
    buf_vprintf(&b, fmt, ap);
    return buf_take(&b);
}

char *xfmt(const char *fmt, ...) {
    va_list ap;
    char *r;
    va_start(ap, fmt);
    r = xvfmt(fmt, ap);
    va_end(ap);
    return r;
}

bool str_eq(const char *a, const char *b) {
    return strcmp(a, b) == 0;
}

bool str_starts(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

bool str_ends(const char *s, const char *suffix) {
    size_t ls = strlen(s);
    size_t lx = strlen(suffix);
    return ls >= lx && memcmp(s + ls - lx, suffix, lx) == 0;
}

void buf_init(Buf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_reserve(Buf *b, size_t extra) {
    size_t need = b->len + extra + 1;
    if (need > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 64;
        while (nc < need) {
            nc *= 2;
        }
        b->data = (char *)xrealloc(b->data, nc);
        b->cap = nc;
    }
}

void buf_add(Buf *b, const char *s, size_t n) {
    buf_reserve(b, n);
    if (n) {
        memcpy(b->data + b->len, s, n);
    }
    b->len += n;
    b->data[b->len] = '\0';
}

void buf_puts(Buf *b, const char *s) {
    buf_add(b, s, strlen(s));
}

void buf_putc(Buf *b, char c) {
    buf_add(b, &c, 1);
}

void buf_vprintf(Buf *b, const char *fmt, va_list ap) {
    va_list ap2;
    int n;
    va_copy(ap2, ap);
    n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    if (n < 0) {
        return;
    }
    buf_reserve(b, (size_t)n);
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap);
    b->len += (size_t)n;
}

void buf_printf(Buf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    buf_vprintf(b, fmt, ap);
    va_end(ap);
}

char *buf_cstr(Buf *b) {
    buf_reserve(b, 0);
    b->data[b->len] = '\0';
    return b->data;
}

char *buf_take(Buf *b) {
    char *r = buf_cstr(b);
    buf_init(b);
    return r;
}

void buf_free(Buf *b) {
    xfree(b->data);
    buf_init(b);
}

void vec_push(Vec *v, void *item) {
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 8;
        v->items = (void **)xrealloc(v->items, (size_t)v->cap * sizeof(void *));
    }
    v->items[v->len++] = item;
}

void *vec_pop(Vec *v) {
    return v->len ? v->items[--v->len] : NULL;
}

void *vec_last(Vec *v) {
    return v->len ? v->items[v->len - 1] : NULL;
}

static uint64_t str_hash(const char *s) {
    return hash_fnv(HASH_INIT, s, strlen(s));
}

static int strmap_find(StrMap *m, const char *key) {
    uint64_t mask;
    uint64_t i;
    if (!m->cap) {
        return -1;
    }
    mask = (uint64_t)m->cap - 1;
    i = str_hash(key) & mask;
    for (;;) {
        if (!m->keys[i]) {
            return (int)i;
        }
        if (str_eq(m->keys[i], key)) {
            return (int)i;
        }
        i = (i + 1) & mask;
    }
}

void *strmap_get(StrMap *m, const char *key) {
    int i = strmap_find(m, key);
    if (i < 0 || !m->keys[i]) {
        return NULL;
    }
    return m->vals[i];
}

bool strmap_has(StrMap *m, const char *key) {
    int i = strmap_find(m, key);
    return i >= 0 && m->keys[i] != NULL;
}

void strmap_set(StrMap *m, const char *key, void *val) {
    int i;
    if ((m->len + 1) * 2 > m->cap) {
        StrMap nm;
        int j;
        memset(&nm, 0, sizeof nm);
        nm.cap = m->cap ? m->cap * 2 : 16;
        nm.keys = (const char **)xcalloc((size_t)nm.cap, sizeof(char *));
        nm.vals = (void **)xcalloc((size_t)nm.cap, sizeof(void *));
        for (j = 0; j < m->cap; j++) {
            if (m->keys[j]) {
                int k = strmap_find(&nm, m->keys[j]);
                nm.keys[k] = m->keys[j];
                nm.vals[k] = m->vals[j];
            }
        }
        xfree((void *)m->keys);
        xfree(m->vals);
        m->keys = nm.keys;
        m->vals = nm.vals;
        m->cap = nm.cap;
    }
    i = strmap_find(m, key);
    if (!m->keys[i]) {
        m->keys[i] = key;
        m->len++;
        vec_push(&m->order, (void *)key);
    }
    m->vals[i] = val;
}

uint64_t hash_fnv(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

char *read_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    Buf b;
    char tmp[65536];
    size_t n;
    if (!f) {
        return NULL;
    }
    buf_init(&b);
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) {
        buf_add(&b, tmp, n);
    }
    if (ferror(f)) {
        fclose(f);
        buf_free(&b);
        return NULL;
    }
    fclose(f);
    if (len_out) {
        *len_out = b.len;
    }
    return buf_take(&b);
}

bool write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    bool ok;
    if (!f) {
        return false;
    }
    ok = fwrite(data, 1, len, f) == len;
    if (fclose(f) != 0) {
        ok = false;
    }
    return ok;
}
