#include <math.h>

#include "tz_math.h"

double tz_math_sqrt(double x) { return sqrt(x); }
double tz_math_pow(double x, double y) { return pow(x, y); }
double tz_math_floor(double x) { return floor(x); }
double tz_math_ceil(double x) { return ceil(x); }
double tz_math_round(double x) { return round(x); }
double tz_math_trunc(double x) { return trunc(x); }
double tz_math_fabs(double x) { return fabs(x); }
double tz_math_sin(double x) { return sin(x); }
double tz_math_cos(double x) { return cos(x); }
double tz_math_tan(double x) { return tan(x); }
double tz_math_asin(double x) { return asin(x); }
double tz_math_acos(double x) { return acos(x); }
double tz_math_atan(double x) { return atan(x); }
double tz_math_atan2(double y, double x) { return atan2(y, x); }
double tz_math_exp(double x) { return exp(x); }
double tz_math_log(double x) { return log(x); }
double tz_math_log2(double x) { return log2(x); }
double tz_math_log10(double x) { return log10(x); }
double tz_math_hypot(double x, double y) { return hypot(x, y); }
double tz_math_inf(void) { return HUGE_VAL; }
double tz_math_nan(void) { return (double)NAN; }
