#include "platform.h"
#include "tz_time.h"

int64_t tz_time_ns(void) {
    return tz_pf_mono_ns();
}

void tz_time_sleep(int64_t ms) {
    tz_pf_sleep_ms(ms);
}

int64_t tz_time_wallns(void) {
    int64_t sec;
    int64_t nsec;
    tz_pf_wall(&sec, &nsec);
    return sec * 1000000000 + nsec;
}

int64_t tz_time_offset(int64_t unix_sec) {
    return tz_pf_utc_offset(unix_sec);
}
