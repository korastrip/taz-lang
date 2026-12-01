#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    int64_t x, y;
} Vec2;

typedef struct {
    Vec2 pos, vel;
} Particle;

static Vec2 vec2_add(Vec2 a, Vec2 o) {
    return (Vec2){a.x + o.x, a.y + o.y};
}

static int64_t vec2_dot(Vec2 a, Vec2 o) {
    return a.x * o.x + a.y * o.y;
}

static Particle particle_step(Particle pt, int64_t w, int64_t h) {
    Vec2 p = vec2_add(pt.pos, pt.vel);
    Vec2 v = pt.vel;
    if (p.x < 0) {
        p.x = -p.x;
        v.x = -v.x;
    }
    if (p.x >= w) {
        p.x = 2 * (w - 1) - p.x;
        v.x = -v.x;
    }
    if (p.y < 0) {
        p.y = -p.y;
        v.y = -v.y;
    }
    if (p.y >= h) {
        p.y = 2 * (h - 1) - p.y;
        v.y = -v.y;
    }
    return (Particle){p, v};
}

static int64_t particle_energy(Particle pt) {
    return vec2_dot(pt.vel, pt.vel);
}

static int64_t next(int64_t x) {
    return (x * 1103515245 + 12345) % 2147483648;
}

int main(void) {
    int64_t len = 0, cap = 0;
    Particle *ps = NULL;
    int64_t x = 1;
    for (int i = 0; i < 1000; i++) {
        x = next(x);
        int64_t px = x % 1000;
        x = next(x);
        int64_t py = x % 1000;
        x = next(x);
        int64_t vx = x % 11 - 5;
        x = next(x);
        int64_t vy = x % 11 - 5;
        if (len == cap) {
            cap = cap ? cap * 2 : 8;
            ps = realloc(ps, (size_t)cap * sizeof(Particle));
            if (!ps) {
                abort();
            }
        }
        ps[len++] = (Particle){{px, py}, {vx, vy}};
    }
    int64_t n = len;
    int64_t check = 0;
    for (int64_t step = 0; step < 10000; step++) {
        for (int64_t i = 0; i < n; i++) {
            ps[i] = particle_step(ps[i], 1000, 1000);
        }
        if (step % 1000 == 0) {
            for (int64_t i = 0; i < n; i++) {
                Particle p = ps[i];
                check = (check * 31 + p.pos.x * 1000 + p.pos.y + particle_energy(p)) % 1000000007;
            }
        }
    }
    printf("%" PRId64 "\n", check);
    free(ps);
    return 0;
}
