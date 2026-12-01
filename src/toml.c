/* taz.toml: C libraries, include and library paths, extra C flags.

   The file sits next to the entry .tz file. Only
   the small subset of TOML the project file needs is accepted:

     links = ["sqlite3", "m"]      # -l...
     includes = ["/opt/include"]   # -I... (relative to the taz.toml directory)
     libdirs = ["/opt/lib"]        # -L...
     cflags = ["-DFOO=1"]

     [macos]                        # also [linux], [windows], [unix]
     links = ["iconv"]              # replaces the top-level value on macOS

   Comments start with '#'. Unknown keys and sections are errors. */
#include "taz.h"

#if defined(_WIN32)
#define TOML_OS "windows"
#elif defined(__APPLE__)
#define TOML_OS "macos"
#else
#define TOML_OS "linux"
#endif

typedef struct {
    const char *path;
    const char *dir;
    const char *s;
    int line;
    bool ok;
} Toml;

static void terr(Toml *t, const char *msg) {
    diag_plain("%s:%d: %s", t->path, t->line, msg);
    t->ok = false;
}

static void skip_ws(Toml *t) {
    while (*t->s == ' ' || *t->s == '\t' || *t->s == '\r') {
        t->s++;
    }
}

static void skip_comment_eol(Toml *t) {
    skip_ws(t);
    if (*t->s == '#') {
        while (*t->s && *t->s != '\n') {
            t->s++;
        }
    }
}

static char *read_string(Toml *t) {
    Buf b;
    if (*t->s != '"') {
        terr(t, "expected a string in double quotes");
        return NULL;
    }
    t->s++;
    buf_init(&b);
    while (*t->s && *t->s != '"' && *t->s != '\n') {
        if (*t->s == '\\' && (t->s[1] == '"' || t->s[1] == '\\')) {
            t->s++;
        }
        buf_putc(&b, *t->s++);
    }
    if (*t->s != '"') {
        terr(t, "unterminated string");
        return NULL;
    }
    t->s++;
    return buf_take(&b);
}

/* ["a", "b"] possibly spanning lines. */
static bool read_list(Toml *t, Vec *out) {
    if (*t->s != '[') {
        terr(t, "expected a list: [\"...\", ...]");
        return false;
    }
    t->s++;
    for (;;) {
        char *v;
        while (*t->s == ' ' || *t->s == '\t' || *t->s == '\r' || *t->s == '\n' || *t->s == '#') {
            if (*t->s == '#') {
                while (*t->s && *t->s != '\n') {
                    t->s++;
                }
                continue;
            }
            if (*t->s == '\n') {
                t->line++;
            }
            t->s++;
        }
        if (*t->s == ']') {
            t->s++;
            return true;
        }
        v = read_string(t);
        if (!v) {
            return false;
        }
        vec_push(out, v);
        skip_ws(t);
        if (*t->s == ',') {
            t->s++;
        } else if (*t->s != ']' && *t->s != '\n') {
            terr(t, "expected ',' or ']' in list");
            return false;
        }
    }
}

static bool section_applies(const char *name) {
    if (str_eq(name, TOML_OS)) {
        return true;
    }
#ifndef _WIN32
    if (str_eq(name, "unix")) {
        return true;
    }
#endif
    return false;
}

static bool is_section(const char *name) {
    return str_eq(name, "macos") || str_eq(name, "linux") || str_eq(name, "windows") || str_eq(name, "unix");
}

static void reset_once(Vec *v, bool *done, bool in_section) {
    if (in_section && !*done) {
        v->len = 0;
        *done = true;
    }
}

static bool parse_toml(Toml *t) {
    bool active = true;
    bool in_section = false;
    bool reset_links = false;
    bool reset_inc = false;
    bool reset_lib = false;
    bool reset_cflags = false;
    t->ok = true;
    t->line = 1;
    while (*t->s && t->ok) {
        skip_ws(t);
        if (*t->s == '\n') {
            t->s++;
            t->line++;
            continue;
        }
        if (*t->s == '#') {
            skip_comment_eol(t);
            continue;
        }
        if (*t->s == '[') {
            const char *st = ++t->s;
            char *name;
            while (*t->s && *t->s != ']' && *t->s != '\n') {
                t->s++;
            }
            if (*t->s != ']') {
                terr(t, "expected ']' to close the section name");
                break;
            }
            name = xstrndup(st, (size_t)(t->s - st));
            t->s++;
            if (!is_section(name)) {
                terr(t, xfmt("unknown section [%s] (sections: macos, linux, windows, unix)", name));
                break;
            }
            active = section_applies(name);
            in_section = true;
        } else {
            const char *st = t->s;
            char *key;
            Vec vals;
            int i;
            while ((*t->s >= 'a' && *t->s <= 'z') || *t->s == '_') {
                t->s++;
            }
            key = xstrndup(st, (size_t)(t->s - st));
            skip_ws(t);
            if (!key[0] || *t->s != '=') {
                terr(t, "expected key = value");
                break;
            }
            t->s++;
            skip_ws(t);
            memset(&vals, 0, sizeof vals);
            if (!read_list(t, &vals)) {
                break;
            }
            if (!active) {
                /* other platform */
            } else if (str_eq(key, "links")) {
                reset_once(&prog.links, &reset_links, in_section);
                for (i = 0; i < vals.len; i++) {
                    vec_push(&prog.links, vals.items[i]);
                }
            } else if (str_eq(key, "includes") || str_eq(key, "libdirs")) {
                if (key[0] == 'i') {
                    reset_once(&prog.incdirs, &reset_inc, in_section);
                } else {
                    reset_once(&prog.libdirs, &reset_lib, in_section);
                }
                for (i = 0; i < vals.len; i++) {
                    char *p = (char *)vals.items[i];
                    if (p[0] != '/' && !(p[0] && p[1] == ':')) {
                        p = xfmt("%s/%s", t->dir, p);
                    }
                    vec_push(key[0] == 'i' ? &prog.incdirs : &prog.libdirs, p);
                }
            } else if (str_eq(key, "cflags")) {
                reset_once(&prog.cflags, &reset_cflags, in_section);
                for (i = 0; i < vals.len; i++) {
                    vec_push(&prog.cflags, vals.items[i]);
                }
            } else {
                terr(t, xfmt("unknown key '%s' (keys: links, includes, libdirs, cflags)", key));
                break;
            }
        }
        skip_comment_eol(t);
        if (*t->s && *t->s != '\n') {
            terr(t, "unexpected text after the value");
        }
    }
    return t->ok;
}

/* Load taz.toml from the directory of the entry file, if there is one. */
bool load_project_file(const char *entry_path) {
    char *dir = xstrdup(entry_path);
    char *slash = strrchr(dir, '/');
    char *p;
    char *text;
    Toml t;
    if (slash) {
        *slash = '\0';
    } else {
        dir = xstrdup(".");
    }
    p = str_eq(dir, ".") ? xstrdup("taz.toml") : xfmt("%s/taz.toml", dir);
    text = read_file(p, NULL);
    if (!text) {
        return true;
    }
    t.path = p;
    t.dir = dir;
    t.s = text;
    return parse_toml(&t);
}
