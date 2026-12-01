#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

int main(void) {
    const int64_t w = 1000;
    const int64_t h = 1000;
    const int64_t maxit = 50;
    int64_t total = 0;
    for (int64_t py = 0; py < h; py++) {
        double ci = (double)py * 2.0 / (double)h - 1.0;
        for (int64_t px = 0; px < w; px++) {
            double cr = (double)px * 3.0 / (double)w - 2.0;
            double zr = 0.0;
            double zi = 0.0;
            double zr2 = 0.0;
            double zi2 = 0.0;
            int64_t i = 0;
            while (i < maxit && zr2 + zi2 <= 4.0) {
                double zri = zr * zi;
                zi = zri + zri + ci;
                zr = zr2 - zi2 + cr;
                zr2 = zr * zr;
                zi2 = zi * zi;
                i++;
            }
            total += i;
        }
    }
    printf("%" PRId64 "\n", total);
    return 0;
}
