/* With TZ_CHAOS=0, fail/delay are inline no-ops from tz_chaos.h. */
#include "tz_chaos.h"

int tz_chaos_off_probe(void);

int tz_chaos_off_probe(void) {
    tz_range r;
    tz_res_void v;
    r.start = 1;
    r.end = 2;
    r.inclusive = true;
    tz_chaos_delay(r);
    v = tz_chaos_fail(1.0);
    return v.ok ? 0 : 1;
}
