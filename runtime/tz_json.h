#ifndef TZ_JSON_H
#define TZ_JSON_H

#include "tz_runtime.h"

/* Externs of lib/tz/json.tz. */
tz_str tz_json_fmtnum(double x); /* shortest text that parses back to x; "null" if not finite */

#endif
