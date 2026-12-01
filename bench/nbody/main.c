#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    double x, y, z, vx, vy, vz, mass;
} Body;

typedef struct {
    int64_t len;
    int64_t cap;
    Body *data;
} BodyList;

static void push(BodyList *l, Body b) {
    if (l->len == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 4;
        l->data = realloc(l->data, (size_t)l->cap * sizeof(Body));
        if (!l->data) {
            abort();
        }
    }
    l->data[l->len++] = b;
}

static BodyList planets(void) {
    const double pi = 3.141592653589793;
    const double solar = 4.0 * pi * pi;
    const double dpy = 365.24;
    BodyList bodies = {0, 0, NULL};
    push(&bodies, (Body){0, 0, 0, 0, 0, 0, solar});
    push(&bodies, (Body){
        4.84143144246472090e+00, -1.16032004402742839e+00, -1.03622044471123109e-01,
        1.66007664274403694e-03 * dpy, 7.69901118419740425e-03 * dpy, -6.90460016972063023e-05 * dpy,
        9.54791938424326609e-04 * solar});
    push(&bodies, (Body){
        8.34336671824457987e+00, 4.12479856412430479e+00, -4.03523417114321381e-01,
        -2.76742510726862411e-03 * dpy, 4.99852801234917238e-03 * dpy, 2.30417297573763929e-05 * dpy,
        2.85885980666130812e-04 * solar});
    push(&bodies, (Body){
        1.28943695621391310e+01, -1.51111514016986312e+01, -2.23307578892655734e-01,
        2.96460137564761618e-03 * dpy, 2.37847173959480950e-03 * dpy, -2.96589568540237556e-05 * dpy,
        4.36624404335156298e-05 * solar});
    push(&bodies, (Body){
        1.53796971148509165e+01, -2.59193146099879641e+01, 1.79258772950371181e-01,
        2.68067772490389322e-03 * dpy, 1.62824170038242295e-03 * dpy, -9.51592254519715870e-05 * dpy,
        5.15138902046611451e-05 * solar});
    return bodies;
}

static void offset(BodyList *bodies) {
    double px = 0.0, py = 0.0, pz = 0.0;
    for (int64_t i = 0; i < bodies->len; i++) {
        Body b = bodies->data[i];
        px += b.vx * b.mass;
        py += b.vy * b.mass;
        pz += b.vz * b.mass;
    }
    Body sun = bodies->data[0];
    double solar = sun.mass;
    sun.vx = -px / solar;
    sun.vy = -py / solar;
    sun.vz = -pz / solar;
    bodies->data[0] = sun;
}

static double energy(const BodyList *bodies) {
    double e = 0.0;
    int64_t n = bodies->len;
    for (int64_t i = 0; i < n; i++) {
        Body b = bodies->data[i];
        e += 0.5 * b.mass * (b.vx * b.vx + b.vy * b.vy + b.vz * b.vz);
        for (int64_t j = i + 1; j < n; j++) {
            Body c = bodies->data[j];
            double dx = b.x - c.x;
            double dy = b.y - c.y;
            double dz = b.z - c.z;
            e -= b.mass * c.mass / sqrt(dx * dx + dy * dy + dz * dz);
        }
    }
    return e;
}

static void advance(BodyList *bodies, double dt) {
    int64_t n = bodies->len;
    for (int64_t i = 0; i < n; i++) {
        Body bi = bodies->data[i];
        for (int64_t j = i + 1; j < n; j++) {
            Body bj = bodies->data[j];
            double dx = bi.x - bj.x;
            double dy = bi.y - bj.y;
            double dz = bi.z - bj.z;
            double d2 = dx * dx + dy * dy + dz * dz;
            double mag = dt / (d2 * sqrt(d2));
            double mi = bi.mass * mag;
            double mj = bj.mass * mag;
            bi.vx -= dx * mj;
            bi.vy -= dy * mj;
            bi.vz -= dz * mj;
            bj.vx += dx * mi;
            bj.vy += dy * mi;
            bj.vz += dz * mi;
            bodies->data[j] = bj;
        }
        bodies->data[i] = bi;
    }
    for (int64_t i = 0; i < n; i++) {
        Body b = bodies->data[i];
        b.x += dt * b.vx;
        b.y += dt * b.vy;
        b.z += dt * b.vz;
        bodies->data[i] = b;
    }
}

int main(void) {
    BodyList bodies = planets();
    offset(&bodies);
    double e0 = energy(&bodies);
    for (int64_t s = 0; s < 1000000; s++) {
        advance(&bodies, 0.01);
    }
    double e1 = energy(&bodies);
    printf("%" PRId64 " %" PRId64 "\n", (int64_t)(e0 * 1000000000.0), (int64_t)(e1 * 1000000000.0));
    free(bodies.data);
    return 0;
}
