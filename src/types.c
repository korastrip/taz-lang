/* Type interning, Taz spelling, DESIGN 4.1 mangling and C type names. */
#include "taz.h"

Type *ty_error, *ty_void, *ty_int, *ty_float, *ty_bool, *ty_str, *ty_range;
Type *ty_none, *ty_errany, *ty_unknown;

static Vec all_types;
static int next_id = 1;

static Type *mk_type(TypeKind k) {
    Type *t = (Type *)xcalloc(1, sizeof(Type));
    t->kind = k;
    t->id = next_id++;
    vec_push(&all_types, t);
    return t;
}

void types_init(void) {
    ty_error = mk_type(TY_ERROR);
    ty_void = mk_type(TY_VOID);
    ty_int = mk_type(TY_INT);
    ty_float = mk_type(TY_FLOAT);
    ty_bool = mk_type(TY_BOOL);
    ty_str = mk_type(TY_STR);
    ty_range = mk_type(TY_RANGE);
    ty_none = mk_type(TY_NONE);
    ty_errany = mk_type(TY_ERRANY);
    ty_unknown = mk_type(TY_UNKNOWN);
}

static Type *find(TypeKind k, Type *elem, Type *key, Decl *d, Type **args, int nargs) {
    int i;
    for (i = 0; i < all_types.len; i++) {
        Type *t = (Type *)all_types.items[i];
        int j;
        if (t->kind != k || t->elem != elem || t->key != key || t->decl != d || t->nargs != nargs) {
            continue;
        }
        for (j = 0; j < nargs; j++) {
            if (t->args[j] != args[j]) {
                break;
            }
        }
        if (j == nargs) {
            return t;
        }
    }
    return NULL;
}

static Type *intern(TypeKind k, Type *elem, Type *key, Decl *d, Type **args, int nargs) {
    Type *t = find(k, elem, key, d, args, nargs);
    if (t) {
        return t;
    }
    t = mk_type(k);
    t->elem = elem;
    t->key = key;
    t->decl = d;
    t->nargs = nargs;
    if (nargs) {
        t->args = (Type **)xmalloc((size_t)nargs * sizeof(Type *));
        memcpy(t->args, args, (size_t)nargs * sizeof(Type *));
    }
    return t;
}

Type *ty_list(Type *elem) {
    if (elem == ty_error) {
        return ty_error;
    }
    return intern(TY_LIST, elem, NULL, NULL, NULL, 0);
}

Type *ty_map(Type *key, Type *val) {
    if (key == ty_error || val == ty_error) {
        return ty_error;
    }
    return intern(TY_MAP, val, key, NULL, NULL, 0);
}

Type *ty_opt(Type *elem) {
    if (elem == ty_error) {
        return ty_error;
    }
    return intern(TY_OPT, elem, NULL, NULL, NULL, 0);
}

Type *ty_res(Type *elem) {
    if (elem == ty_error) {
        return ty_error;
    }
    return intern(TY_RES, elem, NULL, NULL, NULL, 0);
}

Type *ty_ptr(Type *elem) {
    return intern(TY_PTR, elem, NULL, NULL, NULL, 0);
}

Type *ty_param(Decl *d) {
    return intern(TY_PARAM, NULL, NULL, d, NULL, 0);
}

Type *ty_cscalar(const char *name, const char *ctext, bool is_float) {
    int i;
    Type *t;
    for (i = 0; i < all_types.len; i++) {
        t = (Type *)all_types.items[i];
        if (t->kind == TY_CSCALAR && str_eq(t->mangle, name)) {
            return t;
        }
    }
    t = mk_type(TY_CSCALAR);
    t->mangle = xstrdup(name);
    t->ctext = xstrdup(ctext);
    t->elem = is_float ? ty_float : ty_int;
    return t;
}

Type *ty_named(TypeKind k, Decl *d, Type **args, int nargs) {
    int i;
    for (i = 0; i < nargs; i++) {
        if (args[i] == ty_error) {
            return ty_error;
        }
    }
    return intern(k, NULL, NULL, d, args, nargs);
}

static void spell(Buf *b, Type *t) {
    int i;
    switch (t->kind) {
    case TY_ERROR: buf_puts(b, "<error>"); break;
    case TY_VOID: buf_puts(b, "void"); break;
    case TY_INT: buf_puts(b, "int"); break;
    case TY_FLOAT: buf_puts(b, "float"); break;
    case TY_BOOL: buf_puts(b, "bool"); break;
    case TY_STR: buf_puts(b, "str"); break;
    case TY_RANGE: buf_puts(b, "range"); break;
    case TY_NONE: buf_puts(b, "none"); break;
    case TY_ERRANY: buf_puts(b, "error"); break;
    case TY_UNKNOWN: buf_puts(b, "?"); break;
    case TY_LIST: buf_putc(b, '['); spell(b, t->elem); buf_putc(b, ']'); break;
    case TY_MAP:
        buf_putc(b, '{');
        spell(b, t->key);
        buf_puts(b, ": ");
        spell(b, t->elem);
        buf_putc(b, '}');
        break;
    case TY_OPT: spell(b, t->elem); buf_putc(b, '?'); break;
    case TY_RES: spell(b, t->elem); buf_putc(b, '!'); break;
    case TY_PTR: buf_puts(b, "ptr["); spell(b, t->elem); buf_putc(b, ']'); break;
    case TY_CSCALAR: buf_puts(b, t->mangle); break;
    case TY_STRUCT:
    case TY_ENUM:
    case TY_EXTERN:
    case TY_PARAM:
        buf_puts(b, t->decl->name);
        if (t->nargs) {
            buf_putc(b, '[');
            for (i = 0; i < t->nargs; i++) {
                if (i) {
                    buf_puts(b, ", ");
                }
                spell(b, t->args[i]);
            }
            buf_putc(b, ']');
        }
        break;
    }
}

char *ty_str_of(Type *t) {
    Buf b;
    buf_init(&b);
    spell(&b, t);
    return buf_take(&b);
}

const char *ty_mangle(Type *t) {
    Buf b;
    int i;
    if (t->mangle) {
        return t->mangle;
    }
    buf_init(&b);
    switch (t->kind) {
    case TY_VOID: buf_puts(&b, "void"); break;
    case TY_INT: buf_puts(&b, "int"); break;
    case TY_FLOAT: buf_puts(&b, "float"); break;
    case TY_BOOL: buf_puts(&b, "bool"); break;
    case TY_STR: buf_puts(&b, "str"); break;
    case TY_RANGE: buf_puts(&b, "range"); break;
    case TY_LIST: buf_printf(&b, "list_%s", ty_mangle(t->elem)); break;
    case TY_MAP: buf_printf(&b, "map_%s_%s", ty_mangle(t->key), ty_mangle(t->elem)); break;
    case TY_OPT: buf_printf(&b, "opt_%s", ty_mangle(t->elem)); break;
    case TY_RES: buf_printf(&b, "res_%s", ty_mangle(t->elem)); break;
    case TY_PTR: buf_printf(&b, "ptr_%s", ty_mangle(t->elem)); break;
    case TY_STRUCT:
    case TY_ENUM:
    case TY_EXTERN:
        if (t->decl->kind == D_CTYPE) {
            buf_puts(&b, t->decl->name);
            break;
        }
        buf_printf(&b, "%s_%s", t->decl->mod->name, t->decl->name);
        for (i = 0; i < t->nargs; i++) {
            buf_printf(&b, "__%s", ty_mangle(t->args[i]));
        }
        break;
    default:
        buf_puts(&b, "error");
        break;
    }
    t->mangle = buf_take(&b);
    return t->mangle;
}

const char *ty_c(Type *t) {
    if (t->cname) {
        return t->cname;
    }
    switch (t->kind) {
    case TY_VOID: t->cname = "void"; break;
    case TY_INT: t->cname = "int64_t"; break;
    case TY_FLOAT: t->cname = "double"; break;
    case TY_BOOL: t->cname = "bool"; break;
    case TY_STR: t->cname = "tz_str"; break;
    case TY_RANGE: t->cname = "tz_range"; break;
    case TY_CSCALAR: t->cname = xfmt("tz_%s", t->mangle); break;
    case TY_PTR:
        if (t->elem->kind == TY_VOID) {
            t->cname = "void *";
        } else if (t->elem->kind == TY_CSCALAR) {
            t->cname = xfmt("tz_%s *", t->elem->mangle);
        } else if (t->elem->kind == TY_EXTERN && t->elem->decl->kind == D_CTYPE) {
            t->cname = xfmt("%s *", t->elem->decl->name);
        } else if (t->elem->kind == TY_PTR) {
            t->cname = xfmt("%s*", ty_c(t->elem));
        } else {
            t->cname = xfmt("%s *", ty_c(t->elem));
        }
        break;
    case TY_EXTERN:
        if (t->decl->kind == D_CTYPE) {
            t->cname = t->decl->name;
            break;
        }
        t->cname = xfmt("tz_%s", ty_mangle(t));
        break;
    default:
        t->cname = xfmt("tz_%s", ty_mangle(t));
        break;
    }
    return t->cname;
}

bool ty_is_rc(Type *t) {
    switch (t->kind) {
    case TY_STR:
    case TY_LIST:
    case TY_MAP:
        return true;
    case TY_EXTERN:
        return t->decl->kind != D_CTYPE;
    case TY_OPT:
    case TY_RES:
        return t->kind == TY_RES || ty_is_rc(t->elem);
    case TY_STRUCT: {
        int i;
        if (t->rc_state) {
            return t->rc_state == 2;
        }
        type_complete(t);
        t->rc_state = 1;
        for (i = 0; i < t->nfields; i++) {
            if (ty_is_rc(t->ftypes[i])) {
                t->rc_state = 2;
            }
        }
        return t->rc_state == 2;
    }
    case TY_ENUM: {
        int i;
        int j;
        if (t->rc_state) {
            return t->rc_state == 2;
        }
        type_complete(t);
        t->rc_state = 1;
        for (i = 0; i < t->nvariants; i++) {
            for (j = 0; j < t->variants[i].nfields; j++) {
                if (ty_is_rc(t->variants[i].ftypes[j])) {
                    t->rc_state = 2;
                }
            }
        }
        return t->rc_state == 2;
    }
    default:
        return false;
    }
}

bool ty_has_unknown(Type *t) {
    if (!t) {
        return false;
    }
    switch (t->kind) {
    case TY_UNKNOWN:
    case TY_NONE:
    case TY_ERRANY:
        return true;
    case TY_LIST:
    case TY_OPT:
    case TY_RES:
        return ty_has_unknown(t->elem);
    case TY_MAP:
        return ty_has_unknown(t->key) || ty_has_unknown(t->elem);
    default:
        return false;
    }
}

bool ty_is_numeric(Type *t) {
    return t->kind == TY_INT || t->kind == TY_FLOAT;
}

Type *ty_subst(Type *t, Decl **params, Type **args, int n) {
    int i;
    if (!t || n == 0) {
        return t;
    }
    switch (t->kind) {
    case TY_PARAM:
        for (i = 0; i < n; i++) {
            if (t->decl == params[i]) {
                return args[i];
            }
        }
        return t;
    case TY_LIST:
        return ty_list(ty_subst(t->elem, params, args, n));
    case TY_MAP:
        return ty_map(ty_subst(t->key, params, args, n), ty_subst(t->elem, params, args, n));
    case TY_OPT:
        return ty_opt(ty_subst(t->elem, params, args, n));
    case TY_RES:
        return ty_res(ty_subst(t->elem, params, args, n));
    case TY_PTR:
        return ty_ptr(ty_subst(t->elem, params, args, n));
    case TY_STRUCT:
    case TY_ENUM: {
        Type **na;
        if (!t->nargs) {
            return t;
        }
        na = (Type **)xmalloc((size_t)t->nargs * sizeof(Type *));
        for (i = 0; i < t->nargs; i++) {
            na[i] = ty_subst(t->args[i], params, args, n);
        }
        return ty_named(t->kind, t->decl, na, t->nargs);
    }
    default:
        return t;
    }
}
