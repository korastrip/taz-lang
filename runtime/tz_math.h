#ifndef TZ_MATH_H
#define TZ_MATH_H

#include "tz_runtime.h"

/* Externs of lib/tz/math.tz (thin wrappers over <math.h>; link with -lm). */
double tz_math_sqrt(double x);
double tz_math_pow(double x, double y);
double tz_math_floor(double x);
double tz_math_ceil(double x);
double tz_math_round(double x);
double tz_math_trunc(double x);
double tz_math_fabs(double x);
double tz_math_sin(double x);
double tz_math_cos(double x);
double tz_math_tan(double x);
double tz_math_asin(double x);
double tz_math_acos(double x);
double tz_math_atan(double x);
double tz_math_atan2(double y, double x);
double tz_math_exp(double x);
double tz_math_log(double x);
double tz_math_log2(double x);
double tz_math_log10(double x);
double tz_math_hypot(double x, double y);
double tz_math_inf(void);
double tz_math_nan(void);

#endif
