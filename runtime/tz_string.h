#ifndef TZ_STRING_H
#define TZ_STRING_H

#include "tz_runtime.h"

/* Externs of lib/tz/string.tz. Offsets are byte offsets. */
int64_t tz_string_findat(tz_str s, tz_str sub, int64_t from);
int64_t tz_string_findlastraw(tz_str s, tz_str sub);
tz_str tz_string_join(tz_list_str parts, tz_str sep);
tz_str tz_string_upper(tz_str s);
tz_str tz_string_lower(tz_str s);
tz_str tz_string_fromcode(int64_t code);
tz_res_float tz_string_parsefloat(tz_str s);

/* Shared with other runtime modules: UTF-8 helpers. */
int64_t tz_utf8_decode(const char *p, int64_t n, int64_t *cp); /* bytes consumed (>= 1); *cp = -1 if invalid */
int64_t tz_utf8_encode(int64_t cp, char out[4]);                /* invalid code point encodes U+FFFD */

#endif
