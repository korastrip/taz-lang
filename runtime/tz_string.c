#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tz_string.h"

int64_t tz_utf8_decode(const char *p, int64_t n, int64_t *cp) {
    const unsigned char *s = (const unsigned char *)p;
    int64_t need;
    int64_t c;
    int64_t min;
    int64_t i;
    *cp = -1;
    if (n <= 0) {
        return 1;
    }
    if (s[0] < 0x80) {
        *cp = s[0];
        return 1;
    }
    if (s[0] >= 0xC2 && s[0] <= 0xDF) {
        need = 1;
        c = s[0] & 0x1F;
        min = 0x80;
    } else if (s[0] >= 0xE0 && s[0] <= 0xEF) {
        need = 2;
        c = s[0] & 0x0F;
        min = 0x800;
    } else if (s[0] >= 0xF0 && s[0] <= 0xF4) {
        need = 3;
        c = s[0] & 0x07;
        min = 0x10000;
    } else {
        return 1;
    }
    if (n < need + 1) {
        return 1;
    }
    for (i = 1; i <= need; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            return 1;
        }
        c = (c << 6) | (s[i] & 0x3F);
    }
    if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
        return 1;
    }
    *cp = c;
    return need + 1;
}

int64_t tz_utf8_encode(int64_t cp, char out[4]) {
    if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = 0xFFFD;
    }
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

int64_t tz_string_findat(tz_str s, tz_str sub, int64_t from) {
    const char *p;
    const char *last;
    if (from < 0) {
        from = 0;
    }
    if (sub.len == 0) {
        return from <= s.len ? from : -1;
    }
    if (from > s.len - sub.len) {
        return -1;
    }
    p = s.ptr + from;
    last = s.ptr + (s.len - sub.len);
    while (p <= last) {
        const char *q = (const char *)memchr(p, (unsigned char)sub.ptr[0], (size_t)(last - p) + 1);
        if (q == NULL) {
            return -1;
        }
        if (memcmp(q, sub.ptr, (size_t)sub.len) == 0) {
            return (int64_t)(q - s.ptr);
        }
        p = q + 1;
    }
    return -1;
}

int64_t tz_string_findlastraw(tz_str s, tz_str sub) {
    int64_t i;
    if (sub.len > s.len) {
        return -1;
    }
    for (i = s.len - sub.len; i >= 0; i--) {
        if (memcmp(s.ptr + i, sub.ptr, (size_t)sub.len) == 0) {
            return i;
        }
    }
    return -1;
}

tz_str tz_string_join(tz_list_str parts, tz_str sep) {
    tz_strbuf b;
    int64_t n = tz_list_str_len(parts);
    int64_t i;
    tz_strbuf_init(&b);
    for (i = 0; i < n; i++) {
        if (i > 0) {
            tz_strbuf_add_str(&b, sep);
        }
        tz_strbuf_add_str(&b, tz_list_str_get(parts, i, "tz/string", 0));
    }
    return tz_strbuf_finish(&b);
}

/* Simple (length-preserving) case mapping: Latin, Greek, Cyrillic, Armenian,
   Latin Extended Additional, fullwidth ASCII. Other code points are unchanged. */
/* In a pair range, the upper case letter comes first and its lower case
   letter right after it; even_upper says which parity is upper case. */
static int64_t str_pair(int64_t c, int64_t lo, int64_t hi, bool even_upper, bool to_upper) {
    bool is_upper;
    if (c < lo || c > hi) {
        return -1;
    }
    is_upper = (c % 2 == 0) == even_upper;
    if (is_upper == to_upper) {
        return c;
    }
    return to_upper ? c - 1 : c + 1;
}

static int64_t str_map(int64_t c, bool up) {
    int64_t r;
    static const int64_t ranges[][3] = {
        /* contiguous blocks: lower first, lower last, upper first */
        {0x61, 0x7A, 0x41},     {0xE0, 0xF6, 0xC0},     {0xF8, 0xFE, 0xD8},     {0x3B1, 0x3C1, 0x391},
        {0x3C3, 0x3CB, 0x3A3},  {0x3AD, 0x3AF, 0x388},  {0x3CD, 0x3CE, 0x38E},  {0x430, 0x44F, 0x410},
        {0x450, 0x45F, 0x400},  {0x561, 0x586, 0x531},  {0xFF41, 0xFF5A, 0xFF21},
    };
    static const int64_t pairs[][3] = {
        /* first, last, even code points are upper case */
        {0x100, 0x12F, 1}, {0x132, 0x137, 1}, {0x139, 0x148, 0}, {0x14A, 0x177, 1}, {0x179, 0x17E, 0},
        {0x460, 0x481, 1}, {0x48A, 0x4BF, 1}, {0x4C1, 0x4CE, 0}, {0x4D0, 0x4FF, 1}, {0x1E00, 0x1E95, 1},
        {0x1EA0, 0x1EFF, 1},
    };
    size_t i;
    for (i = 0; i < sizeof ranges / sizeof ranges[0]; i++) {
        int64_t lo = ranges[i][0];
        int64_t hi = ranges[i][1];
        int64_t ulo = ranges[i][2];
        if (up && c >= lo && c <= hi) {
            return c - lo + ulo;
        }
        if (!up && c >= ulo && c <= ulo + (hi - lo)) {
            return c - ulo + lo;
        }
    }
    for (i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
        r = str_pair(c, pairs[i][0], pairs[i][1], pairs[i][2] != 0, up);
        if (r >= 0) {
            return r;
        }
    }
    if (up) {
        switch (c) {
        case 0xFF: return 0x178;
        case 0x3C2: return 0x3A3;
        case 0x3AC: return 0x386;
        case 0x3CC: return 0x38C;
        case 0x4CF: return 0x4C0;
        default: return c;
        }
    }
    switch (c) {
    case 0x178: return 0xFF;
    case 0x386: return 0x3AC;
    case 0x38C: return 0x3CC;
    case 0x4C0: return 0x4CF;
    default: return c;
    }
}

static tz_str str_case(tz_str s, bool up) {
    tz_strbuf b;
    int64_t i = 0;
    tz_strbuf_init(&b);
    while (i < s.len) {
        int64_t cp;
        int64_t n = tz_utf8_decode(s.ptr + i, s.len - i, &cp);
        if (cp < 0) {
            tz_strbuf_add_cstr(&b, s.ptr + i, 1);
        } else {
            char enc[4];
            int64_t m = str_map(cp, up);
            tz_strbuf_add_cstr(&b, enc, tz_utf8_encode(m, enc));
        }
        i += n;
    }
    return tz_strbuf_finish(&b);
}

tz_str tz_string_upper(tz_str s) {
    return str_case(s, true);
}

tz_str tz_string_lower(tz_str s) {
    return str_case(s, false);
}

tz_str tz_string_fromcode(int64_t code) {
    char enc[4];
    int64_t n = tz_utf8_encode(code, enc);
    return tz_str_from_bytes(enc, n);
}

static bool str_digits(const char *p, int64_t n, int64_t *i) {
    int64_t start = *i;
    while (*i < n && p[*i] >= '0' && p[*i] <= '9') {
        (*i)++;
    }
    return *i > start;
}

static bool str_ieq(const char *p, int64_t n, const char *word) {
    int64_t k;
    if ((int64_t)strlen(word) != n) {
        return false;
    }
    for (k = 0; k < n; k++) {
        char c = p[k];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != word[k]) {
            return false;
        }
    }
    return true;
}

tz_res_float tz_string_parsefloat(tz_str s) {
    tz_res_float r;
    const char *p = s.ptr;
    int64_t n = s.len;
    int64_t i = 0;
    bool neg = false;
    bool mant;
    char *end = NULL;
    double v;
    r.ok = false;
    r.value = 0.0;
    r.err = tz_str_lit("", 0);
    if (i < n && (p[i] == '+' || p[i] == '-')) {
        neg = p[i] == '-';
        i++;
    }
    if (str_ieq(p + i, n - i, "inf") || str_ieq(p + i, n - i, "infinity")) {
        r.ok = true;
        r.value = neg ? -HUGE_VAL : HUGE_VAL;
        return r;
    }
    if (str_ieq(p + i, n - i, "nan")) {
        r.ok = true;
        r.value = NAN;
        return r;
    }
    mant = str_digits(p, n, &i);
    if (i < n && p[i] == '.') {
        i++;
        mant = str_digits(p, n, &i) || mant;
    }
    if (mant && i < n && (p[i] == 'e' || p[i] == 'E')) {
        i++;
        if (i < n && (p[i] == '+' || p[i] == '-')) {
            i++;
        }
        mant = str_digits(p, n, &i);
    }
    if (!mant || i != n) {
        r.err = tz_err_cstr("invalid number");
        return r;
    }
    errno = 0;
    v = strtod(p, &end);
    if (end != p + n) {
        r.err = tz_err_cstr("invalid number");
        return r;
    }
    if (errno == ERANGE && (v == HUGE_VAL || v == -HUGE_VAL)) {
        r.err = tz_err_cstr("number out of range");
        return r;
    }
    r.ok = true;
    r.value = v;
    return r;
}
