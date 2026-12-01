#include <string.h>

#include "platform.h"
#include "tz_color.h"

/* Through the platform layer: on Windows os.setenv changes the process
   environment, which the C library's getenv does not see. Returns the value
   (owned) in *out, or false when the variable is unset or empty. */
static bool env_value(const char *name, tz_str *out) {
    tz_str v;
    if (!tz_pf_getenv(tz_str_lit(name, (int64_t)strlen(name)), &v)) {
        return false;
    }
    if (v.len == 0) {
        tz_str_release(v);
        return false;
    }
    *out = v;
    return true;
}

/* Conventions followed by most command-line tools:
   NO_COLOR (https://no-color.org) disables colors, FORCE_COLOR or
   CLICOLOR_FORCE (not "0") forces them, otherwise colors are written only
   to a terminal. */
bool tz_color_enabled(int64_t stream) {
    tz_str v;
    if (env_value("NO_COLOR", &v)) {
        tz_str_release(v);
        return false;
    }
    if (env_value("FORCE_COLOR", &v) || env_value("CLICOLOR_FORCE", &v)) {
        bool on = !(v.len == 1 && v.ptr[0] == '0');
        tz_str_release(v);
        return on;
    }
    return tz_pf_ansi_terminal(stream);
}
