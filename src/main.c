/* taz driver. Currently implemented: `taz check file.tz`. */
#include "taz.h"

static char *home_file(const char *sub, const char *name) {
    const char *home = getenv("TAZ_HOME");
    char *path;
    char *text;
    if (!home || !home[0]) {
        home = ".";
    }
    path = xfmt("%s/%s/%s", home, sub, name);
    text = read_file(path, NULL);
    return text;
}

const char *std_lib_source(const char *name, size_t *len) {
    char *t = home_file("lib/tz", xfmt("%s.tz", name));
    if (t && len) {
        *len = strlen(t);
    }
    return t;
}

bool runtime_has_file(const char *name) {
    return home_file("runtime", name) != NULL;
}

static int usage(void) {
    fputs("usage: taz check file.tz\n"
          "       (run, build, emit, bind, test: not implemented yet)\n",
          stderr);
    return 2;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        return usage();
    }
    if (str_eq(argv[1], "--version")) {
        printf("taz %s\n", TAZ_VERSION);
        return 0;
    }
    if (str_eq(argv[1], "check")) {
        if (argc != 3) {
            return usage();
        }
        if (!load_program(argv[2])) {
            return diag_errors ? 1 : 2;
        }
        return check_program() ? 0 : 1;
    }
    fprintf(stderr, "taz: command '%s' is not implemented yet\n", argv[1]);
    return 2;
}
