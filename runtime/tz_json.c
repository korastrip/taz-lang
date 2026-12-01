#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tz_json.h"

/* Shortest round-trip digits, laid out like JavaScript's Number#toString
   (as JSON.stringify does): positional notation unless the decimal exponent
   is >= 21 or <= -7, and exponents without leading zeros ("1e+21", "5e-324"). */
tz_str tz_json_fmtnum(double x) {
    char sci[40];
    char out[400];
    int prec;
    long ex;
    char *e;
    if (isnan(x) || isinf(x)) {
        return tz_str_lit("null", 4);
    }
    if (x == 0.0) {
        return signbit(x) ? tz_str_lit("-0", 2) : tz_str_lit("0", 1);
    }
    for (prec = 1; prec <= 17; prec++) {
        snprintf(sci, sizeof sci, "%.*e", prec - 1, x);
        if (strtod(sci, NULL) == x) {
            break;
        }
    }
    e = strchr(sci, 'e');
    ex = strtol(e + 1, NULL, 10);
    *e = '\0';
    if (ex >= 21 || ex <= -7) {
        snprintf(out, sizeof out, "%se%s%ld", sci, ex < 0 ? "-" : "+", ex < 0 ? -ex : ex);
    } else {
        /* digits of the mantissa, without sign and point */
        char digits[24];
        size_t nd = 0;
        size_t n = 0;
        long k;
        const char *p;
        for (p = sci; *p != '\0'; p++) {
            if (*p >= '0' && *p <= '9') {
                digits[nd++] = *p;
            }
        }
        if (x < 0) {
            out[n++] = '-';
        }
        if (ex < 0) {
            out[n++] = '0';
            out[n++] = '.';
            for (k = 0; k < -ex - 1; k++) {
                out[n++] = '0';
            }
            memcpy(out + n, digits, nd);
            n += nd;
        } else {
            for (k = 0; k <= ex || k < (long)nd; k++) {
                if (k == ex + 1) {
                    out[n++] = '.';
                }
                out[n++] = k < (long)nd ? digits[k] : '0';
            }
        }
        out[n] = '\0';
    }
    return tz_str_from_cstr(out);
}
