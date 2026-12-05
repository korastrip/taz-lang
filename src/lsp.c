/* taz lsp: a Language Server Protocol server (JSON-RPC over stdin/stdout).

   It publishes the diagnostics of `taz check` while you type: on every
   didOpen / didChange / didSave the current buffer is written to a temporary
   file and checked by a child `taz check --diagnostics OUT --text TMP PATH`
   process (the compiler keeps global state, and a crash in it must not take
   the server down). PATH is the document's real path, so "./" imports and
   the file names in messages are right. */
#include "taz.h"
#include "sys.h"

/* ================================================================ JSON */

enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };

typedef struct JVal {
    int kind;
    bool b;
    double n;
    char *s;
    Vec keys;  /* char*  (objects) */
    Vec items; /* JVal*  (arrays, object values) */
} JVal;

typedef struct {
    const char *p;
    const char *end;
    bool ok;
} JParser;

static JVal *jnew(int kind) {
    JVal *v = (JVal *)xcalloc(1, sizeof(JVal));
    v->kind = kind;
    return v;
}

static void jws(JParser *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n')) {
        j->p++;
    }
}

static void put_utf8(Buf *b, uint32_t c) {
    if (c < 0x80) {
        buf_putc(b, (char)c);
    } else if (c < 0x800) {
        buf_putc(b, (char)(0xC0 | (c >> 6)));
        buf_putc(b, (char)(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        buf_putc(b, (char)(0xE0 | (c >> 12)));
        buf_putc(b, (char)(0x80 | ((c >> 6) & 0x3F)));
        buf_putc(b, (char)(0x80 | (c & 0x3F)));
    } else {
        buf_putc(b, (char)(0xF0 | (c >> 18)));
        buf_putc(b, (char)(0x80 | ((c >> 12) & 0x3F)));
        buf_putc(b, (char)(0x80 | ((c >> 6) & 0x3F)));
        buf_putc(b, (char)(0x80 | (c & 0x3F)));
    }
}

static int hex4(const char *p) {
    int v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') {
            v |= c - '0';
        } else if (c >= 'a' && c <= 'f') {
            v |= c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            v |= c - 'A' + 10;
        } else {
            return -1;
        }
    }
    return v;
}

static char *jstring(JParser *j) {
    Buf b;
    buf_init(&b);
    j->p++; /* opening quote */
    while (j->p < j->end && *j->p != '"') {
        char c = *j->p++;
        if (c != '\\') {
            buf_putc(&b, c);
            continue;
        }
        if (j->p >= j->end) {
            break;
        }
        c = *j->p++;
        switch (c) {
        case 'n': buf_putc(&b, '\n'); break;
        case 't': buf_putc(&b, '\t'); break;
        case 'r': buf_putc(&b, '\r'); break;
        case 'b': buf_putc(&b, '\b'); break;
        case 'f': buf_putc(&b, '\f'); break;
        case 'u': {
            int u;
            uint32_t cp;
            if (j->end - j->p < 4 || (u = hex4(j->p)) < 0) {
                j->ok = false;
                return buf_take(&b);
            }
            j->p += 4;
            cp = (uint32_t)u;
            if (cp >= 0xD800 && cp <= 0xDBFF && j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
                int lo = hex4(j->p + 2);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)lo - 0xDC00);
                    j->p += 6;
                }
            }
            put_utf8(&b, cp);
            break;
        }
        default: buf_putc(&b, c); break;
        }
    }
    if (j->p >= j->end) {
        j->ok = false;
    } else {
        j->p++; /* closing quote */
    }
    return buf_take(&b);
}

static JVal *jvalue(JParser *j, int depth) {
    JVal *v;
    jws(j);
    if (j->p >= j->end || depth > 200) {
        j->ok = false;
        return jnew(J_NULL);
    }
    switch (*j->p) {
    case '{':
        v = jnew(J_OBJ);
        j->p++;
        jws(j);
        if (j->p < j->end && *j->p == '}') {
            j->p++;
            return v;
        }
        while (j->ok) {
            char *k;
            jws(j);
            if (j->p >= j->end || *j->p != '"') {
                j->ok = false;
                break;
            }
            k = jstring(j);
            jws(j);
            if (j->p >= j->end || *j->p != ':') {
                j->ok = false;
                break;
            }
            j->p++;
            vec_push(&v->keys, k);
            vec_push(&v->items, jvalue(j, depth + 1));
            jws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == '}') {
                j->p++;
                break;
            }
            j->ok = false;
        }
        return v;
    case '[':
        v = jnew(J_ARR);
        j->p++;
        jws(j);
        if (j->p < j->end && *j->p == ']') {
            j->p++;
            return v;
        }
        while (j->ok) {
            vec_push(&v->items, jvalue(j, depth + 1));
            jws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == ']') {
                j->p++;
                break;
            }
            j->ok = false;
        }
        return v;
    case '"':
        v = jnew(J_STR);
        v->s = jstring(j);
        return v;
    case 't':
    case 'f':
    case 'n': {
        const char *w = *j->p == 't' ? "true" : *j->p == 'f' ? "false" : "null";
        size_t n = strlen(w);
        if ((size_t)(j->end - j->p) < n || strncmp(j->p, w, n) != 0) {
            j->ok = false;
            return jnew(J_NULL);
        }
        j->p += n;
        v = jnew(w[0] == 'n' ? J_NULL : J_BOOL);
        v->b = w[0] == 't';
        return v;
    }
    default: {
        char *endp;
        char tmp[64];
        size_t n = 0;
        while (j->p + n < j->end && n < sizeof tmp - 1 && strchr("+-0123456789.eE", j->p[n])) {
            n++;
        }
        if (n == 0) {
            j->ok = false;
            return jnew(J_NULL);
        }
        memcpy(tmp, j->p, n);
        tmp[n] = '\0';
        v = jnew(J_NUM);
        v->n = strtod(tmp, &endp);
        j->p += n;
        return v;
    }
    }
}

static JVal *jget(JVal *o, const char *key) {
    int i;
    if (!o || o->kind != J_OBJ) {
        return NULL;
    }
    for (i = 0; i < o->keys.len; i++) {
        if (str_eq((char *)o->keys.items[i], key)) {
            return (JVal *)o->items.items[i];
        }
    }
    return NULL;
}

static const char *jstr(JVal *v) {
    return v && v->kind == J_STR ? v->s : NULL;
}

static void jquote(Buf *b, const char *s) {
    buf_putc(b, '"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            buf_putc(b, '\\');
            buf_putc(b, (char)c);
        } else if (c == '\n') {
            buf_puts(b, "\\n");
        } else if (c == '\t') {
            buf_puts(b, "\\t");
        } else if (c == '\r') {
            buf_puts(b, "\\r");
        } else if (c < 0x20) {
            buf_printf(b, "\\u%04x", (unsigned)c);
        } else {
            buf_putc(b, (char)c);
        }
    }
    buf_putc(b, '"');
}

static char *jquote_s(const char *s) {
    Buf b;
    buf_init(&b);
    jquote(&b, s);
    return buf_take(&b);
}

/* UTF-16 length of the first n bytes of s. */
static int utf16_len(const char *s, int n) {
    int units = 0;
    int i;
    for (i = 0; i < n && s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) != 0x80) {
            units += c >= 0xF0 ? 2 : 1;
        }
    }
    return units;
}

/* The JSON text of a request id (number or string), to echo it back. */
static char *jid(JVal *id) {
    Buf b;
    if (!id) {
        return xstrdup("null");
    }
    buf_init(&b);
    if (id->kind == J_STR) {
        jquote(&b, id->s);
    } else if (id->kind == J_NUM) {
        buf_printf(&b, "%.17g", id->n);
    } else {
        buf_puts(&b, "null");
    }
    return buf_take(&b);
}

/* ================================================================ transport */

static char *read_message(size_t *len_out) {
    char line[1024];
    long clen = -1;
    char *body;
    size_t got;
    for (;;) {
        size_t n;
        if (!fgets(line, sizeof line, stdin)) {
            return NULL;
        }
        n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[--n] = '\0';
        }
        if (n == 0) {
            if (clen >= 0) {
                break;
            }
            continue;
        }
        if (strncmp(line, "Content-Length:", 15) == 0) {
            clen = strtol(line + 15, NULL, 10);
        }
    }
    if (clen < 0 || clen > 256L * 1024 * 1024) {
        return NULL;
    }
    body = (char *)xmalloc((size_t)clen + 1);
    got = fread(body, 1, (size_t)clen, stdin);
    if (got != (size_t)clen) {
        return NULL;
    }
    body[clen] = '\0';
    *len_out = (size_t)clen;
    return body;
}

static void send_json(const char *json) {
    fprintf(stdout, "Content-Length: %lu\r\n\r\n%s", (unsigned long)strlen(json), json);
    fflush(stdout);
}

static void respond(JVal *id, const char *result_json) {
    send_json(xfmt("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":%s}", jid(id), result_json));
}

static void respond_error(JVal *id, int code, const char *msg) {
    Buf b;
    buf_init(&b);
    jquote(&b, msg);
    send_json(xfmt("{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":%s}}", jid(id), code,
                   buf_cstr(&b)));
}

/* ================================================================ documents */

typedef struct {
    char *uri;
    char *path;
    char *text;
    char *decls;  /* E, I and D records of the last `taz check --symbols` that produced them */
    char *locals; /* L records of the last check that produced them */
} Doc;

static Vec docs; /* Doc* */
static const char *taz_self;
static char *work_dir;

static Doc *find_doc(const char *uri) {
    int i;
    for (i = 0; i < docs.len; i++) {
        Doc *d = (Doc *)docs.items[i];
        if (str_eq(d->uri, uri)) {
            return d;
        }
    }
    return NULL;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* file:///Users/x/a%20b.tz -> /Users/x/a b.tz ; file:///c%3A/x.tz -> c:/x.tz */
static char *uri_to_path(const char *uri) {
    Buf b;
    const char *p = uri;
    char *r;
    if (str_starts(p, "file://")) {
        p += 7;
    }
    buf_init(&b);
    while (*p) {
        if (p[0] == '%' && hexval(p[1]) >= 0 && hexval(p[2]) >= 0) {
            buf_putc(&b, (char)(hexval(p[1]) * 16 + hexval(p[2])));
            p += 3;
        } else {
            buf_putc(&b, *p++);
        }
    }
    r = buf_take(&b);
    if (r[0] == '/' && r[1] && r[2] == ':') {
        return r + 1; /* Windows drive letter */
    }
    return r;
}

/* Byte column (0-based) of a line -> UTF-16 column, as LSP positions count. */
static int utf16_col(const char *text, int line, int bytecol) {
    const char *p = text;
    int l = 1;
    int i;
    int units = 0;
    while (l < line && *p) {
        if (*p++ == '\n') {
            l++;
        }
    }
    for (i = 0; i < bytecol && p[i] && p[i] != '\n'; i++) {
        unsigned char c = (unsigned char)p[i];
        if ((c & 0xC0) == 0x80) {
            continue; /* continuation byte */
        }
        units += c >= 0xF0 ? 2 : 1;
    }
    return units;
}

static char *field(char **s) {
    char *start = *s;
    char *tab = strchr(start, '\t');
    if (tab) {
        *tab = '\0';
        *s = tab + 1;
    } else {
        *s = start + strlen(start);
    }
    return start;
}

static void publish(Doc *d, const char *diag_text) {
    Buf b;
    bool first = true;
    char *copy = xstrdup(diag_text ? diag_text : "");
    char *line = copy;
    buf_init(&b);
    buf_puts(&b, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    jquote(&b, d->uri);
    buf_puts(&b, ",\"diagnostics\":[");
    while (*line) {
        char *nl = strchr(line, '\n');
        char *rest;
        char *path;
        int ln;
        int col;
        int len;
        char *msg;
        char *hint;
        int sl = 0;
        int sc = 0;
        int el = 0;
        int ec = 0;
        Buf m;
        if (nl) {
            *nl = '\0';
        }
        rest = line;
        path = field(&rest);
        ln = atoi(field(&rest));
        col = atoi(field(&rest));
        len = atoi(field(&rest));
        msg = field(&rest);
        hint = field(&rest);
        buf_init(&m);
        if (path[0] && !str_eq(path, d->path)) {
            /* error in an imported module: show it on the first line */
            buf_printf(&m, "in %s:%d:%d: %s", path, ln, col, msg);
        } else {
            buf_puts(&m, msg);
            if (ln > 0) {
                sl = ln - 1;
                sc = utf16_col(d->text, ln, col - 1);
                el = sl;
                ec = utf16_col(d->text, ln, col - 1 + (len > 0 ? len : 1));
                if (ec <= sc) {
                    ec = sc + 1;
                }
            }
        }
        if (hint[0]) {
            buf_printf(&m, "\nhint: %s", hint);
        }
        if (!first) {
            buf_putc(&b, ',');
        }
        first = false;
        buf_printf(&b, "{\"range\":{\"start\":{\"line\":%d,\"character\":%d},\"end\":{\"line\":%d,\"character\":%d}},"
                       "\"severity\":1,\"source\":\"taz\",\"message\":",
                   sl, sc, el, ec);
        jquote(&b, buf_cstr(&m));
        buf_putc(&b, '}');
        if (!nl) {
            break;
        }
        line = nl + 1;
    }
    buf_puts(&b, "]}}");
    send_json(buf_cstr(&b));
}

static void keep_symbols(Doc *d, const char *text, bool checked) {
    Buf decls;
    Buf locals;
    const char *p = text;
    buf_init(&decls);
    buf_init(&locals);
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) + 1 : strlen(p);
        buf_add(p[0] == 'L' ? &locals : &decls, p, n);
        p += n;
    }
    /* while the buffer does not parse or check, keep what the last good
       state knew: the line being typed (p.) must not erase the locals */
    if (decls.len > 0) {
        d->decls = buf_take(&decls);
    }
    if (locals.len > 0 || checked) {
        d->locals = buf_take(&locals);
    }
}

static void check_doc(Doc *d) {
    char *in = xfmt("%s/buffer-%ld.tz", work_dir, sys_pid());
    char *out = xfmt("%s/diagnostics-%ld.txt", work_dir, sys_pid());
    char *syms = xfmt("%s/symbols-%ld.txt", work_dir, sys_pid());
    char *argv[10];
    char *diags;
    char *symtext;
    int rc;
    if (!write_file(in, d->text, strlen(d->text))) {
        return;
    }
    remove(out);
    remove(syms);
    argv[0] = (char *)taz_self;
    argv[1] = "check";
    argv[2] = "--diagnostics";
    argv[3] = out;
    argv[4] = "--symbols";
    argv[5] = syms;
    argv[6] = "--text";
    argv[7] = in;
    argv[8] = d->path;
    argv[9] = NULL;
    rc = sys_run(argv);
    symtext = read_file(syms, NULL);
    if (symtext) {
        keep_symbols(d, symtext, rc == 0);
    }
    diags = read_file(out, NULL);
    if (!diags && rc != 0 && rc != 1) {
        diags = xfmt("\t0\t0\t0\ttaz check stopped unexpectedly (exit status %d); this is a bug in taz\t\n", rc);
    }
    publish(d, diags);
}

/* ================================================================ symbols

   `taz check --symbols OUT` writes what the language server needs for
   completion, hover and go-to-definition, one record per line, fields
   separated by tabs (newlines inside a field are written \n):

     E  entry-module-name
     I  alias  module                                   import of the entry file
     D  module  kind  name  detail  line  path  doc     declaration
     L  name  type  line  fn-first-line  fn-last-line  kind  type-module  type-name

   D kinds: f function, m method (name = Type.method), s struct, e enum,
   t extern type, c constant, d struct field (Type.field), v enum variant
   (Enum.variant), x private function of an imported project file. Only
   public declarations of imported modules are listed otherwise.
   L is a local variable or parameter of the entry file and the type it was
   given by the checker; kind is list, map, str, opt, res, named or other. */

static void sym_field(FILE *f, const char *s, bool last) {
    for (; s && *s; s++) {
        if (*s == '\n') {
            fputs("\\n", f);
        } else if (*s == '\t' || *s == '\r') {
            fputc(' ', f);
        } else {
            fputc(*s, f);
        }
    }
    fputc(last ? '\n' : '\t', f);
}

static char *type_node_str(Node *n) {
    Buf b;
    int i;
    if (!n) {
        return xstrdup("");
    }
    switch (n->kind) {
    case N_TLIST:
        return xfmt("[%s]", type_node_str(n->a));
    case N_TMAP:
        return xfmt("{%s: %s}", type_node_str(n->a), type_node_str(n->b));
    case N_TOPT:
        return xfmt("%s?", type_node_str(n->a));
    case N_TRES:
        return xfmt("%s!", type_node_str(n->a));
    case N_TNAME:
        buf_init(&b);
        if (n->name2) {
            buf_printf(&b, "%s.", n->name2);
        }
        buf_puts(&b, n->name ? n->name : "?");
        if (n->list.len) {
            buf_putc(&b, '[');
            for (i = 0; i < n->list.len; i++) {
                buf_printf(&b, "%s%s", i ? ", " : "", type_node_str(n->list.items[i]));
            }
            buf_putc(&b, ']');
        }
        return buf_take(&b);
    default:
        return xstrdup("?");
    }
}

/* The // comment lines right above a declaration. */
static char *doc_above(SrcFile *sf, int line) {
    int first = line;
    int l;
    Buf b;
    if (!sf) {
        return xstrdup("");
    }
    while (first > 1) {
        int len;
        const char *t = src_line(sf, first - 1, &len);
        int k = 0;
        while (k < len && (t[k] == ' ' || t[k] == '\t')) {
            k++;
        }
        if (len - k < 2 || t[k] != '/' || t[k + 1] != '/') {
            break;
        }
        first--;
    }
    buf_init(&b);
    for (l = first; l < line; l++) {
        int len;
        const char *t = src_line(sf, l, &len);
        int k = 0;
        while (k < len && (t[k] == ' ' || t[k] == '\t')) {
            k++;
        }
        k += 2;
        if (k < len && t[k] == ' ') {
            k++;
        }
        if (b.len) {
            buf_putc(&b, '\n');
        }
        buf_add(&b, t + k, (size_t)(len - k));
    }
    return buf_take(&b);
}

static char *fn_signature(Decl *d) {
    Node *fn = d->node;
    Buf b;
    int i;
    buf_init(&b);
    buf_puts(&b, "fn ");
    if (d->recv) {
        buf_printf(&b, "%s.", d->recv);
    }
    buf_puts(&b, d->name);
    if (fn->list2.len) {
        buf_putc(&b, '[');
        for (i = 0; i < fn->list2.len; i++) {
            buf_printf(&b, "%s%s", i ? ", " : "", fn->list2.items[i]->name);
        }
        buf_putc(&b, ']');
    }
    buf_putc(&b, '(');
    for (i = 0; i < fn->list.len; i++) {
        Node *p = fn->list.items[i];
        if (i) {
            buf_puts(&b, ", ");
        }
        if (p->flag) {
            buf_puts(&b, "self");
        } else {
            buf_printf(&b, "%s: %s", p->name, type_node_str(p->a));
        }
    }
    buf_putc(&b, ')');
    if (fn->a) {
        buf_printf(&b, " -> %s", type_node_str(fn->a));
    } else if (d->kind == D_FN && d->insts.len) {
        FnInst *fi = (FnInst *)d->insts.items[0];
        if (fi->ret && fi->ret != ty_void && fi->ret != ty_error && fi->state >= 3) {
            buf_printf(&b, " -> %s", ty_str_of(fi->ret));
        }
    }
    return buf_take(&b);
}

static void sym_decl(FILE *f, Module *m, const char *kind, const char *name, const char *detail, Node *at,
                     int docline) {
    fputs("D\t", f);
    sym_field(f, m->name, false);
    sym_field(f, kind, false);
    sym_field(f, name, false);
    sym_field(f, detail, false);
    fprintf(f, "%d\t", at ? at->line : 0);
    sym_field(f, m->file ? m->file->path : "", false);
    sym_field(f, docline > 0 ? doc_above(m->file, docline) : "", true);
}

static int max_line(Node *n) {
    int best;
    int i;
    if (!n) {
        return 0;
    }
    best = n->line;
    if (max_line(n->a) > best) best = max_line(n->a);
    if (max_line(n->b) > best) best = max_line(n->b);
    if (max_line(n->c) > best) best = max_line(n->c);
    if (max_line(n->d) > best) best = max_line(n->d);
    for (i = 0; i < n->list.len; i++) {
        int l = max_line(n->list.items[i]);
        if (l > best) best = l;
    }
    for (i = 0; i < n->list2.len; i++) {
        int l = max_line(n->list2.items[i]);
        if (l > best) best = l;
    }
    return best;
}

typedef struct {
    FILE *f;
    int first;
    int last;
    Vec seen; /* Local* already written */
} LocWalk;

static void sym_local(LocWalk *w, Local *l, int line) {
    Type *t = l->type;
    const char *kind = "other";
    int i;
    if (!t || t == ty_error || !l->name) {
        return;
    }
    for (i = 0; i < w->seen.len; i++) {
        if (w->seen.items[i] == l) {
            return;
        }
    }
    vec_push(&w->seen, l);
    if (t->kind == TY_LIST) kind = "list";
    else if (t->kind == TY_MAP) kind = "map";
    else if (t->kind == TY_STR) kind = "str";
    else if (t->kind == TY_OPT) kind = "opt";
    else if (t->kind == TY_RES) kind = "res";
    else if ((t->kind == TY_STRUCT || t->kind == TY_ENUM || t->kind == TY_EXTERN) && t->decl && t->decl->mod) kind = "named";
    fputs("L\t", w->f);
    sym_field(w->f, l->name, false);
    sym_field(w->f, ty_str_of(t), false);
    fprintf(w->f, "%d\t%d\t%d\t%s\t", line, w->first, w->last, kind);
    if (str_eq(kind, "named")) {
        sym_field(w->f, t->decl->mod->name, false);
        sym_field(w->f, t->decl->name, true);
    } else {
        sym_field(w->f, "", false);
        sym_field(w->f, "", true);
    }
}

static void walk_locals(LocWalk *w, Node *n) {
    int i;
    if (!n) {
        return;
    }
    if (n->local) {
        sym_local(w, n->local, n->line);
    }
    if (n->local2) {
        sym_local(w, n->local2, n->line);
    }
    walk_locals(w, n->a);
    walk_locals(w, n->b);
    walk_locals(w, n->c);
    walk_locals(w, n->d);
    for (i = 0; i < n->list.len; i++) {
        walk_locals(w, n->list.items[i]);
    }
    for (i = 0; i < n->list2.len; i++) {
        walk_locals(w, n->list2.items[i]);
    }
}

void lsp_dump_symbols(FILE *f) {
    int i;
    int j;
    int k;
    if (!prog.entry) {
        return;
    }
    fputs("E\t", f);
    sym_field(f, prog.entry->name, true);
    for (i = 0; i < prog.entry->imports.order.len; i++) {
        const char *alias = (const char *)prog.entry->imports.order.items[i];
        Module *m = (Module *)strmap_get(&prog.entry->imports, alias);
        if (m) {
            fputs("I\t", f);
            sym_field(f, alias, false);
            sym_field(f, m->name, true);
        }
    }
    for (i = 0; i < prog.modules.len; i++) {
        Module *m = (Module *)prog.modules.items[i];
        bool entry = m == prog.entry;
        for (j = 0; j < m->order.len; j++) {
            Decl *d = (Decl *)m->order.items[j];
            Node *n = d->node;
            if (!n || !d->name) {
                continue;
            }
            if (!entry && !d->pub) {
                /* a private function of an imported project file: completion
                   offers it with a note, so that `wow` leads to test.wow */
                if (!m->is_std && d->kind == D_FN && !d->recv) {
                    sym_decl(f, m, "x", d->name, fn_signature(d), n, n->line);
                }
                continue;
            }
            switch (d->kind) {
            case D_FN:
            case D_CFN:
                if (d->recv) {
                    sym_decl(f, m, "m", xfmt("%s.%s", d->recv, d->name), fn_signature(d), n, n->line);
                } else {
                    sym_decl(f, m, "f", d->name, fn_signature(d), n, n->line);
                }
                break;
            case D_STRUCT:
                sym_decl(f, m, "s", d->name, xfmt("struct %s", d->name), n, n->line);
                for (k = 0; k < n->list.len; k++) {
                    Node *fl = n->list.items[k];
                    sym_decl(f, m, "d", xfmt("%s.%s", d->name, fl->name),
                             xfmt("%s: %s", fl->name, type_node_str(fl->a)), fl, fl->line);
                }
                break;
            case D_ENUM:
                sym_decl(f, m, "e", d->name, xfmt("enum %s", d->name), n, n->line);
                for (k = 0; k < n->list.len; k++) {
                    Node *v = n->list.items[k];
                    Buf b;
                    int q;
                    buf_init(&b);
                    buf_puts(&b, v->name);
                    if (v->list.len) {
                        buf_putc(&b, '(');
                        for (q = 0; q < v->list.len; q++) {
                            buf_printf(&b, "%s%s: %s", q ? ", " : "", v->list.items[q]->name,
                                       type_node_str(v->list.items[q]->a));
                        }
                        buf_putc(&b, ')');
                    }
                    sym_decl(f, m, "v", xfmt("%s.%s", d->name, v->name), buf_cstr(&b), v, v->line);
                }
                break;
            case D_EXTERN_TYPE:
            case D_CTYPE:
                sym_decl(f, m, "t", d->name, xfmt("type %s", d->name), n, n->line);
                break;
            case D_CONST:
            case D_CCONST:
                sym_decl(f, m, "c", d->name,
                         d->ctype ? xfmt("let %s: %s", d->name, ty_str_of(d->ctype)) : xfmt("let %s", d->name), n,
                         n->line);
                break;
            default:
                break;
            }
        }
    }
    /* locals of the entry file, function by function */
    for (j = 0; j < prog.entry->order.len; j++) {
        Decl *d = (Decl *)prog.entry->order.items[j];
        LocWalk w;
        if (d->kind != D_FN || !d->node) {
            continue;
        }
        memset(&w, 0, sizeof w);
        w.f = f;
        w.first = d->node->line;
        w.last = max_line(d->node);
        for (k = 0; k < d->insts.len && k < 1; k++) {
            FnInst *fi = (FnInst *)d->insts.items[k];
            int q;
            for (q = 0; q < fi->nparams; q++) {
                if (fi->params[q]) {
                    sym_local(&w, fi->params[q], d->node->line);
                }
            }
            walk_locals(&w, fi->node->b);
        }
        if (!d->insts.len) {
            walk_locals(&w, d->node->b);
        }
    }
}

/* ================================================================ symbol tables (server side) */

typedef struct {
    char kind;   /* D kind letter */
    char *mod;
    char *name;  /* f: name, m/d/v: Type.member */
    char *detail;
    int line;
    char *path;
    char *doc;
} Sym;

typedef struct {
    char *name;
    char *type;
    int line;
    int first;
    int last;
    char *kind;
    char *tmod;
    char *tname;
} Loc;

typedef struct {
    char *entry;
    Vec imps; /* char*: alias, module, alias, module, ... */
    Vec syms; /* Sym* */
    Vec locs; /* Loc* */
} Syms;

static char *unescape_field(char *s) {
    char *r = s;
    char *w = s;
    while (*r) {
        if (r[0] == '\\' && r[1] == 'n') {
            *w++ = '\n';
            r += 2;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
    return s;
}

static void parse_records(Syms *st, const char *text) {
    char *copy;
    char *line;
    if (!text) {
        return;
    }
    copy = xstrdup(text);
    line = copy;
    while (*line) {
        char *nl = strchr(line, '\n');
        char *rest;
        char *tag;
        if (nl) {
            *nl = '\0';
        }
        rest = line;
        tag = field(&rest);
        if (str_eq(tag, "E")) {
            st->entry = field(&rest);
        } else if (str_eq(tag, "I")) {
            char *alias = field(&rest);
            vec_push(&st->imps, alias);
            vec_push(&st->imps, field(&rest));
        } else if (str_eq(tag, "D")) {
            Sym *sy = (Sym *)xcalloc(1, sizeof(Sym));
            char *kind;
            sy->mod = field(&rest);
            kind = field(&rest);
            sy->kind = kind[0];
            sy->name = field(&rest);
            sy->detail = field(&rest);
            sy->line = atoi(field(&rest));
            sy->path = field(&rest);
            sy->doc = unescape_field(field(&rest));
            vec_push(&st->syms, sy);
        } else if (str_eq(tag, "L")) {
            Loc *lo = (Loc *)xcalloc(1, sizeof(Loc));
            lo->name = field(&rest);
            lo->type = field(&rest);
            lo->line = atoi(field(&rest));
            lo->first = atoi(field(&rest));
            lo->last = atoi(field(&rest));
            lo->kind = field(&rest);
            lo->tmod = field(&rest);
            lo->tname = field(&rest);
            vec_push(&st->locs, lo);
        }
        if (!nl) {
            break;
        }
        line = nl + 1;
    }
}

static Syms load_syms(Doc *d) {
    Syms st;
    memset(&st, 0, sizeof st);
    st.entry = "main";
    parse_records(&st, d->decls);
    parse_records(&st, d->locals);
    return st;
}

static const char *alias_module(Syms *st, const char *alias) {
    int i;
    for (i = 0; i + 1 < st->imps.len; i += 2) {
        if (str_eq((char *)st->imps.items[i], alias)) {
            return (char *)st->imps.items[i + 1];
        }
    }
    return NULL;
}

/* The local named name visible at line (1-based): declared in the function
   that contains line, at or before it; the latest declaration wins. */
static Loc *find_local(Syms *st, const char *name, int line) {
    Loc *best = NULL;
    int i;
    for (i = 0; i < st->locs.len; i++) {
        Loc *l = (Loc *)st->locs.items[i];
        if (str_eq(l->name, name) && line >= l->first && line <= l->last + 1 && l->line <= line) {
            if (!best || l->line >= best->line) {
                best = l;
            }
        }
    }
    return best;
}

static Sym *find_sym(Syms *st, const char *mod, char kind, const char *name) {
    int i;
    for (i = 0; i < st->syms.len; i++) {
        Sym *sy = (Sym *)st->syms.items[i];
        if ((kind == 0 || sy->kind == kind) && (!mod || str_eq(sy->mod, mod)) && str_eq(sy->name, name)) {
            return sy;
        }
    }
    return NULL;
}

/* A struct, enum or extern type named name: in mod when given, else in the
   entry module first, then anywhere. */
static Sym *find_type(Syms *st, const char *mod, const char *name) {
    Sym *sy;
    int i;
    static const char kinds[] = "set";
    for (i = 0; kinds[i]; i++) {
        sy = find_sym(st, mod ? mod : st->entry, kinds[i], name);
        if (sy) {
            return sy;
        }
    }
    if (mod) {
        return NULL;
    }
    for (i = 0; kinds[i]; i++) {
        sy = find_sym(st, NULL, kinds[i], name);
        if (sy) {
            return sy;
        }
    }
    return NULL;
}

/* What an expression stands for, as far as member completion goes. */
enum { R_NONE, R_MODULE, R_TYPE, R_VALUE };

typedef struct {
    int what;
    const char *mod;   /* R_MODULE: module; R_TYPE / named R_VALUE: module of the type */
    const char *name;  /* type name */
    const char *kind;  /* R_VALUE: list, map, str, opt, res, named, other */
    const char *type;  /* R_VALUE: Taz spelling of the type */
} Res;

/* Type text (from a field or a signature) -> Res for a value of that type. */
static Res value_of_type_text(Syms *st, const char *mod, const char *t) {
    Res r;
    size_t n = strlen(t);
    memset(&r, 0, sizeof r);
    r.what = R_VALUE;
    r.type = t;
    r.kind = "other";
    if (n == 0) {
        r.what = R_NONE;
        return r;
    }
    if (t[n - 1] == '?') {
        r.kind = "opt";
    } else if (t[n - 1] == '!') {
        r.kind = "res";
    } else if (t[0] == '[') {
        r.kind = "list";
    } else if (t[0] == '{') {
        r.kind = "map";
    } else if (str_eq(t, "str")) {
        r.kind = "str";
    } else {
        char *nm = xstrdup(t);
        char *br = strchr(nm, '[');
        char *dot;
        const char *tm = mod;
        Sym *sy;
        if (br) {
            *br = '\0';
        }
        dot = strchr(nm, '.');
        if (dot) {
            *dot = '\0';
            tm = alias_module(st, nm);
            if (!tm) {
                tm = nm;
            }
            nm = dot + 1;
        }
        sy = find_type(st, tm, nm);
        if (!sy) {
            sy = find_type(st, NULL, nm);
        }
        if (sy) {
            r.kind = "named";
            r.mod = sy->mod;
            r.name = sy->name;
        }
    }
    return r;
}

/* Resolve a receiver like p, io, cli.App, self.items or Color. */
static Res resolve(Syms *st, const char *expr, int line) {
    Res r;
    char *copy = xstrdup(expr);
    char *seg = copy;
    char *dot = strchr(seg, '.');
    Loc *l;
    const char *m;
    memset(&r, 0, sizeof r);
    if (dot) {
        *dot = '\0';
    }
    if ((l = find_local(st, seg, line)) != NULL) {
        r.what = R_VALUE;
        r.kind = l->kind;
        r.type = l->type;
        if (str_eq(l->kind, "named")) {
            r.mod = l->tmod;
            r.name = l->tname;
        }
    } else if ((m = alias_module(st, seg)) != NULL) {
        r.what = R_MODULE;
        r.mod = m;
    } else {
        Sym *ty = find_type(st, st->entry, seg);
        if (ty) {
            r.what = R_TYPE;
            r.mod = ty->mod;
            r.name = ty->name;
        } else {
            r.what = R_NONE;
            return r;
        }
    }
    while (dot) {
        seg = dot + 1;
        dot = strchr(seg, '.');
        if (dot) {
            *dot = '\0';
        }
        if (r.what == R_MODULE) {
            Sym *ty = find_type(st, r.mod, seg);
            if (!ty) {
                r.what = R_NONE;
                return r;
            }
            r.what = R_TYPE;
            r.name = ty->name;
        } else if (r.what == R_VALUE && r.name) {
            Sym *fd = find_sym(st, r.mod, 'd', xfmt("%s.%s", r.name, seg));
            const char *colon;
            if (!fd || !(colon = strchr(fd->detail, ':'))) {
                r.what = R_NONE;
                return r;
            }
            r = value_of_type_text(st, fd->mod, colon + 2);
        } else {
            r.what = R_NONE;
            return r;
        }
    }
    return r;
}

/* ---------------------------------------------------------------- completion items */

enum {
    CK_TEXT = 1, CK_METHODK = 2, CK_FUNCTION = 3, CK_FIELD = 5, CK_VARIABLE = 6, CK_MODULE = 9,
    CK_KEYWORD = 14, CK_SNIPPET = 15, CK_FILE = 17, CK_ENUMK = 13, CK_MEMBER = 20, CK_CONSTANT = 21,
    CK_STRUCTK = 22, CK_TYPEPARAM = 25
};

typedef struct {
    Buf b;
    int n;
    Vec labels; /* char*: no duplicates */
} Items;

static void item_raw(Items *it, const char *label, int kind, const char *detail, const char *doc,
                     const char *snippet, const char *sort, const char *extra);

static void item_full(Items *it, const char *label, int kind, const char *detail, const char *doc,
                      const char *snippet, const char *sort) {
    item_raw(it, label, kind, detail, doc, snippet, sort, NULL);
}

static void item_raw(Items *it, const char *label, int kind, const char *detail, const char *doc,
                     const char *snippet, const char *sort, const char *extra) {
    int i;
    for (i = 0; i < it->labels.len; i++) {
        if (str_eq((char *)it->labels.items[i], label)) {
            return;
        }
    }
    vec_push(&it->labels, xstrdup(label));
    buf_puts(&it->b, it->n++ ? ",{\"label\":" : "{\"label\":");
    jquote(&it->b, label);
    buf_printf(&it->b, ",\"kind\":%d", kind);
    if (detail && detail[0]) {
        buf_puts(&it->b, ",\"detail\":");
        jquote(&it->b, detail);
    }
    if (doc && doc[0]) {
        buf_puts(&it->b, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
        jquote(&it->b, doc);
        buf_putc(&it->b, '}');
    }
    if (snippet) {
        buf_puts(&it->b, ",\"insertText\":");
        jquote(&it->b, snippet);
        buf_puts(&it->b, ",\"insertTextFormat\":2");
    }
    if (sort) {
        buf_puts(&it->b, ",\"sortText\":");
        jquote(&it->b, xfmt("%s%s", sort, label));
    }
    if (extra) {
        buf_puts(&it->b, extra);
    }
    buf_putc(&it->b, '}');
}

/* name($0) for a function or method that takes arguments, name() otherwise. */
static char *call_snippet(const char *name, const char *detail) {
    const char *open = strchr(detail, '(');
    bool noargs = open && (open[1] == ')' || str_starts(open + 1, "self)"));
    return noargs ? xfmt("%s()$0", name) : xfmt("%s($1)$0", name);
}

static void item_sym(Items *it, Sym *sy, const char *label, const char *sort) {
    int kind = CK_TEXT;
    char *snip = NULL;
    switch (sy->kind) {
    case 'f': kind = CK_FUNCTION; snip = call_snippet(label, sy->detail); break;
    case 'm': kind = CK_METHODK; snip = call_snippet(label, sy->detail); break;
    case 's': kind = CK_STRUCTK; break;
    case 'e': kind = CK_ENUMK; break;
    case 't': kind = CK_TYPEPARAM; break;
    case 'c': kind = CK_CONSTANT; break;
    case 'd': kind = CK_FIELD; break;
    case 'v': kind = CK_MEMBER; break;
    default: break;
    }
    item_full(it, label, kind, sy->detail, sy->doc, snip, sort);
}

static const char *after_dot(const char *s) {
    const char *d = strrchr(s, '.');
    return d ? d + 1 : s;
}

static void members_of_module(Items *it, Syms *st, const char *mod) {
    int i;
    for (i = 0; i < st->syms.len; i++) {
        Sym *sy = (Sym *)st->syms.items[i];
        if (str_eq(sy->mod, mod) && strchr("fsetc", sy->kind)) {
            item_sym(it, sy, sy->name, NULL);
        }
    }
}

/* Members of a struct or enum: fields and methods of a value; variants and
   functions without self when completing on the type itself. */
static void members_of_type(Items *it, Syms *st, const char *mod, const char *name, bool on_type) {
    char *prefix = xfmt("%s.", name);
    int i;
    for (i = 0; i < st->syms.len; i++) {
        Sym *sy = (Sym *)st->syms.items[i];
        bool self_method;
        if (!str_eq(sy->mod, mod) || !str_starts(sy->name, prefix)) {
            continue;
        }
        self_method = sy->kind == 'm' && strstr(sy->detail, "(self") != NULL;
        if (on_type) {
            if (sy->kind == 'v' || (sy->kind == 'm' && !self_method)) {
                item_sym(it, sy, after_dot(sy->name), sy->kind == 'v' ? "0" : "1");
            }
        } else if (sy->kind == 'd' || self_method) {
            item_sym(it, sy, after_dot(sy->name), sy->kind == 'd' ? "0" : "1");
        }
    }
}

static void builtin_methods(Items *it, const char *kind, const char *type) {
    static const struct {
        const char *kind;
        const char *name;
        const char *detail;
        const char *snip;
    } bm[] = {
        {"list", "push", "push(value)", "push($1)$0"},
        {"list", "pop", "pop() -> T?", "pop()$0"},
        {"list", "insert", "insert(index: int, value)", "insert($1)$0"},
        {"list", "remove", "remove(index: int) -> T", "remove($1)$0"},
        {"list", "clear", "clear()", "clear()$0"},
        {"list", "slice", "slice(from: int, to: int) -> [T]", "slice($1)$0"},
        {"list", "contains", "contains(value) -> bool", "contains($1)$0"},
        {"map", "get", "get(key) -> V?", "get($1)$0"},
        {"map", "has", "has(key) -> bool", "has($1)$0"},
        {"map", "remove", "remove(key) -> bool", "remove($1)$0"},
        {"map", "keys", "keys() -> [K]", "keys()$0"},
        {"map", "values", "values() -> [V]", "values()$0"},
        {"map", "clear", "clear()", "clear()$0"},
        {"str", "slice", "slice(from: int, to: int) -> str", "slice($1)$0"},
        {"opt", "unwrap", "unwrap() -> T  (panics on none)", "unwrap()$0"},
        {"opt", "or", "or(default: T) -> T", "or($1)$0"},
        {"opt", "is_none", "is_none() -> bool", "is_none()$0"},
        {"opt", "is_some", "is_some() -> bool", "is_some()$0"},
        {"res", "unwrap", "unwrap() -> T  (panics on error)", "unwrap()$0"},
        {"res", "or", "or(default: T) -> T", "or($1)$0"},
        {"res", "is_ok", "is_ok() -> bool", "is_ok()$0"},
        {"res", "is_err", "is_err() -> bool", "is_err()$0"},
        {"res", "error", "error() -> str", "error()$0"},
    };
    size_t i;
    for (i = 0; i < sizeof bm / sizeof bm[0]; i++) {
        if (str_eq(bm[i].kind, kind)) {
            item_full(it, bm[i].name, CK_METHODK, xfmt("%s  (on %s)", bm[i].detail, type ? type : kind), NULL,
                      bm[i].snip, NULL);
        }
    }
}

static const char *const keywords[] = {"fn", "let", "if", "else", "while", "for", "in", "break", "continue",
                                       "return", "match", "struct", "enum", "pub", "extern", "type", "unsafe",
                                       "try", "true", "false", "none", "self", NULL};

static const struct {
    const char *name;
    const char *detail;
    const char *doc;
} builtins[] = {
    {"len", "len(x) -> int", "Length of a str (bytes), a list or a map."},
    {"str", "str(x) -> str", "Text of an int, float, bool or enum value."},
    {"int", "int(x) -> int", "float to int (panics when out of range)."},
    {"float", "float(n) -> float", "int to float."},
    {"print", "print(x)", "Prints a value and a newline."},
    {"ok", "ok(value) -> T!", "A successful result."},
    {"err", "err(message: str) -> T!", "A failed result."},
    {"assert", "assert(cond: bool, message: str)", "Panics when cond is false."},
    {"panic", "panic(message: str)", "Stops the program with a message (exit status 101)."},
};

static const char *const std_modules[] = {"chaos", "cli",  "color", "fs",     "http", "io",   "json",
                                          "math",  "os",   "sqlite", "string", "term", "time", NULL};

static void keyword_snippets(Items *it) {
    item_full(it, "for", CK_SNIPPET, "for (x in items) { }", NULL, "for (${1:x} in ${2:items}) {\n\t$0\n}", "~");
    item_full(it, "if", CK_SNIPPET, "if (cond) { }", NULL, "if (${1:cond}) {\n\t$0\n}", "~");
    item_full(it, "while", CK_SNIPPET, "while (cond) { }", NULL, "while (${1:cond}) {\n\t$0\n}", "~");
    item_full(it, "match", CK_SNIPPET, "match (value) { }", NULL, "match (${1:value}) {\n\t${2:_} => $0\n}", "~");
    item_full(it, "fn", CK_SNIPPET, "fn name() { }", NULL, "fn ${1:name}($2) {\n\t$0\n}", "~");
    item_full(it, "struct", CK_SNIPPET, "struct Name { }", NULL, "struct ${1:Name} {\n\t${2:field}: ${3:int}\n}", "~");
    item_full(it, "enum", CK_SNIPPET, "enum Name { }", NULL, "enum ${1:Name} {\n\t${2:first}\n}", "~");
}

static bool is_word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           (unsigned char)c >= 0x80;
}

/* Text of line `line` (0-based) and the byte offset of UTF-16 column col. */
static char *line_text(const char *text, int line, int col, int *bytecol) {
    const char *p = text;
    const char *e;
    int l = 0;
    int units = 0;
    int i;
    while (l < line && *p) {
        if (*p++ == '\n') {
            l++;
        }
    }
    e = strchr(p, '\n');
    if (!e) {
        e = p + strlen(p);
    }
    for (i = 0; p + i < e && units < col; i++) {
        unsigned char c = (unsigned char)p[i];
        if ((c & 0xC0) == 0x80) {
            continue;
        }
        units += c >= 0xF0 ? 2 : 1;
    }
    while (p + i < e && ((unsigned char)p[i] & 0xC0) == 0x80) {
        i++;
    }
    *bytecol = i;
    return xstrndup(p, (size_t)(e - p));
}

/* Inside a string literal (and not inside its {interpolation}) or a // comment. */
static bool in_string_or_comment(const char *s, int upto) {
    bool str = false;
    int depth = 0; /* braces of an interpolation */
    int i;
    for (i = 0; i < upto; i++) {
        char c = s[i];
        if (str) {
            if (depth == 0) {
                if (c == '\\') {
                    i++;
                } else if (c == '"') {
                    str = false;
                } else if (c == '{') {
                    depth = 1;
                }
            } else if (c == '{') {
                depth++;
            } else if (c == '}') {
                depth--;
            }
        } else if (c == '"') {
            str = true;
            depth = 0;
        } else if (c == '/' && s[i + 1] == '/') {
            return true;
        }
    }
    return str && depth == 0;
}

static char *dir_of_path(const char *path) {
    const char *s = strrchr(path, '/');
    const char *b = strrchr(path, '\\');
    if (b > s) {
        s = b;
    }
    return s ? xstrndup(path, (size_t)(s - path)) : xstrdup(".");
}

static void complete_import(Items *it, Doc *d) {
    Vec files;
    char *dir = dir_of_path(d->path);
    size_t dl = strlen(dir);
    int i;
    for (i = 0; std_modules[i]; i++) {
        item_full(it, xfmt("tz/%s", std_modules[i]), CK_MODULE, "standard module", NULL, NULL, "0");
    }
    memset(&files, 0, sizeof files);
    sys_find_files(dir, ".tz", &files);
    for (i = 0; i < files.len && i < 300; i++) {
        char *f = (char *)files.items[i];
        char *rel;
        if (strlen(f) <= dl + 1 || str_eq(f, d->path)) {
            continue;
        }
        rel = xstrdup(f + dl + 1);
        rel[strlen(rel) - 3] = '\0';
        if (str_ends(rel, "_test")) {
            continue;
        }
        item_full(it, xfmt("./%s", rel), CK_FILE, "local module", NULL, NULL, "1");
    }
}

/* Line (0-based) where a new @imp goes: after the last @imp at the top of
   the file, else at the first line. */
static int import_line(const char *text) {
    const char *p = text;
    int l = 0;
    int after = 0;
    while (*p) {
        const char *q = p;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        if (str_starts(q, "@imp")) {
            after = l + 1;
        } else if (*q && *q != '\n' && *q != '\r' && !str_starts(q, "//") && !str_starts(q, "#!")) {
            break;
        }
        p = strchr(p, '\n');
        if (!p) {
            break;
        }
        p++;
        l++;
    }
    return after;
}

/* Files of the project (the folder of the open file and below) that are not
   imported yet: completing one adds its @imp line. */
static void auto_imports(Items *it, Doc *d, Syms *st) {
    Vec files;
    char *dir = dir_of_path(d->path);
    size_t dl = strlen(dir);
    int at = import_line(d->text);
    int i;
    memset(&files, 0, sizeof files);
    sys_find_files(dir, ".tz", &files);
    for (i = 0; i < files.len && i < 300; i++) {
        char *f = (char *)files.items[i];
        char *rel;
        const char *base;
        char *name;
        Buf e;
        if (strlen(f) <= dl + 1 || str_eq(f, d->path)) {
            continue;
        }
        rel = xstrdup(f + dl + 1);
        rel[strlen(rel) - 3] = '\0';
        base = strrchr(rel, '/');
        name = xstrdup(base ? base + 1 : rel);
        if (str_ends(name, "_test") || str_eq(name, "main") || alias_module(st, name)) {
            continue;
        }
        buf_init(&e);
        buf_printf(&e, ",\"additionalTextEdits\":[{\"range\":{\"start\":{\"line\":%d,\"character\":0},"
                       "\"end\":{\"line\":%d,\"character\":0}},\"newText\":",
                   at, at);
        jquote(&e, xfmt("@imp \"./%s\"\n", rel));
        buf_puts(&e, "}]");
        item_raw(it, name, CK_MODULE, xfmt("@imp \"./%s\" (added at the top)", rel), NULL, NULL, "2",
                 buf_cstr(&e));
    }
}

/* Receiver text before the "." at byte i (exclusive): p, cli.App, self.items. */
static char *receiver_before(const char *s, int dot) {
    int k = dot;
    while (k > 0 && (is_word(s[k - 1]) || s[k - 1] == '.')) {
        k--;
    }
    return xstrndup(s + k, (size_t)(dot - k));
}

static char *completion_json(Doc *d, int line, int col) {
    int bc;
    char *s = line_text(d->text, line, col, &bc);
    int start = bc;
    int k = 0;
    Items it;
    Syms st = load_syms(d);
    int i;
    memset(&it, 0, sizeof it);
    buf_init(&it.b);
    while (s[k] == ' ' || s[k] == '\t') {
        k++;
    }
    /* @imp "tz/|" */
    if (s[k] == '@' && (str_starts(s + k, "@imp ") || str_starts(s + k, "@imp\t"))) {
        const char *q = strchr(s + k, '"');
        if (q && q - s < bc && !strchr(q + 1, '"')) {
            complete_import(&it, d);
        } else if (q && q - s < bc && strchr(q + 1, '"') - s >= bc) {
            complete_import(&it, d);
        }
        return xfmt("{\"isIncomplete\":false,\"items\":[%s]}", buf_cstr(&it.b));
    }
    if (in_string_or_comment(s, bc)) {
        return xstrdup("{\"isIncomplete\":false,\"items\":[]}");
    }
    while (start > 0 && is_word(s[start - 1])) {
        start--;
    }
    if (start > 0 && s[start - 1] == '@') {
        item_full(&it, "imp", CK_KEYWORD, "@imp \"tz/io\": import a Taz module", NULL, "imp \"$1\"", NULL);
        item_full(&it, "impc", CK_KEYWORD, "@impc \"header.h\" { ... }: declare C functions", NULL,
                  "impc \"${1:header.h}\" {\n\t$0\n}", NULL);
    } else if (start > 0 && s[start - 1] == '.') {
        char *recv = receiver_before(s, start - 1);
        Res r = resolve(&st, recv, line + 1);
        if (r.what == R_MODULE) {
            members_of_module(&it, &st, r.mod);
        } else if (r.what == R_TYPE) {
            members_of_type(&it, &st, r.mod, r.name, true);
        } else if (r.what == R_VALUE) {
            if (r.name) {
                members_of_type(&it, &st, r.mod, r.name, false);
            } else {
                builtin_methods(&it, r.kind, r.type);
            }
        }
    } else {
        Vec seen;
        memset(&seen, 0, sizeof seen);
        /* locals visible here, latest declaration first */
        for (i = st.locs.len - 1; i >= 0; i--) {
            Loc *l = (Loc *)st.locs.items[i];
            if (line + 1 >= l->first && line + 1 <= l->last + 1 && l->line <= line + 1) {
                item_full(&it, l->name, CK_VARIABLE, l->type, NULL, NULL, "0");
            }
        }
        for (i = 0; i < st.syms.len; i++) {
            Sym *sy = (Sym *)st.syms.items[i];
            if (str_eq(sy->mod, st.entry) && strchr("fsetc", sy->kind)) {
                item_sym(&it, sy, sy->name, "1");
            }
        }
        for (i = 0; i + 1 < st.imps.len; i += 2) {
            item_full(&it, (char *)st.imps.items[i], CK_MODULE, xfmt("module %s", (char *)st.imps.items[i + 1]),
                      NULL, NULL, "2");
        }
        auto_imports(&it, d, &st);
        /* wo -> test.wow(): functions and types of the imported project files */
        for (i = 0; i + 1 < st.imps.len; i += 2) {
            const char *alias = (const char *)st.imps.items[i];
            const char *mod = (const char *)st.imps.items[i + 1];
            int k2;
            for (k2 = 0; k2 < st.syms.len; k2++) {
                Sym *sy = (Sym *)st.syms.items[k2];
                char *label;
                Buf e;
                if (!str_eq(sy->mod, mod) || str_starts(sy->path, "tz/") || !strchr("fsecx", sy->kind)) {
                    continue;
                }
                label = xfmt("%s.%s", alias, sy->name);
                buf_init(&e);
                buf_puts(&e, ",\"filterText\":");
                jquote(&e, sy->name);
                item_raw(&it, label, sy->kind == 'f' || sy->kind == 'x' ? CK_FUNCTION : sy->kind == 's' ? CK_STRUCTK
                                     : sy->kind == 'e' ? CK_ENUMK : CK_CONSTANT,
                         sy->kind == 'x' ? xfmt("%s  (not pub: add pub in %s)", sy->detail, strrchr(sy->path, '/') ? strrchr(sy->path, '/') + 1 : sy->path)
                                         : sy->detail,
                         sy->doc, sy->kind == 'f' || sy->kind == 'x' ? call_snippet(label, sy->detail) : NULL, "2",
                         buf_cstr(&e));
            }
        }
        for (i = 0; i < (int)(sizeof builtins / sizeof builtins[0]); i++) {
            item_full(&it, builtins[i].name, CK_FUNCTION, builtins[i].detail, builtins[i].doc,
                      call_snippet(builtins[i].name, builtins[i].detail), "3");
        }
        keyword_snippets(&it);
        for (i = 0; keywords[i]; i++) {
            item_full(&it, keywords[i], CK_KEYWORD, NULL, NULL, NULL, "4");
        }
        item_full(&it, "int", CK_TYPEPARAM, "64-bit integer", NULL, NULL, "5");
        item_full(&it, "float", CK_TYPEPARAM, "double", NULL, NULL, "5");
        item_full(&it, "bool", CK_TYPEPARAM, NULL, NULL, NULL, "5");
        item_full(&it, "str", CK_TYPEPARAM, "UTF-8 string", NULL, NULL, "5");
        item_full(&it, "void", CK_TYPEPARAM, NULL, NULL, NULL, "5");
        /* words of the buffer the checker has not seen yet (the line being typed) */
        {
            const char *p = d->text;
            while (*p) {
                const char *w = p;
                while (*p && is_word(*p)) {
                    p++;
                }
                if (p - w >= 3 && !(w[0] >= '0' && w[0] <= '9') && w != s + start) {
                    char *word = xstrndup(w, (size_t)(p - w));
                    char *typed = xstrndup(s + start, (size_t)(bc - start));
                    if (!str_eq(word, typed)) {
                        item_full(&it, word, CK_TEXT, NULL, NULL, NULL, "9");
                    }
                }
                if (*p) {
                    p++;
                }
            }
        }
    }
    return xfmt("{\"isIncomplete\":false,\"items\":[%s]}", buf_cstr(&it.b));
}

/* ---------------------------------------------------------------- hover, definition, signature */

/* The word under the cursor and the receiver before it (or NULL). */
static char *word_at(const char *s, int bc, char **recv, int *wstart) {
    int a = bc;
    int b = bc;
    while (a > 0 && is_word(s[a - 1])) {
        a--;
    }
    while (s[b] && is_word(s[b])) {
        b++;
    }
    *recv = NULL;
    *wstart = a;
    if (a == b) {
        return NULL;
    }
    if (a > 0 && s[a - 1] == '.') {
        *recv = receiver_before(s, a - 1);
    }
    return xstrndup(s + a, (size_t)(b - a));
}

typedef struct {
    Sym *sym;
    Loc *loc;
    const char *text; /* markdown when neither */
} Target;

static Target lookup_target(Syms *st, const char *word, const char *recv, int line) {
    Target t;
    int i;
    memset(&t, 0, sizeof t);
    if (recv) {
        Res r = resolve(st, recv, line);
        if (r.what == R_MODULE) {
            static const char kinds[] = "fsetc";
            for (i = 0; kinds[i] && !t.sym; i++) {
                t.sym = find_sym(st, r.mod, kinds[i], word);
            }
        } else if ((r.what == R_TYPE || r.what == R_VALUE) && r.name) {
            char *full = xfmt("%s.%s", r.name, word);
            if (!(t.sym = find_sym(st, r.mod, 'd', full)) && !(t.sym = find_sym(st, r.mod, 'm', full))) {
                t.sym = find_sym(st, r.mod, 'v', full);
            }
        }
        return t;
    }
    if ((t.loc = find_local(st, word, line)) != NULL) {
        return t;
    }
    {
        static const char kinds[] = "fsetc";
        for (i = 0; kinds[i] && !t.sym; i++) {
            t.sym = find_sym(st, st->entry, kinds[i], word);
        }
        if (t.sym) {
            return t;
        }
    }
    if (alias_module(st, word)) {
        t.text = xfmt("module `%s`", alias_module(st, word));
        return t;
    }
    for (i = 0; i < (int)(sizeof builtins / sizeof builtins[0]); i++) {
        if (str_eq(builtins[i].name, word)) {
            t.text = xfmt("```taz\n%s\n```\n\n%s", builtins[i].detail, builtins[i].doc);
        }
    }
    return t;
}

static char *hover_json(Doc *d, int line, int col) {
    int bc;
    int ws;
    char *s = line_text(d->text, line, col, &bc);
    char *recv;
    char *word = word_at(s, bc, &recv, &ws);
    Syms st = load_syms(d);
    Target t;
    Buf b;
    char *md;
    if (!word || in_string_or_comment(s, ws)) {
        return xstrdup("null");
    }
    t = lookup_target(&st, word, recv, line + 1);
    if (t.loc) {
        md = xfmt("```taz\n%s: %s\n```", t.loc->name, t.loc->type);
    } else if (t.sym) {
        md = t.sym->doc[0] ? xfmt("```taz\n%s\n```\n\n%s", t.sym->detail, t.sym->doc)
                           : xfmt("```taz\n%s\n```", t.sym->detail);
        if (!str_eq(t.sym->mod, st.entry)) {
            md = xfmt("%s\n\n*module %s*", md, t.sym->mod);
        }
    } else if (t.text) {
        md = (char *)t.text;
    } else {
        return xstrdup("null");
    }
    buf_init(&b);
    buf_puts(&b, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
    jquote(&b, md);
    buf_puts(&b, "}}");
    return buf_take(&b);
}

static char *path_to_uri(const char *path) {
    Buf b;
    const char *p;
    buf_init(&b);
    buf_puts(&b, path[0] == '/' ? "file://" : "file:///");
    for (p = path; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (is_word((char)c) && c < 0x80) {
            buf_putc(&b, (char)c);
        } else if (strchr("/-._~:", (char)c)) {
            buf_putc(&b, c == '\\' ? '/' : (char)c);
        } else if (c == '\\') {
            buf_putc(&b, '/');
        } else {
            buf_printf(&b, "%%%02X", c);
        }
    }
    return buf_take(&b);
}

static char *definition_json(Doc *d, int line, int col) {
    int bc;
    int ws;
    char *s = line_text(d->text, line, col, &bc);
    char *recv;
    char *word = word_at(s, bc, &recv, &ws);
    Syms st = load_syms(d);
    Target t;
    const char *path;
    int at;
    if (!word) {
        return xstrdup("null");
    }
    t = lookup_target(&st, word, recv, line + 1);
    if (t.loc) {
        path = d->path;
        at = t.loc->line;
    } else if (t.sym && t.sym->line > 0) {
        path = str_eq(t.sym->mod, st.entry) ? d->path : t.sym->path;
        at = t.sym->line;
    } else {
        return xstrdup("null");
    }
    if (path != d->path && !sys_exists(path)) {
        return xstrdup("null");
    }
    if (path == d->path) {
        return xfmt("{\"uri\":%s,\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,"
                    "\"character\":0}}}",
                    jquote_s(d->uri), at - 1, at - 1);
    }
    return xfmt("{\"uri\":%s,\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":0}}}",
                (jquote_s(path_to_uri(path))), at - 1, at - 1);
}

/* Signature help: the call whose parentheses contain the cursor. */
static char *signature_json(Doc *d, int line, int col) {
    int bc;
    char *s = line_text(d->text, line, col, &bc);
    int depth = 0;
    int commas = 0;
    int i;
    Syms st = load_syms(d);
    for (i = bc - 1; i >= 0; i--) {
        char c = s[i];
        if (c == ')' || c == ']') {
            depth++;
        } else if ((c == '(' || c == '[') && depth > 0) {
            depth--;
        } else if (c == ',' && depth == 0) {
            commas++;
        } else if (c == '(' && depth == 0) {
            int e = i;
            int a = i;
            char *recv = NULL;
            char *name;
            Target t;
            Buf b;
            char *label;
            const char *open;
            int p;
            int nparams = 0;
            while (a > 0 && is_word(s[a - 1])) {
                a--;
            }
            if (a == e) {
                return xstrdup("null");
            }
            name = xstrndup(s + a, (size_t)(e - a));
            if (a > 0 && s[a - 1] == '.') {
                recv = receiver_before(s, a - 1);
            }
            t = lookup_target(&st, name, recv, line + 1);
            if (!t.sym || (t.sym->kind != 'f' && t.sym->kind != 'm')) {
                return xstrdup("null");
            }
            label = t.sym->detail;
            buf_init(&b);
            buf_puts(&b, "{\"signatures\":[{\"label\":");
            jquote(&b, label);
            if (t.sym->doc[0]) {
                buf_puts(&b, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
                jquote(&b, t.sym->doc);
                buf_putc(&b, '}');
            }
            buf_puts(&b, ",\"parameters\":[");
            open = strchr(label, '(');
            if (open && open[1] != ')') {
                const char *q = open + 1;
                int lvl = 0;
                const char *ps = q;
                if (str_starts(q, "self, ")) {
                    q += 6;
                    ps = q;
                } else if (str_starts(q, "self)")) {
                    q = "";
                }
                for (p = 0; *q; q++) {
                    if (*q == '[' || *q == '{' || *q == '(') {
                        lvl++;
                    } else if ((*q == ']' || *q == '}') && lvl > 0) {
                        lvl--;
                    } else if ((*q == ',' && lvl == 0) || (*q == ')' && lvl == 0)) {
                        buf_printf(&b, "%s{\"label\":[%d,%d]}", nparams ? "," : "",
                                   utf16_len(label, (int)(ps - label)), utf16_len(label, (int)(q - label)));
                        nparams++;
                        if (*q == ')') {
                            break;
                        }
                        ps = q + 2;
                    } else if (*q == ')') {
                        lvl--;
                    }
                }
                (void)p;
            }
            buf_printf(&b, "]}],\"activeSignature\":0,\"activeParameter\":%d}", commas);
            return buf_take(&b);
        }
    }
    return xstrdup("null");
}

/* ================================================================ server */

int lsp_main(const char *self) {
    bool shutdown = false;
    taz_self = self;
    work_dir = getenv("TAZ_CACHE_DIR") && getenv("TAZ_CACHE_DIR")[0] ? xfmt("%s/lsp", getenv("TAZ_CACHE_DIR"))
                                                                       : xfmt("%s/lsp", sys_default_cache_dir());
    sys_mkdirs(work_dir);
    sys_binary_stdin();
    for (;;) {
        size_t len = 0;
        char *body = read_message(&len);
        JParser jp;
        JVal *msg;
        JVal *id;
        JVal *params;
        const char *method;
        if (!body) {
            return shutdown ? 0 : 1;
        }
        jp.p = body;
        jp.end = body + len;
        jp.ok = true;
        msg = jvalue(&jp, 0);
        if (!jp.ok) {
            send_json("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"parse error\"}}");
            continue;
        }
        id = jget(msg, "id");
        params = jget(msg, "params");
        method = jstr(jget(msg, "method"));
        if (!method) {
            continue; /* a response to us: we send no requests */
        }
        if (str_eq(method, "initialize")) {
            respond(id, "{\"capabilities\":{\"textDocumentSync\":{\"openClose\":true,\"change\":1,"
                        "\"save\":{\"includeText\":false}},"
                        "\"completionProvider\":{\"triggerCharacters\":[\".\",\"\\\"\",\"/\",\"@\"]},"
                        "\"hoverProvider\":true,\"definitionProvider\":true,"
                        "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]}},"
                        "\"serverInfo\":{\"name\":\"taz\",\"version\":\"" TAZ_VERSION "\"}}");
        } else if (str_eq(method, "shutdown")) {
            shutdown = true;
            respond(id, "null");
        } else if (str_eq(method, "exit")) {
            return shutdown ? 0 : 1;
        } else if (str_eq(method, "textDocument/didOpen")) {
            JVal *td = jget(params, "textDocument");
            const char *uri = jstr(jget(td, "uri"));
            const char *text = jstr(jget(td, "text"));
            if (uri && text) {
                Doc *d = find_doc(uri);
                if (!d) {
                    d = (Doc *)xcalloc(1, sizeof(Doc));
                    d->uri = xstrdup(uri);
                    d->path = uri_to_path(uri);
                    vec_push(&docs, d);
                }
                d->text = xstrdup(text);
                check_doc(d);
            }
        } else if (str_eq(method, "textDocument/didChange")) {
            const char *uri = jstr(jget(jget(params, "textDocument"), "uri"));
            JVal *changes = jget(params, "contentChanges");
            Doc *d = uri ? find_doc(uri) : NULL;
            if (d && changes && changes->kind == J_ARR && changes->items.len > 0) {
                /* full synchronization: the last change holds the whole text */
                const char *text = jstr(jget((JVal *)changes->items.items[changes->items.len - 1], "text"));
                if (text) {
                    d->text = xstrdup(text);
                    check_doc(d);
                }
            }
        } else if (str_eq(method, "textDocument/didSave")) {
            const char *uri = jstr(jget(jget(params, "textDocument"), "uri"));
            Doc *d = uri ? find_doc(uri) : NULL;
            int i;
            if (d) {
                /* another file may import this one: recheck every open document */
                for (i = 0; i < docs.len; i++) {
                    check_doc((Doc *)docs.items[i]);
                }
            }
        } else if (str_eq(method, "textDocument/didClose")) {
            const char *uri = jstr(jget(jget(params, "textDocument"), "uri"));
            Doc *d = uri ? find_doc(uri) : NULL;
            if (d) {
                publish(d, "");
                d->uri = "";
            }
        } else if (str_eq(method, "textDocument/completion") || str_eq(method, "textDocument/hover") ||
                   str_eq(method, "textDocument/definition") || str_eq(method, "textDocument/signatureHelp")) {
            const char *uri = jstr(jget(jget(params, "textDocument"), "uri"));
            JVal *pos = jget(params, "position");
            JVal *pl = jget(pos, "line");
            JVal *pc = jget(pos, "character");
            Doc *d = uri ? find_doc(uri) : NULL;
            if (!d || !pl || !pc || pl->kind != J_NUM || pc->kind != J_NUM) {
                respond(id, "null");
            } else if (method[13] == 'c') {
                respond(id, completion_json(d, (int)pl->n, (int)pc->n));
            } else if (method[13] == 'h') {
                respond(id, hover_json(d, (int)pl->n, (int)pc->n));
            } else if (method[13] == 'd') {
                respond(id, definition_json(d, (int)pl->n, (int)pc->n));
            } else {
                respond(id, signature_json(d, (int)pl->n, (int)pc->n));
            }
        } else if (id) {
            respond_error(id, -32601, xfmt("method not supported: %s", method));
        }
    }
}
