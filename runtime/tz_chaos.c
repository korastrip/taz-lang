#include "platform.h"
#include "tz_chaos.h"

static uint64_t g_state[4];
static bool g_seeded = false;

static uint64_t chaos_rotl(uint64_t x, int k) {
    return (x << k) | (x >> (64 - k));
}

static uint64_t chaos_splitmix(uint64_t *x) {
    uint64_t z;
    *x += UINT64_C(0x9E3779B97F4A7C15);
    z = *x;
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

static void chaos_seed_u64(uint64_t s) {
    int i;
    for (i = 0; i < 4; i++) {
        g_state[i] = chaos_splitmix(&s);
    }
    g_seeded = true;
}

static uint64_t chaos_next(void) {
    uint64_t result;
    uint64_t t;
    if (!g_seeded) {
        uint8_t buf[8];
        uint64_t s = 0;
        int i;
        tz_pf_entropy(buf, sizeof buf);
        for (i = 0; i < 8; i++) {
            s = (s << 8) | buf[i];
        }
        chaos_seed_u64(s);
    }
    result = chaos_rotl(g_state[1] * 5, 7) * 9;
    t = g_state[1] << 17;
    g_state[2] ^= g_state[0];
    g_state[3] ^= g_state[1];
    g_state[1] ^= g_state[2];
    g_state[0] ^= g_state[3];
    g_state[2] ^= t;
    g_state[3] = chaos_rotl(g_state[3], 45);
    return result;
}

/* Uniform in [0, span); span == 0 means the full 2^64 range. */
static uint64_t chaos_uniform(uint64_t span) {
    uint64_t threshold;
    if (span == 0) {
        return chaos_next();
    }
    threshold = (0 - span) % span;
    for (;;) {
        uint64_t x = chaos_next();
        if (x >= threshold) {
            return x % span;
        }
    }
}

/* Two's complement reinterpretation without implementation-defined casts. */
static int64_t chaos_to_i64(uint64_t v) {
    if (v <= (uint64_t)INT64_MAX) {
        return (int64_t)v;
    }
    return -(int64_t)(UINT64_MAX - v) - 1;
}

static uint64_t chaos_to_u64(int64_t v) {
    return v >= 0 ? (uint64_t)v : UINT64_MAX - (uint64_t)(-(v + 1));
}

void tz_chaos_seed(int64_t n) {
    chaos_seed_u64(chaos_to_u64(n));
}

int64_t tz_chaos_int(tz_range r) {
    uint64_t span;
    if (r.start > r.end || (r.start == r.end && !r.inclusive)) {
        tz_panic("tz/chaos", 0, "chaos.int: empty range");
    }
    span = chaos_to_u64(r.end) - chaos_to_u64(r.start) + (r.inclusive ? 1u : 0u);
    return chaos_to_i64(chaos_to_u64(r.start) + chaos_uniform(span));
}

double tz_chaos_float(void) {
    return (double)(chaos_next() >> 11) * (1.0 / 9007199254740992.0);
}

bool tz_chaos_bool(void) {
    return (chaos_next() >> 63) != 0;
}

int64_t tz_chaos_below(int64_t n) {
    if (n <= 0) {
        tz_panic("tz/chaos", 0, "chaos: empty list");
    }
    return (int64_t)chaos_uniform((uint64_t)n);
}

#if !(defined(TZ_CHAOS) && TZ_CHAOS == 0)
tz_res_void tz_chaos_fail(double p) {
    if (tz_chaos_float() < p) {
        return tz_res_void_err(tz_err_cstr("chaos: injected failure"));
    }
    return tz_res_void_ok();
}

void tz_chaos_delay(tz_range r) {
    tz_pf_sleep_ms(tz_chaos_int(r));
}
#endif
