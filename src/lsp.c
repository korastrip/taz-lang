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

static void check_doc(Doc *d) {
    char *in = xfmt("%s/buffer-%ld.tz", work_dir, sys_pid());
    char *out = xfmt("%s/diagnostics-%ld.txt", work_dir, sys_pid());
    char *argv[8];
    char *diags;
    int rc;
    if (!write_file(in, d->text, strlen(d->text))) {
        return;
    }
    remove(out);
    argv[0] = (char *)taz_self;
    argv[1] = "check";
    argv[2] = "--diagnostics";
    argv[3] = out;
    argv[4] = "--text";
    argv[5] = in;
    argv[6] = d->path;
    argv[7] = NULL;
    rc = sys_run(argv);
    diags = read_file(out, NULL);
    if (!diags && rc != 0 && rc != 1) {
        diags = xfmt("\t0\t0\t0\ttaz check stopped unexpectedly (exit status %d); this is a bug in taz\t\n", rc);
    }
    publish(d, diags);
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
                        "\"save\":{\"includeText\":false}}},"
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
        } else if (id) {
            respond_error(id, -32601, xfmt("method not supported: %s", method));
        }
    }
}
