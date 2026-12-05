/* Module loader, name resolution and type checker.

   Produces a fully typed AST: every expression node gets its Type, every
   identifier its resolution, every call its target (FnInst, builtin, enum
   variant). Implicit conversions are made explicit with N_COERCE nodes.
   Generic functions and types are monomorphized here: each (decl, type
   arguments) pair gets its own FnInst with a cloned, separately checked body. */
#include "taz.h"

Program prog;

/* ---------------------------------------------------------------- utils */

static void err_at(Node *n, const char *hint, const char *fmt, ...) {
    va_list ap;
    char *msg;
    va_start(ap, fmt);
    msg = xvfmt(fmt, ap);
    va_end(ap);
    if (!n) {
        diag_plain("%s", msg);
        return;
    }
    diag_error(n->file, n->line, n->col, n->len, hint, "%s", msg);
}

static const char *tn(Type *t) {
    return ty_str_of(t);
}

static bool is_ident_name(const char *s) {
    size_t i;
    if (!s[0] || !((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z') || s[0] == '_')) {
        return false;
    }
    for (i = 1; s[i]; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

static bool is_builtin_type_name(const char *s) {
    static const char *const names[] = {"int", "float", "bool", "str", "void", "range", "ptr", NULL};
    int i;
    for (i = 0; names[i]; i++) {
        if (str_eq(names[i], s)) {
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------- loading */

static StrMap modules_by_key;
static Vec loading; /* Module* currently being loaded, outermost first */

static void report_cycle(Node *imp, Module *m) {
    Buf b;
    int i;
    int start = 0;
    buf_init(&b);
    for (i = 0; i < loading.len; i++) {
        if (loading.items[i] == m) {
            start = i;
        }
    }
    for (i = start; i < loading.len; i++) {
        buf_printf(&b, "%s -> ", ((Module *)loading.items[i])->file->path);
    }
    buf_puts(&b, m->file->path);
    err_at(imp, "break the cycle by moving shared code into a third module", "circular import: %s", buf_take(&b));
}

static char *dir_of(const char *path) {
    const char *slash = strrchr(path, '/');
#ifdef _WIN32
    const char *bs = strrchr(path, '\\');
    if (bs && (!slash || bs > slash)) {
        slash = bs;
    }
#endif
    if (!slash) {
        return xstrdup(".");
    }
    if (slash == path) {
        return xstrdup("/");
    }
    return xstrndup(path, (size_t)(slash - path));
}

static char *base_noext(const char *path) {
    const char *s = strrchr(path, '/');
    const char *b = s ? s + 1 : path;
    size_t n = strlen(b);
#ifdef _WIN32
    {
        const char *bs = strrchr(b, '\\');
        if (bs) {
            b = bs + 1;
            n = strlen(b);
        }
    }
#endif
    if (n > 3 && str_ends(b, ".tz")) {
        n -= 3;
    }
    return xstrndup(b, n);
}

/* Normalize "a/./b/../c" -> "a/c" (purely lexical). */
static char *norm_path(const char *p) {
    Vec parts;
    Buf b;
    const char *s = p;
    bool abs = p[0] == '/';
    int i;
    memset(&parts, 0, sizeof parts);
    while (*s) {
        const char *e = s;
        char *seg;
        while (*e && *e != '/') {
            e++;
        }
        seg = xstrndup(s, (size_t)(e - s));
        if (seg[0] == '\0' || str_eq(seg, ".")) {
            /* skip */
        } else if (str_eq(seg, "..") && parts.len > 0 && !str_eq((char *)vec_last(&parts), "..")) {
            vec_pop(&parts);
        } else {
            vec_push(&parts, seg);
        }
        s = *e ? e + 1 : e;
    }
    buf_init(&b);
    if (abs) {
        buf_putc(&b, '/');
    }
    for (i = 0; i < parts.len; i++) {
        if (i) {
            buf_putc(&b, '/');
        }
        buf_puts(&b, (char *)parts.items[i]);
    }
    if (b.len == 0) {
        buf_putc(&b, '.');
    }
    return buf_take(&b);
}

static Decl *new_decl(DeclKind k, const char *name, Module *m, Node *n) {
    Decl *d = (Decl *)xcalloc(1, sizeof(Decl));
    d->kind = k;
    d->name = xstrdup(name);
    d->mod = m;
    d->node = n;
    return d;
}

static void make_tparams(Decl *d, NodeList *l) {
    int i;
    if (l->len == 0) {
        return;
    }
    d->ntparams = l->len;
    d->tparams = (Decl **)xmalloc((size_t)l->len * sizeof(Decl *));
    for (i = 0; i < l->len; i++) {
        d->tparams[i] = new_decl(D_TPARAM, l->items[i]->name, d->mod, l->items[i]);
    }
}

static void add_decl(Module *m, Decl *d, Node *at) {
    Decl *old = (Decl *)strmap_get(&m->decls, d->name);
    if (old) {
        err_at(at, NULL, "'%s' is already defined in this module (line %d)", d->name,
               old->node ? old->node->line : 0);
        return;
    }
    if (is_builtin_type_name(d->name) && d->kind != D_FN) {
        err_at(at, NULL, "'%s' is a builtin type name and cannot be redefined", d->name);
        return;
    }
    strmap_set(&m->decls, d->name, d);
    vec_push(&m->order, d);
}

static Module *load_source(const char *key, const char *display, char *text, size_t len,
                           const char *dir, const char *name, bool is_std);

static Module *import_module(Module *from, Node *imp) {
    const char *path = imp->sval;
    char *key;
    char *name;
    Module *m;
    if (str_starts(path, "tz/")) {
        size_t len = 0;
        const char *src;
        char *text;
        name = xstrdup(path + 3);
        key = xstrdup(path);
        m = (Module *)strmap_get(&modules_by_key, key);
        if (m) {
            if (m->state == 1) {
                report_cycle(imp, m);
                return NULL;
            }
            return m;
        }
        if (!is_ident_name(name)) {
            err_at(imp, NULL, "invalid standard module name '%s'", path);
            return NULL;
        }
        src = std_lib_source(name, &len);
        if (!src) {
            err_at(imp, "the standard modules are io, fs, string, math, os, time, json, sqlite, chaos, color, cli, http, term",
                   "unknown standard module '%s'", path);
            return NULL;
        }
        text = xstrndup(src, len);
        return load_source(key, xfmt("tz/%s.tz", name), text, len, ".", name, true);
    }
    if (str_starts(path, "./") || str_starts(path, "../") || path[0] == '/') {
        char *file;
        char *text;
        size_t len = 0;
        if (path[0] == '/') {
            file = xstrdup(path);
        } else {
            file = xfmt("%s/%s", from->dir, path);
        }
        if (!str_ends(file, ".tz")) {
            file = xfmt("%s.tz", file);
        }
        key = norm_path(file);
        name = base_noext(key);
        m = (Module *)strmap_get(&modules_by_key, key);
        if (m) {
            if (m->state == 1) {
                report_cycle(imp, m);
                return NULL;
            }
            return m;
        }
        if (!is_ident_name(name)) {
            err_at(imp, "module file names must be valid identifiers", "invalid module name '%s'", name);
            return NULL;
        }
        text = read_file(key, &len);
        if (!text) {
            err_at(imp, NULL, "cannot read module '%s' (looked for %s)", path, key);
            return NULL;
        }
        {
            char *disp = key;
            if (str_starts(disp, "./")) {
                disp += 2;
            }
            return load_source(key, disp, text, len, dir_of(key), name, false);
        }
    }
    err_at(imp, "use \"tz/name\" for standard modules or \"./file\" for local files",
           "invalid import path '%s'", path);
    return NULL;
}

static void collect_decls(Module *m) {
    int i;
    int j;
    for (i = 0; i < m->root->list.len; i++) {
        Node *n = m->root->list.items[i];
        Decl *d;
        switch (n->kind) {
        case N_FN:
            if (!n->name) {
                break;
            }
            if (n->name2) {
                d = new_decl(D_FN, n->name, m, n);
                d->recv = n->name2;
            } else {
                d = new_decl(D_FN, n->name, m, n);
                add_decl(m, d, n);
            }
            d->pub = n->pub;
            d->is_extern = n->ext;
            d->has_self = n->flag;
            make_tparams(d, &n->list2);
            n->decl = d;
            if (d->recv) {
                vec_push(&m->order, d);
            }
            if (n->ext && n->list2.len) {
                err_at(n, "write generic functions in Taz", "extern functions cannot be generic");
            }
            break;
        case N_STRUCT:
        case N_ENUM:
            if (!n->name) {
                break;
            }
            d = new_decl(n->kind == N_STRUCT ? D_STRUCT : D_ENUM, n->name, m, n);
            d->pub = n->pub;
            make_tparams(d, &n->list2);
            n->decl = d;
            add_decl(m, d, n);
            break;
        case N_EXTERN_TYPE:
            if (!n->name) {
                break;
            }
            d = new_decl(D_EXTERN_TYPE, n->name, m, n);
            d->pub = n->pub;
            n->decl = d;
            add_decl(m, d, n);
            break;
        case N_CONST:
            if (!n->name) {
                break;
            }
            d = new_decl(D_CONST, n->name, m, n);
            d->pub = n->pub;
            n->decl = d;
            add_decl(m, d, n);
            break;
        case N_IMPC:
            if (n->sval) {
                vec_push(&m->impc, n->sval);
            }
            for (j = 0; j < n->list.len; j++) {
                Node *c = n->list.items[j];
                if (!c->name) {
                    continue;
                }
                if (c->kind == N_FN) {
                    if (c->name2) {
                        err_at(c, NULL, "C functions cannot be methods");
                        continue;
                    }
                    d = new_decl(D_CFN, c->name, m, c);
                    d->csym = c->name;
                } else if (c->kind == N_EXTERN_TYPE) {
                    d = new_decl(D_CTYPE, c->name, m, c);
                } else {
                    d = new_decl(D_CCONST, c->name, m, c);
                }
                d->pub = true;
                c->decl = d;
                add_decl(m, d, c);
            }
            break;
        default:
            break;
        }
    }
    /* attach methods */
    for (i = 0; i < m->order.len; i++) {
        Decl *d = (Decl *)m->order.items[i];
        Decl *td;
        if (d->kind != D_FN || !d->recv) {
            continue;
        }
        td = (Decl *)strmap_get(&m->decls, d->recv);
        if (!td || (td->kind != D_STRUCT && td->kind != D_ENUM && td->kind != D_EXTERN_TYPE)) {
            err_at(d->node, "methods are declared on a struct, enum or extern type of the same module",
                   "unknown type '%s' for method '%s'", d->recv, d->name);
            continue;
        }
        if (strmap_get(&td->methods, d->name)) {
            err_at(d->node, NULL, "method '%s.%s' is already defined", d->recv, d->name);
            continue;
        }
        if (td->kind == D_STRUCT) {
            int k;
            for (k = 0; k < td->node->list.len; k++) {
                if (td->node->list.items[k]->name && str_eq(td->node->list.items[k]->name, d->name)) {
                    err_at(d->node, NULL, "'%s' is both a field and a method of '%s'", d->name, d->recv);
                }
            }
        }
        d->recv_decl = td;
        /* methods of generic types share the type's parameters */
        if (td->ntparams) {
            int own = d->ntparams;
            Decl **all = (Decl **)xmalloc((size_t)(td->ntparams + own) * sizeof(Decl *));
            memcpy(all, td->tparams, (size_t)td->ntparams * sizeof(Decl *));
            if (own) {
                memcpy(all + td->ntparams, d->tparams, (size_t)own * sizeof(Decl *));
            }
            d->tparams = all;
            d->ntparams = td->ntparams + own;
        }
        strmap_set(&td->methods, d->name, d);
    }
}

static Module *load_source(const char *key, const char *display, char *text, size_t len,
                           const char *dir, const char *name, bool is_std) {
    Module *m = (Module *)xcalloc(1, sizeof(Module));
    int i;
    m->key = xstrdup(key);
    m->name = xstrdup(name);
    m->dir = xstrdup(dir);
    m->is_std = is_std;
    m->file = src_new(display, text, len);
    m->state = 1;
    vec_push(&loading, m);
    m->has_runtime_h = runtime_has_file(xfmt("tz_%s.h", name));
    strmap_set(&modules_by_key, m->key, m);
    m->root = parse_file(m->file);
    for (i = 0; i < m->root->list.len; i++) {
        Node *n = m->root->list.items[i];
        Module *dep;
        if (n->kind != N_IMP || !n->sval) {
            continue;
        }
        dep = import_module(m, n);
        if (!dep) {
            continue;
        }
        n->mod = dep;
        if (strmap_get(&m->imports, dep->name)) {
            Module *other = (Module *)strmap_get(&m->imports, dep->name);
            if (other != dep) {
                err_at(n, NULL, "another imported module is already named '%s'", dep->name);
            }
            continue;
        }
        strmap_set(&m->imports, dep->name, dep);
    }
    collect_decls(m);
    vec_pop(&loading);
    m->state = 2;
    m->index = prog.modules.len;
    vec_push(&prog.modules, m);
    return m;
}

bool load_program(const char *path) {
    size_t len = 0;
    char *text = read_file(path, &len);
    if (!text) {
        fprintf(stderr, "taz: error: cannot read '%s'\n", path);
        return false;
    }
    return load_program_text(path, text, len);
}

bool load_program_text(const char *path, char *text, size_t len) {
    int i;
    int j;
    types_init();
    prog.entry = load_source(norm_path(path), path, text, len, dir_of(path), "main", false);
    prog.entry->is_entry = true;
    /* module names become C symbol prefixes: they must be unique */
    for (i = 0; i < prog.modules.len; i++) {
        for (j = i + 1; j < prog.modules.len; j++) {
            Module *a = (Module *)prog.modules.items[i];
            Module *b = (Module *)prog.modules.items[j];
            if (str_eq(a->name, b->name)) {
                diag_plain("two modules are named '%s' (%s and %s); rename one of the files", a->name,
                           a->key, b->key);
            }
        }
    }
    return diag_errors == 0;
}

/* ---------------------------------------------------------------- type resolution */

typedef struct {
    Module *mod;
    Decl **tps;
    Type **targs; /* NULL: map type params to TY_PARAM */
    int ntp;
    bool in_impc;
} TCtx;

static Type *resolve_type(TCtx *c, Node *n);

static Type *cscalar_named(const char *s) {
    static const struct {
        const char *name;
        const char *ctext;
        bool f;
    } cs[] = {{"c_char", "char", false},     {"c_schar", "signed char", false},
              {"c_uchar", "unsigned char", false}, {"c_short", "short", false},
              {"c_ushort", "unsigned short", false}, {"c_int", "int", false},
              {"c_uint", "unsigned int", false}, {"c_long", "long", false},
              {"c_ulong", "unsigned long", false}, {"c_longlong", "long long", false},
              {"c_ulonglong", "unsigned long long", false}, {"c_size", "size_t", false},
              {"c_int8", "int8_t", false},    {"c_uint8", "uint8_t", false},
              {"c_int16", "int16_t", false},  {"c_uint16", "uint16_t", false},
              {"c_int32", "int32_t", false},  {"c_uint32", "uint32_t", false},
              {"c_int64", "int64_t", false},  {"c_uint64", "uint64_t", false},
              {"c_float", "float", true},     {"c_double", "double", true},
              {NULL, NULL, false}};
    int i;
    for (i = 0; cs[i].name; i++) {
        if (str_eq(cs[i].name, s)) {
            return ty_cscalar(cs[i].name, cs[i].ctext, cs[i].f);
        }
    }
    return NULL;
}

/* "unknown name" hint when an imported module declares the name: members of
   another file are written module.name, and must be pub there. */
static char *import_hint(Module *m, const char *name) {
    int i;
    for (i = 0; i < m->imports.order.len; i++) {
        const char *alias = (const char *)m->imports.order.items[i];
        Module *dep = (Module *)strmap_get(&m->imports, alias);
        Decl *d = dep ? (Decl *)strmap_get(&dep->decls, name) : NULL;
        if (!d || d->recv) {
            continue;
        }
        if (d->pub) {
            return xfmt("'%s' is declared in module '%s': write %s.%s%s", name, alias, alias, name,
                        d->kind == D_FN || d->kind == D_CFN ? "()" : "");
        }
        if (dep->is_std) {
            continue;
        }
        {
            const char *path = dep->file ? dep->file->path : alias;
            const char *slash = strrchr(path, '/');
            const char *bslash = strrchr(path, '\\');
            if (bslash > slash) {
                slash = bslash;
            }
            return xfmt("'%s' is declared in %s but is not pub: mark it 'pub fn %s' there, then write %s.%s%s", name,
                        slash ? slash + 1 : path, name, alias, name, d->kind == D_FN || d->kind == D_CFN ? "()" : "");
        }
    }
    return NULL;
}

static Decl *lookup_type_decl(Module *m, Node *n, const char *qual, const char *name, bool report) {
    Decl *d;
    if (qual) {
        Module *im = (Module *)strmap_get(&m->imports, qual);
        if (!im) {
            if (report) {
                err_at(n, NULL, "unknown module '%s'", qual);
            }
            return NULL;
        }
        d = (Decl *)strmap_get(&im->decls, name);
        if (!d || (d->kind != D_STRUCT && d->kind != D_ENUM && d->kind != D_EXTERN_TYPE &&
                   d->kind != D_CTYPE)) {
            if (report) {
                err_at(n, NULL, "module '%s' has no type '%s'", qual, name);
            }
            return NULL;
        }
        if (!d->pub) {
            if (report) {
                err_at(n, "mark it 'pub' to export it", "type '%s' of module '%s' is not public", name, qual);
            }
            return NULL;
        }
        return d;
    }
    d = (Decl *)strmap_get(&m->decls, name);
    if (d && (d->kind == D_STRUCT || d->kind == D_ENUM || d->kind == D_EXTERN_TYPE || d->kind == D_CTYPE)) {
        return d;
    }
    return NULL;
}

static Type *resolve_type(TCtx *c, Node *n) {
    int i;
    switch (n->kind) {
    case N_TLIST: {
        Type *e = resolve_type(c, n->a);
        if (e == ty_void) {
            err_at(n->a, NULL, "a list cannot hold void");
            return ty_error;
        }
        return ty_list(e);
    }
    case N_TMAP: {
        Type *k = resolve_type(c, n->a);
        Type *v = resolve_type(c, n->b);
        if (k != ty_error && k != ty_int && k != ty_str && k != ty_bool && k->kind != TY_PARAM) {
            err_at(n->a, "map keys are int, str or bool", "%s cannot be a map key", tn(k));
            return ty_error;
        }
        if (v == ty_void) {
            err_at(n->b, NULL, "a map cannot hold void");
            return ty_error;
        }
        return ty_map(k, v);
    }
    case N_TOPT: {
        Type *e = resolve_type(c, n->a);
        if (e->kind == TY_OPT) {
            err_at(n, NULL, "an optional of an optional is not allowed");
            return ty_error;
        }
        if (e == ty_void) {
            err_at(n, NULL, "void? is not a type");
            return ty_error;
        }
        return ty_opt(e);
    }
    case N_TRES: {
        Type *e = resolve_type(c, n->a);
        if (e->kind == TY_RES) {
            err_at(n, NULL, "a result of a result is not allowed");
            return ty_error;
        }
        return ty_res(e);
    }
    case N_TNAME:
        break;
    default:
        err_at(n, NULL, "expected a type");
        return ty_error;
    }
    if (!n->name2) {
        const char *s = n->name;
        for (i = 0; i < c->ntp; i++) {
            if (str_eq(c->tps[i]->name, s)) {
                if (n->list.len) {
                    err_at(n, NULL, "type parameter '%s' takes no arguments", s);
                }
                return c->targs ? c->targs[i] : ty_param(c->tps[i]);
            }
        }
        if (str_eq(s, "int")) return ty_int;
        if (str_eq(s, "float")) return ty_float;
        if (str_eq(s, "bool")) return ty_bool;
        if (str_eq(s, "str")) return ty_str;
        if (str_eq(s, "void")) return ty_void;
        if (str_eq(s, "range")) return ty_range;
        if (str_eq(s, "ptr")) {
            Type *e;
            if (n->list.len != 1) {
                err_at(n, "write ptr[T], e.g. ptr[c_char]", "ptr needs exactly one type argument");
                return ty_error;
            }
            e = resolve_type(c, n->list.items[0]);
            return e == ty_error ? ty_error : ty_ptr(e);
        }
        {
            Type *cs = cscalar_named(s);
            if (cs) {
                if (!c->in_impc) {
                    err_at(n, "C scalar types are only used in @impc declarations; use int or float",
                           "'%s' is a C type", s);
                    return ty_error;
                }
                return cs;
            }
        }
    }
    {
        Decl *d = lookup_type_decl(c->mod, n, n->name2, n->name, true);
        Type **args = NULL;
        if (!d) {
            if (!n->name2) {
                Decl *other = (Decl *)strmap_get(&c->mod->decls, n->name);
                if (other) {
                    err_at(n, NULL, "'%s' is not a type", n->name);
                } else {
                    err_at(n, import_hint(c->mod, n->name), "unknown type '%s'", n->name);
                }
            }
            return ty_error;
        }
        if (d->kind == D_CTYPE) {
            return ty_named(TY_EXTERN, d, NULL, 0);
        }
        if (n->list.len != d->ntparams) {
            if (d->ntparams == 0) {
                err_at(n, NULL, "type '%s' is not generic", d->name);
            } else {
                err_at(n, NULL, "type '%s' needs %d type argument%s", d->name, d->ntparams,
                       d->ntparams == 1 ? "" : "s");
            }
            return ty_error;
        }
        if (n->list.len) {
            args = (Type **)xmalloc((size_t)n->list.len * sizeof(Type *));
            for (i = 0; i < n->list.len; i++) {
                args[i] = resolve_type(c, n->list.items[i]);
                if (args[i] == ty_void) {
                    err_at(n->list.items[i], NULL, "void cannot be a type argument");
                    return ty_error;
                }
            }
        }
        return ty_named(d->kind == D_STRUCT ? TY_STRUCT : d->kind == D_ENUM ? TY_ENUM : TY_EXTERN, d, args,
                        n->list.len);
    }
}

Type *resolve_c_type(Decl *d, Node *tnode) {
    TCtx tc;
    memset(&tc, 0, sizeof tc);
    tc.mod = d->mod;
    tc.in_impc = true;
    return resolve_type(&tc, tnode);
}

static bool ty_is_concrete(Type *t) {
    int i;
    switch (t->kind) {
    case TY_PARAM:
    case TY_UNKNOWN:
    case TY_NONE:
    case TY_ERRANY:
        return false;
    case TY_LIST:
    case TY_OPT:
    case TY_RES:
    case TY_PTR:
        return ty_is_concrete(t->elem);
    case TY_MAP:
        return ty_is_concrete(t->key) && ty_is_concrete(t->elem);
    case TY_STRUCT:
    case TY_ENUM:
        for (i = 0; i < t->nargs; i++) {
            if (!ty_is_concrete(t->args[i])) {
                return false;
            }
        }
        return true;
    default:
        return true;
    }
}

void type_complete(Type *t) {
    TCtx c;
    Node *dn;
    int i;
    int j;
    if (t->body_done || (t->kind != TY_STRUCT && t->kind != TY_ENUM)) {
        return;
    }
    t->body_done = true;
    dn = t->decl->node;
    memset(&c, 0, sizeof c);
    c.mod = t->decl->mod;
    c.tps = t->decl->tparams;
    c.targs = t->nargs ? t->args : NULL;
    c.ntp = t->decl->ntparams;
    if (t->kind == TY_STRUCT) {
        t->nfields = dn->list.len;
        t->fnames = (char **)xmalloc((size_t)(t->nfields + 1) * sizeof(char *));
        t->ftypes = (Type **)xmalloc((size_t)(t->nfields + 1) * sizeof(Type *));
        for (i = 0; i < t->nfields; i++) {
            Node *f = dn->list.items[i];
            t->fnames[i] = f->name;
            t->ftypes[i] = resolve_type(&c, f->a);
            if (t->ftypes[i] == ty_void) {
                err_at(f->a, NULL, "a struct field cannot be void");
                t->ftypes[i] = ty_error;
            }
            for (j = 0; j < i; j++) {
                if (str_eq(t->fnames[j], f->name)) {
                    err_at(f, NULL, "duplicate field '%s'", f->name);
                }
            }
        }
    } else {
        t->nvariants = dn->list.len;
        t->variants = (Variant *)xcalloc((size_t)(t->nvariants + 1), sizeof(Variant));
        for (i = 0; i < t->nvariants; i++) {
            Node *v = dn->list.items[i];
            Variant *var = &t->variants[i];
            var->name = v->name;
            var->nfields = v->list.len;
            var->fnames = (char **)xmalloc((size_t)(var->nfields + 1) * sizeof(char *));
            var->ftypes = (Type **)xmalloc((size_t)(var->nfields + 1) * sizeof(Type *));
            for (j = 0; j < var->nfields; j++) {
                var->fnames[j] = v->list.items[j]->name;
                var->ftypes[j] = resolve_type(&c, v->list.items[j]->a);
                if (var->ftypes[j] == ty_void) {
                    err_at(v->list.items[j]->a, NULL, "a variant field cannot be void");
                    var->ftypes[j] = ty_error;
                }
            }
            for (j = 0; j < i; j++) {
                if (str_eq(t->variants[j].name, v->name)) {
                    err_at(v, NULL, "duplicate variant '%s'", v->name);
                }
            }
        }
    }
}

/* Detect structs/enums that contain themselves by value. */
static bool contains_type(Type *t, Type *target, int depth) {
    int i;
    int j;
    if (depth > 64) {
        return false;
    }
    switch (t->kind) {
    case TY_OPT:
    case TY_RES:
        return t->elem == target || contains_type(t->elem, target, depth + 1);
    case TY_STRUCT:
        type_complete(t);
        for (i = 0; i < t->nfields; i++) {
            if (t->ftypes[i] == target || contains_type(t->ftypes[i], target, depth + 1)) {
                return true;
            }
        }
        return false;
    case TY_ENUM:
        type_complete(t);
        for (i = 0; i < t->nvariants; i++) {
            for (j = 0; j < t->variants[i].nfields; j++) {
                Type *f = t->variants[i].ftypes[j];
                if (f == target || contains_type(f, target, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    default:
        return false;
    }
}

/* ---------------------------------------------------------------- scopes */

typedef struct Scope {
    struct Scope *parent;
    StrMap vars;
    bool is_fn;
} Scope;

typedef struct {
    Module *mod;
    FnInst *fn;
    Scope *scope;
    int loops;
    int unsafe_depth;
    Decl **tps;
    Type **targs;
    int ntp;
} Ctx;

enum { MODE_STMT, MODE_SOFT, MODE_STRICT };

static Type *check_expr(Ctx *c, Node *e, Type *expect);
static Type *check_expr_mode(Ctx *c, Node *e, Type *expect, int mode);
static Type *check_block(Ctx *c, Node *b, Type *expect, int mode);
static void check_stmt(Ctx *c, Node *s, Type *expect_tail, int mode, bool is_last);
static FnInst *get_inst(Decl *d, Type **targs, Module *emit_mod, Node *at);
static Type *fn_ret_type(FnInst *fi, Node *at);
static bool coerce(Node *e, Type *target);

static void push_scope(Ctx *c, bool is_fn) {
    Scope *s = (Scope *)xcalloc(1, sizeof(Scope));
    s->parent = c->scope;
    s->is_fn = is_fn;
    c->scope = s;
}

static void pop_scope(Ctx *c) {
    c->scope = c->scope->parent;
}

static Local *lookup_local(Ctx *c, const char *name) {
    Scope *s;
    for (s = c->scope; s; s = s->parent) {
        Local *l = (Local *)strmap_get(&s->vars, name);
        if (l) {
            return l;
        }
        if (s->is_fn) {
            break;
        }
    }
    return NULL;
}

static const char *const c_reserved[] = {
    "auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else",
    "enum", "extern", "float", "for", "goto", "if", "inline", "int", "long", "register",
    "restrict", "return", "short", "signed", "sizeof", "static", "struct", "switch", "typedef",
    "union", "unsigned", "void", "volatile", "while", "bool", "true", "false", "NULL", "main",
    "errno", "assert", "stdin", "stdout", "stderr", "EOF", "abs", "labs", "div", "exit", "abort",
    "malloc", "calloc", "realloc", "free", "printf", "fprintf", "sprintf", "snprintf", "puts",
    "putchar", "getchar", "fopen", "fclose", "fread", "fwrite", "fflush", "memcpy", "memmove",
    "memset", "memcmp", "memchr", "strlen", "strcmp", "strncmp", "strcpy", "strncpy", "strcat",
    "strchr", "strrchr", "strstr", "strtol", "strtod", "strtoll", "atoi", "atol", "atof", "qsort",
    "bsearch", "rand", "srand", "time", "clock", "signal", "raise", "setjmp", "longjmp", "sqrt",
    "pow", "sin", "cos", "tan", "exp", "log", "floor", "ceil", "fabs", "fmod", "round", "trunc",
    "isnan", "isinf", "index", "rindex", "system", "getenv", "remove", "rename", "y0", "y1", "j0",
    "j1", "gamma", "log2", "log10", "max", "min", "offsetof", "va_list", "size_t", "FILE", "wait",
    "read", "write", "close", "open", "link", "unlink", "access", "sleep", "pipe", "fork", "dup",
    "kill", "select", "socket", "stat", "environ", "optarg", "optind", "accept", "bind", "connect",
    "listen", "send", "recv", "random", "erf", "erfc", "frexp", "ldexp", "modf", "hypot", "cbrt",
    "nan", "atan", "atan2", "asin", "acos", "sinh", "cosh", "tanh", "remainder", "lround",
    "copysign", "signbit", "isalpha", "isdigit", "isspace", "isupper", "islower", "toupper",
    "tolower", "putc", "getc", "fputs", "fgets", "gets", "scanf", "sscanf", "fscanf", "perror",
    "strerror", "ftell", "fseek", "rewind", "feof", "ferror", "tmpnam", "setvbuf", "setbuf",
    "localtime", "gmtime", "mktime", "strftime", "difftime", "ctime", "asctime", "_Exit", "atexit",
    "complex", "imaginary", "I", "noreturn", "alignas", "alignof", "static_assert", "thread_local",
    "INFINITY", "NAN", "fn", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t",
    "uint32_t", "uint64_t", "intptr_t", "uintptr_t", "ptrdiff_t", "INT64_MIN", "INT64_MAX", "SIZE_MAX",
    "HUGE_VAL", "argc", "argv", NULL};

char *c_ident(const char *name) {
    int i;
    if (name[0] == '_' || str_starts(name, "tz_") || str_starts(name, "TZ_")) {
        return xfmt("%s_", name);
    }
    for (i = 0; c_reserved[i]; i++) {
        if (str_eq(c_reserved[i], name)) {
            return xfmt("%s_", name);
        }
    }
    return xstrdup(name);
}

static Local *declare_local(Ctx *c, Node *at, const char *name, Type *t, bool is_let) {
    Local *l;
    Local *old = lookup_local(c, name);
    if (old) {
        err_at(at, "names cannot be redeclared in an inner scope; choose another name",
               "'%s' is already defined", name);
    }
    l = (Local *)xcalloc(1, sizeof(Local));
    l->name = xstrdup(name);
    l->cname = c_ident(name);
    l->type = t;
    l->is_let = is_let;
    l->line = at ? at->line : 0;
    strmap_set(&c->scope->vars, l->name, l);
    return l;
}

/* ---------------------------------------------------------------- type relations */

/* Least common type for branches / list elements / return values, or NULL. */
static Type *unify(Type *a, Type *b) {
    if (a == b) {
        return a;
    }
    if (a == ty_error || b == ty_error) {
        return ty_error;
    }
    if (a == ty_unknown) {
        return b;
    }
    if (b == ty_unknown) {
        return a;
    }
    if (a == ty_none || b == ty_none) {
        Type *o = a == ty_none ? b : a;
        if (o == ty_void || o == ty_errany) {
            return NULL;
        }
        if (o->kind == TY_OPT) {
            return o;
        }
        return ty_opt(o);
    }
    if (a == ty_errany || b == ty_errany) {
        Type *o = a == ty_errany ? b : a;
        if (o->kind == TY_RES) {
            return o;
        }
        return ty_res(o);
    }
    if (a->kind == TY_OPT && b->kind != TY_OPT) {
        Type *u = unify(a->elem, b);
        return u && u == a->elem ? a : (u ? ty_opt(u) : NULL);
    }
    if (b->kind == TY_OPT && a->kind != TY_OPT) {
        return unify(b, a);
    }
    if (a->kind == TY_RES && b->kind != TY_RES) {
        Type *u = unify(a->elem, b);
        return u && u == a->elem ? a : (u ? ty_res(u) : NULL);
    }
    if (b->kind == TY_RES && a->kind != TY_RES) {
        return unify(b, a);
    }
    if (a->kind == b->kind) {
        switch (a->kind) {
        case TY_LIST: {
            Type *u = unify(a->elem, b->elem);
            return u ? ty_list(u) : NULL;
        }
        case TY_MAP: {
            Type *k = unify(a->key, b->key);
            Type *v = unify(a->elem, b->elem);
            return k && v ? ty_map(k, v) : NULL;
        }
        case TY_OPT: {
            Type *u = unify(a->elem, b->elem);
            return u && u->kind != TY_OPT ? ty_opt(u) : NULL;
        }
        case TY_RES: {
            Type *u = unify(a->elem, b->elem);
            return u ? ty_res(u) : NULL;
        }
        default:
            break;
        }
    }
    return NULL;
}

static void wrap_coerce(Node *e, int kind, Type *t) {
    Node *inner = (Node *)xmalloc(sizeof(Node));
    *inner = *e;
    memset(&e->list, 0, sizeof e->list);
    memset(&e->list2, 0, sizeof e->list2);
    e->kind = N_COERCE;
    e->a = inner;
    e->b = NULL;
    e->c = NULL;
    e->d = NULL;
    e->ck = kind;
    e->type = t;
    e->paren = false;
    e->local = NULL;
    e->fn = NULL;
}

/* Retype an empty or partially-unknown literal in place. */
static bool retype_literal(Node *e, Type *target) {
    int i;
    if (e->kind == N_LIST && target->kind == TY_LIST) {
        for (i = 0; i < e->list.len; i++) {
            if (!coerce(e->list.items[i], target->elem)) {
                return false;
            }
        }
        e->type = target;
        return true;
    }
    if (e->kind == N_MAP && target->kind == TY_MAP) {
        for (i = 0; i < e->list.len; i++) {
            if (!coerce(e->list.items[i]->a, target->key) || !coerce(e->list.items[i]->b, target->elem)) {
                return false;
            }
        }
        e->type = target;
        return true;
    }
    if ((e->kind == N_IF || e->kind == N_MATCH) && e->type && ty_has_unknown(e->type)) {
        /* branch values were coerced to the unified type; retype them again */
        e->type = target;
        return true;
    }
    return false;
}

/* Make e usable where target is expected, inserting conversions. */
static bool coerce(Node *e, Type *target) {
    Type *src = e->type;
    if (!src || src == target || src == ty_error || target == ty_error) {
        return true;
    }
    if (target->kind == TY_OPT) {
        if (src == ty_none) {
            wrap_coerce(e, CO_OPT_NONE, target);
            return true;
        }
        if (src->kind != TY_OPT && coerce(e, target->elem)) {
            wrap_coerce(e, CO_OPT_WRAP, target);
            return true;
        }
        if (src->kind == TY_OPT && ty_has_unknown(src)) {
            return retype_literal(e, target);
        }
        return false;
    }
    if (target->kind == TY_RES) {
        if (src == ty_errany) {
            e->type = target;
            if (e->kind == N_COERCE) {
                return true;
            }
            wrap_coerce(e, CO_RES_ERR, target);
            return true;
        }
        if (src == ty_void && target->elem == ty_void) {
            wrap_coerce(e, CO_RES_VOID_OK, target);
            return true;
        }
        if (src->kind != TY_RES && src != ty_void && coerce(e, target->elem)) {
            wrap_coerce(e, CO_RES_OK, target);
            return true;
        }
        return false;
    }
    if (ty_has_unknown(src) && (src->kind == TY_LIST || src->kind == TY_MAP)) {
        Type *u = unify(src, target);
        if (u == target) {
            return retype_literal(e, target);
        }
    }
    return false;
}

static void coerce_or_err(Node *e, Type *target, const char *what) {
    if (e->type == ty_errany && target->kind != TY_RES && target != ty_error) {
        err_at(e, xfmt("declare the function to return a result, e.g. -> %s!", tn(target)),
               "err(...) can only be returned from a function that returns a result (T!)");
        return;
    }
    if (!coerce(e, target)) {
        const char *hint = NULL;
        if (e->type == ty_int && target == ty_float) {
            hint = "convert with float(...)";
        } else if (e->type == ty_float && target == ty_int) {
            hint = "convert with int(...)";
        } else if ((e->type == ty_int || e->type == ty_float || e->type == ty_bool) && target == ty_str) {
            hint = "convert with str(...)";
        } else if (e->type == ty_none) {
            hint = xfmt("declare it optional: %s?", tn(target));
        }
        if (e->type == ty_void) {
            err_at(e, NULL, "%s: expression has no value", what);
        } else {
            err_at(e, hint, "%s: expected %s, found %s", what, tn(target), tn(e->type));
        }
    }
}

/* ---------------------------------------------------------------- expressions */

/* An enum whose variants carry no payload (enum Color { red green }): its
   values convert to their variant name and the type can be iterated. */
static bool is_plain_enum(Type *t) {
    int i;
    if (!t || t->kind != TY_ENUM) {
        return false;
    }
    type_complete(t);
    if (t->nvariants == 0) {
        return false;
    }
    for (i = 0; i < t->nvariants; i++) {
        if (t->variants[i].nfields) {
            return false;
        }
    }
    return true;
}

static bool is_interpolatable(Type *t) {
    return t == ty_int || t == ty_float || t == ty_bool || t == ty_str || t == ty_error || is_plain_enum(t);
}

static const char *op_verb(int op) {
    switch (op) {
    case T_PLUS: case T_PLUSW: return "add";
    case T_MINUS: case T_MINUSW: return "subtract";
    case T_STAR: case T_STARW: return "multiply";
    case T_SLASH: return "divide";
    case T_PERCENT: return "take the remainder of";
    case T_EQ: case T_NE: case T_LT: case T_LE: case T_GT: case T_GE: return "compare";
    case T_AMP: case T_PIPE: case T_CARET: return "combine bits of";
    case T_SHL: case T_SHR: return "shift";
    default: return "combine";
    }
}

static Type *check_binary_types(Node *e, int op, Type *l, Type *r) {
    if (l == ty_error || r == ty_error) {
        return ty_error;
    }
    switch (op) {
    case T_PLUS:
        if (l == ty_str && r == ty_str) {
            return ty_str;
        }
        /* fallthrough */
    case T_MINUS:
    case T_STAR:
    case T_SLASH:
    case T_PERCENT:
        if (l == r && (l == ty_int || l == ty_float)) {
            return l;
        }
        break;
    case T_PLUSW:
    case T_MINUSW:
    case T_STARW:
    case T_AMP:
    case T_PIPE:
    case T_CARET:
    case T_SHL:
    case T_SHR:
        if (l == ty_int && r == ty_int) {
            return ty_int;
        }
        if (l == r) {
            err_at(e, NULL, "operator %s works only on int, not %s", tok_name((TokKind)op), tn(l));
            return ty_error;
        }
        break;
    case T_EQ:
    case T_NE:
        if (l == r && (l == ty_int || l == ty_float || l == ty_bool || l == ty_str)) {
            return ty_bool;
        }
        if (l == r && l->kind == TY_ENUM) {
            int i;
            type_complete(l);
            for (i = 0; i < l->nvariants; i++) {
                if (l->variants[i].nfields) {
                    err_at(e, "use match to compare enums with payloads",
                           "cannot compare %s values with %s", tn(l), tok_name((TokKind)op));
                    return ty_error;
                }
            }
            return ty_bool;
        }
        if ((l->kind == TY_OPT && r == ty_none) || (r->kind == TY_OPT && l == ty_none)) {
            return ty_bool;
        }
        if (l == r) {
            err_at(e, "== works on int, float, bool, str and simple enums", "cannot compare %s values",
                   tn(l));
            return ty_error;
        }
        break;
    case T_LT:
    case T_LE:
    case T_GT:
    case T_GE:
        if (l == r && (l == ty_int || l == ty_float || l == ty_str)) {
            return ty_bool;
        }
        if (l == r) {
            err_at(e, NULL, "cannot order %s values", tn(l));
            return ty_error;
        }
        break;
    case T_ANDAND:
    case T_OROR:
        if (l == ty_bool && r == ty_bool) {
            return ty_bool;
        }
        err_at(e, NULL, "operator %s needs bool operands, found %s and %s", tok_name((TokKind)op), tn(l),
               tn(r));
        return ty_error;
    default:
        break;
    }
    {
        const char *hint = NULL;
        if ((l == ty_int && r == ty_float) || (l == ty_float && r == ty_int)) {
            hint = "there are no implicit conversions; use float(x) or int(x)";
        } else if (l == ty_str || r == ty_str) {
            hint = "convert with str(...), or use interpolation: \"{x}\"";
        }
        if (op == T_EQ || op == T_NE || op == T_LT || op == T_LE || op == T_GT || op == T_GE) {
            err_at(e, hint, "cannot compare %s and %s", tn(l), tn(r));
        } else {
            err_at(e, hint, "cannot %s %s and %s", op_verb(op), tn(l), tn(r));
        }
    }
    return ty_error;
}

static Module *as_module(Ctx *c, Node *n) {
    if (n->kind == N_IDENT && !n->paren && !lookup_local(c, n->name) && !strmap_get(&c->mod->decls, n->name)) {
        return (Module *)strmap_get(&c->mod->imports, n->name);
    }
    return NULL;
}

/* Resolve Name or mod.Name used as a type in expression position. */
static Decl *as_type_decl(Ctx *c, Node *n) {
    if (n->paren) {
        return NULL;
    }
    if (n->kind == N_IDENT) {
        if (lookup_local(c, n->name)) {
            return NULL;
        }
        return lookup_type_decl(c->mod, n, NULL, n->name, false);
    }
    if (n->kind == N_FIELD && n->a->kind == N_IDENT) {
        Module *m = as_module(c, n->a);
        if (m) {
            Decl *d = (Decl *)strmap_get(&m->decls, n->name);
            if (d && (d->kind == D_STRUCT || d->kind == D_ENUM || d->kind == D_EXTERN_TYPE)) {
                if (!d->pub) {
                    err_at(n, "mark it 'pub' to export it", "type '%s' of module '%s' is not public", n->name,
                           m->name);
                }
                return d;
            }
        }
    }
    return NULL;
}

static Type *decl_type_noargs(Decl *d) {
    if (d->kind == D_STRUCT) {
        return ty_named(TY_STRUCT, d, NULL, 0);
    }
    if (d->kind == D_ENUM) {
        return ty_named(TY_ENUM, d, NULL, 0);
    }
    return ty_named(TY_EXTERN, d, NULL, 0);
}

static int find_variant(Type *t, const char *name) {
    int i;
    type_complete(t);
    for (i = 0; i < t->nvariants; i++) {
        if (str_eq(t->variants[i].name, name)) {
            return i;
        }
    }
    return -1;
}

/* Constant folding for top-level `let`: literals, unary minus and + - * / %
   on int (checked) or float. Returns a literal node or NULL (error reported). */
static Node *const_lit(Node *at, Type *t, bool neg, uint64_t mag, double f, bool bv) {
    Node *lit;
    if (t == ty_float) {
        lit = node_new(N_FLOAT, at->file, at->line, at->col, at->len);
        lit->fval = f;
        lit->type = ty_float;
        return lit;
    }
    if (t == ty_bool) {
        lit = node_new(N_BOOL, at->file, at->line, at->col, at->len);
        lit->ival = bv;
        lit->type = ty_bool;
        return lit;
    }
    lit = node_new(N_INT, at->file, at->line, at->col, at->len);
    lit->ival = mag;
    lit->type = ty_int;
    if (neg && mag != 0) {
        Node *u = node_new(N_UNARY, at->file, at->line, at->col, at->len);
        u->op = T_MINUS;
        u->a = lit;
        u->type = ty_int;
        return u;
    }
    return lit;
}

typedef struct {
    Type *t;
    int64_t i;
    double f;
    bool b;
    bool ok;
} CVal;

static CVal fold_rec(Node *e) {
    CVal r;
    memset(&r, 0, sizeof r);
    r.t = ty_error;
    switch (e->kind) {
    case N_INT:
        if (e->ival > (uint64_t)INT64_MAX) {
            err_at(e, "int is a signed 64-bit integer", "integer literal is too large");
            return r;
        }
        r.t = ty_int;
        r.i = (int64_t)e->ival;
        r.ok = true;
        return r;
    case N_FLOAT:
        r.t = ty_float;
        r.f = e->fval;
        r.ok = true;
        return r;
    case N_BOOL:
        r.t = ty_bool;
        r.b = e->ival != 0;
        r.ok = true;
        return r;
    case N_UNARY:
        if (e->op == T_MINUS && e->a->kind == N_INT && !e->a->paren) {
            if (e->a->ival > (uint64_t)INT64_MAX + 1) {
                err_at(e->a, NULL, "integer literal is too large");
                return r;
            }
            r.t = ty_int;
            r.i = e->a->ival == (uint64_t)INT64_MAX + 1 ? INT64_MIN : -(int64_t)e->a->ival;
            r.ok = true;
            return r;
        }
        r = fold_rec(e->a);
        if (!r.ok) {
            return r;
        }
        if (e->op == T_MINUS && r.t == ty_int) {
            if (r.i == INT64_MIN) {
                err_at(e, NULL, "integer overflow in constant");
                r.ok = false;
                return r;
            }
            r.i = -r.i;
            return r;
        }
        if (e->op == T_MINUS && r.t == ty_float) {
            r.f = -r.f;
            return r;
        }
        if (e->op == T_BANG && r.t == ty_bool) {
            r.b = !r.b;
            return r;
        }
        break;
    case N_BINARY: {
        CVal a = fold_rec(e->a);
        CVal b;
        if (!a.ok) {
            return a;
        }
        b = fold_rec(e->b);
        if (!b.ok) {
            return b;
        }
        if (a.t != b.t) {
            break;
        }
        r = a;
        if (a.t == ty_int) {
            int64_t x = a.i;
            int64_t y = b.i;
            bool ovf = false;
            switch (e->op) {
            case T_PLUS:
                ovf = (y > 0 && x > INT64_MAX - y) || (y < 0 && x < INT64_MIN - y);
                if (!ovf) r.i = x + y;
                break;
            case T_MINUS:
                ovf = (y < 0 && x > INT64_MAX + y) || (y > 0 && x < INT64_MIN + y);
                if (!ovf) r.i = x - y;
                break;
            case T_STAR:
                if (x != 0 && y != 0) {
                    if (x > 0 ? (y > 0 ? x > INT64_MAX / y : y < INT64_MIN / x)
                              : (y > 0 ? x < INT64_MIN / y : x < INT64_MAX / y)) {
                        ovf = true;
                    }
                }
                if (!ovf) r.i = x * y;
                break;
            case T_SLASH:
            case T_PERCENT:
                if (y == 0) {
                    err_at(e, NULL, "division by zero in constant");
                    r.ok = false;
                    return r;
                }
                ovf = x == INT64_MIN && y == -1;
                if (!ovf) r.i = e->op == T_SLASH ? x / y : x % y;
                break;
            default:
                r.ok = false;
                break;
            }
            if (ovf) {
                err_at(e, NULL, "integer overflow in constant");
                r.ok = false;
                return r;
            }
            if (r.ok) {
                return r;
            }
        } else if (a.t == ty_float) {
            switch (e->op) {
            case T_PLUS: r.f = a.f + b.f; return r;
            case T_MINUS: r.f = a.f - b.f; return r;
            case T_STAR: r.f = a.f * b.f; return r;
            case T_SLASH: r.f = a.f / b.f; return r;
            default: break;
            }
        }
        r.ok = false;
        break;
    }
    default:
        break;
    }
    err_at(e, "constants are literals (numbers, strings, booleans) or arithmetic on number literals",
           "a top-level constant must be a literal value");
    r.ok = false;
    r.t = ty_error;
    return r;
}

static Node *fold_const(Node *v, Type **t) {
    CVal r;
    if (v->kind == N_STR) {
        *t = ty_str;
        return NULL;
    }
    r = fold_rec(v);
    if (!r.ok) {
        *t = ty_error;
        return NULL;
    }
    *t = r.t;
    if (r.t == ty_int) {
        uint64_t mag = r.i < 0 ? (uint64_t)(-(r.i + 1)) + 1u : (uint64_t)r.i;
        return const_lit(v, ty_int, r.i < 0, mag, 0.0, false);
    }
    return const_lit(v, r.t, false, 0, r.f, r.b);
}

static Type *check_const(Decl *d) {
    Node *n = d->node;
    if (d->ctype) {
        return d->ctype;
    }
    if (d->checking) {
        err_at(n, NULL, "constant '%s' refers to itself", d->name);
        return ty_error;
    }
    d->checking = true;
    if (d->kind == D_CCONST) {
        TCtx tc;
        memset(&tc, 0, sizeof tc);
        tc.mod = d->mod;
        tc.in_impc = true;
        d->ctype = n->a ? resolve_type(&tc, n->a) : ty_error;
        if (d->ctype->kind == TY_CSCALAR) {
            d->ctype = d->ctype->elem;
        }
        return d->ctype;
    }
    {
        Node *v = n->b;
        Type *t = ty_error;
        Node *folded;
        if (!v) {
            d->ctype = ty_error;
            return ty_error;
        }
        folded = fold_const(v, &t);
        if (folded) {
            v = folded;
        }
        v->type = t;
        if (v->kind == N_UNARY) {
            v->a->type = t;
        }
        if (n->a) {
            TCtx tc;
            Type *at;
            memset(&tc, 0, sizeof tc);
            tc.mod = d->mod;
            at = resolve_type(&tc, n->a);
            if (at != t && at != ty_error && t != ty_error) {
                err_at(v, NULL, "constant '%s' is declared %s but its value is %s", d->name, tn(at), tn(t));
            }
        }
        d->cvalue = v;
        d->ctype = t;
        return t;
    }
}

static Type *check_ident(Ctx *c, Node *e) {
    Local *l = lookup_local(c, e->name);
    Decl *d;
    if (l) {
        e->rk = RK_LOCAL;
        e->local = l;
        return l->type;
    }
    d = (Decl *)strmap_get(&c->mod->decls, e->name);
    if (d) {
        e->decl = d;
        switch (d->kind) {
        case D_CONST:
            e->rk = RK_CONST;
            return check_const(d);
        case D_CCONST:
            e->rk = RK_CCONST;
            if (!c->unsafe_depth) {
                /* C constants are plain values; allowed outside unsafe */
            }
            return check_const(d);
        case D_FN:
        case D_CFN:
            err_at(e, "functions are not values; call it with ()", "'%s' is a function", e->name);
            return ty_error;
        default:
            err_at(e, NULL, "'%s' is a type, not a value", e->name);
            return ty_error;
        }
    }
    if (strmap_get(&c->mod->imports, e->name)) {
        err_at(e, xfmt("access its members with %s.name", e->name), "'%s' is a module, not a value", e->name);
        return ty_error;
    }
    if (str_eq(e->name, "self")) {
        err_at(e, "declare the method as fn Type.name(self)", "'self' is only available in methods");
        return ty_error;
    }
    err_at(e, import_hint(c->mod, e->name), "unknown name '%s'", e->name);
    return ty_error;
}

static Type *check_args(Ctx *c, Node *call, NodeList *args, int skip, Type **ptypes, int np, const char *fname) {
    int i;
    int given = args->len;
    if (given != np - skip) {
        err_at(call, NULL, "'%s' takes %d argument%s, but %d %s given", fname, np - skip,
               np - skip == 1 ? "" : "s", given, given == 1 ? "was" : "were");
        for (i = 0; i < given; i++) {
            check_expr(c, args->items[i], NULL);
        }
        return ty_error;
    }
    for (i = 0; i < given; i++) {
        Node *a = args->items[i];
        Type *pt = ptypes[i + skip];
        check_expr(c, a, pt);
        if (a->type != ty_error && !coerce(a, pt)) {
            err_at(a, (a->type == ty_int && pt == ty_float) ? "convert with float(...)"
                      : (a->type == ty_float && pt == ty_int) ? "convert with int(...)"
                      : NULL,
                   "argument %d of '%s' must be %s, found %s", i + 1, fname, tn(pt), tn(a->type));
        }
    }
    return NULL;
}

/* Bind type parameters by matching a parameter type against an argument type. */
static void infer_bind(Type *pt, Type *at, Decl **tps, Type **binds, int n) {
    int i;
    if (!pt || !at || at == ty_error) {
        return;
    }
    switch (pt->kind) {
    case TY_PARAM:
        for (i = 0; i < n; i++) {
            if (tps[i] == pt->decl) {
                if (!binds[i] && ty_is_concrete(at) && at != ty_void) {
                    binds[i] = at;
                }
                return;
            }
        }
        return;
    case TY_LIST:
        if (at->kind == TY_LIST) {
            infer_bind(pt->elem, at->elem, tps, binds, n);
        }
        return;
    case TY_MAP:
        if (at->kind == TY_MAP) {
            infer_bind(pt->key, at->key, tps, binds, n);
            infer_bind(pt->elem, at->elem, tps, binds, n);
        }
        return;
    case TY_OPT:
    case TY_RES:
        if (at->kind == pt->kind) {
            infer_bind(pt->elem, at->elem, tps, binds, n);
        } else {
            infer_bind(pt->elem, at, tps, binds, n);
        }
        return;
    case TY_STRUCT:
    case TY_ENUM:
        if (at->kind == pt->kind && at->decl == pt->decl) {
            for (i = 0; i < pt->nargs && i < at->nargs; i++) {
                infer_bind(pt->args[i], at->args[i], tps, binds, n);
            }
        }
        return;
    default:
        return;
    }
}

static Type **param_types_generic(Decl *d) {
    Node *fn = d->node;
    TCtx tc;
    Type **pts = (Type **)xcalloc((size_t)fn->list.len + 1, sizeof(Type *));
    int i;
    memset(&tc, 0, sizeof tc);
    tc.mod = d->mod;
    tc.tps = d->tparams;
    tc.ntp = d->ntparams;
    for (i = 0; i < fn->list.len; i++) {
        Node *p = fn->list.items[i];
        if (p->flag && !d->recv_decl) {
            pts[i] = ty_error;
        } else if (p->flag) {
            Type **args = NULL;
            int k;
            Decl *rd = d->recv_decl;
            if (rd->ntparams) {
                args = (Type **)xmalloc((size_t)rd->ntparams * sizeof(Type *));
                for (k = 0; k < rd->ntparams; k++) {
                    args[k] = ty_param(rd->tparams[k]);
                }
            }
            pts[i] = ty_named(rd->kind == D_STRUCT ? TY_STRUCT : rd->kind == D_ENUM ? TY_ENUM : TY_EXTERN, rd, args,
                              rd->ntparams);
        } else {
            pts[i] = resolve_type(&tc, p->a);
        }
    }
    return pts;
}

/* Call a user function declaration (free, static method or method). recv: receiver expression or NULL. */
static Type *call_decl(Ctx *c, Node *call, Decl *d, Node *recv, Type *expect) {
    Node *fn = d->node;
    int np = fn->list.len;
    int skip = recv ? 1 : 0;
    Type **targs = NULL;
    FnInst *fi;
    const char *fname = d->recv ? xfmt("%s.%s", d->recv, d->name) : d->name;
    int i;
    if (recv && !d->has_self) {
        err_at(call, xfmt("call it as %s.%s(...)", d->recv, d->name), "'%s' is not a method (it has no self)", fname);
        return ty_error;
    }
    if (!recv && d->has_self) {
        err_at(call, "call it on a value: value.method(...)", "method '%s' needs a receiver", fname);
        return ty_error;
    }
    if (d->ntparams) {
        Type **pts = param_types_generic(d);
        Type **binds = (Type **)xcalloc((size_t)d->ntparams, sizeof(Type *));
        if (recv) {
            infer_bind(pts[0], recv->type, d->tparams, binds, d->ntparams);
        }
        if (call->list.len == np - skip) {
            for (i = 0; i < call->list.len; i++) {
                Type *pt = pts[i + skip];
                Node *a = call->list.items[i];
                Type *hint = ty_is_concrete(pt) ? pt : NULL;
                check_expr(c, a, hint);
                infer_bind(pt, a->type, d->tparams, binds, d->ntparams);
            }
        }
        if (fn->a && expect) {
            TCtx tc;
            memset(&tc, 0, sizeof tc);
            tc.mod = d->mod;
            tc.tps = d->tparams;
            tc.ntp = d->ntparams;
            infer_bind(resolve_type(&tc, fn->a), expect, d->tparams, binds, d->ntparams);
        }
        for (i = 0; i < d->ntparams; i++) {
            if (!binds[i]) {
                if (call->list.len == np - skip) {
                    err_at(call, "annotate the variable the result is assigned to",
                           "cannot infer type parameter '%s' of '%s'", d->tparams[i]->name, fname);
                } else {
                    check_args(c, call, &call->list, skip, pts, np, fname);
                }
                return ty_error;
            }
        }
        targs = binds;
    }
    fi = get_inst(d, targs, c->fn ? c->fn->emit_mod : c->mod, call);
    if (!fi) {
        return ty_error;
    }
    if (recv && fi->nparams > 0) {
        if (!coerce(recv, fi->ptypes[0])) {
            err_at(recv, NULL, "receiver must be %s, found %s", tn(fi->ptypes[0]), tn(recv->type));
        }
    }
    if (check_args(c, call, &call->list, skip, fi->ptypes, fi->nparams, fname) == ty_error) {
        return ty_error;
    }
    call->ck = CK_FN;
    call->fn = fi;
    if (c->fn) {
        vec_push(&c->fn->calls, fi);
    }
    return fn_ret_type(fi, call);
}

static Type *call_cfn(Ctx *c, Node *call, Decl *d) {
    Node *fn = d->node;
    TCtx tc;
    Type **pts;
    int i;
    Type *rt;
    memset(&tc, 0, sizeof tc);
    tc.mod = d->mod;
    tc.in_impc = true;
    pts = (Type **)xcalloc((size_t)fn->list.len + 1, sizeof(Type *));
    for (i = 0; i < fn->list.len; i++) {
        Type *t = resolve_type(&tc, fn->list.items[i]->a);
        pts[i] = t->kind == TY_CSCALAR ? t->elem : t;
    }
    rt = fn->a ? resolve_type(&tc, fn->a) : ty_void;
    if (rt->kind == TY_CSCALAR) {
        rt = rt->elem;
    }
    check_args(c, call, &call->list, 0, pts, fn->list.len, d->name);
    call->ck = CK_CFN;
    call->decl = d;
    {
        bool uses_ptr = rt->kind == TY_PTR;
        for (i = 0; i < fn->list.len; i++) {
            if (pts[i]->kind == TY_PTR) {
                uses_ptr = true;
            }
        }
        if (uses_ptr && !c->unsafe_depth) {
            err_at(call, "wrap the call in unsafe { ... }", "calling '%s' uses raw pointers and needs an unsafe block",
                   d->name);
        }
    }
    return rt;
}

static Type *variant_ctor(Ctx *c, Node *call, Type *et, int vi, NodeList *args, Type *expect) {
    Variant *v;
    Decl *d = et->decl;
    if (d->ntparams && et->nargs && !ty_is_concrete(et)) {
        /* generic enum: infer from args / expect */
        Type **binds = (Type **)xcalloc((size_t)d->ntparams, sizeof(Type *));
        int i;
        if (expect && expect->kind == TY_ENUM && expect->decl == d) {
            et = expect;
        } else {
            v = &et->variants[vi];
            if (args && args->len == v->nfields) {
                for (i = 0; i < args->len; i++) {
                    check_expr(c, args->items[i], NULL);
                    infer_bind(v->ftypes[i], args->items[i]->type, d->tparams, binds, d->ntparams);
                }
            }
            for (i = 0; i < d->ntparams; i++) {
                if (!binds[i]) {
                    err_at(call, "annotate the variable's type", "cannot infer type parameter '%s' of '%s'",
                           d->tparams[i]->name, d->name);
                    return ty_error;
                }
            }
            et = ty_named(TY_ENUM, d, binds, d->ntparams);
        }
    }
    type_complete(et);
    v = &et->variants[vi];
    call->ck = CK_VARIANT;
    call->idx = vi;
    call->aux = et;
    if (!args) {
        if (v->nfields) {
            err_at(call, xfmt("write %s.%s(...)", d->name, v->name), "variant '%s' needs %d value%s", v->name,
                   v->nfields, v->nfields == 1 ? "" : "s");
            return ty_error;
        }
        return et;
    }
    check_args(c, call, args, 0, v->ftypes, v->nfields, v->name);
    return et;
}

static Type *generic_enum_placeholder(Decl *d) {
    Type **args = (Type **)xmalloc((size_t)d->ntparams * sizeof(Type *));
    int i;
    Type *t;
    for (i = 0; i < d->ntparams; i++) {
        args[i] = ty_param(d->tparams[i]);
    }
    t = ty_named(TY_ENUM, d, args, d->ntparams);
    type_complete(t);
    return t;
}

static Type *check_builtin_method(Ctx *c, Node *call, Node *recv, const char *name, Type *expect) {
    Type *t = recv->type;
    NodeList *args = &call->list;
    int na = args->len;
    (void)expect;
#define NEED(n)                                                                                             \
    do {                                                                                                    \
        if (na != (n)) {                                                                                    \
            err_at(call, NULL, "'%s' takes %d argument%s, but %d %s given", name, (n), (n) == 1 ? "" : "s", na, \
                   na == 1 ? "was" : "were");                                                               \
            return ty_error;                                                                                \
        }                                                                                                   \
    } while (0)
#define ARG(i, ty)                                                                                          \
    do {                                                                                                    \
        check_expr(c, args->items[i], (ty));                                                                \
        coerce_or_err(args->items[i], (ty), xfmt("argument %d of '%s'", (i) + 1, name));                     \
    } while (0)
    call->ck = CK_METHOD_BI;
    if (t->kind == TY_LIST) {
        Type *el = t->elem;
        if (str_eq(name, "push")) { NEED(1); ARG(0, el); call->bi = BM_PUSH; return ty_void; }
        if (str_eq(name, "pop")) { NEED(0); call->bi = BM_POP; return ty_opt(el); }
        if (str_eq(name, "insert")) { NEED(2); ARG(0, ty_int); ARG(1, el); call->bi = BM_INSERT; return ty_void; }
        if (str_eq(name, "remove")) { NEED(1); ARG(0, ty_int); call->bi = BM_REMOVE; return el; }
        if (str_eq(name, "clear")) { NEED(0); call->bi = BM_CLEAR; return ty_void; }
        if (str_eq(name, "slice")) { NEED(2); ARG(0, ty_int); ARG(1, ty_int); call->bi = BM_SLICE; return t; }
        if (str_eq(name, "contains")) {
            NEED(1);
            if (el != ty_int && el != ty_str && el != ty_bool && el != ty_float) {
                err_at(call, NULL, "contains works on lists of int, float, bool or str, not %s", tn(t));
                return ty_error;
            }
            ARG(0, el);
            call->bi = BM_CONTAINS;
            return ty_bool;
        }
    } else if (t->kind == TY_MAP) {
        if (str_eq(name, "get")) { NEED(1); ARG(0, t->key); call->bi = BM_GET; return ty_opt(t->elem); }
        if (str_eq(name, "has")) { NEED(1); ARG(0, t->key); call->bi = BM_HAS; return ty_bool; }
        if (str_eq(name, "remove")) { NEED(1); ARG(0, t->key); call->bi = BM_DEL; return ty_bool; }
        if (str_eq(name, "keys")) { NEED(0); call->bi = BM_KEYS; return ty_list(t->key); }
        if (str_eq(name, "values")) { NEED(0); call->bi = BM_VALUES; return ty_list(t->elem); }
        if (str_eq(name, "clear")) { NEED(0); call->bi = BM_CLEAR; return ty_void; }
    } else if (t->kind == TY_STR) {
        if (str_eq(name, "slice")) { NEED(2); ARG(0, ty_int); ARG(1, ty_int); call->bi = BM_SLICE; return ty_str; }
        if (str_eq(name, "cptr")) {
            NEED(0);
            if (!c->unsafe_depth) {
                err_at(call, "wrap it in unsafe { ... }", "cptr() returns a raw pointer and needs an unsafe block");
            }
            call->bi = BM_CPTR;
            return ty_ptr(cscalar_named("c_char"));
        }
    } else if (t->kind == TY_OPT) {
        if (str_eq(name, "unwrap")) { NEED(0); call->bi = BM_UNWRAP; return t->elem; }
        if (str_eq(name, "or")) { NEED(1); ARG(0, t->elem); call->bi = BM_OR; return t->elem; }
        if (str_eq(name, "is_none")) { NEED(0); call->bi = BM_IS_NONE; return ty_bool; }
        if (str_eq(name, "is_some")) { NEED(0); call->bi = BM_IS_SOME; return ty_bool; }
    } else if (t->kind == TY_RES) {
        if (str_eq(name, "unwrap")) { NEED(0); call->bi = BM_UNWRAP; return t->elem; }
        if (str_eq(name, "or")) {
            NEED(1);
            if (t->elem == ty_void) {
                err_at(call, NULL, "or() needs a value type, not void!");
                return ty_error;
            }
            ARG(0, t->elem);
            call->bi = BM_OR;
            return t->elem;
        }
        if (str_eq(name, "is_ok")) { NEED(0); call->bi = BM_IS_OK; return ty_bool; }
        if (str_eq(name, "is_err")) { NEED(0); call->bi = BM_IS_ERR; return ty_bool; }
        if (str_eq(name, "error")) { NEED(0); call->bi = BM_ERRMSG; return ty_str; }
    }
#undef NEED
#undef ARG
    call->ck = CK_NONE;
    err_at(call->a, NULL, "%s has no method '%s'", tn(t), name);
    return ty_error;
}

static Type *check_builtin_call(Ctx *c, Node *call, const char *name, Type *expect) {
    NodeList *args = &call->list;
    int na = args->len;
    Node *a0 = na > 0 ? args->items[0] : NULL;
    call->ck = CK_BUILTIN;
    if (str_eq(name, "len")) {
        call->bi = BI_LEN;
        if (na != 1) {
            err_at(call, NULL, "len takes 1 argument");
            return ty_error;
        }
        check_expr(c, a0, NULL);
        if (a0->type == ty_error) {
            return ty_int;
        }
        if (a0->type != ty_str && a0->type->kind != TY_LIST && a0->type->kind != TY_MAP) {
            err_at(a0, NULL, "len works on str, lists and maps, not %s", tn(a0->type));
        }
        return ty_int;
    }
    if (str_eq(name, "str") || str_eq(name, "int") || str_eq(name, "float")) {
        Type *at;
        call->bi = name[0] == 's' ? BI_STR : name[0] == 'i' ? BI_INT : BI_FLOAT;
        if (na != 1) {
            err_at(call, NULL, "%s() takes 1 argument", name);
            return ty_error;
        }
        at = check_expr(c, a0, NULL);
        if (at == ty_error) {
            return call->bi == BI_STR ? ty_str : call->bi == BI_INT ? ty_int : ty_float;
        }
        if (call->bi == BI_STR) {
            if (!is_interpolatable(at)) {
                err_at(a0, NULL, "cannot convert %s to str", tn(at));
            }
            return ty_str;
        }
        if (call->bi == BI_INT) {
            if (at != ty_int && at != ty_float) {
                err_at(a0, at == ty_str ? "parse text with string.to_int(s)" : NULL, "cannot convert %s to int",
                       tn(at));
            }
            return ty_int;
        }
        if (at != ty_int && at != ty_float) {
            err_at(a0, at == ty_str ? "parse text with string.to_float(s)" : NULL, "cannot convert %s to float",
                   tn(at));
        }
        return ty_float;
    }
    if (str_eq(name, "ok")) {
        call->bi = BI_OK;
        if (na == 0) {
            return ty_res(ty_void);
        }
        if (na != 1) {
            err_at(call, NULL, "ok takes 1 argument");
            return ty_error;
        }
        if (expect && expect->kind == TY_RES) {
            check_expr(c, a0, expect->elem);
            coerce_or_err(a0, expect->elem, "ok value");
            return expect;
        }
        check_expr(c, a0, NULL);
        if (a0->type == ty_void || ty_has_unknown(a0->type)) {
            err_at(a0, NULL, "cannot infer the type of this ok value");
            return ty_error;
        }
        return ty_res(a0->type);
    }
    if (str_eq(name, "err")) {
        call->bi = BI_ERR;
        if (na != 1) {
            err_at(call, "write err(\"message\")", "err takes 1 argument (the message)");
            return ty_error;
        }
        check_expr(c, a0, ty_str);
        coerce_or_err(a0, ty_str, "error message");
        if (expect && expect->kind == TY_RES) {
            return expect;
        }
        return ty_errany;
    }
    if (str_eq(name, "print")) {
        call->bi = BI_PRINT;
        if (na != 1) {
            err_at(call, NULL, "print takes 1 argument");
            return ty_void;
        }
        check_expr(c, a0, NULL);
        if (!is_interpolatable(a0->type)) {
            err_at(a0, NULL, "cannot print %s", tn(a0->type));
        }
        return ty_void;
    }
    if (str_eq(name, "assert")) {
        call->bi = BI_ASSERT;
        if (na < 1 || na > 2) {
            err_at(call, NULL, "assert takes a condition and an optional message");
            return ty_void;
        }
        check_expr(c, a0, ty_bool);
        coerce_or_err(a0, ty_bool, "assert condition");
        if (na == 2) {
            check_expr(c, args->items[1], ty_str);
            coerce_or_err(args->items[1], ty_str, "assert message");
        }
        return ty_void;
    }
    if (str_eq(name, "panic")) {
        call->bi = BI_PANIC;
        if (na != 1) {
            err_at(call, NULL, "panic takes 1 argument (the message)");
            return ty_void;
        }
        check_expr(c, a0, ty_str);
        coerce_or_err(a0, ty_str, "panic message");
        return ty_void;
    }
    call->ck = CK_NONE;
    return NULL;
}

static bool is_builtin_fn(const char *s) {
    static const char *const names[] = {"len", "str", "int", "float", "ok", "err", "print", "assert", "panic", NULL};
    int i;
    for (i = 0; names[i]; i++) {
        if (str_eq(names[i], s)) {
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------- formats */

static Node *fmt_text(Node *at, Buf *lit) {
    Node *n = node_new(N_STR, at->file, at->line, at->col, at->len);
    n->slen = (int64_t)lit->len;
    n->sval = (char *)xmalloc(lit->len + 1);
    memcpy(n->sval, buf_cstr(lit), lit->len + 1);
    n->type = ty_str;
    lit->len = 0;
    return n;
}

/* io.printf / io.eprintf / string.format: the format must be a string
   literal; its % specifiers are matched against the arguments here, and the
   result is an interpolation (N_INTERP, already typed) that builds the text.
   Specifiers: %d %x %X %o (int), %f %e %g (float), %s %v (any value that can
   be interpolated), %% ; flags - 0 + space, a width and a .precision. */
static Node *check_format(Ctx *c, Node *call, NodeList *args, const char *what) {
    Node *fmt;
    Node *ip;
    Buf lit;
    int ai = 1;
    int nspec = 0;
    int64_t i;
    if (args->len < 1) {
        err_at(call, xfmt("write %s(\"%%d files\\n\", n)", what), "%s takes a format string and its arguments",
               what);
        return NULL;
    }
    fmt = args->items[0];
    if (fmt->kind != N_STR || fmt->paren) {
        for (i = 0; i < args->len; i++) {
            check_expr(c, args->items[i], NULL);
        }
        err_at(fmt, fmt->kind == N_INTERP ? "use either % specifiers or {expr} interpolation" : NULL,
               "the format of %s must be a string literal", what);
        return NULL;
    }
    fmt->type = ty_str;
    ip = node_new(N_INTERP, call->file, call->line, call->col, call->len);
    buf_init(&lit);
    for (i = 0; i < fmt->slen; i++) {
        const char *p = fmt->sval;
        char flags[8];
        int nf = 0;
        int64_t width = -1;
        int64_t prec = -1;
        int64_t j;
        char conv;
        Node *arg;
        Type *t;
        if (p[i] != '%') {
            buf_putc(&lit, p[i]);
            continue;
        }
        if (i + 1 < fmt->slen && p[i + 1] == '%') {
            buf_putc(&lit, '%');
            i++;
            continue;
        }
        j = i + 1;
        while (j < fmt->slen && p[j] && strchr("-0+ ", p[j])) {
            if (nf < 6 && !memchr(flags, p[j], (size_t)nf)) {
                flags[nf++] = p[j];
            }
            j++;
        }
        flags[nf] = '\0';
        while (j < fmt->slen && p[j] >= '0' && p[j] <= '9') {
            width = (width < 0 ? 0 : width) * 10 + (p[j] - '0');
            if (width > 4096) {
                width = 4096;
            }
            j++;
        }
        if (j < fmt->slen && p[j] == '.') {
            prec = 0;
            j++;
            while (j < fmt->slen && p[j] >= '0' && p[j] <= '9') {
                prec = prec * 10 + (p[j] - '0');
                if (prec > 4096) {
                    prec = 4096;
                }
                j++;
            }
        }
        conv = j < fmt->slen ? p[j] : '\0';
        if (!conv || !strchr("dxXofegsv", conv)) {
            err_at(fmt, "use %d, %x, %f, %.2f, %s or %v; write %% for a percent sign",
                   "invalid format specifier '%.*s' in %s", (int)(j - i + (conv ? 1 : 0)), p + i, what);
            i = conv ? j : j - 1;
            if (ai < args->len) {
                check_expr(c, args->items[ai++], NULL); /* the argument it was meant for */
            }
            continue;
        }
        i = j;
        nspec++;
        if (ai >= args->len) {
            err_at(fmt, NULL, "%s: the format has more %% specifiers than arguments", what);
            continue;
        }
        arg = args->items[ai++];
        t = check_expr(c, arg, NULL);
        if (t != ty_error) {
            if (strchr("dxXo", conv) && t != ty_int) {
                err_at(arg, t == ty_float ? "convert with int(x), or use %f" : NULL, "%%%c expects an int, found %s",
                       conv, tn(t));
            } else if (strchr("feg", conv) && t != ty_float) {
                err_at(arg, t == ty_int ? "convert with float(n), or use %d" : NULL, "%%%c expects a float, found %s",
                       conv, tn(t));
            } else if (strchr("sv", conv) && !is_interpolatable(t)) {
                err_at(arg, t->kind == TY_OPT ? "unwrap it first with match or .or(default)" : NULL,
                       "cannot format a value of type %s", tn(t));
            }
        }
        nl_push(&ip->list, fmt_text(fmt, &lit));
        if (nf == 0 && width < 0 && prec < 0 && (conv == 's' || conv == 'v' || (conv == 'd' && t == ty_int))) {
            nl_push(&ip->list, arg);
        } else {
            Node *w = node_new(N_CALL, arg->file, arg->line, arg->col, arg->len);
            w->ck = CK_BUILTIN;
            w->bi = BI_FMT;
            w->name = xstrdup(flags);
            w->ival = width > 0 ? (uint64_t)width : 0;
            w->idx = (int)prec;
            w->op = conv;
            w->type = ty_str;
            nl_push(&w->list, arg);
            nl_push(&ip->list, w);
        }
    }
    for (; ai < args->len; ai++) {
        check_expr(c, args->items[ai], NULL);
        err_at(args->items[ai], NULL, "%s: argument %d has no %% specifier in the format (%d specifier%s)", what,
               ai, nspec, nspec == 1 ? "" : "s");
    }
    nl_push(&ip->list, fmt_text(fmt, &lit));
    ip->type = ty_str;
    return ip;
}

static Type *check_call(Ctx *c, Node *e, Type *expect) {
    Node *f = e->a;
    if (f->kind == N_IDENT && !f->paren) {
        Local *l = lookup_local(c, f->name);
        Decl *d;
        if (l) {
            err_at(f, NULL, "'%s' is a %s variable, not a function", f->name, tn(l->type));
            return ty_error;
        }
        d = (Decl *)strmap_get(&c->mod->decls, f->name);
        if (d && d->kind == D_FN) {
            return call_decl(c, e, d, NULL, expect);
        }
        if (d && d->kind == D_CFN) {
            return call_cfn(c, e, d);
        }
        if (d && (d->kind == D_STRUCT)) {
            err_at(e, xfmt("build a struct with %s{field: value}", d->name), "'%s' is a struct, not a function",
                   d->name);
            return ty_error;
        }
        if (!d && is_builtin_fn(f->name)) {
            return check_builtin_call(c, e, f->name, expect);
        }
        if (d) {
            err_at(f, NULL, "'%s' is not a function", f->name);
            return ty_error;
        }
        if (strmap_get(&c->mod->imports, f->name)) {
            err_at(f, NULL, "'%s' is a module, not a function", f->name);
            return ty_error;
        }
        err_at(f, import_hint(c->mod, f->name), "unknown function '%s'", f->name);
        return ty_error;
    }
    if (f->kind == N_FIELD) {
        Module *m = as_module(c, f->a);
        Decl *td;
        if (m && m->is_std &&
            ((str_eq(m->name, "io") && (str_eq(f->name, "printf") || str_eq(f->name, "eprintf"))) ||
             (str_eq(m->name, "string") && str_eq(f->name, "format")))) {
            Node *ip = check_format(c, e, &e->list, xfmt("%s.%s", m->name, f->name));
            if (!ip) {
                return m->name[0] == 'i' ? ty_void : ty_str;
            }
            if (m->name[0] == 'i') {
                e->ck = CK_BUILTIN;
                e->bi = BI_WRITE;
                e->op = f->name[0] == 'e' ? 2 : 1;
                memset(&e->list, 0, sizeof e->list);
                nl_push(&e->list, ip);
                return ty_void;
            }
            e->kind = N_INTERP;
            e->a = NULL;
            e->ck = CK_NONE;
            e->list = ip->list;
            return ty_str;
        }
        if (m) {
            Decl *d = (Decl *)strmap_get(&m->decls, f->name);
            if (!d || (d->kind != D_FN && d->kind != D_CFN)) {
                err_at(f, NULL, "module '%s' has no function '%s'", m->name, f->name);
                return ty_error;
            }
            if (!d->pub) {
                err_at(f, "mark it 'pub' to export it", "function '%s' of module '%s' is not public", f->name,
                       m->name);
                return ty_error;
            }
            if (d->kind == D_CFN) {
                return call_cfn(c, e, d);
            }
            return call_decl(c, e, d, NULL, expect);
        }
        td = as_type_decl(c, f->a);
        if (td) {
            Decl *md = (Decl *)strmap_get(&td->methods, f->name);
            if (td->kind == D_ENUM) {
                Type *et = td->ntparams ? generic_enum_placeholder(td) : decl_type_noargs(td);
                int vi = find_variant(et, f->name);
                if (vi >= 0) {
                    return variant_ctor(c, e, et, vi, &e->list, expect);
                }
            }
            if (md) {
                if (md->mod != c->mod && !md->pub) {
                    err_at(f, "mark it 'pub' to export it", "method '%s.%s' is not public", td->name, f->name);
                    return ty_error;
                }
                return call_decl(c, e, md, NULL, expect);
            }
            err_at(f, NULL, "type '%s' has no %s '%s'", td->name, td->kind == D_ENUM ? "variant or method" : "method",
                   f->name);
            return ty_error;
        }
        /* method call on a value */
        {
            Type *rt = check_expr(c, f->a, NULL);
            if (rt == ty_error) {
                int i;
                for (i = 0; i < e->list.len; i++) {
                    check_expr(c, e->list.items[i], NULL);
                }
                return ty_error;
            }
            if (rt->kind == TY_STRUCT || rt->kind == TY_ENUM || rt->kind == TY_EXTERN) {
                Decl *md = (Decl *)strmap_get(&rt->decl->methods, f->name);
                if (md) {
                    if (md->mod != c->mod && !md->pub) {
                        err_at(f, "mark it 'pub' to export it", "method '%s.%s' is not public", rt->decl->name,
                               f->name);
                        return ty_error;
                    }
                    e->d = f->a; /* receiver */
                    return call_decl(c, e, md, f->a, expect);
                }
                if (rt->kind == TY_STRUCT) {
                    int i;
                    type_complete(rt);
                    for (i = 0; i < rt->nfields; i++) {
                        if (str_eq(rt->fnames[i], f->name)) {
                            err_at(f, NULL, "'%s' is a field of %s, not a method", f->name, tn(rt));
                            return ty_error;
                        }
                    }
                }
                err_at(f, NULL, "%s has no method '%s'", tn(rt), f->name);
                return ty_error;
            }
            e->d = f->a;
            return check_builtin_method(c, e, f->a, f->name, expect);
        }
    }
    check_expr(c, f, NULL);
    if (f->type != ty_error) {
        err_at(f, NULL, "this expression is not a function");
    }
    return ty_error;
}

static Type *check_field(Ctx *c, Node *e, Type *expect) {
    Module *m = as_module(c, e->a);
    Decl *td;
    Type *bt;
    (void)expect;
    if (m) {
        Decl *d = (Decl *)strmap_get(&m->decls, e->name);
        if (!d) {
            err_at(e, NULL, "module '%s' has no member '%s'", m->name, e->name);
            return ty_error;
        }
        if (!d->pub) {
            err_at(e, "mark it 'pub' to export it", "'%s' of module '%s' is not public", e->name, m->name);
            return ty_error;
        }
        if (d->kind == D_CONST || d->kind == D_CCONST) {
            e->rk = d->kind == D_CONST ? RK_CONST : RK_CCONST;
            e->decl = d;
            return check_const(d);
        }
        if (d->kind == D_FN || d->kind == D_CFN) {
            err_at(e, "functions are not values; call it with ()", "'%s.%s' is a function", m->name, e->name);
        } else {
            err_at(e, NULL, "'%s.%s' is a type, not a value", m->name, e->name);
        }
        return ty_error;
    }
    td = as_type_decl(c, e->a);
    if (td) {
        if (td->kind == D_ENUM) {
            Type *et = td->ntparams ? generic_enum_placeholder(td) : decl_type_noargs(td);
            int vi = find_variant(et, e->name);
            if (vi >= 0) {
                if (td->ntparams) {
                    if (expect && expect->kind == TY_ENUM && expect->decl == td) {
                        et = expect;
                    } else {
                        err_at(e, "annotate the variable's type", "cannot infer the type arguments of '%s'",
                               td->name);
                        return ty_error;
                    }
                }
                return variant_ctor(c, e, et, vi, NULL, expect);
            }
            err_at(e, NULL, "enum '%s' has no variant '%s'", td->name, e->name);
            return ty_error;
        }
        err_at(e, NULL, "'%s' is a type; '%s.%s' is not a value", td->name, td->name, e->name);
        return ty_error;
    }
    bt = check_expr(c, e->a, NULL);
    if (bt == ty_error) {
        return ty_error;
    }
    if (bt->kind == TY_STRUCT) {
        int i;
        type_complete(bt);
        for (i = 0; i < bt->nfields; i++) {
            if (str_eq(bt->fnames[i], e->name)) {
                e->idx = i;
                if (bt->ftypes[i]->kind == TY_PTR && !c->unsafe_depth) {
                    err_at(e, "wrap it in unsafe { ... }", "field '%s' is a raw pointer and needs an unsafe block",
                           e->name);
                }
                if (bt->decl->mod != c->mod && !bt->decl->pub) {
                    err_at(e, NULL, "type '%s' is not public", bt->decl->name);
                }
                return bt->ftypes[i];
            }
        }
        if (strmap_get(&bt->decl->methods, e->name)) {
            err_at(e, xfmt("call it: .%s()", e->name), "'%s' is a method of %s", e->name, tn(bt));
            return ty_error;
        }
        err_at(e, NULL, "%s has no field '%s'", tn(bt), e->name);
        return ty_error;
    }
    if (bt->kind == TY_LIST || bt->kind == TY_STR || bt->kind == TY_MAP) {
        if (str_eq(e->name, "len")) {
            err_at(e, "use len(x)", "%s has no field 'len'", tn(bt));
            return ty_error;
        }
    }
    err_at(e, NULL, "%s has no field '%s'", tn(bt), e->name);
    return ty_error;
}

static Type *check_structlit(Ctx *c, Node *e, Type *expect) {
    Decl *d = as_type_decl(c, e->a);
    Type *st;
    int i;
    int j;
    bool *seen;
    if (!d || d->kind != D_STRUCT) {
        if (!d && e->a->kind == N_IDENT) {
            err_at(e->a, import_hint(c->mod, e->a->name), "unknown struct '%s'", e->a->name);
        } else {
            err_at(e->a, NULL, "'%s' is not a struct", e->a->kind == N_IDENT ? e->a->name : e->a->name);
        }
        for (i = 0; i < e->list.len; i++) {
            check_expr(c, e->list.items[i]->a, NULL);
        }
        return ty_error;
    }
    if (d->ntparams) {
        if (expect && expect->kind == TY_STRUCT && expect->decl == d) {
            st = expect;
        } else {
            Type *gen;
            Type **binds = (Type **)xcalloc((size_t)d->ntparams, sizeof(Type *));
            Type **args = (Type **)xmalloc((size_t)d->ntparams * sizeof(Type *));
            for (i = 0; i < d->ntparams; i++) {
                args[i] = ty_param(d->tparams[i]);
            }
            gen = ty_named(TY_STRUCT, d, args, d->ntparams);
            type_complete(gen);
            for (i = 0; i < e->list.len; i++) {
                Node *fi = e->list.items[i];
                for (j = 0; j < gen->nfields; j++) {
                    if (str_eq(gen->fnames[j], fi->name)) {
                        Type *hint = ty_is_concrete(gen->ftypes[j]) ? gen->ftypes[j] : NULL;
                        check_expr(c, fi->a, hint);
                        infer_bind(gen->ftypes[j], fi->a->type, d->tparams, binds, d->ntparams);
                    }
                }
            }
            for (i = 0; i < d->ntparams; i++) {
                if (!binds[i]) {
                    err_at(e, "annotate the variable's type", "cannot infer type parameter '%s' of '%s'",
                           d->tparams[i]->name, d->name);
                    return ty_error;
                }
            }
            st = ty_named(TY_STRUCT, d, binds, d->ntparams);
        }
    } else {
        st = decl_type_noargs(d);
    }
    type_complete(st);
    if (d->mod != c->mod && !d->pub) {
        err_at(e->a, NULL, "struct '%s' is not public", d->name);
    }
    seen = (bool *)xcalloc((size_t)st->nfields + 1, sizeof(bool));
    for (i = 0; i < e->list.len; i++) {
        Node *fi = e->list.items[i];
        int found = -1;
        for (j = 0; j < st->nfields; j++) {
            if (str_eq(st->fnames[j], fi->name)) {
                found = j;
            }
        }
        if (found < 0) {
            err_at(fi, NULL, "struct '%s' has no field '%s'", d->name, fi->name);
            check_expr(c, fi->a, NULL);
            continue;
        }
        if (seen[found]) {
            err_at(fi, NULL, "field '%s' is given twice", fi->name);
        }
        seen[found] = true;
        fi->idx = found;
        if (!fi->a->type || d->ntparams == 0 || st == expect) {
            check_expr(c, fi->a, st->ftypes[found]);
        }
        coerce_or_err(fi->a, st->ftypes[found], xfmt("field '%s'", fi->name));
    }
    for (j = 0; j < st->nfields; j++) {
        if (!seen[j]) {
            err_at(e, "every field must be given a value", "missing field '%s' in %s literal", st->fnames[j], d->name);
            break;
        }
    }
    return st;
}

static Type *check_index(Ctx *c, Node *e) {
    Type *bt = check_expr(c, e->a, NULL);
    Type *it;
    if (bt == ty_error) {
        check_expr(c, e->b, NULL);
        return ty_error;
    }
    if (bt->kind == TY_MAP) {
        it = check_expr(c, e->b, bt->key);
        coerce_or_err(e->b, bt->key, "map key");
        (void)it;
        return ty_opt(bt->elem);
    }
    it = check_expr(c, e->b, ty_int);
    if (it != ty_error && it != ty_int) {
        if (it == ty_range) {
            err_at(e->b, "use .slice(start, end)", "indexing with a range is not supported");
        } else {
            err_at(e->b, NULL, "index must be int, found %s", tn(it));
        }
    }
    if (bt->kind == TY_LIST) {
        return bt->elem;
    }
    if (bt == ty_str) {
        return ty_int;
    }
    err_at(e->a, NULL, "%s cannot be indexed", tn(bt));
    return ty_error;
}

static Type *check_list(Ctx *c, Node *e, Type *expect) {
    Type *el = (expect && expect->kind == TY_LIST) ? expect->elem : NULL;
    Type *u = ty_unknown;
    int i;
    for (i = 0; i < e->list.len; i++) {
        Node *x = e->list.items[i];
        Type *t = check_expr(c, x, el);
        Type *nu;
        if (t == ty_void) {
            err_at(x, NULL, "list element has no value");
            return ty_error;
        }
        nu = unify(u, t);
        if (!nu) {
            err_at(x, "a list holds exactly one element type", "list elements have different types: %s and %s",
                   tn(u), tn(t));
            return ty_error;
        }
        u = nu;
    }
    if (el && ty_has_unknown(u)) {
        Type *nu = unify(u, el);
        if (nu) {
            u = nu;
        }
    }
    if (el && u != el && unify(u, el) == el) {
        u = el;
    }
    if (u == ty_error) {
        return ty_error;
    }
    for (i = 0; i < e->list.len; i++) {
        if (!ty_has_unknown(u)) {
            coerce(e->list.items[i], u);
        }
    }
    return ty_list(u);
}

static Type *check_map(Ctx *c, Node *e, Type *expect) {
    Type *ke = (expect && expect->kind == TY_MAP) ? expect->key : NULL;
    Type *ve = (expect && expect->kind == TY_MAP) ? expect->elem : NULL;
    Type *ku = ty_unknown;
    Type *vu = ty_unknown;
    int i;
    for (i = 0; i < e->list.len; i++) {
        Node *p = e->list.items[i];
        Type *kt = check_expr(c, p->a, ke);
        Type *vt = check_expr(c, p->b, ve);
        Type *nk = unify(ku, kt);
        Type *nv = unify(vu, vt);
        if (!nk) {
            err_at(p->a, NULL, "map keys have different types: %s and %s", tn(ku), tn(kt));
            return ty_error;
        }
        if (!nv) {
            err_at(p->b, NULL, "map values have different types: %s and %s", tn(vu), tn(vt));
            return ty_error;
        }
        ku = nk;
        vu = nv;
    }
    if (ke && (ku == ty_unknown || unify(ku, ke) == ke)) {
        ku = ke;
    }
    if (ve && (ty_has_unknown(vu) || unify(vu, ve) == ve)) {
        Type *nv = unify(vu, ve);
        if (nv) {
            vu = nv;
        }
    }
    if (ku == ty_error || vu == ty_error) {
        return ty_error;
    }
    if (ku != ty_unknown && ku != ty_int && ku != ty_str && ku != ty_bool) {
        err_at(e, "map keys are int, str or bool", "%s cannot be a map key", tn(ku));
        return ty_error;
    }
    for (i = 0; i < e->list.len; i++) {
        if (!ty_has_unknown(ku)) {
            coerce(e->list.items[i]->a, ku);
        }
        if (!ty_has_unknown(vu)) {
            coerce(e->list.items[i]->b, vu);
        }
    }
    return ty_map(ku, vu);
}

/* The node producing a block's value (last expression statement), or NULL. */
static Node *block_tail(Node *b) {
    Node *last;
    if (!b || b->kind != N_BLOCK || b->list.len == 0) {
        return NULL;
    }
    last = b->list.items[b->list.len - 1];
    if (last->kind == N_EXPRSTMT) {
        return last->a;
    }
    return NULL;
}

static bool block_diverges(Node *b) {
    Node *last;
    if (!b || b->list.len == 0) {
        return false;
    }
    last = b->list.items[b->list.len - 1];
    if (last->kind == N_RETURN || last->kind == N_BREAK || last->kind == N_CONTINUE) {
        return true;
    }
    if (last->kind == N_EXPRSTMT && last->a->kind == N_CALL && last->a->ck == CK_BUILTIN &&
        last->a->bi == BI_PANIC) {
        return true;
    }
    return false;
}

/* Unify the values of branch blocks; returns the result type of the if/match. */
static Type *unify_branches(Node *at, Node **blocks, Type **types, int n, int mode, const char *what) {
    Type *u = NULL;
    int i;
    bool mismatch = false;
    for (i = 0; i < n; i++) {
        Type *t = types[i];
        if (block_diverges(blocks[i]) && (t == ty_void || t == NULL)) {
            continue; /* a branch ending in return/break does not contribute */
        }
        if (!u) {
            u = t;
            continue;
        }
        {
            Type *nu = unify(u, t);
            if (!nu || (nu == ty_void) != (u == ty_void)) {
                if (u == ty_void || t == ty_void) {
                    if (mode == MODE_STRICT) {
                        err_at(at, NULL, "%s used as a value, but a branch has no value", what);
                        return ty_error;
                    }
                    return ty_void;
                }
                mismatch = true;
                if (mode == MODE_STRICT) {
                    err_at(at, NULL, "%s branches have different types: %s and %s", what, tn(u), tn(t));
                    return ty_error;
                }
                return ty_void;
            }
            u = nu;
        }
    }
    (void)mismatch;
    if (!u) {
        return ty_void;
    }
    if (u != ty_void && u != ty_error && !ty_has_unknown(u)) {
        for (i = 0; i < n; i++) {
            Node *tail = block_tail(blocks[i]);
            if (tail && tail->type && tail->type != ty_void) {
                coerce(tail, u);
            }
        }
    }
    return u;
}

static Type *check_if(Ctx *c, Node *e, Type *expect, int mode) {
    Type *ct = check_expr(c, e->a, ty_bool);
    Type *types[2];
    Node *blocks[2];
    if (ct != ty_bool && ct != ty_error) {
        err_at(e->a, ct->kind == TY_OPT ? "compare with none: x != none" : NULL, "condition must be bool, found %s",
               tn(ct));
    }
    types[0] = check_block(c, e->b, expect, mode == MODE_STMT ? MODE_STMT : mode);
    blocks[0] = e->b;
    if (!e->c) {
        if (mode == MODE_STRICT) {
            err_at(e, "add an else branch", "if used as a value needs an else branch");
            return ty_error;
        }
        return ty_void;
    }
    types[1] = check_block(c, e->c, expect, mode == MODE_STMT ? MODE_STMT : mode);
    blocks[1] = e->c;
    if (mode == MODE_STMT) {
        return ty_void;
    }
    return unify_branches(e, blocks, types, 2, mode, "if");
}

/* ---------------------------------------------------------------- patterns */

typedef struct {
    bool catch_all;
    bool none;
    bool some_all;
    bool ok_all;
    bool err_all;
    bool t;
    bool f;
    bool *variants;
} Cover;

static bool pattern_irrefutable(Node *p) {
    return p->kind == N_PWILD || (p->kind == N_PBIND);
}

static void check_pattern(Ctx *c, Node *p, Type *t, bool top, bool allow_bind, Cover *cov) {
    p->type = t;
    if (t == ty_error) {
        if (p->kind == N_PBIND) {
            p->local = declare_local(c, p, p->name, ty_error, true);
        }
        return;
    }
    switch (p->kind) {
    case N_PWILD:
        if (cov) {
            cov->catch_all = true;
        }
        return;
    case N_PBIND:
        if (!allow_bind) {
            err_at(p, NULL, "bindings are not allowed in alternative patterns");
            return;
        }
        if (top && t->kind == TY_OPT) {
            /* binding on an optional subject binds the present value */
            p->flag = true;
            p->local = declare_local(c, p, p->name, t->elem, true);
            if (cov) {
                cov->some_all = true;
            }
            return;
        }
        p->local = declare_local(c, p, p->name, t, true);
        if (cov) {
            cov->catch_all = true;
        }
        return;
    case N_PLIT: {
        Type *lt;
        Node *lit = p->a;
        if (lit->kind == N_UNARY) {
            lt = lit->a->kind == N_INT ? ty_int : ty_float;
            lit->type = lt;
            lit->a->type = lt;
        } else if (lit->kind == N_INT) {
            lt = ty_int;
        } else if (lit->kind == N_FLOAT) {
            lt = ty_float;
        } else if (lit->kind == N_STR) {
            lt = ty_str;
        } else if (lit->kind == N_BOOL) {
            lt = ty_bool;
            if (cov) {
                if (lit->ival) {
                    cov->t = true;
                } else {
                    cov->f = true;
                }
            }
        } else {
            lt = ty_error;
        }
        lit->type = lt;
        if (lit->kind == N_INT && lit->ival > (uint64_t)INT64_MAX) {
            err_at(lit, NULL, "integer literal is too large");
        }
        if (lt != t && lt != ty_error) {
            err_at(p, NULL, "pattern of type %s cannot match a value of type %s", tn(lt), tn(t));
        }
        return;
    }
    case N_PRANGE: {
        Type *a = p->a->kind == N_FLOAT || (p->a->kind == N_UNARY && p->a->a->kind == N_FLOAT) ? ty_float : ty_int;
        p->a->type = a;
        p->b->type = a;
        if (p->a->kind == N_UNARY) {
            p->a->a->type = a;
        }
        if (p->b->kind == N_UNARY) {
            p->b->a->type = a;
        }
        if (t != ty_int || a != ty_int) {
            err_at(p, NULL, "range patterns match int values, not %s", tn(t));
        }
        return;
    }
    case N_PVARIANT: {
        int vi;
        Variant *v;
        int i;
        if (t->kind != TY_ENUM) {
            err_at(p, NULL, "variant pattern cannot match a value of type %s", tn(t));
            return;
        }
        if (p->d) {
            Decl *d = lookup_type_decl(c->mod, p->d, p->d->name2, p->d->name, true);
            if (d && d != t->decl) {
                err_at(p, NULL, "pattern of type %s cannot match a value of type %s", d->name, tn(t));
                return;
            }
            if (!d) {
                return;
            }
        }
        vi = find_variant(t, p->name ? p->name : "");
        if (vi < 0) {
            err_at(p, NULL, "enum %s has no variant '%s'", tn(t), p->name ? p->name : "?");
            return;
        }
        p->idx = vi;
        v = &t->variants[vi];
        if (p->flag && p->list.len != v->nfields) {
            err_at(p, NULL, "variant '%s' has %d field%s, but the pattern has %d", v->name, v->nfields,
                   v->nfields == 1 ? "" : "s", p->list.len);
            return;
        }
        {
            bool all = true;
            for (i = 0; i < p->list.len; i++) {
                check_pattern(c, p->list.items[i], v->ftypes[i], false, allow_bind, NULL);
                if (!pattern_irrefutable(p->list.items[i])) {
                    all = false;
                }
            }
            if (cov && all) {
                cov->variants[vi] = true;
            }
        }
        return;
    }
    case N_PNONE:
        if (t->kind != TY_OPT) {
            err_at(p, NULL, "'none' pattern needs an optional value, found %s", tn(t));
            return;
        }
        if (cov) {
            cov->none = true;
        }
        return;
    case N_PSOME:
        if (t->kind != TY_OPT) {
            err_at(p, NULL, "'some' pattern needs an optional value, found %s", tn(t));
            return;
        }
        check_pattern(c, p->a, t->elem, false, allow_bind, NULL);
        if (cov && pattern_irrefutable(p->a)) {
            cov->some_all = true;
        }
        return;
    case N_POK:
    case N_PERR:
        if (t->kind != TY_RES) {
            err_at(p, NULL, "'%s' pattern needs a result value (T!), found %s", p->kind == N_POK ? "ok" : "err",
                   tn(t));
            return;
        }
        if (p->kind == N_POK) {
            if (t->elem == ty_void && p->a->kind == N_PBIND) {
                err_at(p->a, "write ok(_)", "the value of void! cannot be bound");
                return;
            }
            check_pattern(c, p->a, t->elem, false, allow_bind, NULL);
            if (cov && pattern_irrefutable(p->a)) {
                cov->ok_all = true;
            }
        } else {
            check_pattern(c, p->a, ty_str, false, allow_bind, NULL);
            if (cov && pattern_irrefutable(p->a)) {
                cov->err_all = true;
            }
        }
        return;
    case N_POR: {
        int i;
        for (i = 0; i < p->list.len; i++) {
            check_pattern(c, p->list.items[i], t, top, false, cov);
        }
        return;
    }
    default:
        err_at(p, NULL, "invalid pattern");
        return;
    }
}

static Type *check_match(Ctx *c, Node *e, Type *expect, int mode) {
    Type *st = check_expr(c, e->a, NULL);
    Cover cov;
    Node **blocks;
    Type **types;
    int i;
    int n = e->list.len;
    memset(&cov, 0, sizeof cov);
    if (st == ty_void) {
        err_at(e->a, NULL, "match subject has no value");
        st = ty_error;
    }
    if (st->kind == TY_ENUM) {
        type_complete(st);
        cov.variants = (bool *)xcalloc((size_t)st->nvariants + 1, sizeof(bool));
    }
    blocks = (Node **)xcalloc((size_t)n + 1, sizeof(Node *));
    types = (Type **)xcalloc((size_t)n + 1, sizeof(Type *));
    for (i = 0; i < n; i++) {
        Node *arm = e->list.items[i];
        push_scope(c, false);
        check_pattern(c, arm->a, st, true, true, &cov);
        types[i] = arm->b ? check_block(c, arm->b, expect, mode) : ty_void;
        blocks[i] = arm->b;
        pop_scope(c);
    }
    /* exhaustiveness */
    if (st != ty_error && !cov.catch_all) {
        const char *missing = NULL;
        if (st->kind == TY_ENUM) {
            for (i = 0; i < st->nvariants; i++) {
                if (!cov.variants[i]) {
                    missing = xfmt(".%s", st->variants[i].name);
                    break;
                }
            }
        } else if (st == ty_bool) {
            if (!cov.t) {
                missing = "true";
            } else if (!cov.f) {
                missing = "false";
            }
        } else if (st->kind == TY_OPT) {
            if (!cov.none) {
                missing = "none";
            } else if (!cov.some_all) {
                missing = "a value";
            }
        } else if (st->kind == TY_RES) {
            if (!cov.ok_all) {
                missing = "ok(...)";
            } else if (!cov.err_all) {
                missing = "err(...)";
            }
        } else {
            missing = "_";
        }
        if (missing) {
            if (str_eq(missing, "_")) {
                err_at(e, "add a '_ =>' arm for the remaining values", "match is not exhaustive");
            } else {
                err_at(e, "add the missing case or a '_ =>' arm", "match is not exhaustive: %s is not handled",
                       missing);
            }
        }
    }
    if (mode == MODE_STMT || n == 0) {
        return ty_void;
    }
    return unify_branches(e, blocks, types, n, mode, "match");
}

/* ---------------------------------------------------------------- expression dispatcher */

static Type *check_expr_inner(Ctx *c, Node *e, Type *expect, int mode) {
    switch (e->kind) {
    case N_INT:
        if (e->ival > (uint64_t)INT64_MAX) {
            err_at(e, "int is a signed 64-bit integer", "integer literal is too large");
        }
        return ty_int;
    case N_FLOAT:
        return ty_float;
    case N_BOOL:
        return ty_bool;
    case N_STR:
        return ty_str;
    case N_NONE:
        if (expect && expect->kind == TY_OPT) {
            return ty_none;
        }
        return ty_none;
    case N_INTERP: {
        int i;
        for (i = 0; i < e->list.len; i++) {
            Node *p = e->list.items[i];
            Type *t;
            if (p->kind == N_STR && (i % 2) == 0) {
                p->type = ty_str;
                continue;
            }
            t = check_expr(c, p, NULL);
            if (!is_interpolatable(t)) {
                err_at(p, t->kind == TY_OPT ? "unwrap it first with match or .or(default)" : NULL,
                       "cannot interpolate a value of type %s", tn(t));
            }
        }
        return ty_str;
    }
    case N_IDENT:
        return check_ident(c, e);
    case N_UNARY: {
        Type *t;
        if (e->op == T_MINUS && e->a->kind == N_INT && !e->a->paren) {
            e->a->type = ty_int;
            if (e->a->ival > (uint64_t)INT64_MAX + 1) {
                err_at(e->a, NULL, "integer literal is too large");
            }
            return ty_int;
        }
        t = check_expr(c, e->a, NULL);
        if (t == ty_error) {
            return ty_error;
        }
        if (e->op == T_MINUS) {
            if (t != ty_int && t != ty_float) {
                err_at(e, NULL, "cannot negate %s", tn(t));
                return ty_error;
            }
            return t;
        }
        if (e->op == T_BANG) {
            if (t != ty_bool) {
                err_at(e, NULL, "operator ! needs a bool, found %s", tn(t));
                return ty_error;
            }
            return ty_bool;
        }
        if (t != ty_int) {
            err_at(e, NULL, "operator ~ needs an int, found %s", tn(t));
            return ty_error;
        }
        return ty_int;
    }
    case N_BINARY: {
        Type *l = check_expr(c, e->a, NULL);
        Type *r = check_expr(c, e->b, (e->op == T_EQ || e->op == T_NE) && l != ty_none ? l : NULL);
        if (l == ty_none && r != ty_none && (e->op == T_EQ || e->op == T_NE)) {
            /* none == x */
        }
        if ((e->op == T_EQ || e->op == T_NE) && l->kind == TY_OPT && r->kind != TY_OPT && r != ty_none &&
            r != ty_error) {
            err_at(e, "compare with none, or unwrap with match / .or(default)", "cannot compare %s and %s", tn(l),
                   tn(r));
            return ty_error;
        }
        return check_binary_types(e, e->op, l, r);
    }
    case N_RANGE: {
        Type *a = check_expr(c, e->a, ty_int);
        Type *b = check_expr(c, e->b, ty_int);
        if ((a != ty_int && a != ty_error) || (b != ty_int && b != ty_error)) {
            Type *bad = (a != ty_int && a != ty_error) ? a : b;
            err_at(e, NULL, "range bounds must be int, found %s", tn(bad));
            return ty_error;
        }
        return ty_range;
    }
    case N_CALL:
        return check_call(c, e, expect);
    case N_INDEX:
        return check_index(c, e);
    case N_FIELD:
        return check_field(c, e, expect);
    case N_STRUCTLIT:
        return check_structlit(c, e, expect);
    case N_LIST:
        return check_list(c, e, expect);
    case N_MAP:
        return check_map(c, e, expect);
    case N_IF:
        return check_if(c, e, expect, mode);
    case N_MATCH:
        return check_match(c, e, expect, mode);
    case N_TRY: {
        Type *t = check_expr(c, e->a, NULL);
        if (t == ty_error) {
            return ty_error;
        }
        if (t->kind != TY_RES) {
            err_at(e, "try works on results (T!)", "cannot use try on a value of type %s", tn(t));
            return ty_error;
        }
        if (c->fn) {
            Node *marker = node_new(N_RETURN, e->file, e->line, e->col, e->len);
            marker->type = ty_errany;
            marker->flag = true; /* implicit: from try */
            vec_push(&c->fn->rets, marker);
        }
        return t->elem;
    }
    case N_COERCE:
        return e->type;
    default:
        err_at(e, NULL, "expected an expression");
        return ty_error;
    }
}

static Type *check_expr_mode(Ctx *c, Node *e, Type *expect, int mode) {
    Type *t = check_expr_inner(c, e, expect, mode);
    if (e->kind != N_COERCE) {
        e->type = t;
    }
    if (t && t->kind == TY_PTR && !c->unsafe_depth && e->kind != N_FIELD && e->kind != N_CALL) {
        err_at(e, "wrap it in unsafe { ... }", "raw pointers can only be used inside unsafe blocks");
    }
    return e->type;
}

static Type *check_expr(Ctx *c, Node *e, Type *expect) {
    return check_expr_mode(c, e, expect, MODE_STRICT);
}

/* ---------------------------------------------------------------- statements */

/* Check an assignment target; returns its type. Sets flags for codegen. */
static Type *check_lvalue(Ctx *c, Node *e, bool *through_heap, bool is_compound) {
    switch (e->kind) {
    case N_IDENT: {
        Local *l = lookup_local(c, e->name);
        if (!l) {
            Decl *d = (Decl *)strmap_get(&c->mod->decls, e->name);
            if (d) {
                err_at(e, NULL, "cannot assign to '%s'", e->name);
            } else {
                err_at(e, NULL, "unknown name '%s'", e->name);
            }
            return ty_error;
        }
        e->rk = RK_LOCAL;
        e->local = l;
        e->type = l->type;
        return l->type;
    }
    case N_FIELD: {
        Type *bt = check_lvalue(c, e->a, through_heap, false);
        int i;
        if (bt == ty_error) {
            return ty_error;
        }
        if (bt->kind != TY_STRUCT) {
            err_at(e, NULL, "%s has no field '%s'", tn(bt), e->name);
            return ty_error;
        }
        type_complete(bt);
        for (i = 0; i < bt->nfields; i++) {
            if (str_eq(bt->fnames[i], e->name)) {
                e->idx = i;
                e->type = bt->ftypes[i];
                return e->type;
            }
        }
        err_at(e, NULL, "%s has no field '%s'", tn(bt), e->name);
        return ty_error;
    }
    case N_INDEX: {
        Type *bt = check_lvalue(c, e->a, through_heap, false);
        if (bt == ty_error) {
            check_expr(c, e->b, NULL);
            return ty_error;
        }
        *through_heap = true;
        if (bt->kind == TY_LIST) {
            Type *it = check_expr(c, e->b, ty_int);
            if (it != ty_int && it != ty_error) {
                err_at(e->b, NULL, "index must be int, found %s", tn(it));
            }
            e->type = bt->elem;
            return bt->elem;
        }
        if (bt->kind == TY_MAP) {
            check_expr(c, e->b, bt->key);
            coerce_or_err(e->b, bt->key, "map key");
            e->flag = true; /* map store */
            if (is_compound) {
                err_at(e, "read the value with match first, then assign", "compound assignment to a map entry is not supported");
                return ty_error;
            }
            e->type = bt->elem;
            return bt->elem;
        }
        if (bt == ty_str) {
            err_at(e, "strings are immutable", "cannot assign to a string byte");
            return ty_error;
        }
        err_at(e->a, NULL, "%s cannot be indexed", tn(bt));
        return ty_error;
    }
    default:
        err_at(e, NULL, "cannot assign to this expression");
        return ty_error;
    }
}

static Local *lvalue_root(Node *e) {
    while (e->kind == N_FIELD || e->kind == N_INDEX) {
        e = e->a;
    }
    return e->kind == N_IDENT ? e->local : NULL;
}

static int compound_binop(int op) {
    switch (op) {
    case T_PLUSEQ: return T_PLUS;
    case T_MINUSEQ: return T_MINUS;
    case T_STAREQ: return T_STAR;
    case T_SLASHEQ: return T_SLASH;
    case T_PERCENTEQ: return T_PERCENT;
    default: return 0;
    }
}

static void check_decl_value(Ctx *c, Node *s, const char *name, Node *texpr, Node *val, bool is_let) {
    Type *t = NULL;
    Type *vt;
    if (texpr) {
        TCtx tc;
        memset(&tc, 0, sizeof tc);
        tc.mod = c->mod;
        tc.tps = c->tps;
        tc.targs = c->targs;
        tc.ntp = c->ntp;
        t = resolve_type(&tc, texpr);
        if (t == ty_void) {
            err_at(texpr, NULL, "a variable cannot be void");
            t = ty_error;
        }
        if (t->kind == TY_PTR && !c->unsafe_depth) {
            err_at(texpr, "wrap it in unsafe { ... }", "raw pointers can only be used inside unsafe blocks");
        }
    }
    vt = val ? check_expr(c, val, t) : ty_error;
    if (!t) {
        if (vt == ty_void) {
            err_at(val, NULL, "cannot assign: the expression has no value");
            vt = ty_error;
        } else if (ty_has_unknown(vt)) {
            err_at(val, xfmt("add a type: %s: %s = ...", name,
                             vt == ty_none ? "int?" : vt->kind == TY_MAP ? "{str: int}" : vt == ty_errany ? "int!" : "[int]"),
                   "cannot infer the type of '%s'", name);
            vt = ty_error;
        }
        t = vt;
    } else if (val) {
        coerce_or_err(val, t, xfmt("cannot assign to '%s'", name));
    }
    s->local = declare_local(c, s, name, t, is_let);
}

static void check_assign(Ctx *c, Node *s) {
    Node *lhs = s->a;
    if (lhs->kind == N_IDENT && s->op == T_ASSIGN && !lookup_local(c, lhs->name)) {
        Decl *d = (Decl *)strmap_get(&c->mod->decls, lhs->name);
        if (d && (d->kind == D_CONST || d->kind == D_FN)) {
            err_at(lhs, NULL, "cannot assign to %s '%s'", d->kind == D_CONST ? "constant" : "function", lhs->name);
            check_expr(c, s->b, NULL);
            return;
        }
        if (strmap_get(&c->mod->imports, lhs->name)) {
            err_at(lhs, NULL, "'%s' is a module name", lhs->name);
            check_expr(c, s->b, NULL);
            return;
        }
        /* first assignment declares the variable */
        s->flag = true;
        check_decl_value(c, s, lhs->name, NULL, s->b, false);
        lhs->local = s->local;
        lhs->rk = RK_LOCAL;
        lhs->type = s->local->type;
        return;
    }
    {
        bool heap = false;
        Type *lt = check_lvalue(c, lhs, &heap, s->op != T_ASSIGN);
        Local *root = lvalue_root(lhs);
        Type *rt;
        if (root && !heap) {
            if (root->is_self && lhs->kind != N_IDENT) {
                /* allowed: self is a local copy */
            }
            if (root->is_param || root->is_let) {
                if (lhs->kind == N_IDENT) {
                    err_at(lhs, root->is_param ? "parameters are immutable; copy it into a new variable"
                                               : "declare it without 'let' to make it mutable",
                           "cannot assign to %s '%s'", root->is_param ? "parameter" : "immutable variable",
                           root->name);
                } else {
                    err_at(lhs, root->is_param ? "parameters are immutable; copy it into a new variable"
                                               : "declare it without 'let' to make it mutable",
                           "cannot assign to a field of %s '%s'", root->is_param ? "parameter" : "immutable variable",
                           root->name);
                }
            }
        }
        if (lt == ty_error) {
            check_expr(c, s->b, NULL);
            return;
        }
        if (s->op == T_ASSIGN) {
            check_expr(c, s->b, lt);
            if (s->b->type != ty_error && !coerce(s->b, lt)) {
                if (lhs->kind == N_IDENT) {
                    err_at(s->b, "a variable keeps the type of its first assignment",
                           "cannot assign %s to '%s', which has type %s", tn(s->b->type), lhs->name, tn(lt));
                } else {
                    err_at(s->b, NULL, "cannot assign %s to a place of type %s", tn(s->b->type), tn(lt));
                }
            }
        } else {
            int bop = compound_binop(s->op);
            Type *res;
            rt = check_expr(c, s->b, lt);
            res = check_binary_types(s, bop, lt, rt);
            if (res != ty_error && res != lt) {
                err_at(s, NULL, "result of %s is %s, but the variable has type %s", tok_name((TokKind)s->op), tn(res),
                       tn(lt));
            }
        }
    }
}

static Type *check_block(Ctx *c, Node *b, Type *expect, int mode) {
    int i;
    Type *t = ty_void;
    if (!b) {
        return ty_void;
    }
    push_scope(c, false);
    for (i = 0; i < b->list.len; i++) {
        bool last = i == b->list.len - 1;
        Node *s = b->list.items[i];
        check_stmt(c, s, expect, mode, last);
        if (last && s->kind == N_EXPRSTMT) {
            t = s->a->type ? s->a->type : ty_void;
        }
    }
    pop_scope(c);
    b->type = t;
    return t;
}

/* for (t in Color): the loop runs over the list [Color.red, Color.green, ...]. */
static bool rewrite_enum_loop(Ctx *c, Node *s) {
    Decl *td = as_type_decl(c, s->a);
    Type *et;
    Node *lst;
    int i;
    if (!td || td->kind != D_ENUM) {
        return true;
    }
    if (td->ntparams) {
        err_at(s->a, NULL, "cannot iterate over the generic enum '%s'", td->name);
        return false;
    }
    et = decl_type_noargs(td);
    if (!is_plain_enum(et)) {
        err_at(s->a, "only an enum whose variants have no fields can be iterated",
               "cannot iterate over enum '%s'", td->name);
        return false;
    }
    lst = node_new(N_LIST, s->a->file, s->a->line, s->a->col, s->a->len);
    for (i = 0; i < et->nvariants; i++) {
        Node *v = node_new(N_FIELD, s->a->file, s->a->line, s->a->col, s->a->len);
        v->a = node_clone(s->a);
        v->name = et->variants[i].name;
        nl_push(&lst->list, v);
    }
    s->a = lst;
    return true;
}

static void check_for(Ctx *c, Node *s) {
    Type *it = rewrite_enum_loop(c, s) ? check_expr(c, s->a, NULL) : ty_error;
    Type *vt = ty_error;
    Type *kt = NULL;
    push_scope(c, false);
    if (it == ty_range) {
        vt = ty_int;
        if (s->name2) {
            err_at(s->d, NULL, "a range loop has a single variable");
        }
    } else if (it->kind == TY_LIST) {
        vt = it->elem;
        if (s->name2) {
            kt = ty_int;
        }
    } else if (it->kind == TY_MAP) {
        if (s->name2) {
            kt = it->key;
            vt = it->elem;
        } else {
            vt = it->key;
        }
    } else if (it == ty_str) {
        err_at(s->a, "iterate bytes with for (i in 0..<len(s)) or characters with string.chars(s)",
               "cannot iterate over a str directly");
    } else if (it != ty_error) {
        err_at(s->a, NULL, "cannot iterate over a value of type %s", tn(it));
    }
    if (s->name2) {
        s->local2 = declare_local(c, s->d, s->name2, kt ? kt : ty_error, true);
    }
    if (s->name) {
        s->local = declare_local(c, s->d, s->name, vt, true);
    }
    c->loops++;
    check_block(c, s->b, NULL, MODE_STMT);
    c->loops--;
    pop_scope(c);
}

static void check_stmt(Ctx *c, Node *s, Type *expect_tail, int mode, bool is_last) {
    switch (s->kind) {
    case N_EXPRSTMT: {
        int m = is_last ? mode : MODE_STMT;
        Type *t;
        if (m == MODE_STMT && (s->a->kind == N_IF || s->a->kind == N_MATCH)) {
            t = check_expr_mode(c, s->a, NULL, MODE_STMT);
        } else if (m == MODE_SOFT && (s->a->kind == N_IF || s->a->kind == N_MATCH)) {
            t = check_expr_mode(c, s->a, expect_tail, MODE_SOFT);
        } else {
            t = check_expr_mode(c, s->a, is_last ? expect_tail : NULL, m == MODE_STMT ? MODE_STRICT : m);
        }
        (void)t;
        return;
    }
    case N_LET:
        if (!s->name) {
            return;
        }
        check_decl_value(c, s, s->name, s->a, s->b, s->flag);
        return;
    case N_ASSIGN:
        check_assign(c, s);
        return;
    case N_RETURN:
        if (!c->fn) {
            err_at(s, NULL, "return outside of a function");
            return;
        }
        if (s->a) {
            Type *rt = c->fn->state == 1 ? c->fn->ret : NULL;
            check_expr(c, s->a, rt);
            if (s->a->type == ty_void) {
                err_at(s->a, NULL, "return value has no value");
                s->a->type = ty_error;
            }
        }
        vec_push(&c->fn->rets, s);
        return;
    case N_BREAK:
    case N_CONTINUE:
        if (!c->loops) {
            err_at(s, NULL, "'%s' outside of a loop", s->kind == N_BREAK ? "break" : "continue");
        }
        return;
    case N_WHILE: {
        Type *ct = check_expr(c, s->a, ty_bool);
        if (ct != ty_bool && ct != ty_error) {
            err_at(s->a, NULL, "condition must be bool, found %s", tn(ct));
        }
        c->loops++;
        check_block(c, s->b, NULL, MODE_STMT);
        c->loops--;
        return;
    }
    case N_FOR:
        check_for(c, s);
        return;
    case N_UNSAFE:
        c->unsafe_depth++;
        check_block(c, s->a, NULL, MODE_STMT);
        c->unsafe_depth--;
        return;
    default:
        err_at(s, NULL, "invalid statement");
        return;
    }
}

/* ---------------------------------------------------------------- functions */

static FnInst *get_inst(Decl *d, Type **targs, Module *emit_mod, Node *at) {
    int i;
    int j;
    FnInst *fi;
    TCtx tc;
    Node *fn = d->node;
    for (i = 0; i < d->insts.len; i++) {
        fi = (FnInst *)d->insts.items[i];
        if (d->ntparams) {
            if (fi->emit_mod != emit_mod) {
                continue;
            }
            for (j = 0; j < d->ntparams; j++) {
                if (fi->targs[j] != targs[j]) {
                    break;
                }
            }
            if (j < d->ntparams) {
                continue;
            }
        }
        return fi;
    }
    if (d->insts.len > 2000) {
        err_at(at, NULL, "too many instantiations of '%s' (infinite generic recursion?)", d->name);
        return NULL;
    }
    fi = (FnInst *)xcalloc(1, sizeof(FnInst));
    fi->decl = d;
    fi->ntargs = d->ntparams;
    if (d->ntparams) {
        fi->targs = (Type **)xmalloc((size_t)d->ntparams * sizeof(Type *));
        memcpy(fi->targs, targs, (size_t)d->ntparams * sizeof(Type *));
        fi->node = node_clone(fn);
        fi->emit_mod = emit_mod;
    } else {
        fi->node = fn;
        fi->emit_mod = d->mod;
    }
    vec_push(&d->insts, fi);
    vec_push(&prog.fninsts, fi);
    memset(&tc, 0, sizeof tc);
    tc.mod = d->mod;
    tc.tps = d->tparams;
    tc.targs = fi->targs;
    tc.ntp = d->ntparams;
    fi->nparams = fn->list.len;
    fi->ptypes = (Type **)xcalloc((size_t)fi->nparams + 1, sizeof(Type *));
    fi->params = (Local **)xcalloc((size_t)fi->nparams + 1, sizeof(Local *));
    for (i = 0; i < fn->list.len; i++) {
        Node *p = fn->list.items[i];
        Type *pt;
        Local *l = (Local *)xcalloc(1, sizeof(Local));
        if (p->flag && !d->recv_decl) {
            if (!d->recv) {
                err_at(p, "declare a method as fn Type.name(self)", "'self' is only allowed as the first parameter of a method");
            }
            pt = ty_error;
            l->is_self = true;
        } else if (p->flag) {
            Decl *rd = d->recv_decl;
            Type **args = NULL;
            if (rd->ntparams) {
                args = fi->targs;
            }
            pt = ty_named(rd->kind == D_STRUCT ? TY_STRUCT : rd->kind == D_ENUM ? TY_ENUM : TY_EXTERN, rd, args,
                          rd->ntparams);
            l->is_self = true;
            fi->recv_type = pt;
        } else {
            pt = resolve_type(&tc, p->a);
            if (pt == ty_void) {
                err_at(p->a, NULL, "a parameter cannot be void");
                pt = ty_error;
            }
        }
        for (j = 0; j < i; j++) {
            if (str_eq(fn->list.items[j]->name, p->name)) {
                err_at(p, NULL, "duplicate parameter '%s'", p->name);
            }
        }
        fi->ptypes[i] = pt;
        l->name = p->name;
        l->cname = c_ident(p->name);
        l->type = pt;
        l->is_param = true;
        l->is_let = true;
        fi->params[i] = l;
    }
    if (fn->a) {
        fi->ret = resolve_type(&tc, fn->a);
        fi->state = 1;
    } else if (d->is_extern) {
        fi->ret = ty_void;
        fi->state = 1;
    }
    return fi;
}

static void check_fn_body(FnInst *fi);

static Type *fn_ret_type(FnInst *fi, Node *at) {
    if (fi->state == 1 || fi->state == 3) {
        return fi->ret;
    }
    if (fi->state == 2) {
        err_at(at, xfmt("add a return type: fn %s(...) -> T", fi->decl->name),
               "cannot infer the return type of recursive function '%s'", fi->decl->name);
        return ty_error;
    }
    check_fn_body(fi);
    return fi->ret ? fi->ret : ty_error;
}

static bool is_main_decl(Decl *d) {
    return d->mod->is_entry && !d->recv && str_eq(d->name, "main");
}

static void check_fn_body(FnInst *fi) {
    Ctx c;
    Node *fn = fi->node;
    Decl *d = fi->decl;
    bool annotated = fi->state == 1;
    Type *bt;
    Node *tail;
    int i;
    if (fi->checked) {
        return;
    }
    fi->checked = true;
    if (d->is_extern) {
        fi->state = 3;
        return;
    }
    if (!annotated) {
        fi->state = 2;
    }
    memset(&c, 0, sizeof c);
    c.mod = d->mod;
    c.fn = fi;
    c.tps = d->tparams;
    c.targs = fi->targs;
    c.ntp = d->ntparams;
    push_scope(&c, true);
    for (i = 0; i < fi->nparams; i++) {
        strmap_set(&c.scope->vars, fi->params[i]->name, fi->params[i]);
    }
    bt = check_block(&c, fn->b, annotated ? fi->ret : NULL, MODE_SOFT);
    pop_scope(&c);
    tail = block_tail(fn->b);
    if (tail && (tail->type == ty_void || !tail->type)) {
        tail = NULL;
    }
    if (is_main_decl(d) && !annotated && tail && tail->type != ty_int) {
        tail = NULL;
        bt = ty_void;
    }
    if (!annotated) {
        Type *u = NULL;
        bool bad = false;
        bool tail_void_reachable = !tail && !block_diverges(fn->b);
        for (i = 0; i < fi->rets.len; i++) {
            Node *r = (Node *)fi->rets.items[i];
            Type *t = r->flag ? ty_errany : (r->a ? r->a->type : ty_void);
            Type *nu;
            if (!u) {
                u = t;
                continue;
            }
            nu = unify(u, t);
            if (!nu || (u == ty_void) != (t == ty_void && nu == ty_void)) {
                if (u == ty_void && t == ty_errany) {
                    nu = ty_res(ty_void);
                } else if (t == ty_void && (u == ty_errany || (u->kind == TY_RES && u->elem == ty_void))) {
                    nu = ty_res(ty_void);
                } else if (!nu) {
                    err_at(r->a ? r->a : r, NULL, "'%s' returns %s here but %s elsewhere", d->name, tn(t), tn(u));
                    bad = true;
                    break;
                }
            }
            u = nu;
        }
        if (!bad) {
            Type *tt = tail ? tail->type : (tail_void_reachable || !u ? ty_void : NULL);
            if (tt) {
                if (!u) {
                    u = tt;
                } else {
                    Type *nu = unify(u, tt);
                    if (tt == ty_void && (u == ty_errany || (u->kind == TY_RES && u->elem == ty_void))) {
                        nu = ty_res(ty_void);
                    } else if (u == ty_void && tt == ty_errany) {
                        nu = ty_res(ty_void);
                    } else if (tt == ty_void && u != ty_void) {
                        /* falls off the end without a value after returning one */
                        if (!nu || nu != ty_void) {
                            err_at(fn->b->c ? fn->b->c : fn, xfmt("end '%s' with a value of type %s", d->name, tn(u)),
                                   "'%s' returns %s but can reach its end without a value", d->name, tn(u));
                            bad = true;
                        }
                    }
                    if (!bad && !nu) {
                        err_at(tail, NULL, "'%s' returns %s here but %s elsewhere", d->name, tn(tt), tn(u));
                        bad = true;
                    }
                    if (!bad) {
                        u = nu;
                    }
                }
            }
        }
        if (bad || !u) {
            u = bad ? ty_error : ty_void;
        }
        if (u == ty_errany) {
            u = ty_res(ty_void);
        }
        if (ty_has_unknown(u)) {
            err_at(fn, xfmt("add a return type: fn %s(...) -> T", d->name), "cannot infer the return type of '%s'",
                   d->name);
            u = ty_error;
        }
        fi->ret = u;
    } else {
        /* annotated: falling off the end must produce the declared type */
        Type *r = fi->ret;
        if (!tail && r != ty_void && r != ty_error && !block_diverges(fn->b) &&
            !(r->kind == TY_RES && r->elem == ty_void)) {
            Node *last = fn->b && fn->b->list.len ? fn->b->list.items[fn->b->list.len - 1] : NULL;
            bool ok_end = false;
            if (last && last->kind == N_EXPRSTMT && (last->a->kind == N_IF || last->a->kind == N_MATCH) &&
                last->a->type && last->a->type != ty_void) {
                ok_end = true;
            }
            if (last && last->kind == N_EXPRSTMT && (last->a->kind == N_IF || last->a->kind == N_MATCH)) {
                /* if/match whose every branch returns */
                ok_end = ok_end || last->a->type == ty_void;
            }
            if (!ok_end) {
                err_at(fn->b && fn->b->c ? fn->b->c : fn, xfmt("end '%s' with a value of type %s", d->name, tn(r)),
                       "'%s' must return %s but can reach its end without a value", d->name, tn(r));
            }
        }
    }
    /* coerce returns and tail */
    for (i = 0; i < fi->rets.len; i++) {
        Node *r = (Node *)fi->rets.items[i];
        if (r->flag) {
            if (fi->ret->kind != TY_RES && fi->ret != ty_error) {
                err_at(r, xfmt("declare '%s' to return a result, e.g. -> %s!", d->name,
                               fi->ret == ty_void ? "void" : tn(fi->ret)),
                       "try can only be used in a function that returns a result");
            }
            continue;
        }
        if (r->a) {
            if (fi->ret == ty_void) {
                err_at(r->a, NULL, "'%s' does not return a value", d->name);
            } else {
                coerce_or_err(r->a, fi->ret, "return value");
            }
        } else if (fi->ret != ty_void && fi->ret != ty_error && !(fi->ret->kind == TY_RES && fi->ret->elem == ty_void)) {
            err_at(r, NULL, "'%s' must return a value of type %s", d->name, tn(fi->ret));
        }
    }
    if (tail && fi->ret != ty_void && fi->ret != ty_error) {
        if (tail->type != fi->ret && !coerce(tail, fi->ret)) {
            if (annotated && (tail->kind == N_IF || tail->kind == N_MATCH)) {
                /* branches already reported */
            }
            err_at(tail, NULL, "'%s' must return %s, found %s", d->name, tn(fi->ret), tn(tail->type));
        }
    }
    (void)bt;
    fn->type = fi->ret;
    fi->state = 3;
}

/* ---------------------------------------------------------------- program */

bool check_module_ok = false;

static void check_main(Module *m) {
    Decl *d = (Decl *)strmap_get(&m->decls, "main");
    FnInst *fi;
    if (!d && check_module_ok) {
        return; /* taz check on a file meant to be imported */
    }
    if (!d || d->kind != D_FN) {
        diag_error(m->file, 1, 1, 1, "add fn main() { ... }", "program has no main function");
        return;
    }
    if (d->node->list.len) {
        err_at(d->node, "read arguments with os.args()", "main takes no parameters");
        return;
    }
    if (d->ntparams) {
        err_at(d->node, NULL, "main cannot be generic");
        return;
    }
    fi = get_inst(d, NULL, m, d->node);
    check_fn_body(fi);
    if (fi->ret != ty_void && fi->ret != ty_int && fi->ret != ty_error &&
        !(fi->ret->kind == TY_RES && fi->ret->elem == ty_void)) {
        err_at(d->node, "main returns nothing, an int exit code, or void!", "main cannot return %s", tn(fi->ret));
    }
}

bool check_program(void) {
    int i;
    int j;
    for (i = 0; i < prog.modules.len; i++) {
        Module *m = (Module *)prog.modules.items[i];
        for (j = 0; j < m->order.len; j++) {
            Decl *d = (Decl *)m->order.items[j];
            if ((d->kind == D_STRUCT || d->kind == D_ENUM) && d->ntparams == 0) {
                Type *t = decl_type_noargs(d);
                type_complete(t);
                if (contains_type(t, t, 0)) {
                    err_at(d->node, "store it in a list to break the cycle, e.g. children: [Node]",
                           "type '%s' contains itself", d->name);
                }
            } else if (d->kind == D_STRUCT || d->kind == D_ENUM) {
                Type *t = d->kind == D_ENUM ? generic_enum_placeholder(d) : NULL;
                if (!t) {
                    Type **args = (Type **)xmalloc((size_t)d->ntparams * sizeof(Type *));
                    int k;
                    for (k = 0; k < d->ntparams; k++) {
                        args[k] = ty_param(d->tparams[k]);
                    }
                    t = ty_named(TY_STRUCT, d, args, d->ntparams);
                    type_complete(t);
                }
            } else if (d->kind == D_CONST || d->kind == D_CCONST) {
                check_const(d);
            } else if (d->kind == D_CFN) {
                TCtx tc;
                int k;
                memset(&tc, 0, sizeof tc);
                tc.mod = m;
                tc.in_impc = true;
                for (k = 0; k < d->node->list.len; k++) {
                    if (d->node->list.items[k]->a) {
                        resolve_type(&tc, d->node->list.items[k]->a);
                    }
                }
                if (d->node->a) {
                    resolve_type(&tc, d->node->a);
                }
            }
        }
    }
    if (diag_errors) {
        return false;
    }
    for (i = 0; i < prog.modules.len; i++) {
        Module *m = (Module *)prog.modules.items[i];
        for (j = 0; j < m->order.len; j++) {
            Decl *d = (Decl *)m->order.items[j];
            if (d->kind == D_FN && d->ntparams == 0 && !(d->recv_decl == NULL && d->recv)) {
                FnInst *fi = get_inst(d, NULL, m, d->node);
                if (fi) {
                    check_fn_body(fi);
                }
            }
        }
    }
    check_main(prog.entry);
    /* generic instances discovered while checking (their bodies may create more) */
    for (i = 0; i < prog.fninsts.len; i++) {
        check_fn_body((FnInst *)prog.fninsts.items[i]);
    }
    return diag_errors == 0;
}
