#ifndef TZ_TIME_H
#define TZ_TIME_H

#include "tz_runtime.h"

/* Externs of lib/tz/time.tz. */
int64_t tz_time_ns(void);               /* monotonic clock, nanoseconds */
void tz_time_sleep(int64_t ms);
int64_t tz_time_wallns(void);           /* Unix time in nanoseconds */
int64_t tz_time_offset(int64_t unix_sec); /* local UTC offset in seconds at that instant */

#endif
