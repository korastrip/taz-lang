#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *ptr;
    int64_t len;
} Str;

static void *xmalloc(size_t n) {
    void *p = malloc(n);
    if (!p) {
        abort();
    }
    return p;
}

int main(void) {
    int64_t cap = 16;
    int64_t count = 0;
    Str *parts = xmalloc((size_t)cap * sizeof(Str));
    int64_t total = 0;
    for (int64_t i = 0; i < 1000000; i++) {
        char buf[64];
        int len = snprintf(buf, sizeof buf, "item-%" PRId64 "-%" PRId64, i, i % 97);
        Str s;
        s.len = len;
        s.ptr = xmalloc((size_t)len + 1);
        memcpy(s.ptr, buf, (size_t)len + 1);
        total += s.len;
        if (count == cap) {
            cap *= 2;
            parts = realloc(parts, (size_t)cap * sizeof(Str));
            if (!parts) {
                abort();
            }
        }
        parts[count++] = s;
    }
    int64_t n = count > 0 ? count - 1 : 0;
    for (int64_t i = 0; i < count; i++) {
        n += parts[i].len;
    }
    char *joined = xmalloc((size_t)n + 1);
    char *w = joined;
    for (int64_t i = 0; i < count; i++) {
        if (i > 0) {
            *w++ = ',';
        }
        memcpy(w, parts[i].ptr, (size_t)parts[i].len);
        w += parts[i].len;
    }
    *w = '\0';
    int64_t h = 0;
    for (int64_t k = 0; k < n; k++) {
        h = (h * 31 + (unsigned char)joined[k]) % 1000000007;
    }
    /* Immutable-string semantics: each `acc + "ab"` allocates a new string. */
    char *acc = xmalloc(1);
    int64_t acclen = 0;
    acc[0] = '\0';
    for (int64_t i = 0; i < 20000; i++) {
        char *next = xmalloc((size_t)acclen + 3);
        memcpy(next, acc, (size_t)acclen);
        memcpy(next + acclen, "ab", 3);
        free(acc);
        acc = next;
        acclen += 2;
    }
    printf("%" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 "\n", total, n, h, acclen);
    for (int64_t i = 0; i < count; i++) {
        free(parts[i].ptr);
    }
    free(parts);
    free(joined);
    free(acc);
    return 0;
}
