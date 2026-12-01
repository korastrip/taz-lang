/* taz bind header.h: generate Taz declarations from a C header.

   A small C declaration reader, not a C compiler: it does not run the
   preprocessor. It binds
   - function prototypes whose types it can map,
   - opaque types (typedef struct X X; typedef struct X *Y;),
   - enum constants and numeric #define constants,
   - typedefs of scalar types (used to map later declarations),
   and reports everything else on stderr ("skipped NAME at file:line: why")
   instead of failing. The output is one @impc block, meant to be reviewed. */
#include "taz.h"

typedef struct {
    char *s;
    int line;
    bool is_str;
} CTok;

typedef struct {
    Vec toks; /* CTok* */
    const char *path;
    Buf out;
    StrMap names;   /* bound names (no duplicates) */
    StrMap aliases; /* typedef name -> Taz type text */
    StrMap opaque;  /* opaque type names */
    int nbound;
    int nskipped;
} Bind;

static void skipped(Bind *b, const char *name, int line, const char *why) {
    fprintf(stderr, "taz bind: skipped %s at %s:%d: %s\n", name ? name : "declaration", b->path, line, why);
    b->nskipped++;
}

static bool is_id0(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_idc(char c) {
    return is_id0(c) || (c >= '0' && c <= '9');
}

/* ---- numeric literal of a #define value: returns the Taz type or NULL */
static const char *define_value_type(const char *v) {
    const char *p = v;
    bool hex = false;
    bool flt = false;
    while (*p == '(' || *p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '-' || *p == '+') {
        p++;
    }
    if (!(*p >= '0' && *p <= '9') && *p != '.') {
        return NULL;
    }
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        hex = true;
        p += 2;
    }
    while (*p && *p != ')' && *p != ' ' && *p != '\t') {
        char c = *p;
        if (c >= '0' && c <= '9') {
        } else if (hex && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
        } else if (!hex && (c == '.' || c == 'e' || c == 'E')) {
            flt = true;
        } else if (!hex && flt && (c == '+' || c == '-') && (p[-1] == 'e' || p[-1] == 'E')) {
        } else if (c == 'u' || c == 'U' || c == 'l' || c == 'L' || (flt && (c == 'f' || c == 'F'))) {
        } else {
            return NULL;
        }
        p++;
    }
    while (*p == ')' || *p == ' ' || *p == '\t') {
        p++;
    }
    if (*p) {
        return NULL;
    }
    return flt ? "c_double" : "c_longlong";
}

/* ---- tokenizer: strips comments, handles #define lines, skips other
   preprocessor lines. */
static void tokenize(Bind *b, const char *s) {
    int line = 1;
    bool bol = true;
    while (*s) {
        if (*s == '\n') {
            line++;
            bol = true;
            s++;
            continue;
        }
        if (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\f' || *s == '\v') {
            s++;
            continue;
        }
        if (s[0] == '/' && s[1] == '/') {
            while (*s && *s != '\n') {
                s++;
            }
            continue;
        }
        if (s[0] == '/' && s[1] == '*') {
            s += 2;
            while (*s && !(s[0] == '*' && s[1] == '/')) {
                if (*s == '\n') {
                    line++;
                }
                s++;
            }
            if (*s) {
                s += 2;
            }
            continue;
        }
        if (*s == '#' && bol) {
            /* preprocessor line (with continuations) */
            Buf l;
            const char *p;
            buf_init(&l);
            s++;
            while (*s && *s != '\n') {
                if (s[0] == '\\' && s[1] == '\n') {
                    s += 2;
                    line++;
                    buf_putc(&l, ' ');
                    continue;
                }
                if (s[0] == '/' && s[1] == '*') {
                    s += 2;
                    while (*s && !(s[0] == '*' && s[1] == '/')) {
                        s++;
                    }
                    if (*s) {
                        s += 2;
                    }
                    continue;
                }
                if (s[0] == '/' && s[1] == '/') {
                    while (*s && *s != '\n') {
                        s++;
                    }
                    break;
                }
                buf_putc(&l, *s++);
            }
            p = buf_cstr(&l);
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (str_starts(p, "define") && (p[6] == ' ' || p[6] == '\t')) {
                const char *n = p + 6;
                const char *ne;
                char *name;
                while (*n == ' ' || *n == '\t') {
                    n++;
                }
                ne = n;
                while (is_idc(*ne)) {
                    ne++;
                }
                name = xstrndup(n, (size_t)(ne - n));
                if (*ne == '(') {
                    skipped(b, name, line, "function-like macro");
                } else if (name[0] && !str_starts(name, "_")) {
                    const char *v = ne;
                    const char *ty;
                    char *val;
                    size_t vl;
                    while (*v == ' ' || *v == '\t') {
                        v++;
                    }
                    val = xstrdup(v);
                    vl = strlen(val);
                    while (vl > 0 && (val[vl - 1] == ' ' || val[vl - 1] == '\t')) {
                        val[--vl] = '\0';
                    }
                    ty = vl ? define_value_type(val) : NULL;
                    if (!vl) {
                        /* include guard or flag macro: nothing to bind */
                    } else if (!ty) {
                        skipped(b, name, line, "#define value is not a number literal");
                    } else if (!strmap_has(&b->names, name)) {
                        strmap_set(&b->names, name, name);
                        buf_printf(&b->out, "  let %s: %s\n", name, ty);
                        b->nbound++;
                    }
                }
            }
            continue;
        }
        bol = false;
        {
            CTok *t = (CTok *)xcalloc(1, sizeof(CTok));
            const char *st = s;
            t->line = line;
            if (is_id0(*s)) {
                while (is_idc(*s)) {
                    s++;
                }
            } else if (*s >= '0' && *s <= '9') {
                while (is_idc(*s) || *s == '.') {
                    s++;
                }
            } else if (*s == '"' || *s == '\'') {
                char q = *s++;
                while (*s && *s != q && *s != '\n') {
                    if (*s == '\\' && s[1]) {
                        s++;
                    }
                    s++;
                }
                if (*s == q) {
                    s++;
                }
                t->is_str = true;
            } else if (s[0] == '.' && s[1] == '.' && s[2] == '.') {
                s += 3;
            } else {
                s++;
            }
            t->s = xstrndup(st, (size_t)(s - st));
            vec_push(&b->toks, t);
        }
    }
}

/* ---- types */

static bool tk(CTok *t, const char *s) {
    return t && str_eq(t->s, s);
}

static bool is_ignorable_word(Bind *b, const char *w) {
    static const char *const words[] = {"const", "volatile", "extern", "restrict", "__restrict", "__restrict__",
                                        "__inline", "register", "auto", NULL};
    int i;
    bool caps = true;
    const char *p;
    for (i = 0; words[i]; i++) {
        if (str_eq(words[i], w)) {
            return true;
        }
    }
    /* unknown ALL_CAPS words are API macros (SQLITE_API, ZEXTERN...) */
    for (p = w; *p; p++) {
        if (*p >= 'a' && *p <= 'z') {
            caps = false;
        }
    }
    return caps && !strmap_has(&b->aliases, w) && !strmap_has(&b->opaque, w) && strlen(w) > 1;
}

/* Map the C type spelled by toks[a..e) to a Taz type, or NULL. param: true
   for parameters (const char * maps to str). */
static char *map_type(Bind *b, CTok **toks, int a, int e, bool param, const char **why) {
    int stars = 0;
    bool is_const = false;
    bool is_unsigned = false;
    bool is_signed = false;
    int nlong = 0;
    const char *base = NULL;
    char *res;
    int i;
    for (i = a; i < e; i++) {
        const char *w = toks[i]->s;
        if (str_eq(w, "*")) {
            stars++;
        } else if (str_eq(w, "const")) {
            if (stars == 0) {
                is_const = true;
            }
        } else if (str_eq(w, "unsigned")) {
            is_unsigned = true;
        } else if (str_eq(w, "signed")) {
            is_signed = true;
        } else if (str_eq(w, "long")) {
            nlong++;
        } else if (str_eq(w, "struct") || str_eq(w, "union") || str_eq(w, "enum")) {
            if (str_eq(w, "enum") && i + 1 < e) {
                base = "c_int";
                i++;
            }
        } else if (is_id0(w[0])) {
            if (base && !is_ignorable_word(b, w)) {
                *why = "type not understood";
                return NULL;
            }
            if (!is_ignorable_word(b, w) || strmap_has(&b->aliases, w) || strmap_has(&b->opaque, w)) {
                base = w;
            }
        } else {
            *why = "type not understood";
            return NULL;
        }
    }
    if (!base) {
        base = (nlong || is_unsigned || is_signed) ? "int" : NULL;
    }
    if (!base) {
        *why = "missing type";
        return NULL;
    }
    if (str_eq(base, "void")) {
        res = stars ? xstrdup("void") : NULL;
        if (!stars) {
            return xstrdup("void");
        }
    } else if (str_eq(base, "char")) {
        if (stars == 1 && is_const && !is_unsigned) {
            return xstrdup("str");
        }
        res = xstrdup(is_unsigned ? "c_uchar" : is_signed ? "c_schar" : "c_char");
    } else if (str_eq(base, "short")) {
        res = xstrdup(is_unsigned ? "c_ushort" : "c_short");
    } else if (str_eq(base, "int")) {
        if (nlong >= 2) {
            res = xstrdup(is_unsigned ? "c_ulonglong" : "c_longlong");
        } else if (nlong == 1) {
            res = xstrdup(is_unsigned ? "c_ulong" : "c_long");
        } else {
            res = xstrdup(is_unsigned ? "c_uint" : "c_int");
        }
    } else if (str_eq(base, "float")) {
        res = xstrdup("c_float");
    } else if (str_eq(base, "double")) {
        res = xstrdup(nlong ? NULL : "float");
        if (!res) {
            *why = "long double has no Taz equivalent";
            return NULL;
        }
    } else if (str_eq(base, "bool") || str_eq(base, "_Bool")) {
        res = xstrdup("bool");
    } else if (str_eq(base, "size_t")) {
        res = xstrdup("c_size");
    } else if (str_eq(base, "int8_t") || str_eq(base, "uint8_t") || str_eq(base, "int16_t") ||
               str_eq(base, "uint16_t") || str_eq(base, "int32_t") || str_eq(base, "uint32_t") ||
               str_eq(base, "uint64_t")) {
        res = xfmt("c_%.*s", (int)(strlen(base) - 2), base);
    } else if (str_eq(base, "int64_t")) {
        res = xstrdup("int");
    } else if (strmap_has(&b->aliases, base)) {
        res = xstrdup((char *)strmap_get(&b->aliases, base));
    } else if (strmap_has(&b->opaque, base)) {
        res = xstrdup(base);
        if (!stars) {
            *why = xfmt("opaque type %s passed by value", base);
            return NULL;
        }
    } else {
        *why = xfmt("unknown type %s", base);
        return NULL;
    }
    (void)param;
    while (stars-- > 0) {
        res = xfmt("ptr[%s]", res);
    }
    return res;
}

static char *taz_name(const char *c) {
    static const char *const kw[] = {"fn", "let", "if", "else", "while", "for", "in", "break", "continue", "return",
                                     "match", "struct", "enum", "pub", "extern", "type", "unsafe", "try", "true",
                                     "false", "none", "self", NULL};
    int i;
    for (i = 0; kw[i]; i++) {
        if (str_eq(kw[i], c)) {
            return xfmt("%s_", c);
        }
    }
    return xstrdup(c);
}

/* ---- declarations */

static void bind_function(Bind *b, CTok **d, int n) {
    int lp = -1;
    int rp = -1;
    int depth = 0;
    int i;
    const char *why = NULL;
    char *name;
    char *ret;
    Buf params;
    int start;
    for (i = 0; i < n; i++) {
        if (tk(d[i], "(")) {
            if (depth == 0 && lp < 0) {
                lp = i;
            }
            depth++;
        } else if (tk(d[i], ")")) {
            depth--;
            if (depth == 0 && rp < 0 && lp >= 0) {
                rp = i;
            }
        }
    }
    if (lp < 1 || rp < 0 || !is_id0(d[lp - 1]->s[0])) {
        skipped(b, NULL, d[0]->line, "not a function prototype (function pointer?)");
        return;
    }
    name = d[lp - 1]->s;
    for (i = 0; i < lp - 1; i++) {
        if (tk(d[i], "static") || tk(d[i], "inline")) {
            return; /* inline definitions are not part of the C ABI */
        }
    }
    if (strmap_has(&b->names, name)) {
        return;
    }
    start = 0;
    ret = map_type(b, d, start, lp - 1, false, &why);
    if (!ret) {
        skipped(b, name, d[0]->line, xfmt("return %s", why));
        return;
    }
    buf_init(&params);
    if (!(rp == lp + 1 || (rp == lp + 2 && tk(d[lp + 1], "void")))) {
        int a = lp + 1;
        int k = 0;
        for (i = lp + 1; i <= rp; i++) {
            if (i == rp || (tk(d[i], ",") )) {
                int e = i;
                char *pname;
                char *pt;
                if (e - a == 1 && tk(d[a], "...")) {
                    skipped(b, name, d[0]->line, "variadic function");
                    return;
                }
                if (e > a && tk(d[e - 1], "]")) {
                    skipped(b, name, d[0]->line, "array parameter");
                    return;
                }
                if (e - a >= 2 && is_id0(d[e - 1]->s[0]) && !is_ignorable_word(b, d[e - 1]->s) &&
                    !str_eq(d[e - 1]->s, "int") && !str_eq(d[e - 1]->s, "char") && !str_eq(d[e - 1]->s, "long") &&
                    !str_eq(d[e - 1]->s, "double") && !str_eq(d[e - 1]->s, "float") && !str_eq(d[e - 1]->s, "short") &&
                    !strmap_has(&b->aliases, d[e - 1]->s) && !strmap_has(&b->opaque, d[e - 1]->s) &&
                    !str_eq(d[e - 1]->s, "size_t")) {
                    pname = taz_name(d[e - 1]->s);
                    e--;
                } else {
                    pname = xfmt("a%d", k);
                }
                pt = map_type(b, d, a, e, true, &why);
                if (!pt || str_eq(pt, "void")) {
                    skipped(b, name, d[0]->line, xfmt("parameter %s: %s", pname, pt ? "void" : why));
                    return;
                }
                buf_printf(&params, "%s%s: %s", k ? ", " : "", pname, pt);
                k++;
                a = i + 1;
            } else if (tk(d[i], "(")) {
                skipped(b, name, d[0]->line, "function pointer parameter");
                return;
            }
        }
    }
    strmap_set(&b->names, name, name);
    buf_printf(&b->out, "  fn %s(%s)%s%s\n", name, buf_cstr(&params), str_eq(ret, "void") ? "" : " -> ",
               str_eq(ret, "void") ? "" : ret);
    b->nbound++;
}

static void bind_enum_body(Bind *b, CTok **d, int lb, int rb) {
    int i;
    for (i = lb + 1; i < rb; i++) {
        if (is_id0(d[i]->s[0]) && (tk(d[i - 1], "{") || tk(d[i - 1], ","))) {
            const char *nm = d[i]->s;
            if (!strmap_has(&b->names, nm)) {
                strmap_set(&b->names, nm, (void *)nm);
                buf_printf(&b->out, "  let %s: c_int\n", nm);
                b->nbound++;
            }
        }
    }
}

static void bind_typedef(Bind *b, CTok **d, int n) {
    const char *name;
    int lb = -1;
    int rb = -1;
    int i;
    const char *why = NULL;
    for (i = 0; i + 2 < n; i++) {
        if (tk(d[i], "(") && tk(d[i + 1], "*") && is_id0(d[i + 2]->s[0])) {
            skipped(b, d[i + 2]->s, d[0]->line, "function pointer type");
            return;
        }
    }
    if (n < 3 || !is_id0(d[n - 1]->s[0])) {
        skipped(b, NULL, d[0]->line, "typedef not understood (array type?)");
        return;
    }
    name = d[n - 1]->s;
    for (i = 0; i < n; i++) {
        if (tk(d[i], "(")) {
            skipped(b, name, d[0]->line, "function pointer type");
            return;
        }
        if (tk(d[i], "{") && lb < 0) {
            lb = i;
        }
        if (tk(d[i], "}")) {
            rb = i;
        }
    }
    if (tk(d[1], "enum")) {
        if (lb >= 0 && rb > lb) {
            bind_enum_body(b, d, lb, rb);
        }
        strmap_set(&b->aliases, name, "c_int");
        return;
    }
    if (tk(d[1], "struct") || tk(d[1], "union")) {
        bool ptr = tk(d[n - 2], "*");
        if (lb >= 0 && !ptr) {
            fprintf(stderr, "taz bind: note: %s at %s:%d: struct fields are not bound; it is an opaque type\n", name,
                    b->path, d[0]->line);
        }
        if (!strmap_has(&b->names, name)) {
            strmap_set(&b->names, name, (void *)name);
            strmap_set(&b->opaque, name, (void *)name);
            buf_printf(&b->out, "  type %s\n", name);
            b->nbound++;
        }
        return;
    }
    {
        char *t = map_type(b, d, 1, n - 1, false, &why);
        if (!t || str_eq(t, "void") || str_eq(t, "str")) {
            skipped(b, name, d[0]->line, t ? "typedef of void or char pointer" : why);
            return;
        }
        strmap_set(&b->aliases, name, t);
    }
}

static bool all_caps(const char *w) {
    const char *p;
    if (!is_id0(w[0])) {
        return false;
    }
    for (p = w; *p; p++) {
        if (*p >= 'a' && *p <= 'z') {
            return false;
        }
    }
    return true;
}

static void bind_decl(Bind *b, CTok **d, int n) {
    int i;
    /* leading annotation macros: API_AVAILABLE(macos(10.7)) int f(void); */
    while (n >= 3 && all_caps(d[0]->s) && tk(d[1], "(")) {
        int depth = 0;
        for (i = 1; i < n; i++) {
            if (tk(d[i], "(")) {
                depth++;
            } else if (tk(d[i], ")") && --depth == 0) {
                break;
            }
        }
        d += i + 1;
        n -= i + 1;
    }
    if (n <= 0) {
        return;
    }
    /* K&R prototype macro: name OF((int a, int b)) is name(int a, int b) */
    for (i = 0; i + 2 < n; i++) {
        if (tk(d[i], "OF") && tk(d[i + 1], "(") && tk(d[i + 2], "(")) {
            CTok **nd = (CTok **)xcalloc((size_t)n, sizeof(CTok *));
            int k = 0;
            int j;
            int depth = 0;
            int close = -1;
            for (j = i + 1; j < n; j++) {
                if (tk(d[j], "(")) {
                    depth++;
                } else if (tk(d[j], ")") && --depth == 0) {
                    close = j;
                    break;
                }
            }
            if (close < 0) {
                break;
            }
            for (j = 0; j < n; j++) {
                if (j == i || j == i + 1 || j == close) {
                    continue;
                }
                nd[k++] = d[j];
            }
            d = nd;
            n = k;
            break;
        }
    }
    if (tk(d[0], "typedef")) {
        bind_typedef(b, d, n);
        return;
    }
    if ((tk(d[0], "enum")) && n > 2) {
        for (i = 0; i < n; i++) {
            if (tk(d[i], "{")) {
                int j;
                for (j = n - 1; j > i; j--) {
                    if (tk(d[j], "}")) {
                        bind_enum_body(b, d, i, j);
                        return;
                    }
                }
            }
        }
        return;
    }
    if ((tk(d[0], "struct") || tk(d[0], "union")) && (n == 2 || tk(d[2], "{"))) {
        return; /* struct X; / struct X {...}; : usable only through a typedef */
    }
    for (i = 0; i < n; i++) {
        if (tk(d[i], "(")) {
            bind_function(b, d, n);
            return;
        }
    }
    skipped(b, n > 1 ? d[n - 1]->s : NULL, d[0]->line, "global variable");
}

int bind_header(const char *path, const char *outpath) {
    Bind b;
    char *text = read_file(path, NULL);
    CTok **t;
    int n;
    int i;
    int start;
    int depth;
    Buf res;
    const char *base;
    if (!text) {
        fprintf(stderr, "taz: error: cannot read '%s'\n", path);
        return 2;
    }
    memset(&b, 0, sizeof b);
    b.path = path;
    buf_init(&b.out);
    tokenize(&b, text);
    t = (CTok **)b.toks.items;
    n = b.toks.len;
    start = 0;
    depth = 0;
    for (i = 0; i < n; i++) {
        const char *s = t[i]->s;
        if (depth == 0 && i == start) {
            /* extern "C" { ... } wrappers and stray braces */
            if (tk(t[i], "extern") && i + 1 < n && t[i + 1]->is_str) {
                i++;
                if (i + 1 < n && tk(t[i + 1], "{")) {
                    i++;
                }
                start = i + 1;
                continue;
            }
            if (tk(t[i], "}") || tk(t[i], ";")) {
                start = i + 1;
                continue;
            }
        }
        if (str_eq(s, "{") || str_eq(s, "(") || str_eq(s, "[")) {
            depth++;
        } else if (str_eq(s, "}") || str_eq(s, ")") || str_eq(s, "]")) {
            depth--;
            if (depth == 0 && str_eq(s, "}") && i > start && tk(t[start], "typedef") == false) {
                /* function definition body: ") {...}" */
                int k;
                for (k = i; k > start; k--) {
                    if (tk(t[k], "{")) {
                        break;
                    }
                }
                if (k > start && tk(t[k - 1], ")")) {
                    start = i + 1;
                }
            }
            if (depth < 0) {
                depth = 0;
            }
        } else if (str_eq(s, ";") && depth == 0) {
            bind_decl(&b, t + start, i - start);
            start = i + 1;
        }
    }
    base = strrchr(path, '/');
    base = base ? base + 1 : path;
    buf_init(&res);
    buf_printf(&res, "// Generated by taz bind from %s. Review it before use: C types are kept\n", base);
    buf_puts(&res, "// as c_int, c_size... and pointers are ptr[T] (usable inside unsafe blocks).\n");
    buf_printf(&res, "@impc \"%s\" {\n%s}\n", base, buf_cstr(&b.out));
    if (outpath) {
        if (!write_file(outpath, res.data, res.len)) {
            fprintf(stderr, "taz: error: cannot write '%s'\n", outpath);
            return 1;
        }
    } else {
        fputs(buf_cstr(&res), stdout);
    }
    fprintf(stderr, "taz bind: %d declarations bound, %d skipped\n", b.nbound, b.nskipped);
    return 0;
}
