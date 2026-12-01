#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* Growable arrays with push, like the Taz/Go/Rust/Python versions. */

static void *grow(void *data, int64_t *cap, size_t elem) {
    *cap = *cap ? *cap * 2 : 8;
    data = realloc(data, (size_t)*cap * elem);
    if (!data) {
        abort();
    }
    return data;
}

static int64_t sieve(int64_t n) {
    int64_t len = 0, cap = 0;
    bool *flags = NULL;
    for (int64_t i = 0; i <= n; i++) {
        if (len == cap) {
            flags = grow(flags, &cap, sizeof(bool));
        }
        flags[len++] = true;
    }
    flags[0] = false;
    flags[1] = false;
    for (int64_t i = 2; i * i <= n; i++) {
        if (flags[i]) {
            for (int64_t j = i * i; j <= n; j += i) {
                flags[j] = false;
            }
        }
    }
    int64_t count = 0;
    for (int64_t i = 0; i < len; i++) {
        if (flags[i]) {
            count++;
        }
    }
    free(flags);
    return count;
}

static void siftdown(int64_t *a, int64_t start, int64_t end) {
    int64_t root = start;
    while (root * 2 + 1 <= end) {
        int64_t child = root * 2 + 1;
        if (child + 1 <= end && a[child] < a[child + 1]) {
            child++;
        }
        if (a[root] < a[child]) {
            int64_t t = a[root];
            a[root] = a[child];
            a[child] = t;
            root = child;
        } else {
            return;
        }
    }
}

static void heapsort_i64(int64_t *a, int64_t n) {
    for (int64_t start = (n - 2) / 2; start >= 0; start--) {
        siftdown(a, start, n - 1);
    }
    for (int64_t end = n - 1; end > 0;) {
        int64_t t = a[end];
        a[end] = a[0];
        a[0] = t;
        end--;
        siftdown(a, 0, end);
    }
}

int main(void) {
    int64_t primes = sieve(5000000);
    int64_t m = 500000;
    int64_t len = 0, cap = 0;
    int64_t *a = NULL;
    int64_t x = 42;
    for (int64_t k = 0; k < m; k++) {
        x = (x * 1103515245 + 12345) % 2147483648;
        if (len == cap) {
            a = grow(a, &cap, sizeof(int64_t));
        }
        a[len++] = x % 1000000;
    }
    heapsort_i64(a, len);
    bool sorted = true;
    int64_t check = 0;
    for (int64_t k = 0; k < m; k++) {
        if (k > 0 && a[k - 1] > a[k]) {
            sorted = false;
        }
        check = (check * 31 + a[k]) % 1000000007;
    }
    printf("%" PRId64 " %s %" PRId64 " %" PRId64 " %" PRId64 "\n", primes, sorted ? "true" : "false", check, a[0],
           a[m - 1]);
    free(a);
    return 0;
}
