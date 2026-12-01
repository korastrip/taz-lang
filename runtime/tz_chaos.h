#ifndef TZ_CHAOS_H
#define TZ_CHAOS_H

#include "tz_runtime.h"

/* Externs of lib/tz/chaos.tz. PRNG: xoshiro256**, seeded from OS entropy on
   first use unless chaos.seed(n) is called. Not for cryptography. */
void tz_chaos_seed(int64_t n);
int64_t tz_chaos_int(tz_range r);   /* uniform in r; panics on an empty range */
double tz_chaos_float(void);        /* uniform in [0, 1) */
bool tz_chaos_bool(void);
int64_t tz_chaos_below(int64_t n);  /* uniform in [0, n); panics if n <= 0 */

/* Fault injection. With TZ_CHAOS=0 (taz build without --chaos) these are
   inline no-ops, so they compile to nothing. */
#if defined(TZ_CHAOS) && TZ_CHAOS == 0
static inline tz_res_void tz_chaos_fail(double p) {
    tz_res_void r;
    (void)p;
    r.ok = true;
    r.err = tz_str_lit("", 0);
    return r;
}
static inline void tz_chaos_delay(tz_range r) {
    (void)r;
}
#else
tz_res_void tz_chaos_fail(double p); /* fails with probability p */
void tz_chaos_delay(tz_range r);     /* sleeps a uniform number of milliseconds in r */
#endif

#endif
