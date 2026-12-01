#include <stdlib.h>

#include "platform.h"
#include "tz_term.h"

bool tz_term_tty(int64_t stream) {
    return tz_pf_isatty(stream);
}

int64_t tz_term_width(void) {
    int64_t w = tz_pf_term_width();
    const char *cols;
    if (w > 0) {
        return w;
    }
    cols = getenv("COLUMNS");
    if (cols != NULL) {
        long v = strtol(cols, NULL, 10);
        if (v > 0 && v < 10000) {
            return (int64_t)v;
        }
    }
    return 80;
}

bool tz_term_echo(bool on) {
    return tz_pf_set_echo(on);
}
