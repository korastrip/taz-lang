#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "tz_color.h"

static bool env_set(const char *name) {
    const char *v = getenv(name);
    return v != NULL && v[0] != '\0';
}

/* Conventions followed by most command-line tools:
   NO_COLOR (https://no-color.org) disables colors, FORCE_COLOR or
   CLICOLOR_FORCE (not "0") forces them, otherwise colors are written only
   to a terminal. */
bool tz_color_enabled(int64_t stream) {
    const char *force;
    if (env_set("NO_COLOR")) {
        return false;
    }
    force = getenv("FORCE_COLOR");
    if (force == NULL || force[0] == '\0') {
        force = getenv("CLICOLOR_FORCE");
    }
    if (force != NULL && force[0] != '\0') {
        return strcmp(force, "0") != 0;
    }
    return tz_pf_ansi_terminal(stream);
}
