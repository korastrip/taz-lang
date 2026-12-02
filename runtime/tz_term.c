#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "tz_term.h"

bool tz_term_tty(int64_t stream) {
    return tz_pf_isatty(stream);
}

static int64_t term_size(int64_t measured, const char *var, int64_t def) {
    const char *v;
    if (measured > 0) {
        return measured;
    }
    v = getenv(var);
    if (v != NULL) {
        long n = strtol(v, NULL, 10);
        if (n > 0 && n < 10000) {
            return (int64_t)n;
        }
    }
    return def;
}

int64_t tz_term_width(void) {
    return term_size(tz_pf_term_width(), "COLUMNS", 80);
}

int64_t tz_term_height(void) {
    return term_size(tz_pf_term_height(), "LINES", 24);
}

bool tz_term_echo(bool on) {
    return tz_pf_set_echo(on);
}

bool tz_term_screen(void) {
    return tz_pf_ansi_terminal(2);
}

bool tz_term_interactive(void) {
    return tz_pf_isatty(0) && tz_pf_ansi_terminal(2);
}

void tz_term_cursor(bool visible) {
    tz_pf_cursor(visible);
}

/* ---- readkey: bytes to key names ---- */

static int g_pushed = -1; /* a byte read ahead and given back */

static int key_byte(int64_t timeout_ms) {
    if (g_pushed >= 0) {
        int c = g_pushed;
        g_pushed = -1;
        return c;
    }
    return tz_pf_read_byte(timeout_ms);
}

static tz_opt_str key_some(tz_str s) {
    tz_opt_str r;
    r.has = true;
    r.value = s;
    return r;
}

static tz_opt_str key_name(const char *name) {
    return key_some(tz_str_from_cstr(name));
}

/* After ESC: a CSI/SS3 sequence (ESC [ ... final, ESC O x), or a lone ESC.
   Returns NULL for a sequence that names no key we report. */
static const char *key_escape(void) {
    char params[16];
    int np = 0;
    int c = key_byte(50); /* a lone ESC is not followed by anything quickly */
    int fin;
    if (c != '[' && c != 'O') {
        if (c >= 0) {
            g_pushed = c; /* Alt+key: ESC, then the key */
        }
        return "esc";
    }
    if (c == 'O') {
        fin = key_byte(50);
        switch (fin) {
        case 'A': return "up";
        case 'B': return "down";
        case 'C': return "right";
        case 'D': return "left";
        case 'H': return "home";
        case 'F': return "end";
        }
        return NULL;
    }
    for (;;) {
        fin = key_byte(50);
        if (fin < 0) {
            return NULL;
        }
        if (fin >= 0x30 && fin <= 0x3F) {
            if (np < (int)sizeof params - 1) {
                params[np++] = (char)fin;
            }
            continue;
        }
        break;
    }
    params[np] = 0;
    switch (fin) {
    case 'A': return "up";
    case 'B': return "down";
    case 'C': return "right";
    case 'D': return "left";
    case 'H': return "home";
    case 'F': return "end";
    case 'Z': return "shift-tab";
    case '~':
        switch (atoi(params)) { /* "3" or "3;5" (with modifiers) */
        case 1: case 7: return "home";
        case 4: case 8: return "end";
        case 2: return "insert";
        case 3: return "delete";
        case 5: return "pageup";
        case 6: return "pagedown";
        }
        return NULL;
    }
    return NULL;
}

/* One key; timeout_ms < 0 waits for it. none at the end of input, or when no
   key came within timeout_ms (at the end of input that wait still happens,
   so a polling loop does not spin). */
static tz_opt_str read_key(int64_t timeout_ms) {
    fflush(stdout);
    fflush(stderr);
    tz_pf_raw_input(true);
    for (;;) {
        int c = key_byte(timeout_ms);
        if (c < 0) {
            tz_opt_str r;
            if (c == -1 && timeout_ms > 0) {
                tz_pf_sleep_ms(timeout_ms);
            }
            r.has = false;
            r.value = tz_str_lit("", 0);
            return r;
        }
        if (c == '\r') {
            int d = key_byte(0); /* "\r\n" (Windows text piped in) is one Enter */
            if (d >= 0 && d != '\n') {
                g_pushed = d;
            }
            return key_name("enter");
        }
        if (c == '\n') {
            return key_name("enter");
        }
        if (c == '\t') {
            return key_name("tab");
        }
        if (c == 127 || c == 8) {
            return key_name("backspace");
        }
        if (c == 27) {
            const char *k = key_escape();
            if (k != NULL) {
                return key_name(k);
            }
            continue; /* F-keys, mouse reports...: not keys we name */
        }
        if (c >= 1 && c <= 26) {
            char name[7] = "ctrl-a";
            name[5] = (char)('a' + c - 1);
            return key_name(name);
        }
        if (c < 32) {
            continue;
        }
        {
            /* one UTF-8 character: the lead byte says how many follow */
            char buf[4];
            int n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            int i;
            buf[0] = (char)c;
            for (i = 1; i < n; i++) {
                int d = key_byte(-1);
                if (d < 0 || (d & 0xC0) != 0x80) {
                    if (d >= 0) {
                        g_pushed = d;
                    }
                    break;
                }
                buf[i] = (char)d;
            }
            return key_some(tz_str_from_bytes(buf, (int64_t)i));
        }
    }
}

tz_opt_str tz_term_readkey(void) {
    return read_key(-1);
}

tz_opt_str tz_term_pollkey(int64_t ms) {
    return read_key(ms < 0 ? 0 : ms);
}
