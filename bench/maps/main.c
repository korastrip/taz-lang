#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Minimal open-addressing hash maps (linear probing, power-of-two capacity,
 * load factor <= 1/2). Same operations as main.tz: has, then get, then set. */

static void *xcalloc(size_t n, size_t size) {
    void *p = calloc(n, size);
    if (!p) {
        abort();
    }
    return p;
}

/* ---- {str: int} ---- */

typedef struct {
    char *key; /* NULL = empty slot */
    size_t klen;
    uint64_t hash;
    int64_t value;
} SEntry;

typedef struct {
    SEntry *slots;
    size_t cap;
    size_t len;
} SMap;

static uint64_t fnv1a(const char *s, size_t n) {
    uint64_t h = 1469598103934665603u;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211u;
    }
    return h;
}

static SEntry *sfind(const SMap *m, const char *k, size_t n, uint64_t h) {
    size_t i = (size_t)h & (m->cap - 1);
    for (;;) {
        SEntry *e = &m->slots[i];
        if (!e->key || (e->hash == h && e->klen == n && memcmp(e->key, k, n) == 0)) {
            return e;
        }
        i = (i + 1) & (m->cap - 1);
    }
}

static void sgrow(SMap *m) {
    SMap old = *m;
    m->cap = old.cap ? old.cap * 2 : 16;
    m->slots = xcalloc(m->cap, sizeof(SEntry));
    for (size_t i = 0; i < old.cap; i++) {
        if (old.slots[i].key) {
            *sfind(m, old.slots[i].key, old.slots[i].klen, old.slots[i].hash) = old.slots[i];
        }
    }
    free(old.slots);
}

static bool shas(const SMap *m, const char *k, size_t n) {
    return m->cap && sfind(m, k, n, fnv1a(k, n))->key != NULL;
}

static int64_t sget(const SMap *m, const char *k, size_t n) {
    return sfind(m, k, n, fnv1a(k, n))->value;
}

static void sset(SMap *m, const char *k, size_t n, int64_t v) {
    if ((m->len + 1) * 2 > m->cap) {
        sgrow(m);
    }
    uint64_t h = fnv1a(k, n);
    SEntry *e = sfind(m, k, n, h);
    if (!e->key) {
        e->key = malloc(n + 1);
        if (!e->key) {
            abort();
        }
        memcpy(e->key, k, n + 1);
        e->klen = n;
        e->hash = h;
        m->len++;
    }
    e->value = v;
}

/* ---- {int: int} ---- */

typedef struct {
    bool used;
    int64_t key;
    int64_t value;
} IEntry;

typedef struct {
    IEntry *slots;
    size_t cap;
    size_t len;
} IMap;

static uint64_t mix(int64_t k) {
    uint64_t z = (uint64_t)k + 0x9e3779b97f4a7c15u;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return z ^ (z >> 31);
}

static IEntry *ifind(const IMap *m, int64_t k) {
    size_t i = (size_t)mix(k) & (m->cap - 1);
    for (;;) {
        IEntry *e = &m->slots[i];
        if (!e->used || e->key == k) {
            return e;
        }
        i = (i + 1) & (m->cap - 1);
    }
}

static void igrow(IMap *m) {
    IMap old = *m;
    m->cap = old.cap ? old.cap * 2 : 16;
    m->slots = xcalloc(m->cap, sizeof(IEntry));
    for (size_t i = 0; i < old.cap; i++) {
        if (old.slots[i].used) {
            *ifind(m, old.slots[i].key) = old.slots[i];
        }
    }
    free(old.slots);
}

static bool ihas(const IMap *m, int64_t k) {
    return m->cap && ifind(m, k)->used;
}

static int64_t iget(const IMap *m, int64_t k) {
    return ifind(m, k)->value;
}

static void iset(IMap *m, int64_t k, int64_t v) {
    if ((m->len + 1) * 2 > m->cap) {
        igrow(m);
    }
    IEntry *e = ifind(m, k);
    if (!e->used) {
        e->used = true;
        e->key = k;
        m->len++;
    }
    e->value = v;
}

int main(void) {
    SMap counts = {NULL, 0, 0};
    int64_t distinct = 0;
    int64_t x = 7;
    char w[32];
    for (int64_t i = 0; i < 1000000; i++) {
        x = (x * 1103515245 + 12345) % 2147483648;
        size_t n = (size_t)snprintf(w, sizeof w, "w%" PRId64, x % 20000);
        if (shas(&counts, w, n)) {
            sset(&counts, w, n, sget(&counts, w, n) + 1);
        } else {
            sset(&counts, w, n, 1);
            distinct++;
        }
    }
    int64_t check = 0;
    for (int64_t k = 0; k < 20000; k++) {
        size_t n = (size_t)snprintf(w, sizeof w, "w%" PRId64, k);
        if (shas(&counts, w, n)) {
            check = (check * 31 + sget(&counts, w, n)) % 1000000007;
        }
    }
    IMap squares = {NULL, 0, 0};
    for (int64_t i = 0; i < 500000; i++) {
        iset(&squares, i * 7919 % 1000003, i);
    }
    int64_t hits = 0;
    int64_t sum = 0;
    for (int64_t i = 0; i < 1000000; i++) {
        if (ihas(&squares, i)) {
            hits++;
            sum += iget(&squares, i);
        }
    }
    printf("%" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 "\n", distinct, check, hits, sum);
    for (size_t i = 0; i < counts.cap; i++) {
        free(counts.slots[i].key);
    }
    free(counts.slots);
    free(squares.slots);
    return 0;
}
