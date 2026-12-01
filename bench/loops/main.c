#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

static int64_t sumsq(int64_t n) {
    int64_t total = 0;
    for (int64_t i = 1; i <= n; i++) {
        total += i * i;
        if (total > 1000000000000) {
            total = total % 999999999989;
        }
    }
    return total;
}

static int64_t collatz(int64_t start) {
    int64_t n = start;
    int64_t steps = 0;
    while (n != 1) {
        if (n % 2 == 0) {
            n = n / 2;
        } else {
            n = 3 * n + 1;
        }
        steps++;
    }
    return steps;
}

int main(void) {
    int64_t s = sumsq(20000000);
    int64_t best = 0;
    int64_t bestn = 0;
    for (int64_t i = 1; i < 300000; i++) {
        int64_t c = collatz(i);
        if (c > best) {
            best = c;
            bestn = i;
        }
    }
    printf("%" PRId64 " %" PRId64 " %" PRId64 "\n", s, bestn, best);
    return 0;
}
