/* Lowering and C code generation.

   One .c and one .h per Taz module that has reachable code. Expressions are
   lowered to C expressions plus the statements they need (temporaries `_tN`),
   evaluated left to right. Reference counting is explicit:
   - an expression is either borrowed (no reference held) or owned (+1);
   - owned temporaries are registered in the innermost level (statement,
     block, loop, function) and released when that level ends, or on
     return / break / continue for every level being left;
   - sinks (variables, fields, returns, constructors) take ownership, so a
     borrowed value is retained when it is stored.
   Container instantiations use the TZ_* macros of tz_runtime.h. */
#include "taz.h"

/* ================================================================ types */

static bool is_rc(Type *t) {
    return t && t->kind != TY_ERROR && ty_is_rc(t);
}

static const char *ct(Type *t) {
    return ty_c(t);
}

static const char *mg(Type *t) {
    return ty_mangle(t);
}

static bool is_void(Type *t) {
    return !t || t == ty_void;
}

static const char *rc_fn(Type *t, bool retain) {
    if (t->kind == TY_STR) {
        return retain ? "tz_str_retain" : "tz_str_release";
    }
    return xfmt("tz_%s_%s", mg(t), retain ? "retain" : "release");
}

static const char *zero_of(Type *t) {
    switch (t->kind) {
    case TY_INT:
    case TY_CSCALAR:
        return "0";
    case TY_FLOAT:
        return "0.0";
    case TY_BOOL:
        return "false";
    case TY_LIST:
    case TY_MAP:
    case TY_PTR:
        return "NULL";
    case TY_EXTERN:
        return t->decl->kind == D_CTYPE ? "{0}" : "NULL";
    default:
        return "{0}";
    }
}

/* Mangled names predefined (with all four guards) by tz_runtime.h. */
static bool predefined(Type *t) {
    static const char *const names[] = {"list_str", "list_int", "list_float", "list_bool", "opt_int",
                                        "opt_float", "opt_bool", "opt_str", "opt_list_str", "res_void",
                                        "res_int", "res_float", "res_bool", "res_str", "res_list_str",
                                        "map_str_str", NULL};
    const char *m = mg(t);
    int i;
    for (i = 0; names[i]; i++) {
        if (str_eq(names[i], m)) {
            return true;
        }
    }
    return false;
}

/* ================================================================ text helpers */

static char *c_quote(const char *s, int64_t n) {
    Buf b;
    int64_t i;
    buf_init(&b);
    buf_putc(&b, '"');
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            buf_putc(&b, '\\');
            buf_putc(&b, (char)c);
        } else if (c == '\n') {
            buf_puts(&b, "\\n");
        } else if (c == '\t') {
            buf_puts(&b, "\\t");
        } else if (c == '\r') {
            buf_puts(&b, "\\r");
        } else if (c == '?' && i > 0 && s[i - 1] == '?') {
            buf_puts(&b, "\\?"); /* no trigraphs */
        } else if (c >= 32 && c < 127) {
            buf_putc(&b, (char)c);
        } else {
            buf_printf(&b, "\\%03o", (unsigned)c);
        }
    }
    buf_putc(&b, '"');
    return buf_take(&b);
}

static char *c_cstr(const char *s) {
    return c_quote(s, (int64_t)strlen(s));
}

static char *str_lit(const char *s, int64_t n) {
    return xfmt("tz_str_lit(%s, %lld)", c_quote(s, n), (long long)n);
}

static bool is_idch(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

/* A name or a field path (x, _t1, p.name, _t2->x): stable and cheap. */
static bool simple(const char *c) {
    const char *p = c;
    if (!*p || !is_idch(*p) || (*p >= '0' && *p <= '9')) {
        return false;
    }
    for (; *p; p++) {
        if (is_idch(*p) || *p == '.') {
            continue;
        }
        if (p[0] == '-' && p[1] == '>') {
            p++;
            continue;
        }
        return false;
    }
    return true;
}

/* A float or int literal whose value is zero ("0", "0.0", "0e0", "-0.0"). */
static bool is_zero_lit(const char *c) {
    const char *p = c;
    bool digit = false;
    if (*p == '-') {
        p++;
    }
    for (; *p == '0' || *p == '.'; p++) {
        digit = digit || *p == '0';
    }
    if (*p == 'e' || *p == 'E') {
        p++;
        if (*p == '+' || *p == '-') {
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            p++;
        }
    }
    return digit && *p == '\0';
}

static bool is_num_lit(const char *c) {
    const char *p = c;
    if (*p == '-') {
        p++;
    }
    if (!*p) {
        return false;
    }
    for (; *p; p++) {
        if (!(*p >= '0' && *p <= '9')) {
            return false;
        }
    }
    return true;
}

/* No operator at parenthesis depth 0: safe as an operand of any C operator. */
static bool atomic(const char *c) {
    int depth = 0;
    const char *p;
    bool in_str = false;
    if (c[0] == '-' || c[0] == '!' || c[0] == '~') {
        return false;
    }
    for (p = c; *p; p++) {
        char ch = *p;
        if (in_str) {
            if (ch == '\\' && p[1]) {
                p++;
            } else if (ch == '"') {
                in_str = false;
            }
            continue;
        }
        if (ch == '"') {
            in_str = true;
        } else if (ch == '(' || ch == '[') {
            depth++;
        } else if (ch == ')' || ch == ']') {
            depth--;
        } else if (depth == 0) {
            if (ch == '-' && p[1] == '>') {
                p++;
                continue;
            }
            if (strchr(" +-*/%<>=!&|^~?:,", ch)) {
                return false;
            }
        }
    }
    return true;
}

static char *par(const char *c) {
    return atomic(c) ? xstrdup(c) : xfmt("(%s)", c);
}

/* f(...) with the closing parenthesis matching the first opening one. */
static bool is_call_text(const char *c) {
    const char *p = c;
    int depth = 0;
    bool in_str = false;
    if (!is_idch(*p)) {
        return false;
    }
    while (is_idch(*p)) {
        p++;
    }
    if (*p != '(') {
        return false;
    }
    for (; *p; p++) {
        if (in_str) {
            if (*p == '\\' && p[1]) {
                p++;
            } else if (*p == '"') {
                in_str = false;
            }
            continue;
        }
        if (*p == '"') {
            in_str = true;
        } else if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            depth--;
            if (depth == 0) {
                return p[1] == '\0';
            }
        }
    }
    return false;
}

static char *join(char **parts, int n, const char *sep) {
    Buf b;
    int i;
    buf_init(&b);
    for (i = 0; i < n; i++) {
        if (i) {
            buf_puts(&b, sep);
        }
        buf_puts(&b, parts[i]);
    }
    return buf_take(&b);
}

/* ================================================================ generator state */

enum { LV_FN, LV_LOOP, LV_BLOCK, LV_STMT };

typedef struct {
    char *c;
    Type *t;
} Own;

typedef struct Lvl {
    struct Lvl *up;
    int kind;
    Vec owns;
} Lvl;

typedef struct {
    Buf *b;
    int ind;
    FnInst *fn;
    int ntemps;
    Lvl *lv;
    bool ended;      /* the last emitted statement was return/break/continue */
    char *hint;      /* name for the list/map literal being declared */
    Vec lcache;      /* ListCache*: lists whose len/data stay in locals during a loop */
    Vec declared;    /* Local*: locals already declared in the C output */
} G;

typedef struct {
    char *c;
    bool own; /* the expression yields a +1 reference */
    bool var; /* c is a temporary declared by the generator, not yet registered */
} V;

static V mkv(char *c, bool own) {
    V v;
    v.c = c;
    v.own = own;
    v.var = false;
    return v;
}

static void L(G *g, const char *fmt, ...) {
    va_list ap;
    int i;
    for (i = 0; i < g->ind; i++) {
        buf_puts(g->b, "    ");
    }
    va_start(ap, fmt);
    buf_vprintf(g->b, fmt, ap);
    va_end(ap);
    buf_putc(g->b, '\n');
    g->ended = false;
}

static char *tmp(G *g) {
    return xfmt("_t%d", ++g->ntemps);
}

static const char *F(Node *n) {
    return c_cstr(n->file->path);
}

static void lv_push(G *g, int kind) {
    Lvl *l = (Lvl *)xcalloc(1, sizeof(Lvl));
    l->kind = kind;
    l->up = g->lv;
    g->lv = l;
}

static void emit_release(G *g, Own *o) {
    L(g, "%s(%s);", rc_fn(o->t, false), o->c);
}

static void lv_pop(G *g) {
    Lvl *l = g->lv;
    int i;
    if (!g->ended) {
        for (i = l->owns.len - 1; i >= 0; i--) {
            emit_release(g, (Own *)l->owns.items[i]);
        }
    }
    g->lv = l->up;
}

static void own_push(Lvl *l, char *c, Type *t) {
    Own *o;
    if (!is_rc(t)) {
        return;
    }
    o = (Own *)xcalloc(1, sizeof(Own));
    o->c = c;
    o->t = t;
    vec_push(&l->owns, o);
}

static void reg_tmp(G *g, char *c, Type *t) {
    own_push(g->lv, c, t);
}

static void reg_local(G *g, char *c, Type *t) {
    Lvl *l = g->lv;
    while (l->kind == LV_STMT && l->up) {
        l = l->up;
    }
    own_push(l, c, t);
}

/* Emit releases for every level from the innermost one down to (and
   including) the first level of the given kind. */
static void release_to(G *g, int kind) {
    Lvl *l;
    int i;
    for (l = g->lv; l; l = l->up) {
        for (i = l->owns.len - 1; i >= 0; i--) {
            emit_release(g, (Own *)l->owns.items[i]);
        }
        if (l->kind == kind) {
            break;
        }
    }
}

static bool live_owns(G *g, int kind) {
    Lvl *l;
    for (l = g->lv; l; l = l->up) {
        if (l->owns.len) {
            return true;
        }
        if (l->kind == kind) {
            break;
        }
    }
    return false;
}

/* ================================================================ effects */

static bool has_effect(Node *n) {
    int i;
    if (!n) {
        return false;
    }
    switch (n->kind) {
    case N_CALL:
        if (n->ck != CK_BUILTIN && n->ck != CK_METHOD_BI && n->ck != CK_VARIANT) {
            return true;
        }
        if (n->ck == CK_BUILTIN &&
            (n->bi == BI_PRINT || n->bi == BI_WRITE || n->bi == BI_PANIC || n->bi == BI_ASSERT)) {
            return true;
        }
        if (n->ck == CK_METHOD_BI && (n->bi == BM_PUSH || n->bi == BM_POP || n->bi == BM_INSERT ||
                                      n->bi == BM_REMOVE || n->bi == BM_CLEAR || n->bi == BM_DEL)) {
            return true;
        }
        break;
    case N_TRY:
    case N_ASSIGN:
        return true;
    default:
        break;
    }
    if (has_effect(n->a) || has_effect(n->b) || has_effect(n->c)) {
        return true;
    }
    for (i = 0; i < n->list.len; i++) {
        if (has_effect(n->list.items[i])) {
            return true;
        }
    }
    for (i = 0; i < n->list2.len; i++) {
        if (has_effect(n->list2.items[i])) {
            return true;
        }
    }
    return false;
}

/* ================================================================ expressions */

static V gen(G *g, Node *e);
static void gen_if(G *g, Node *e, char *dest);
static void gen_match(G *g, Node *e, char *dest);
static void gen_block_body(G *g, Node *b, char *dest);

static char *use_val(G *g, V v, Type *t) {
    if (v.own && is_rc(t)) {
        char *n;
        if (v.var) {
            reg_tmp(g, v.c, t);
            return v.c;
        }
        n = tmp(g);
        L(g, "%s %s = %s;", ct(t), n, v.c);
        reg_tmp(g, n, t);
        return n;
    }
    return v.c;
}

/* Borrowed use: owned results are kept in a temporary released at the end
   of the current level. */
static char *val(G *g, Node *e) {
    return use_val(g, gen(g, e), e->type);
}

static char *use_own(G *g, V v, Type *t) {
    char *n;
    if (!is_rc(t) || v.own) {
        return v.c;
    }
    if (str_starts(v.c, "tz_str_lit(")) {
        return v.c;
    }
    if (simple(v.c)) {
        L(g, "%s(%s);", rc_fn(t, true), v.c);
        return v.c;
    }
    n = tmp(g);
    L(g, "%s %s = %s;", ct(t), n, v.c);
    L(g, "%s(%s);", rc_fn(t, true), n);
    return n;
}

/* Owned use (+1), for sinks that take ownership. */
static char *own(G *g, Node *e) {
    return use_own(g, gen(g, e), e->type);
}

/* Evaluate operands left to right; an operand whose evaluation has effects
   is stored in a temporary when a later operand also has effects (C leaves
   the order of evaluation of operands unspecified). own_mask: bit i set =
   operand i is taken owned. */
static void gen_ops(G *g, Node **ns, int n, unsigned own_mask, char **out) {
    int i;
    int j;
    for (i = 0; i < n; i++) {
        bool later = false;
        for (j = i + 1; j < n; j++) {
            if (has_effect(ns[j])) {
                later = true;
            }
        }
        out[i] = (own_mask >> i) & 1u ? own(g, ns[i]) : val(g, ns[i]);
        if (later && has_effect(ns[i]) && !simple(out[i]) && !is_num_lit(out[i])) {
            char *t = tmp(g);
            L(g, "%s %s = %s;", ct(ns[i]->type), t, out[i]);
            out[i] = t;
        }
    }
}

static char *ensure_stable(G *g, char *c, Type *t) {
    char *n;
    if (simple(c) || is_num_lit(c)) {
        return c;
    }
    n = tmp(g);
    L(g, "%s %s = %s;", ct(t), n, c);
    return n;
}

/* Generate e into a scratch buffer as a borrowed value; succeed only if it
   needed no statement and no temporary (so it can be used inline). */
static bool try_inline(G *g, Node *e, char **out) {
    Buf scratch;
    Buf *saved = g->b;
    int saved_temps = g->ntemps;
    Lvl *saved_lv = g->lv;
    char *c;
    bool ok;
    buf_init(&scratch);
    g->b = &scratch;
    lv_push(g, LV_STMT);
    c = val(g, e);
    ok = scratch.len == 0 && g->lv->owns.len == 0;
    g->lv = saved_lv;
    g->b = saved;
    if (!ok) {
        g->ntemps = saved_temps;
        return false;
    }
    *out = c;
    return true;
}

static char *int_lit(uint64_t v) {
    return xfmt("%llu", (unsigned long long)v);
}

static char *float_lit(Node *e) {
    char *s;
    if (e->text && !strchr(e->text, '_') && (strchr(e->text, '.') || strchr(e->text, 'e') || strchr(e->text, 'E'))) {
        return xstrdup(e->text);
    }
    s = xfmt("%.17g", e->fval);
    if (!strchr(s, '.') && !strchr(s, 'e') && !strchr(s, 'n') && !strchr(s, 'i')) {
        s = xfmt("%s.0", s);
    }
    return s;
}

static V gen_lit_value(Node *e) {
    switch (e->kind) {
    case N_INT:
        return mkv(int_lit(e->ival), false);
    case N_FLOAT:
        return mkv(float_lit(e), false);
    case N_BOOL:
        return mkv(xstrdup(e->ival ? "true" : "false"), false);
    case N_STR:
        return mkv(str_lit(e->sval, e->slen), false);
    case N_UNARY:
        if (e->a->kind == N_INT) {
            if (e->a->ival == (uint64_t)INT64_MAX + 1) {
                return mkv(xstrdup("INT64_MIN"), false);
            }
            return mkv(xfmt("-%s", int_lit(e->a->ival)), false);
        }
        return mkv(xfmt("-%s", float_lit(e->a)), false);
    default:
        return mkv(xstrdup("0"), false);
    }
}

/* C expression of a constant of an @impc block, converted to its Taz type. */
static V gen_cconst(Node *e) {
    Decl *d = e->decl;
    Type *raw = d->node->a ? resolve_c_type(d, d->node->a) : ty_int;
    if (raw->kind == TY_CSCALAR) {
        return mkv(xfmt("(%s)%s", raw->elem == ty_float ? "double" : "int64_t", d->name), false);
    }
    return mkv(xstrdup(d->name), false);
}

static char *variant_tag(Type *et, int vi);

/* Name of a value of an enum without payload, as a (static) tz_str. */
static char *enum_name(G *g, char *c, Type *t) {
    char *r = tmp(g);
    int i;
    L(g, "tz_str %s;", r);
    L(g, "switch (%s.tag) {", par(c));
    for (i = 0; i < t->nvariants; i++) {
        const char *nm = t->variants[i].name;
        L(g, "case %s:", variant_tag(t, i));
        L(g, "    %s = %s;", r, str_lit(nm, (int64_t)strlen(nm)));
        L(g, "    break;");
    }
    L(g, "default:");
    L(g, "    %s = tz_str_lit(\"\", 0);", r);
    L(g, "    break;");
    L(g, "}");
    return r;
}

static V gen_interp(G *g, Node *e) {
    char *b = tmp(g);
    int i;
    L(g, "tz_strbuf %s;", b);
    L(g, "tz_strbuf_init(&%s);", b);
    for (i = 0; i < e->list.len; i++) {
        Node *p = e->list.items[i];
        Type *t;
        char *c;
        if (p->kind == N_STR && (i % 2) == 0) {
            if (p->slen) {
                L(g, "tz_strbuf_add_cstr(&%s, %s, %lld);", b, c_quote(p->sval, p->slen), (long long)p->slen);
            }
            continue;
        }
        t = p->type;
        c = val(g, p);
        if (t == ty_int) {
            L(g, "tz_strbuf_add_int(&%s, %s);", b, c);
        } else if (t == ty_float) {
            L(g, "tz_strbuf_add_float(&%s, %s);", b, c);
        } else if (t == ty_bool) {
            L(g, "tz_strbuf_add_bool(&%s, %s);", b, c);
        } else if (t->kind == TY_ENUM) {
            L(g, "tz_strbuf_add_str(&%s, %s);", b, enum_name(g, c, t));
        } else {
            L(g, "tz_strbuf_add_str(&%s, %s);", b, c);
        }
    }
    return mkv(xfmt("tz_strbuf_finish(&%s)", b), true);
}

static const char *arith_fn(int op) {
    switch (op) {
    case T_PLUS: return "tz_add_i64";
    case T_MINUS: return "tz_sub_i64";
    case T_STAR: return "tz_mul_i64";
    case T_SLASH: return "tz_div_i64";
    case T_PERCENT: return "tz_mod_i64";
    case T_SHL: return "tz_shl_i64";
    case T_SHR: return "tz_shr_i64";
    default: return NULL;
    }
}

static const char *c_op(int op) {
    switch (op) {
    case T_PLUS: return "+";
    case T_MINUS: return "-";
    case T_STAR: return "*";
    case T_SLASH: return "/";
    case T_EQ: return "==";
    case T_NE: return "!=";
    case T_LT: return "<";
    case T_LE: return "<=";
    case T_GT: return ">";
    case T_GE: return ">=";
    case T_AMP: return "&";
    case T_PIPE: return "|";
    case T_CARET: return "^";
    case T_ANDAND: return "&&";
    case T_OROR: return "||";
    default: return "?";
    }
}

/* a op b on values of type t (already evaluated). */
static V binop_text(Node *at, int op, Type *t, char *a, char *b) {
    if (t == ty_int) {
        const char *f = arith_fn(op);
        if (f) {
            return mkv(xfmt("%s(%s, %s, %s, %d)", f, a, b, F(at), at->line), false);
        }
        if (op == T_PLUSW) {
            return mkv(xfmt("tz_wadd_i64(%s, %s)", a, b), false);
        }
        if (op == T_MINUSW) {
            return mkv(xfmt("tz_wsub_i64(%s, %s)", a, b), false);
        }
        if (op == T_STARW) {
            return mkv(xfmt("tz_wmul_i64(%s, %s)", a, b), false);
        }
    }
    if (t == ty_float && op == T_PERCENT) {
        return mkv(xfmt("tz_fmod(%s, %s)", a, b), false);
    }
    if (t == ty_float && op == T_SLASH && is_zero_lit(b)) {
        /* MSVC rejects a constant division by zero (C2124); x / 0.0 is inf or nan */
        return mkv(xfmt("tz_fdiv(%s, %s)", a, b), false);
    }
    if (t == ty_str) {
        switch (op) {
        case T_PLUS: return mkv(xfmt("tz_str_concat(%s, %s)", a, b), true);
        case T_EQ: return mkv(xfmt("tz_str_eq(%s, %s)", a, b), false);
        case T_NE: return mkv(xfmt("!tz_str_eq(%s, %s)", a, b), false);
        default: return mkv(xfmt("tz_str_cmp(%s, %s) %s 0", a, b, c_op(op)), false);
        }
    }
    if (t->kind == TY_ENUM) {
        return mkv(xfmt("%s.tag %s %s.tag", par(a), c_op(op), par(b)), false);
    }
    return mkv(xfmt("%s %s %s", par(a), c_op(op), par(b)), false);
}

static V gen_logic(G *g, Node *e) {
    char *l = val(g, e->a);
    char *r;
    char *t;
    if (try_inline(g, e->b, &r)) {
        return mkv(xfmt("%s %s %s", par(l), c_op(e->op), par(r)), false);
    }
    t = tmp(g);
    L(g, "bool %s = %s;", t, l);
    L(g, e->op == T_ANDAND ? "if (%s) {" : "if (!%s) {", t);
    g->ind++;
    lv_push(g, LV_STMT);
    r = val(g, e->b);
    L(g, "%s = %s;", t, r);
    lv_pop(g);
    g->ind--;
    L(g, "}");
    return mkv(t, false);
}

static V gen_binary(G *g, Node *e) {
    Type *lt = e->a->type;
    Type *rt = e->b->type;
    Node *ns[2];
    char *out[2];
    if (e->op == T_ANDAND || e->op == T_OROR) {
        return gen_logic(g, e);
    }
    if ((e->op == T_EQ || e->op == T_NE) && (lt == ty_none || rt == ty_none)) {
        Node *o = lt == ty_none ? e->b : e->a;
        char *c;
        if (o->type == ty_none) {
            return mkv(xstrdup(e->op == T_EQ ? "true" : "false"), false);
        }
        c = val(g, o);
        return mkv(xfmt(e->op == T_EQ ? "!%s.has" : "%s.has", par(c)), false);
    }
    ns[0] = e->a;
    ns[1] = e->b;
    gen_ops(g, ns, 2, 0, out);
    return binop_text(e, e->op, lt, out[0], out[1]);
}

static V gen_unary(G *g, Node *e) {
    char *c;
    if (e->op == T_MINUS && e->a->kind == N_INT && !e->a->paren) {
        return gen_lit_value(e);
    }
    c = val(g, e->a);
    if (e->op == T_MINUS) {
        if (e->type == ty_int) {
            return mkv(xfmt("tz_neg_i64(%s, %s, %d)", c, F(e), e->line), false);
        }
        return mkv(xfmt("-%s", par(c)), false);
    }
    if (e->op == T_BANG) {
        return mkv(xfmt("!%s", par(c)), false);
    }
    return mkv(xfmt("~%s", par(c)), false);
}

static char *variant_ctor_name(Type *et, int vi) {
    return xfmt("%s_%s", ct(et), et->variants[vi].name);
}

static char *variant_tag(Type *et, int vi) {
    return xfmt("TZ_%s_%s", mg(et), et->variants[vi].name);
}

/* Arguments of a user function call; list elements of refcounted type are
   held (retained) for the duration of the call, since the callee may
   modify the list. */
static void gen_call_args(G *g, Node **ns, int n, char **out) {
    int i;
    int j;
    for (i = 0; i < n; i++) {
        Node *a = ns[i];
        bool later = false;
        for (j = i + 1; j < n; j++) {
            if (has_effect(ns[j])) {
                later = true;
            }
        }
        if (is_rc(a->type) && a->kind == N_INDEX && a->a->type->kind == TY_LIST) {
            char *c = own(g, a);
            if (!simple(c)) {
                char *t = tmp(g);
                L(g, "%s %s = %s;", ct(a->type), t, c);
                c = t;
            }
            reg_tmp(g, c, a->type);
            out[i] = c;
            continue;
        }
        out[i] = val(g, a);
        if (later && has_effect(a) && !simple(out[i]) && !is_num_lit(out[i])) {
            char *t = tmp(g);
            L(g, "%s %s = %s;", ct(a->type), t, out[i]);
            out[i] = t;
        }
    }
}

static const char *cscalar_bounds(Type *raw, const char **hi) {
    static const struct {
        const char *name;
        const char *lo;
        const char *hi;
    } b[] = {{"c_char", "CHAR_MIN", "CHAR_MAX"},     {"c_schar", "SCHAR_MIN", "SCHAR_MAX"},
             {"c_uchar", "0", "UCHAR_MAX"},          {"c_short", "SHRT_MIN", "SHRT_MAX"},
             {"c_ushort", "0", "USHRT_MAX"},         {"c_int", "INT_MIN", "INT_MAX"},
             {"c_uint", "0", "UINT_MAX"},            {"c_long", "LONG_MIN", "LONG_MAX"},
             {"c_ulong", "0", "INT64_MAX"},          {"c_longlong", "LLONG_MIN", "LLONG_MAX"},
             {"c_ulonglong", "0", "INT64_MAX"},      {"c_size", "0", "INT64_MAX"},
             {"c_int8", "INT8_MIN", "INT8_MAX"},     {"c_uint8", "0", "UINT8_MAX"},
             {"c_int16", "INT16_MIN", "INT16_MAX"},  {"c_uint16", "0", "UINT16_MAX"},
             {"c_int32", "INT32_MIN", "INT32_MAX"},  {"c_uint32", "0", "UINT32_MAX"},
             {"c_int64", NULL, NULL},                {"c_uint64", "0", "INT64_MAX"},
             {NULL, NULL, NULL}};
    int i;
    for (i = 0; b[i].name; i++) {
        if (str_eq(b[i].name, raw->mangle)) {
            *hi = b[i].hi;
            return b[i].lo;
        }
    }
    *hi = NULL;
    return NULL;
}

static V gen_cfn_call(G *g, Node *e) {
    Decl *d = e->decl;
    Node *fn = d->node;
    int n = e->list.len;
    char **out = (char **)xcalloc((size_t)n + 1, sizeof(char *));
    Type *rt;
    char *call;
    int i;
    gen_call_args(g, e->list.items, n, out);
    for (i = 0; i < n && i < fn->list.len; i++) {
        Type *raw = resolve_c_type(d, fn->list.items[i]->a);
        Node *a = e->list.items[i];
        if (raw->kind == TY_CSCALAR) {
            if (raw->elem == ty_float) {
                out[i] = xfmt("(%s)%s", ct(raw), par(out[i]));
            } else {
                const char *hi;
                const char *lo = cscalar_bounds(raw, &hi);
                if (lo) {
                    out[i] = xfmt("(%s)tz_c_range(%s, %s, %s, %s, %d)", ct(raw), out[i], lo, hi, F(a), a->line);
                } else {
                    out[i] = xfmt("(%s)%s", ct(raw), par(out[i]));
                }
            }
        } else if (raw == ty_str) {
            out[i] = xfmt("%s.ptr", par(out[i]));
        }
    }
    call = xfmt("%s(%s)", d->csym ? d->csym : d->name, join(out, n, ", "));
    rt = fn->a ? resolve_c_type(d, fn->a) : ty_void;
    if (rt->kind == TY_CSCALAR) {
        if (rt->elem == ty_float) {
            return mkv(xfmt("(double)%s", call), false);
        }
        if (str_eq(rt->mangle, "c_uint64") || str_eq(rt->mangle, "c_ulong") || str_eq(rt->mangle, "c_ulonglong") ||
            str_eq(rt->mangle, "c_size")) {
            return mkv(xfmt("tz_c_from_u64((uint64_t)%s, %s, %d)", call, F(e), e->line), false);
        }
        return mkv(xfmt("(int64_t)%s", call), false);
    }
    if (rt == ty_str || (rt->kind == TY_OPT && rt->elem == ty_str)) {
        /* a C string result is copied; NULL is none for -> str?, and a clear
           panic for -> str (never a NULL dereference) */
        char *p = tmp(g);
        L(g, "const char *%s = %s;", p, call);
        if (rt == ty_str) {
            L(g, "if (%s == NULL) {", p);
            L(g, "    tz_panic(%s, %d, %s);", F(e), e->line,
              c_cstr(xfmt("C function %s returned NULL; declare it -> str? to get none", d->name)));
            L(g, "}");
            return mkv(xfmt("tz_str_from_cstr(%s)", p), true);
        }
        return mkv(xfmt("%s == NULL ? %s_none() : %s_some(tz_str_from_cstr(%s))", p, ct(rt), ct(rt), p), true);
    }
    return mkv(call, false);
}

static V gen_builtin(G *g, Node *e) {
    Node *a0 = e->list.len > 0 ? e->list.items[0] : NULL;
    char *c;
    switch (e->bi) {
    case BI_LEN:
        c = val(g, a0);
        if (a0->type == ty_str) {
            return mkv(xfmt("%s.len", par(c)), false);
        }
        return mkv(xfmt("%s->len", par(c)), false);
    case BI_STR:
        c = val(g, a0);
        if (a0->type == ty_int) {
            return mkv(xfmt("tz_str_from_int(%s)", c), true);
        }
        if (a0->type == ty_float) {
            return mkv(xfmt("tz_str_from_float(%s)", c), true);
        }
        if (a0->type == ty_bool) {
            return mkv(xfmt("tz_str_from_bool(%s)", c), false);
        }
        if (a0->type->kind == TY_ENUM) {
            return mkv(enum_name(g, c, a0->type), false);
        }
        return mkv(c, false);
    case BI_INT:
        c = val(g, a0);
        if (a0->type == ty_float) {
            return mkv(xfmt("tz_float_to_int(%s, %s, %d)", c, F(e), e->line), false);
        }
        return mkv(c, false);
    case BI_FLOAT:
        c = val(g, a0);
        if (a0->type == ty_int) {
            return mkv(xfmt("(double)%s", par(c)), false);
        }
        return mkv(c, false);
    case BI_OK:
        if (!a0) {
            return mkv(xstrdup("tz_res_void_ok()"), true);
        }
        c = own(g, a0);
        return mkv(xfmt("%s_ok(%s)", ct(e->type), c), true);
    case BI_ERR:
        c = own(g, a0);
        if (e->type->kind == TY_RES) {
            return mkv(xfmt("%s_err(%s)", ct(e->type), c), true);
        }
        return mkv(c, true); /* bare message; wrapped by the enclosing coercion */
    case BI_PRINT:
        c = val(g, a0);
        if (a0->type == ty_int) {
            c = use_val(g, mkv(xfmt("tz_str_from_int(%s)", c), true), ty_str);
        } else if (a0->type == ty_float) {
            c = use_val(g, mkv(xfmt("tz_str_from_float(%s)", c), true), ty_str);
        } else if (a0->type == ty_bool) {
            c = xfmt("tz_str_from_bool(%s)", c);
        } else if (a0->type->kind == TY_ENUM) {
            c = enum_name(g, c, a0->type);
        }
        return mkv(xfmt("tz_rt_println(%s)", c), false);
    case BI_WRITE:
        c = val(g, a0);
        return mkv(xfmt("tz_rt_write(%s, %d)", c, e->op), false);
    case BI_FMT: {
        Type *t = a0->type;
        const char *fl = c_cstr(e->name);
        c = val(g, a0);
        if (t == ty_int && strchr("dxXo", e->op)) {
            return mkv(xfmt("tz_fmt_int(%s, %s, %lld, %d, '%c')", c, fl, (long long)(e->ival ? (int64_t)e->ival : -1),
                            e->idx, e->op), true);
        }
        if (t == ty_float && strchr("feg", e->op)) {
            return mkv(xfmt("tz_fmt_float(%s, %s, %lld, %d, '%c')", c, fl,
                            (long long)(e->ival ? (int64_t)e->ival : -1), e->idx, e->op), true);
        }
        if (t == ty_int) {
            c = use_val(g, mkv(xfmt("tz_str_from_int(%s)", c), true), ty_str);
        } else if (t == ty_float) {
            c = use_val(g, mkv(xfmt("tz_str_from_float(%s)", c), true), ty_str);
        } else if (t == ty_bool) {
            c = xfmt("tz_str_from_bool(%s)", c);
        } else if (t->kind == TY_ENUM) {
            c = enum_name(g, c, t);
        }
        return mkv(xfmt("tz_fmt_str(%s, %s, %lld, %d)", c, fl, (long long)(e->ival ? (int64_t)e->ival : -1),
                        e->idx), true);
    }
    case BI_ASSERT:
        c = val(g, a0);
        L(g, "if (!%s) {", par(c));
        g->ind++;
        if (e->list.len > 1) {
            char *m = val(g, e->list.items[1]);
            L(g, "tz_panic_str(%s, %d, \"assertion failed: \", %s);", F(e), e->line, m);
        } else {
            L(g, "tz_panic(%s, %d, \"assertion failed\");", F(e), e->line);
        }
        g->ind--;
        L(g, "}");
        return mkv(xstrdup(""), false);
    case BI_PANIC:
        c = val(g, a0);
        return mkv(xfmt("tz_panic_str(%s, %d, \"\", %s)", F(e), e->line, c), false);
    default:
        return mkv(xstrdup("0"), false);
    }
}

static V gen_method_bi(G *g, Node *e) {
    Node *recv = e->d;
    Type *t = recv->type;
    const char *P = ct(t);
    int na = e->list.len;
    Node *ns[3];
    char *out[3];
    int i;
    ns[0] = recv;
    for (i = 0; i < na && i < 2; i++) {
        ns[i + 1] = e->list.items[i];
    }
    switch (e->bi) {
    case BM_UNWRAP:
    case BM_OR: {
        char *r;
        V v = gen(g, recv);
        r = use_val(g, v, t);
        r = ensure_stable(g, r, t);
        if (e->bi == BM_UNWRAP) {
            if (t->kind == TY_OPT) {
                L(g, "if (!%s.has) {", r);
                g->ind++;
                L(g, "tz_panic(%s, %d, \"unwrap of none\");", F(e), e->line);
            } else {
                L(g, "if (!%s.ok) {", r);
                g->ind++;
                L(g, "tz_panic_str(%s, %d, \"unwrap of error: \", %s.err);", F(e), e->line, r);
            }
            g->ind--;
            L(g, "}");
            if (is_void(t->elem)) {
                return mkv(xstrdup(""), false);
            }
            return mkv(xfmt("%s.value", r), false);
        }
        {
            char *d = val(g, e->list.items[0]);
            return mkv(xfmt("%s.%s ? %s.value : %s", r, t->kind == TY_OPT ? "has" : "ok", r, par(d)), false);
        }
    }
    default:
        break;
    }
    gen_ops(g, ns, na + 1, 0, out);
    switch (e->bi) {
    case BM_PUSH: return mkv(xfmt("%s_push(%s, %s)", P, out[0], out[1]), false);
    case BM_POP: return mkv(xfmt("%s_pop(%s)", P, out[0]), true);
    case BM_INSERT:
        return mkv(xfmt("%s_insert(%s, %s, %s, %s, %d)", P, out[0], out[1], out[2], F(e), e->line), false);
    case BM_REMOVE:
        if (t->kind == TY_MAP) {
            return mkv(xfmt("%s_remove(%s, %s)", P, out[0], out[1]), false);
        }
        return mkv(xfmt("%s_remove(%s, %s, %s, %d)", P, out[0], out[1], F(e), e->line), is_rc(t->elem));
    case BM_DEL: return mkv(xfmt("%s_remove(%s, %s)", P, out[0], out[1]), false);
    case BM_CLEAR: return mkv(xfmt("%s_clear(%s)", P, out[0]), false);
    case BM_SLICE:
        if (t == ty_str) {
            return mkv(xfmt("tz_str_slice(%s, %s, %s, %s, %d)", out[0], out[1], out[2], F(e), e->line), true);
        }
        return mkv(xfmt("%s_slice(%s, %s, %s, %s, %d)", P, out[0], out[1], out[2], F(e), e->line), true);
    case BM_CONTAINS: return mkv(xfmt("%s_contains(%s, %s)", P, out[0], out[1]), false);
    case BM_GET: return mkv(xfmt("%s_get(%s, %s)", P, out[0], out[1]), true);
    case BM_HAS: return mkv(xfmt("%s_has(%s, %s)", P, out[0], out[1]), false);
    case BM_KEYS: return mkv(xfmt("%s_keys(%s)", P, out[0]), true);
    case BM_VALUES: return mkv(xfmt("%s_values(%s)", P, out[0]), true);
    case BM_IS_NONE: return mkv(xfmt("!%s.has", par(out[0])), false);
    case BM_IS_SOME: return mkv(xfmt("%s.has", par(out[0])), false);
    case BM_IS_OK: return mkv(xfmt("%s.ok", par(out[0])), false);
    case BM_IS_ERR: return mkv(xfmt("!%s.ok", par(out[0])), false);
    case BM_ERRMSG: return mkv(xfmt("%s.err", par(out[0])), false);
    case BM_CPTR: return mkv(xfmt("(tz_c_char *)%s.ptr", par(out[0])), false);
    default: return mkv(xstrdup("0"), false);
    }
}

static V gen_call(G *g, Node *e) {
    switch (e->ck) {
    case CK_FN: {
        FnInst *fi = e->fn;
        int n = e->list.len + (e->d ? 1 : 0);
        Node **ns = (Node **)xcalloc((size_t)n + 1, sizeof(Node *));
        char **out = (char **)xcalloc((size_t)n + 1, sizeof(char *));
        int i;
        int k = 0;
        if (e->d) {
            ns[k++] = e->d;
        }
        for (i = 0; i < e->list.len; i++) {
            ns[k++] = e->list.items[i];
        }
        gen_call_args(g, ns, n, out);
        return mkv(xfmt("%s(%s)", fi->cname, join(out, n, ", ")), !is_void(fi->ret) && is_rc(fi->ret));
    }
    case CK_VARIANT: {
        Type *et = e->aux;
        int n = e->list.len;
        char **out = (char **)xcalloc((size_t)n + 1, sizeof(char *));
        gen_ops(g, e->list.items, n, n ? (unsigned)((1u << n) - 1u) : 0u, out);
        return mkv(xfmt("%s(%s)", variant_ctor_name(et, e->idx), join(out, n, ", ")), is_rc(et));
    }
    case CK_BUILTIN:
        return gen_builtin(g, e);
    case CK_METHOD_BI:
        return gen_method_bi(g, e);
    case CK_CFN:
        return gen_cfn_call(g, e);
    default:
        return mkv(xstrdup("0"), false);
    }
}

static V gen_field(G *g, Node *e) {
    Type *bt;
    char *b;
    if (e->ck == CK_VARIANT) {
        return mkv(xfmt("%s()", variant_ctor_name(e->aux, e->idx)), is_rc(e->aux));
    }
    if (e->rk == RK_CONST) {
        return gen_lit_value(e->decl->cvalue);
    }
    if (e->rk == RK_CCONST) {
        return gen_cconst(e);
    }
    bt = e->a->type;
    b = val(g, e->a);
    return mkv(xfmt("%s.%s", par(b), c_ident(bt->fnames[e->idx])), false);
}

/* ---- list reads inside loops ----
   In a loop that cannot change the size or storage of a list held by a local
   variable, `len` and `data` are copied into locals before the loop: for a
   list of int, a store into l->data[i] could otherwise alias l->len, and the
   C compiler would reload it at every bounds check. The loop is safe when it
   calls no user or C function, uses no push/pop/insert/remove/clear and never
   assigns the variable itself (stores through l[i] = v keep the storage). */
typedef struct {
    Local *local;
    char *len;
    char *data;
} ListCache;

static bool loop_resizes(Node *n) {
    int i;
    if (!n) {
        return false;
    }
    if (n->kind == N_CALL) {
        if (n->ck != CK_BUILTIN && n->ck != CK_METHOD_BI && n->ck != CK_VARIANT) {
            return true;
        }
        if (n->ck == CK_METHOD_BI && (n->bi == BM_PUSH || n->bi == BM_POP || n->bi == BM_INSERT ||
                                      n->bi == BM_REMOVE || n->bi == BM_CLEAR)) {
            return true;
        }
    }
    if (n->kind == N_TRY) {
        return true;
    }
    if (loop_resizes(n->a) || loop_resizes(n->b) || loop_resizes(n->c) || loop_resizes(n->d)) {
        return true;
    }
    for (i = 0; i < n->list.len; i++) {
        if (loop_resizes(n->list.items[i])) {
            return true;
        }
    }
    for (i = 0; i < n->list2.len; i++) {
        if (loop_resizes(n->list2.items[i])) {
            return true;
        }
    }
    return false;
}

/* Locals of list type read as l[i] in n, and locals assigned in n. */
static void loop_lists(Node *n, Vec *read, Vec *assigned) {
    int i;
    if (!n) {
        return;
    }
    if (n->kind == N_INDEX && n->a->kind == N_IDENT && n->a->rk == RK_LOCAL && n->a->local &&
        n->a->type && n->a->type->kind == TY_LIST) {
        bool seen = false;
        for (i = 0; i < read->len; i++) {
            if (read->items[i] == n->a->local) {
                seen = true;
            }
        }
        if (!seen) {
            vec_push(read, n->a->local);
        }
    }
    if (n->kind == N_ASSIGN && n->a && n->a->kind == N_IDENT && n->a->local) {
        vec_push(assigned, n->a->local);
    }
    loop_lists(n->a, read, assigned);
    loop_lists(n->b, read, assigned);
    loop_lists(n->c, read, assigned);
    loop_lists(n->d, read, assigned);
    for (i = 0; i < n->list.len; i++) {
        loop_lists(n->list.items[i], read, assigned);
    }
    for (i = 0; i < n->list2.len; i++) {
        loop_lists(n->list2.items[i], read, assigned);
    }
}

static ListCache *find_cache(G *g, Local *l) {
    int i;
    for (i = g->lcache.len - 1; i >= 0; i--) {
        ListCache *c = (ListCache *)g->lcache.items[i];
        if (c->local == l) {
            return c;
        }
    }
    return NULL;
}

/* Declares the caches for the loop (cond and body); returns how many were
   pushed on g->lcache, to pop after the loop. */
static int cache_loop_lists(G *g, Node *cond, Node *body) {
    Vec read;
    Vec assigned;
    int i;
    int j;
    int pushed = 0;
    if (loop_resizes(cond) || loop_resizes(body)) {
        return 0;
    }
    memset(&read, 0, sizeof read);
    memset(&assigned, 0, sizeof assigned);
    loop_lists(cond, &read, &assigned);
    loop_lists(body, &read, &assigned);
    for (i = 0; i < read.len; i++) {
        Local *l = (Local *)read.items[i];
        bool reassigned = false;
        ListCache *c;
        for (j = 0; j < assigned.len; j++) {
            if (assigned.items[j] == l) {
                reassigned = true;
            }
        }
        bool known = l->is_param || l->is_self;
        for (j = 0; j < g->declared.len && !known; j++) {
            if (g->declared.items[j] == l) {
                known = true;
            }
        }
        if (reassigned || !known || find_cache(g, l)) {
            continue;
        }
        c = (ListCache *)xcalloc(1, sizeof(ListCache));
        c->local = l;
        c->len = tmp(g);
        c->data = tmp(g);
        L(g, "int64_t %s = %s->len;", c->len, l->cname);
        L(g, "%s *%s = %s->data;", ct(l->type->elem), c->data, l->cname);
        L(g, "(void)%s;", c->len);
        L(g, "(void)%s;", c->data);
        vec_push(&g->lcache, c);
        pushed++;
    }
    return pushed;
}

static void uncache_loop_lists(G *g, int n) {
    while (n-- > 0) {
        vec_pop(&g->lcache);
    }
}

static V gen_index(G *g, Node *e) {
    Type *bt = e->a->type;
    Node *ns[2];
    char *out[2];
    ns[0] = e->a;
    ns[1] = e->b;
    gen_ops(g, ns, 2, 0, out);
    if (bt->kind == TY_MAP) {
        return mkv(xfmt("%s_get(%s, %s)", ct(bt), out[0], out[1]), true);
    }
    if (bt == ty_str) {
        return mkv(xfmt("tz_str_byte(%s, %s, %s, %d)", out[0], out[1], F(e), e->line), false);
    }
    if (e->a->kind == N_IDENT && e->a->rk == RK_LOCAL) {
        ListCache *c = find_cache(g, e->a->local);
        if (c) {
            return mkv(xfmt("%s[tz_index(%s, %s, %s, %d)]", c->data, out[1], c->len, F(e), e->line), false);
        }
    }
    {
        char *l = par(out[0]);
        if (!simple(l)) {
            l = ensure_stable(g, out[0], bt);
        }
        return mkv(xfmt("%s->data[tz_index(%s, %s->len, %s, %d)]", l, out[1], l, F(e), e->line), false);
    }
}

static V gen_structlit(G *g, Node *e) {
    Type *st = e->type;
    int n = e->list.len;
    Node **ns = (Node **)xcalloc((size_t)n + 1, sizeof(Node *));
    char **out = (char **)xcalloc((size_t)n + 1, sizeof(char *));
    char **ord = (char **)xcalloc((size_t)st->nfields + 1, sizeof(char *));
    int i;
    unsigned mask = 0;
    for (i = 0; i < n; i++) {
        ns[i] = e->list.items[i]->a;
    }
    /* every field is owned by the new struct */
    for (i = 0; i < n; i++) {
        out[i] = own(g, ns[i]);
        {
            int j;
            bool later = false;
            for (j = i + 1; j < n; j++) {
                if (has_effect(ns[j])) {
                    later = true;
                }
            }
            if (later && has_effect(ns[i]) && !simple(out[i]) && !is_num_lit(out[i])) {
                char *t = tmp(g);
                L(g, "%s %s = %s;", ct(ns[i]->type), t, out[i]);
                out[i] = t;
            }
        }
    }
    (void)mask;
    for (i = 0; i < n; i++) {
        ord[e->list.items[i]->idx] = out[i];
    }
    if (st->nfields == 0) {
        return mkv(xfmt("(%s){0}", ct(st)), false);
    }
    return mkv(xfmt("(%s){%s}", ct(st), join(ord, st->nfields, ", ")), is_rc(st));
}

static V gen_list(G *g, Node *e) {
    Type *t = e->type;
    char *name = g->hint ? g->hint : tmp(g);
    int i;
    V v;
    g->hint = NULL;
    L(g, "%s %s = %s_new();", ct(t), name, ct(t));
    for (i = 0; i < e->list.len; i++) {
        char *c = val(g, e->list.items[i]);
        L(g, "%s_push(%s, %s);", ct(t), name, c);
    }
    v = mkv(name, true);
    v.var = true;
    return v;
}

static V gen_map(G *g, Node *e) {
    Type *t = e->type;
    char *name = g->hint ? g->hint : tmp(g);
    int i;
    V v;
    g->hint = NULL;
    L(g, "%s %s = %s_new();", ct(t), name, ct(t));
    for (i = 0; i < e->list.len; i++) {
        Node *ns[2];
        char *out[2];
        ns[0] = e->list.items[i]->a;
        ns[1] = e->list.items[i]->b;
        gen_ops(g, ns, 2, 0, out);
        L(g, "%s_set(%s, %s, %s);", ct(t), name, out[0], out[1]);
    }
    v = mkv(name, true);
    v.var = true;
    return v;
}

static V gen_valued_branches(G *g, Node *e) {
    Type *t = e->type;
    char *r;
    V v;
    if (is_void(t)) {
        if (e->kind == N_IF) {
            gen_if(g, e, NULL);
        } else {
            gen_match(g, e, NULL);
        }
        return mkv(xstrdup(""), false);
    }
    r = tmp(g);
    L(g, "%s %s = %s;", ct(t), r, zero_of(t));
    if (e->kind == N_IF) {
        gen_if(g, e, r);
    } else {
        gen_match(g, e, r);
    }
    v = mkv(r, is_rc(t));
    v.var = true;
    return v;
}

static V gen_try(G *g, Node *e) {
    Type *rt = e->a->type;
    V v = gen(g, e->a);
    char *r;
    if (v.own) {
        r = use_val(g, v, rt);
    } else {
        r = ensure_stable(g, v.c, rt);
    }
    L(g, "if (!%s.ok) {", r);
    g->ind++;
    L(g, "tz_str_retain(%s.err);", r);
    release_to(g, LV_FN);
    L(g, "return %s_err(%s.err);", ct(g->fn->ret), r);
    g->ind--;
    L(g, "}");
    if (is_void(rt->elem)) {
        return mkv(xstrdup(""), false);
    }
    return mkv(xfmt("%s.value", r), false);
}

static void gen_exprstmt(G *g, Node *e);

static V gen_coerce(G *g, Node *e) {
    Type *t = e->type;
    Node *in = e->a;
    char *c;
    switch (e->ck) {
    case CO_OPT_WRAP:
        c = own(g, in);
        return mkv(xfmt("%s_some(%s)", ct(t), c), true);
    case CO_OPT_NONE:
        return mkv(xfmt("%s_none()", ct(t)), true);
    case CO_RES_OK:
        c = own(g, in);
        return mkv(xfmt("%s_ok(%s)", ct(t), c), true);
    case CO_RES_ERR:
        if (in->kind == N_CALL && in->ck == CK_BUILTIN && in->bi == BI_ERR) {
            c = own(g, in->list.items[0]);
            return mkv(xfmt("%s_err(%s)", ct(t), c), true);
        }
        return gen(g, in);
    case CO_RES_VOID_OK:
        gen_exprstmt(g, in);
        return mkv(xstrdup("tz_res_void_ok()"), true);
    default:
        return gen(g, in);
    }
}

static V gen(G *g, Node *e) {
    switch (e->kind) {
    case N_INT:
    case N_FLOAT:
    case N_BOOL:
    case N_STR:
        return gen_lit_value(e);
    case N_NONE:
        if (e->type && e->type->kind == TY_OPT) {
            return mkv(xfmt("%s_none()", ct(e->type)), true);
        }
        return mkv(xstrdup("0"), false);
    case N_INTERP:
        return gen_interp(g, e);
    case N_IDENT:
        if (e->rk == RK_LOCAL) {
            return mkv(e->local->cname, false);
        }
        if (e->rk == RK_CONST) {
            return gen_lit_value(e->decl->cvalue);
        }
        if (e->rk == RK_CCONST) {
            return gen_cconst(e);
        }
        return mkv(xstrdup("0"), false);
    case N_UNARY:
        return gen_unary(g, e);
    case N_BINARY:
        return gen_binary(g, e);
    case N_RANGE: {
        Node *ns[2];
        char *out[2];
        ns[0] = e->a;
        ns[1] = e->b;
        gen_ops(g, ns, 2, 0, out);
        return mkv(xfmt("tz_range_new(%s, %s, %s)", out[0], out[1], e->flag ? "true" : "false"), false);
    }
    case N_CALL:
        return gen_call(g, e);
    case N_INDEX:
        return gen_index(g, e);
    case N_FIELD:
        return gen_field(g, e);
    case N_STRUCTLIT:
        return gen_structlit(g, e);
    case N_LIST:
        return gen_list(g, e);
    case N_MAP:
        return gen_map(g, e);
    case N_IF:
    case N_MATCH:
        return gen_valued_branches(g, e);
    case N_TRY:
        return gen_try(g, e);
    case N_COERCE:
        return gen_coerce(g, e);
    default:
        return mkv(xstrdup("0"), false);
    }
}

/* ================================================================ if / match */

static void gen_if(G *g, Node *e, char *dest) {
    char *c = val(g, e->a);
    Node *els;
    L(g, "if (%s) {", c);
    g->ind++;
    gen_block_body(g, e->b, dest);
    g->ind--;
    els = e->c;
    while (els) {
        if (els->list.len == 1 && els->list.items[0]->kind == N_EXPRSTMT && els->list.items[0]->a->kind == N_IF) {
            Node *in = els->list.items[0]->a;
            char *ic;
            if (try_inline(g, in->a, &ic)) {
                L(g, "} else if (%s) {", ic);
                g->ind++;
                gen_block_body(g, in->b, dest);
                g->ind--;
                els = in->c;
                continue;
            }
        }
        L(g, "} else {");
        g->ind++;
        gen_block_body(g, els, dest);
        g->ind--;
        break;
    }
    L(g, "}");
}

static char *and2(char *a, char *b) {
    if (!a) {
        return b;
    }
    if (!b) {
        return a;
    }
    return xfmt("%s && %s", par(a), par(b));
}

static char *lit_text(Node *lit) {
    return gen_lit_value(lit).c;
}

/* Condition (C expression) for pattern p against the stable value s, or
   NULL when the pattern always matches. */
static char *pat_cond(Node *p, char *s, Type *t) {
    switch (p->kind) {
    case N_PWILD:
        return NULL;
    case N_PBIND:
        return p->flag ? xfmt("%s.has", s) : NULL;
    case N_PLIT: {
        Node *lit = p->a;
        if (t == ty_str) {
            return xfmt("tz_str_eq(%s, %s)", s, lit_text(lit));
        }
        if (t == ty_bool) {
            return lit->ival ? xstrdup(s) : xfmt("!%s", s);
        }
        return xfmt("%s == %s", s, par(lit_text(lit)));
    }
    case N_PRANGE:
        return xfmt("%s >= %s && %s %s %s", s, par(lit_text(p->a)), s, p->flag ? "<=" : "<", par(lit_text(p->b)));
    case N_PVARIANT: {
        char *c = xfmt("%s.tag == %s", s, variant_tag(t, p->idx));
        Variant *v = &t->variants[p->idx];
        int i;
        for (i = 0; i < p->list.len && i < v->nfields; i++) {
            char *sub = pat_cond(p->list.items[i], xfmt("%s.as.%s.%s", s, c_ident(v->name), c_ident(v->fnames[i])),
                                 v->ftypes[i]);
            c = and2(c, sub);
        }
        return c;
    }
    case N_PNONE:
        return xfmt("!%s.has", s);
    case N_PSOME:
        return and2(xfmt("%s.has", s), pat_cond(p->a, xfmt("%s.value", s), t->elem));
    case N_POK:
        if (is_void(t->elem)) {
            return xfmt("%s.ok", s);
        }
        return and2(xfmt("%s.ok", s), pat_cond(p->a, xfmt("%s.value", s), t->elem));
    case N_PERR:
        return and2(xfmt("!%s.ok", s), pat_cond(p->a, xfmt("%s.err", s), ty_str));
    case N_POR: {
        Buf b;
        int i;
        buf_init(&b);
        for (i = 0; i < p->list.len; i++) {
            char *c = pat_cond(p->list.items[i], s, t);
            if (!c) {
                return NULL;
            }
            if (i) {
                buf_puts(&b, " || ");
            }
            buf_puts(&b, par(c));
        }
        return xfmt("(%s)", buf_take(&b));
    }
    default:
        return NULL;
    }
}

static void bind_local(G *g, Local *l, char *src) {
    vec_push(&g->declared, l);
    L(g, "%s %s = %s;", ct(l->type), l->cname, src);
    if (l->nreads == 0) {
        L(g, "(void)%s;", l->cname);
    }
}

/* Declare the variables bound by p (borrowed from the match subject). */
static void pat_bind(G *g, Node *p, char *s, Type *t) {
    switch (p->kind) {
    case N_PBIND:
        bind_local(g, p->local, p->flag ? xfmt("%s.value", s) : s);
        return;
    case N_PVARIANT: {
        Variant *v = &t->variants[p->idx];
        int i;
        for (i = 0; i < p->list.len && i < v->nfields; i++) {
            pat_bind(g, p->list.items[i], xfmt("%s.as.%s.%s", s, c_ident(v->name), c_ident(v->fnames[i])),
                     v->ftypes[i]);
        }
        return;
    }
    case N_PSOME:
        pat_bind(g, p->a, xfmt("%s.value", s), t->elem);
        return;
    case N_POK:
        if (!is_void(t->elem)) {
            pat_bind(g, p->a, xfmt("%s.value", s), t->elem);
        }
        return;
    case N_PERR:
        pat_bind(g, p->a, xfmt("%s.err", s), ty_str);
        return;
    default:
        return;
    }
}

static void gen_match(G *g, Node *e, char *dest) {
    Type *st = e->a->type;
    V v = gen(g, e->a);
    char *s;
    int i;
    bool first = true;
    if (is_rc(st)) {
        if (v.own) {
            s = use_val(g, v, st);
        } else {
            /* hold the subject: arms may reassign the variable it came from */
            s = tmp(g);
            L(g, "%s %s = %s;", ct(st), s, v.c);
            L(g, "%s(%s);", rc_fn(st, true), s);
            reg_tmp(g, s, st);
        }
    } else {
        s = ensure_stable(g, v.c, st);
    }
    for (i = 0; i < e->list.len; i++) {
        Node *arm = e->list.items[i];
        char *c = pat_cond(arm->a, s, st);
        bool last = c == NULL;
        if (c) {
            L(g, first ? "if (%s) {" : "} else if (%s) {", c);
        } else {
            L(g, first ? "{" : "} else {");
        }
        g->ind++;
        lv_push(g, LV_BLOCK);
        pat_bind(g, arm->a, s, st);
        gen_block_body(g, arm->b, dest);
        lv_pop(g);
        g->ind--;
        first = false;
        if (last) {
            break;
        }
    }
    if (!first) {
        L(g, "}");
    }
}

/* ================================================================ statements */

static void gen_stmt(G *g, Node *s);

static bool block_ends_with_jump(Node *b) {
    Node *last;
    if (!b || b->list.len == 0) {
        return false;
    }
    last = b->list.items[b->list.len - 1];
    return last->kind == N_RETURN || last->kind == N_BREAK || last->kind == N_CONTINUE;
}

static void gen_block_body(G *g, Node *b, char *dest) {
    int i;
    lv_push(g, LV_BLOCK);
    for (i = 0; b && i < b->list.len; i++) {
        Node *s = b->list.items[i];
        bool last = i == b->list.len - 1;
        if (last && dest && s->kind == N_EXPRSTMT && !is_void(s->a->type)) {
            char *c;
            lv_push(g, LV_STMT);
            c = own(g, s->a);
            L(g, "%s = %s;", dest, c);
            lv_pop(g);
        } else {
            gen_stmt(g, s);
        }
    }
    (void)block_ends_with_jump;
    lv_pop(g);
}

static void gen_exprstmt(G *g, Node *e) {
    V v;
    if (e->kind == N_IF) {
        gen_if(g, e, NULL);
        return;
    }
    if (e->kind == N_MATCH) {
        gen_match(g, e, NULL);
        return;
    }
    v = gen(g, e);
    if (!v.c || !v.c[0]) {
        return;
    }
    if (is_void(e->type)) {
        L(g, "%s;", v.c);
        return;
    }
    if (v.own && is_rc(e->type)) {
        L(g, "%s(%s);", rc_fn(e->type, false), v.c);
        return;
    }
    if (v.var || simple(v.c) || is_num_lit(v.c)) {
        return;
    }
    if (is_call_text(v.c)) {
        L(g, "%s;", v.c);
    } else {
        L(g, "(void)%s;", par(v.c));
    }
}

static void gen_decl(G *g, Local *l, Node *value) {
    Type *t = l->type;
    vec_push(&g->declared, l);
    lv_push(g, LV_STMT);
    if (value->kind == N_LIST || value->kind == N_MAP) {
        g->hint = l->cname;
        gen(g, value);
        g->hint = NULL;
    } else {
        char *c = own(g, value);
        L(g, "%s %s = %s;", ct(t), l->cname, c);
    }
    reg_local(g, l->cname, t);
    if (l->nreads == 0 && !is_rc(t)) {
        L(g, "(void)%s;", l->cname);
    }
    lv_pop(g);
}

/* Lvalue for a place (local, field path, list element through a pointer). */
static char *gen_place(G *g, Node *n) {
    switch (n->kind) {
    case N_IDENT:
        return n->local->cname;
    case N_FIELD: {
        char *b = gen_place(g, n->a);
        const char *f = c_ident(n->a->type->fnames[n->idx]);
        if (str_starts(b, "(*") && b[strlen(b) - 1] == ')') {
            return xfmt("%.*s->%s", (int)(strlen(b) - 3), b + 2, f);
        }
        return xfmt("%s.%s", b, f);
    }
    case N_INDEX: {
        Type *lt = n->a->type;
        char *b = gen_place(g, n->a);
        char *i = val(g, n->b);
        char *p = tmp(g);
        L(g, "%s *%s = %s_at(%s, %s, %s, %d);", ct(lt->elem), p, ct(lt), b, i, F(n), n->line);
        return xfmt("(*%s)", p);
    }
    default:
        return xstrdup("0");
    }
}

static void gen_assign(G *g, Node *s) {
    Node *lhs = s->a;
    Node *rhs = s->b;
    Type *t = lhs->type;
    if (s->op == T_ASSIGN && lhs->kind == N_IDENT && rhs->kind == N_IDENT && rhs->rk == RK_LOCAL &&
        rhs->local == lhs->local) {
        return; /* x = x */
    }
    lv_push(g, LV_STMT);
    if (s->op == T_ASSIGN) {
        if (lhs->kind == N_INDEX) {
            Type *bt = lhs->a->type;
            Node *ns[2];
            char *out[2];
            char *r = val(g, rhs);
            char *b;
            if (has_effect(rhs) && !simple(r) && !is_num_lit(r)) {
                r = ensure_stable(g, r, t);
            }
            b = gen_place(g, lhs->a);
            ns[0] = lhs->b;
            (void)ns;
            out[0] = val(g, lhs->b);
            (void)out;
            if (bt->kind == TY_MAP) {
                L(g, "%s_set(%s, %s, %s);", ct(bt), b, out[0], r);
            } else if (lhs->a->kind == N_IDENT && lhs->a->rk == RK_LOCAL && !is_rc(bt->elem) &&
                       find_cache(g, lhs->a->local)) {
                ListCache *c = find_cache(g, lhs->a->local);
                L(g, "%s[tz_index(%s, %s, %s, %d)] = %s;", c->data, out[0], c->len, F(lhs), lhs->line, r);
            } else {
                L(g, "%s_set(%s, %s, %s, %s, %d);", ct(bt), b, out[0], r, F(lhs), lhs->line);
            }
        } else {
            char *c = own(g, rhs);
            char *place;
            if (is_rc(t)) {
                if (!simple(c) && !str_starts(c, "tz_str_lit(")) {
                    char *n = tmp(g);
                    L(g, "%s %s = %s;", ct(t), n, c);
                    c = n;
                }
                place = gen_place(g, lhs);
                L(g, "%s(%s);", rc_fn(t, false), place);
                L(g, "%s = %s;", place, c);
            } else {
                if (has_effect(rhs) && lhs->kind != N_IDENT) {
                    c = ensure_stable(g, c, t);
                }
                place = gen_place(g, lhs);
                L(g, "%s = %s;", place, c);
            }
        }
    } else {
        int bop = s->op == T_PLUSEQ ? T_PLUS
                  : s->op == T_MINUSEQ ? T_MINUS
                  : s->op == T_STAREQ ? T_STAR
                  : s->op == T_SLASHEQ ? T_SLASH
                  : T_PERCENT;
        char *r = val(g, rhs);
        char *place;
        V nv;
        if (has_effect(rhs) && lhs->kind != N_IDENT) {
            r = ensure_stable(g, r, rhs->type);
        }
        place = gen_place(g, lhs);
        if (t == ty_float && bop != T_PERCENT) {
            L(g, "%s %s= %s;", place, c_op(bop), r);
        } else {
            nv = binop_text(s, bop, t, place, r);
            if (is_rc(t)) {
                char *n = tmp(g);
                L(g, "%s %s = %s;", ct(t), n, nv.c);
                L(g, "%s(%s);", rc_fn(t, false), place);
                L(g, "%s = %s;", place, n);
            } else {
                L(g, "%s = %s;", place, nv.c);
            }
        }
    }
    lv_pop(g);
}

static bool is_res_void(Type *t) {
    return t && t->kind == TY_RES && is_void(t->elem);
}

static void emit_return_value(G *g, Node *value) {
    char *c = own(g, value);
    if (live_owns(g, LV_FN)) {
        if (!simple(c) || !str_starts(c, "_t")) {
            char *n = tmp(g);
            L(g, "%s %s = %s;", ct(g->fn->ret), n, c);
            c = n;
        }
        release_to(g, LV_FN);
    }
    L(g, "return %s;", c);
    g->ended = true;
}

static void gen_return(G *g, Node *s) {
    lv_push(g, LV_STMT);
    if (s->a) {
        emit_return_value(g, s->a);
    } else {
        release_to(g, LV_FN);
        if (is_res_void(g->fn->ret)) {
            L(g, "return tz_res_void_ok();");
        } else {
            L(g, "return;");
        }
        g->ended = true;
    }
    lv_pop(g);
}

static void gen_while(G *g, Node *s) {
    char *c;
    int cached = cache_loop_lists(g, s->a, s->b);
    if (try_inline(g, s->a, &c)) {
        L(g, "while (%s) {", c);
        g->ind++;
    } else {
        char *t;
        L(g, "for (;;) {");
        g->ind++;
        lv_push(g, LV_STMT);
        c = val(g, s->a);
        t = tmp(g);
        L(g, "bool %s = %s;", t, c);
        lv_pop(g);
        L(g, "if (!%s) {", t);
        L(g, "    break;");
        L(g, "}");
    }
    lv_push(g, LV_LOOP);
    gen_block_body(g, s->b, NULL);
    lv_pop(g);
    g->ind--;
    L(g, "}");
    uncache_loop_lists(g, cached);
}

static void loop_elem(G *g, Local *l, char *src) {
    if (!l) {
        return;
    }
    vec_push(&g->declared, l);
    L(g, "%s %s = %s;", ct(l->type), l->cname, src);
    if (is_rc(l->type)) {
        L(g, "%s(%s);", rc_fn(l->type, true), l->cname);
        own_push(g->lv, l->cname, l->type);
    } else if (l->nreads == 0) {
        L(g, "(void)%s;", l->cname);
    }
}

static void gen_for(G *g, Node *s) {
    Node *it = s->a;
    Type *t = it->type;
    Local *x = s->local;
    Local *k = s->local2;
    int cached = cache_loop_lists(g, s->a, s->b);
    lv_push(g, LV_STMT);
    if (it->kind == N_RANGE) {
        Node *ns[2];
        char *out[2];
        char *v = x ? x->cname : tmp(g);
        ns[0] = it->a;
        ns[1] = it->b;
        gen_ops(g, ns, 2, 0, out);
        out[1] = ensure_stable(g, out[1], ty_int);
        if (!it->flag) {
            L(g, "for (int64_t %s = %s; %s < %s; %s++) {", v, out[0], v, out[1], v);
        } else if (is_num_lit(out[1]) && !str_eq(out[1], "9223372036854775807")) {
            L(g, "for (int64_t %s = %s; %s <= %s; %s++) {", v, out[0], v, out[1], v);
        } else {
            char *go = tmp(g);
            out[0] = ensure_stable(g, out[0], ty_int);
            L(g, "for (int64_t %s = %s, %s = %s <= %s; %s; %s = %s < %s, %s += %s) {", v, out[0], go, out[0], out[1],
              go, go, v, out[1], v, go);
        }
        g->ind++;
        lv_push(g, LV_LOOP);
        if (x && x->nreads == 0) {
            L(g, "(void)%s;", v);
        }
    } else if (t == ty_range) {
        char *r = ensure_stable(g, val(g, it), t);
        char *v = x ? x->cname : tmp(g);
        char *go = tmp(g);
        L(g, "for (int64_t %s = %s.start, %s = %s.inclusive ? %s.start <= %s.end : %s.start < %s.end; %s; %s = %s.inclusive ? %s < %s.end : %s < %s.end - 1, %s += %s) {",
          v, r, go, r, r, r, r, r, go, go, r, v, r, v, r, v, go);
        g->ind++;
        lv_push(g, LV_LOOP);
        if (x && x->nreads == 0) {
            L(g, "(void)%s;", v);
        }
    } else if (t->kind == TY_LIST) {
        V lv = gen(g, it);
        char *l;
        char *i;
        if (lv.own) {
            l = use_val(g, lv, t);
        } else {
            l = tmp(g);
            L(g, "%s %s = %s;", ct(t), l, lv.c);
            L(g, "%s(%s);", rc_fn(t, true), l);
            reg_tmp(g, l, t);
        }
        i = k ? k->cname : tmp(g);
        L(g, "for (int64_t %s = 0; %s < %s->len; %s++) {", i, i, l, i);
        g->ind++;
        lv_push(g, LV_LOOP);
        loop_elem(g, x, xfmt("%s->data[%s]", l, i));
    } else {
        /* map: iterate over snapshots of its keys (and values) */
        char *m = val(g, it);
        char *ks = tmp(g);
        char *vs = NULL;
        char *i = tmp(g);
        Type *klt = ty_list(t->key);
        Type *vlt = ty_list(t->elem);
        L(g, "%s %s = %s_keys(%s);", ct(klt), ks, ct(t), m);
        reg_tmp(g, ks, klt);
        if (k) {
            vs = tmp(g);
            L(g, "%s %s = %s_values(%s);", ct(vlt), vs, ct(t), m);
            reg_tmp(g, vs, vlt);
        }
        L(g, "for (int64_t %s = 0; %s < %s->len; %s++) {", i, i, ks, i);
        g->ind++;
        lv_push(g, LV_LOOP);
        if (k) {
            loop_elem(g, k, xfmt("%s->data[%s]", ks, i));
            loop_elem(g, x, xfmt("%s->data[%s]", vs, i));
        } else {
            loop_elem(g, x, xfmt("%s->data[%s]", ks, i));
        }
    }
    gen_block_body(g, s->b, NULL);
    lv_pop(g);
    g->ind--;
    L(g, "}");
    lv_pop(g);
    uncache_loop_lists(g, cached);
}

static void gen_stmt(G *g, Node *s) {
    switch (s->kind) {
    case N_EXPRSTMT:
        lv_push(g, LV_STMT);
        gen_exprstmt(g, s->a);
        lv_pop(g);
        return;
    case N_LET:
        if (s->local && s->b) {
            gen_decl(g, s->local, s->b);
        }
        return;
    case N_ASSIGN:
        if (s->flag) {
            gen_decl(g, s->local, s->b);
        } else {
            gen_assign(g, s);
        }
        return;
    case N_RETURN:
        gen_return(g, s);
        return;
    case N_BREAK:
    case N_CONTINUE:
        release_to(g, LV_LOOP);
        L(g, s->kind == N_BREAK ? "break;" : "continue;");
        g->ended = true;
        return;
    case N_WHILE:
        gen_while(g, s);
        return;
    case N_FOR:
        gen_for(g, s);
        return;
    case N_UNSAFE:
        L(g, "{");
        g->ind++;
        gen_block_body(g, s->a, NULL);
        g->ind--;
        L(g, "}");
        return;
    default:
        return;
    }
}

/* ================================================================ functions */

static char *fn_sig(FnInst *fi) {
    Buf b;
    int i;
    buf_init(&b);
    if (!fi->external) {
        buf_puts(&b, "static ");
    }
    buf_printf(&b, "%s %s(", is_void(fi->ret) ? "void" : ct(fi->ret), fi->cname);
    for (i = 0; i < fi->nparams; i++) {
        if (i) {
            buf_puts(&b, ", ");
        }
        buf_printf(&b, "%s %s", ct(fi->ptypes[i]), fi->params[i]->cname);
    }
    if (fi->nparams == 0) {
        buf_puts(&b, "void");
    }
    buf_putc(&b, ')');
    return buf_take(&b);
}

static bool is_entry_main(FnInst *fi) {
    Decl *d = fi->decl;
    return d->mod->is_entry && !d->recv && str_eq(d->name, "main");
}

/* True when the C emitted for statement s ends every path with a return
   (a return, or an if/else chain whose branches all end with one). The
   fallback return after such a body is unreachable and MSVC warns (C4702). */
static bool stmt_returns(Node *s);

static bool block_returns(Node *b) {
    return b && b->list.len > 0 && stmt_returns(b->list.items[b->list.len - 1]);
}

static bool stmt_returns(Node *s) {
    if (s->kind == N_RETURN) {
        return true;
    }
    if (s->kind == N_EXPRSTMT && s->a->kind == N_IF) {
        return s->a->c && block_returns(s->a->b) && block_returns(s->a->c);
    }
    return false;
}

static void gen_fn(Buf *out, FnInst *fi) {
    G g;
    Node *fn = fi->node;
    Node *body = fn->b;
    int i;
    int n = body ? body->list.len : 0;
    Type *rt = fi->ret;
    memset(&g, 0, sizeof g);
    g.b = out;
    g.fn = fi;
    buf_printf(out, "/* %s:%d */\n", fn->file->path, fn->line);
    buf_printf(out, "%s {\n", fn_sig(fi));
    g.ind = 1;
    lv_push(&g, LV_FN);
    for (i = 0; i < fi->nparams; i++) {
        if (fi->params[i]->nreads == 0) {
            L(&g, "(void)%s;", fi->params[i]->cname);
        }
    }
    lv_push(&g, LV_BLOCK);
    for (i = 0; i < n; i++) {
        Node *s = body->list.items[i];
        bool last = i == n - 1;
        if (last && s->kind == N_EXPRSTMT && !is_void(rt) && !is_void(s->a->type) && s->a->type == rt &&
            !(is_entry_main(fi) && rt != ty_int && !is_res_void(rt))) {
            lv_push(&g, LV_STMT);
            emit_return_value(&g, s->a);
            lv_pop(&g);
        } else {
            gen_stmt(&g, s);
        }
    }
    if (!g.ended) {
        if (is_res_void(rt)) {
            release_to(&g, LV_FN);
            L(&g, "return tz_res_void_ok();");
            g.ended = true;
        } else if (!is_void(rt) && n > 0 && stmt_returns(body->list.items[n - 1])) {
            g.ended = true;
        } else if (!is_void(rt)) {
            /* unreachable (every path returned or panicked); keeps C compilers quiet */
            const char *z = zero_of(rt);
            if (z[0] == '{') {
                L(&g, "return (%s){0};", ct(rt));
            } else {
                L(&g, "return %s;", z);
            }
            g.ended = true;
        }
    }
    lv_pop(&g);
    lv_pop(&g);
    buf_puts(out, "}\n");
}

/* ================================================================ program analysis */

static void count_reads(Node *n, bool lvalue_root) {
    int i;
    if (!n) {
        return;
    }
    switch (n->kind) {
    case N_IDENT:
        if (n->rk == RK_LOCAL && n->local && !lvalue_root) {
            n->local->nreads++;
        }
        return;
    case N_ASSIGN:
        if (n->a) {
            Node *l = n->a;
            if (l->kind == N_IDENT) {
                if (n->op != T_ASSIGN) {
                    count_reads(l, false);
                }
            } else {
                /* field/index places: the root is written, sub-expressions are read */
                Node *p = l;
                while (p->kind == N_FIELD || p->kind == N_INDEX) {
                    if (p->kind == N_INDEX) {
                        count_reads(p->b, false);
                    }
                    p = p->a;
                }
                count_reads(p, l->kind == N_FIELD && n->op == T_ASSIGN);
            }
        }
        count_reads(n->b, false);
        return;
    default:
        break;
    }
    count_reads(n->a, false);
    count_reads(n->b, false);
    count_reads(n->c, false);
    if (n->kind == N_CALL && n->d) {
        /* receiver is also n->a->a; counted through n->a */
    } else {
        count_reads(n->d, false);
    }
    for (i = 0; i < n->list.len; i++) {
        count_reads(n->list.items[i], false);
    }
    for (i = 0; i < n->list2.len; i++) {
        count_reads(n->list2.items[i], false);
    }
}

typedef struct {
    Module *mod;
    Vec fns;    /* FnInst* emitted in this module */
    Vec types;  /* Type* used, dependencies first */
    StrMap seen;
} TU;

static void use_type(TU *tu, Type *t);

static void use_type(TU *tu, Type *t) {
    int i;
    int j;
    if (!t) {
        return;
    }
    switch (t->kind) {
    case TY_ERROR:
    case TY_VOID:
    case TY_NONE:
    case TY_ERRANY:
    case TY_UNKNOWN:
    case TY_PARAM:
    case TY_INT:
    case TY_FLOAT:
    case TY_BOOL:
    case TY_STR:
    case TY_RANGE:
    case TY_CSCALAR:
    case TY_EXTERN:
        return;
    case TY_PTR:
        use_type(tu, t->elem);
        return;
    default:
        break;
    }
    if (ty_has_unknown(t)) {
        return;
    }
    if (strmap_has(&tu->seen, mg(t))) {
        return;
    }
    strmap_set(&tu->seen, mg(t), t);
    switch (t->kind) {
    case TY_LIST:
        use_type(tu, t->elem);
        use_type(tu, ty_opt(t->elem));
        break;
    case TY_MAP:
        use_type(tu, t->key);
        use_type(tu, t->elem);
        use_type(tu, ty_opt(t->elem));
        use_type(tu, ty_list(t->key));
        use_type(tu, ty_list(t->elem));
        break;
    case TY_OPT:
    case TY_RES:
        use_type(tu, t->elem);
        break;
    case TY_STRUCT:
        type_complete(t);
        for (i = 0; i < t->nfields; i++) {
            use_type(tu, t->ftypes[i]);
        }
        break;
    case TY_ENUM:
        type_complete(t);
        for (i = 0; i < t->nvariants; i++) {
            for (j = 0; j < t->variants[i].nfields; j++) {
                use_type(tu, t->variants[i].ftypes[j]);
            }
        }
        break;
    default:
        break;
    }
    vec_push(&tu->types, t);
}

static void use_node_types(TU *tu, Node *n) {
    int i;
    if (!n) {
        return;
    }
    if (n->kind >= N_TNAME && n->kind <= N_TRES) {
        return;
    }
    use_type(tu, n->type);
    if (n->aux) {
        use_type(tu, n->aux);
    }
    if (n->local) {
        use_type(tu, n->local->type);
    }
    if (n->local2) {
        use_type(tu, n->local2->type);
    }
    if (n->kind == N_FOR && n->a && n->a->type && n->a->type->kind == TY_MAP) {
        use_type(tu, ty_list(n->a->type->key));
        use_type(tu, ty_list(n->a->type->elem));
    }
    use_node_types(tu, n->a);
    use_node_types(tu, n->b);
    use_node_types(tu, n->c);
    use_node_types(tu, n->d);
    for (i = 0; i < n->list.len; i++) {
        use_node_types(tu, n->list.items[i]);
    }
    for (i = 0; i < n->list2.len; i++) {
        use_node_types(tu, n->list2.items[i]);
    }
}

/* ================================================================ type emission */

static void guard_open(Buf *b, const char *kind, const char *m) {
    buf_printf(b, "#ifndef TZ_%s_%s\n#define TZ_%s_%s\n", kind, m, kind, m);
}

static const char *elem_mangle(Type *t) {
    return mg(t->elem);
}

static void emit_fwd(Buf *b, Type *t) {
    if (predefined(t)) {
        return;
    }
    switch (t->kind) {
    case TY_STRUCT:
    case TY_ENUM:
        guard_open(b, "FWD", mg(t));
        buf_printf(b, "typedef struct %s %s;\n#endif\n", ct(t), ct(t));
        break;
    case TY_OPT:
        guard_open(b, "FWD", mg(t));
        buf_printf(b, "TZ_OPT_FWD(%s)\n#endif\n", elem_mangle(t));
        break;
    case TY_RES:
        guard_open(b, "FWD", mg(t));
        buf_printf(b, "TZ_RES_FWD(%s)\n#endif\n", elem_mangle(t));
        break;
    default:
        break;
    }
}

static const char *map_m(Type *t) {
    return mg(t) + 4; /* skip "map_" */
}

static void emit_listmap_type(Buf *b, Type *t) {
    if (predefined(t)) {
        return;
    }
    if (t->kind == TY_LIST) {
        buf_printf(b, "#ifndef TZ_DEF_%s\n#define TZ_FWD_%s\n#define TZ_DEF_%s\nTZ_LIST_TYPE(%s, %s)\n#endif\n", mg(t),
                   mg(t), mg(t), elem_mangle(t), ct(t->elem));
    } else if (t->kind == TY_MAP) {
        buf_printf(b, "#ifndef TZ_DEF_%s\n#define TZ_FWD_%s\n#define TZ_DEF_%s\nTZ_MAP_TYPE(%s, %s, %s)\n#endif\n",
                   mg(t), mg(t), mg(t), map_m(t), ct(t->key), ct(t->elem));
    }
}

static void emit_def(Buf *b, Type *t) {
    int i;
    int j;
    if (predefined(t)) {
        return;
    }
    switch (t->kind) {
    case TY_STRUCT:
        guard_open(b, "DEF", mg(t));
        buf_printf(b, "struct %s {\n", ct(t));
        for (i = 0; i < t->nfields; i++) {
            buf_printf(b, "    %s %s;\n", ct(t->ftypes[i]), c_ident(t->fnames[i]));
        }
        if (t->nfields == 0) {
            buf_puts(b, "    bool unused_;\n");
        }
        buf_puts(b, "};\n#endif\n");
        break;
    case TY_ENUM: {
        bool payload = false;
        guard_open(b, "DEF", mg(t));
        buf_puts(b, "enum {\n");
        for (i = 0; i < t->nvariants; i++) {
            buf_printf(b, "    %s%s\n", variant_tag(t, i), i + 1 < t->nvariants ? "," : "");
            if (t->variants[i].nfields) {
                payload = true;
            }
        }
        if (t->nvariants == 0) {
            buf_printf(b, "    TZ_%s_none_\n", mg(t));
        }
        buf_printf(b, "};\nstruct %s {\n    int32_t tag;\n", ct(t));
        if (payload) {
            buf_puts(b, "    union {\n");
            for (i = 0; i < t->nvariants; i++) {
                Variant *v = &t->variants[i];
                if (!v->nfields) {
                    continue;
                }
                buf_puts(b, "        struct {\n");
                for (j = 0; j < v->nfields; j++) {
                    buf_printf(b, "            %s %s;\n", ct(v->ftypes[j]), c_ident(v->fnames[j]));
                }
                buf_printf(b, "        } %s;\n", c_ident(v->name));
            }
            buf_puts(b, "    } as;\n");
        }
        buf_puts(b, "};\n#endif\n");
        break;
    }
    case TY_OPT:
        guard_open(b, "DEF", mg(t));
        buf_printf(b, "TZ_OPT_BODY(%s, %s)\n#endif\n", elem_mangle(t), ct(t->elem));
        break;
    case TY_RES:
        guard_open(b, "DEF", mg(t));
        buf_printf(b, "TZ_RES_BODY(%s, %s)\n#endif\n", elem_mangle(t), ct(t->elem));
        break;
    default:
        break;
    }
}

/* Definitions in dependency order: a struct, enum, option or result needs the
   complete definition of everything it holds by value (lists and maps are
   pointers and only need their typedef, emitted earlier). */
static void emit_def_rec(Buf *b, Type *t, StrMap *done) {
    int i;
    int j;
    if (!t || (t->kind != TY_STRUCT && t->kind != TY_ENUM && t->kind != TY_OPT && t->kind != TY_RES)) {
        return;
    }
    if (ty_has_unknown(t) || strmap_has(done, mg(t))) {
        return;
    }
    strmap_set(done, mg(t), t);
    if (t->kind == TY_STRUCT) {
        for (i = 0; i < t->nfields; i++) {
            emit_def_rec(b, t->ftypes[i], done);
        }
    } else if (t->kind == TY_ENUM) {
        for (i = 0; i < t->nvariants; i++) {
            for (j = 0; j < t->variants[i].nfields; j++) {
                emit_def_rec(b, t->variants[i].ftypes[j], done);
            }
        }
    } else {
        emit_def_rec(b, t->elem, done);
    }
    emit_def(b, t);
}

static const char *ret_or_nop(Type *t, bool retain) {
    return is_rc(t) ? rc_fn(t, retain) : "TZ_NOP";
}

static char *variant_params(Variant *v) {
    Buf b;
    int j;
    buf_init(&b);
    for (j = 0; j < v->nfields; j++) {
        if (j) {
            buf_puts(&b, ", ");
        }
        buf_printf(&b, "%s %s", ct(v->ftypes[j]), c_ident(v->fnames[j]));
    }
    if (v->nfields == 0) {
        buf_puts(&b, "void");
    }
    return buf_take(&b);
}

static void emit_protos(Buf *b, Type *t) {
    int i;
    switch (t->kind) {
    case TY_STRUCT:
        if (is_rc(t)) {
            guard_open(b, "PROTO", mg(t));
            buf_printf(b, "TZ_INLINE void %s(%s _v);\n", rc_fn(t, true), ct(t));
            buf_printf(b, "TZ_INLINE void %s(%s _v);\n#endif\n", rc_fn(t, false), ct(t));
        }
        break;
    case TY_ENUM:
        guard_open(b, "PROTO", mg(t));
        for (i = 0; i < t->nvariants; i++) {
            buf_printf(b, "TZ_INLINE %s %s(%s);\n", ct(t), variant_ctor_name(t, i), variant_params(&t->variants[i]));
        }
        if (is_rc(t)) {
            buf_printf(b, "TZ_INLINE void %s(%s _v);\n", rc_fn(t, true), ct(t));
            buf_printf(b, "TZ_INLINE void %s(%s _v);\n", rc_fn(t, false), ct(t));
        }
        buf_puts(b, "#endif\n");
        break;
    case TY_LIST:
        if (!predefined(t)) {
            guard_open(b, "PROTO", mg(t));
            buf_printf(b, "TZ_LIST_PROTOS(%s, %s, TZ_INLINE)\n#endif\n", elem_mangle(t), ct(t->elem));
        }
        break;
    case TY_MAP:
        if (!predefined(t)) {
            guard_open(b, "PROTO", mg(t));
            buf_printf(b, "TZ_MAP_PROTOS(%s, %s, %s, %s, %s, %s, TZ_INLINE)\n#endif\n", map_m(t), ct(t->key),
                       ct(t->elem), ct(ty_list(t->key)), ct(ty_list(t->elem)), ct(ty_opt(t->elem)));
        }
        break;
    case TY_OPT:
        if (!predefined(t)) {
            guard_open(b, "PROTO", mg(t));
            buf_printf(b, "TZ_OPT_PROTOS(%s, %s, TZ_INLINE)\n#endif\n", elem_mangle(t), ct(t->elem));
        }
        break;
    case TY_RES:
        if (!predefined(t)) {
            guard_open(b, "PROTO", mg(t));
            buf_printf(b, "TZ_RES_PROTOS(%s, %s, TZ_INLINE)\n#endif\n", elem_mangle(t), ct(t->elem));
        }
        break;
    default:
        break;
    }
}

static void emit_rc_helpers(Buf *b, Type *t, const char *loc, bool retain) {
    int i;
    int j;
    buf_printf(b, "/* %s */\nTZ_INLINE void %s(%s _v) {\n", loc, rc_fn(t, retain), ct(t));
    if (t->kind == TY_STRUCT) {
        for (i = 0; i < t->nfields; i++) {
            if (is_rc(t->ftypes[i])) {
                buf_printf(b, "    %s(_v.%s);\n", rc_fn(t->ftypes[i], retain), c_ident(t->fnames[i]));
            }
        }
    } else {
        bool first = true;
        for (i = 0; i < t->nvariants; i++) {
            Variant *v = &t->variants[i];
            bool any = false;
            for (j = 0; j < v->nfields; j++) {
                if (is_rc(v->ftypes[j])) {
                    any = true;
                }
            }
            if (!any) {
                continue;
            }
            buf_printf(b, "    %sif (_v.tag == %s) {\n", first ? "" : "} else ", variant_tag(t, i));
            for (j = 0; j < v->nfields; j++) {
                if (is_rc(v->ftypes[j])) {
                    buf_printf(b, "        %s(_v.as.%s.%s);\n", rc_fn(v->ftypes[j], retain), c_ident(v->name),
                               c_ident(v->fnames[j]));
                }
            }
            first = false;
        }
        if (!first) {
            buf_puts(b, "    }\n");
        }
    }
    buf_puts(b, "}\n");
}

static void emit_impls(Buf *b, Type *t) {
    int i;
    int j;
    switch (t->kind) {
    case TY_STRUCT:
    case TY_ENUM: {
        Node *dn = t->decl->node;
        char *loc = xfmt("%s:%d", dn->file->path, dn->line);
        if (t->kind == TY_STRUCT && !is_rc(t)) {
            break;
        }
        guard_open(b, "IMPL", mg(t));
        if (t->kind == TY_ENUM) {
            for (i = 0; i < t->nvariants; i++) {
                Variant *v = &t->variants[i];
                buf_printf(b, "/* %s */\nTZ_INLINE %s %s(%s) {\n", loc, ct(t), variant_ctor_name(t, i),
                           variant_params(v));
                buf_printf(b, "    %s _v;\n    memset(&_v, 0, sizeof _v);\n    _v.tag = %s;\n", ct(t),
                           variant_tag(t, i));
                for (j = 0; j < v->nfields; j++) {
                    buf_printf(b, "    _v.as.%s.%s = %s;\n", c_ident(v->name), c_ident(v->fnames[j]),
                               c_ident(v->fnames[j]));
                }
                buf_puts(b, "    return _v;\n}\n");
            }
        }
        if (is_rc(t)) {
            emit_rc_helpers(b, t, loc, true);
            emit_rc_helpers(b, t, loc, false);
        }
        buf_puts(b, "#endif\n");
        break;
    }
    case TY_LIST:
        if (!predefined(t)) {
            guard_open(b, "IMPL", mg(t));
            buf_printf(b, "TZ_LIST_IMPL(%s, %s, %s, %s, TZ_INLINE)\n#endif\n", elem_mangle(t), ct(t->elem),
                       ret_or_nop(t->elem, true), ret_or_nop(t->elem, false));
        }
        break;
    case TY_MAP:
        if (!predefined(t)) {
            const char *hash = t->key == ty_str ? "tz_str_hash" : t->key == ty_bool ? "TZ_HASH_BOOL" : "tz_hash_int";
            const char *eq = t->key == ty_str ? "tz_str_eq" : "TZ_EQ_SCALAR";
            guard_open(b, "IMPL", mg(t));
            buf_printf(b, "TZ_MAP_IMPL(%s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, TZ_INLINE)\n#endif\n",
                       map_m(t), ct(t->key), ct(t->elem), ct(ty_list(t->key)), ct(ty_list(t->elem)),
                       ct(ty_opt(t->elem)), hash, eq, ret_or_nop(t->key, true),
                       ret_or_nop(t->key, false), ret_or_nop(t->elem, true), ret_or_nop(t->elem, false));
        }
        break;
    case TY_OPT:
        if (!predefined(t)) {
            guard_open(b, "IMPL", mg(t));
            buf_printf(b, "TZ_OPT_IMPL(%s, %s, %s, %s, TZ_INLINE)\n#endif\n", elem_mangle(t), ct(t->elem),
                       ret_or_nop(t->elem, true), ret_or_nop(t->elem, false));
        }
        break;
    case TY_RES:
        if (!predefined(t)) {
            guard_open(b, "IMPL", mg(t));
            buf_printf(b, "TZ_RES_IMPL(%s, %s, %s, %s, TZ_INLINE)\n#endif\n", elem_mangle(t), ct(t->elem),
                       ret_or_nop(t->elem, true), ret_or_nop(t->elem, false));
        }
        break;
    default:
        break;
    }
}

/* ================================================================ program */

static FnInst *main_inst(void) {
    Decl *d = (Decl *)strmap_get(&prog.entry->decls, "main");
    if (!d || d->kind != D_FN || d->insts.len == 0) {
        return NULL;
    }
    return (FnInst *)d->insts.items[0];
}

static void name_fn(FnInst *fi) {
    Decl *d = fi->decl;
    Module *dm = d->mod;
    char *base = d->recv ? xfmt("%s_%s", d->recv, d->name) : xstrdup(d->name);
    int i;
    if (d->is_extern) {
        fi->cname = xfmt("tz_%s_%s", dm->name, base);
        return;
    }
    for (i = 0; i < fi->ntargs; i++) {
        base = xfmt("%s__%s", base, mg(fi->targs[i]));
    }
    if (fi->external) {
        fi->cname = xfmt("tz_%s_%s", dm->name, base);
    } else if (fi->emit_mod->is_entry && dm->is_entry) {
        fi->cname = c_ident(base);
    } else {
        fi->cname = xfmt("%s_%s", dm->name, base);
    }
}

static Vec reachable; /* FnInst* in discovery order */

static void compute_reachable(void) {
    FnInst *m = main_inst();
    int i;
    int j;
    if (!m) {
        return;
    }
    m->reachable = true;
    vec_push(&reachable, m);
    for (i = 0; i < reachable.len; i++) {
        FnInst *fi = (FnInst *)reachable.items[i];
        for (j = 0; j < fi->calls.len; j++) {
            FnInst *c = (FnInst *)fi->calls.items[j];
            if (!c->decl->is_extern && c->emit_mod != fi->emit_mod) {
                c->external = true;
            }
            if (!c->reachable) {
                c->reachable = true;
                vec_push(&reachable, c);
            }
        }
    }
}

static bool imports_reach(Module *from, Module *to, int depth) {
    int i;
    if (from == to) {
        return true;
    }
    if (depth > 64) {
        return false;
    }
    for (i = 0; i < from->imports.order.len; i++) {
        Module *im = (Module *)strmap_get(&from->imports, (const char *)from->imports.order.items[i]);
        if (im && imports_reach(im, to, depth + 1)) {
            return true;
        }
    }
    return false;
}

static bool mod_emitted(Module *m) {
    int i;
    for (i = 0; i < prog.fninsts.len; i++) {
        FnInst *fi = (FnInst *)prog.fninsts.items[i];
        if (fi->reachable && !fi->decl->is_extern && fi->emit_mod == m) {
            return true;
        }
    }
    return false;
}

/* Generated files are <module>.tz.c / <module>.tz.h, so that a module named
   like a C header (string, math, time) never shadows the system one. */
static char *file_base(Module *m) {
    return xfmt("%s.tz", m->name);
}

static char *upper(const char *s) {
    char *r = xstrdup(s);
    char *p;
    for (p = r; *p; p++) {
        if (*p >= 'a' && *p <= 'z') {
            *p = (char)(*p - 'a' + 'A');
        }
    }
    return r;
}

static void add_file(Vec *out, char *name, char *text) {
    OutFile *f = (OutFile *)xcalloc(1, sizeof(OutFile));
    f->name = name;
    f->text = text;
    vec_push(out, f);
}

static void gen_module(Vec *out, Module *m) {
    TU tu;
    Buf h;
    Buf c;
    int i;
    char *base = file_base(m);
    FnInst *mainfi = main_inst();
    memset(&tu, 0, sizeof tu);
    tu.mod = m;
    for (i = 0; i < prog.fninsts.len; i++) {
        FnInst *fi = (FnInst *)prog.fninsts.items[i];
        if (fi->reachable && !fi->decl->is_extern && fi->emit_mod == m) {
            int k;
            vec_push(&tu.fns, fi);
            for (k = 0; k < fi->nparams; k++) {
                use_type(&tu, fi->ptypes[k]);
            }
            use_type(&tu, fi->ret);
            use_node_types(&tu, fi->node->b);
        }
    }

    /* ---- header */
    buf_init(&h);
    buf_printf(&h, "/* Generated by taz %s from %s. Do not edit. */\n", TAZ_VERSION, m->file->path);
    buf_printf(&h, "#ifndef TZ_GEN_%s_H\n#define TZ_GEN_%s_H\n\n#include \"tz_runtime.h\"\n", upper(m->name),
               upper(m->name));
    for (i = 0; i < prog.modules.len; i++) {
        Module *x = (Module *)prog.modules.items[i];
        if (x != m && imports_reach(m, x, 0) && mod_emitted(x)) {
            buf_printf(&h, "#include \"%s.h\"\n", file_base(x));
        }
    }
    for (i = 0; i < prog.modules.len; i++) {
        Module *x = (Module *)prog.modules.items[i];
        if (imports_reach(m, x, 0) && x->has_runtime_h) {
            buf_printf(&h, "#include \"tz_%s.h\"\n", x->name);
        }
    }
    for (i = 0; i < prog.modules.len; i++) {
        Module *x = (Module *)prog.modules.items[i];
        int k;
        if (!imports_reach(m, x, 0)) {
            continue;
        }
        for (k = 0; k < x->impc.len; k++) {
            buf_printf(&h, "#include \"%s\"\n", (char *)x->impc.items[k]);
        }
    }
    if (tu.types.len) {
        buf_puts(&h, "\n");
    }
    for (i = 0; i < tu.types.len; i++) {
        emit_fwd(&h, (Type *)tu.types.items[i]);
    }
    for (i = 0; i < tu.types.len; i++) {
        Type *t = (Type *)tu.types.items[i];
        if (t->kind == TY_LIST || t->kind == TY_MAP) {
            emit_listmap_type(&h, t);
        }
    }
    {
        StrMap done;
        memset(&done, 0, sizeof done);
        for (i = 0; i < tu.types.len; i++) {
            emit_def_rec(&h, (Type *)tu.types.items[i], &done);
        }
    }
    /* container and struct helpers: static inline, in the header so that C
       compilers do not warn about the unused ones */
    for (i = 0; i < tu.types.len; i++) {
        emit_protos(&h, (Type *)tu.types.items[i]);
    }
    for (i = 0; i < tu.types.len; i++) {
        emit_impls(&h, (Type *)tu.types.items[i]);
    }
    {
        bool any = false;
        for (i = 0; i < tu.fns.len; i++) {
            FnInst *fi = (FnInst *)tu.fns.items[i];
            if (fi->external) {
                if (!any) {
                    buf_puts(&h, "\n");
                    any = true;
                }
                buf_printf(&h, "%s;\n", fn_sig(fi));
            }
        }
    }
    buf_puts(&h, "\n#endif\n");
    add_file(out, xfmt("%s.h", base), buf_take(&h));

    /* ---- source */
    buf_init(&c);
    buf_printf(&c, "/* Generated by taz %s from %s. Do not edit. */\n#include \"%s.h\"\n", TAZ_VERSION, m->file->path,
               base);
    {
        bool any = false;
        for (i = 0; i < tu.fns.len; i++) {
            FnInst *fi = (FnInst *)tu.fns.items[i];
            if (!fi->external) {
                if (!any) {
                    buf_puts(&c, "\n");
                    any = true;
                }
                buf_printf(&c, "%s;\n", fn_sig(fi));
            }
        }
    }
    for (i = 0; i < tu.fns.len; i++) {
        buf_puts(&c, "\n");
        gen_fn(&c, (FnInst *)tu.fns.items[i]);
    }
    if (m->is_entry && mainfi) {
        Type *rt = mainfi->ret;
        buf_puts(&c, "\nint main(int argc, char **argv) {\n    tz_rt_init(argc, argv);\n");
        if (rt == ty_int) {
            buf_printf(&c, "    int64_t code = %s();\n    tz_rt_exit();\n    return tz_rt_exit_code(code);\n",
                       mainfi->cname);
        } else if (is_res_void(rt)) {
            buf_printf(&c,
                       "    tz_res_void result = %s();\n    tz_rt_exit();\n"
                       "    return tz_rt_main_result(result.ok, result.err);\n",
                       mainfi->cname);
        } else {
            buf_printf(&c, "    %s();\n    tz_rt_exit();\n    return 0;\n", mainfi->cname);
        }
        buf_puts(&c, "}\n");
    }
    add_file(out, xfmt("%s.c", base), buf_take(&c));
}

void gen_program(Vec *out) {
    int i;
    int j;
    compute_reachable();
    for (i = 0; i < prog.fninsts.len; i++) {
        FnInst *fi = (FnInst *)prog.fninsts.items[i];
        if (fi->reachable) {
            name_fn(fi);
        }
    }
    for (i = 0; i < prog.fninsts.len; i++) {
        FnInst *fi = (FnInst *)prog.fninsts.items[i];
        if (!fi->reachable || fi->decl->is_extern) {
            continue;
        }
        for (j = 0; j < fi->nparams; j++) {
            fi->params[j]->nreads = 0;
        }
    }
    for (i = 0; i < prog.fninsts.len; i++) {
        FnInst *fi = (FnInst *)prog.fninsts.items[i];
        if (fi->reachable && !fi->decl->is_extern) {
            count_reads(fi->node->b, false);
        }
    }
    for (i = 0; i < prog.modules.len; i++) {
        Module *m = (Module *)prog.modules.items[i];
        if (mod_emitted(m)) {
            gen_module(out, m);
        }
    }
}

void gen_runtime_files(Vec *names) {
    int i;
    bool any_mod = false;
    vec_push(names, "tz_runtime.h");
    vec_push(names, "tz_runtime.c");
    for (i = 0; i < prog.modules.len; i++) {
        Module *m = (Module *)prog.modules.items[i];
        char *h = xfmt("tz_%s.h", m->name);
        char *c = xfmt("tz_%s.c", m->name);
        if (m->has_runtime_h) {
            vec_push(names, h);
            if (runtime_has_file(c)) {
                vec_push(names, c);
                any_mod = true;
            }
        }
    }
    if (any_mod) {
        vec_push(names, "platform.h");
        vec_push(names, "platform_posix.c");
        vec_push(names, "platform_win32.c");
    }
}
