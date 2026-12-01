/* Recursive-descent parser following grammar/syntax.peg rule by rule, with
   precedence climbing for binary operators. On a syntax error the parser
   reports it, resynchronizes at the next newline or closing brace, and keeps
   going so one run reports every error. */
#include "taz.h"

typedef struct {
    SrcFile *f;
    Token *t;
    int n;
    int i;
    bool panic; /* suppress errors until resync */
    int nerr;
    int depth;  /* recursion depth (capped, see too_deep) */
    bool eof_reported;
} Parser;

#define MAX_DEPTH 500

void nl_push(NodeList *l, Node *n) {
    if (l->len == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 4;
        l->items = (Node **)xrealloc(l->items, (size_t)l->cap * sizeof(Node *));
    }
    l->items[l->len++] = n;
}

Node *node_new(NodeKind k, SrcFile *f, int line, int col, int len) {
    Node *n = (Node *)xcalloc(1, sizeof(Node));
    n->kind = k;
    n->file = f;
    n->line = line;
    n->col = col;
    n->len = len;
    return n;
}

static void clone_list(NodeList *dst, NodeList *src) {
    int i;
    memset(dst, 0, sizeof *dst);
    for (i = 0; i < src->len; i++) {
        nl_push(dst, node_clone(src->items[i]));
    }
}

Node *node_clone(Node *n) {
    Node *c;
    if (!n) {
        return NULL;
    }
    c = (Node *)xmalloc(sizeof(Node));
    *c = *n;
    c->a = node_clone(n->a);
    c->b = node_clone(n->b);
    c->c = node_clone(n->c);
    c->d = node_clone(n->d);
    clone_list(&c->list, &n->list);
    clone_list(&c->list2, &n->list2);
    c->type = NULL;
    c->rk = RK_NONE;
    c->ck = CK_NONE;
    c->bi = BI_NONE;
    c->local = NULL;
    c->local2 = NULL;
    c->fn = NULL;
    c->aux = NULL;
    if (n->kind != N_IDENT) {
        c->decl = n->decl;
    } else {
        c->decl = NULL;
    }
    return c;
}

void node_span(Node *n, Node *from, Node *to) {
    n->line = from->line;
    n->col = from->col;
    if (to->line == from->line && to->col + to->len >= from->col) {
        n->len = to->col + to->len - from->col;
    } else {
        int ll;
        src_line(from->file, from->line, &ll);
        n->len = ll - from->col + 1;
        if (n->len < 1) {
            n->len = 1;
        }
    }
}

static Token *peek(Parser *p) {
    return &p->t[p->i];
}

static Token *peek2(Parser *p) {
    return &p->t[p->i + 1 < p->n ? p->i + 1 : p->n - 1];
}

static TokKind pk(Parser *p) {
    return p->t[p->i].kind;
}

static Token *advance(Parser *p) {
    Token *t = &p->t[p->i];
    if (p->i < p->n - 1) {
        p->i++;
    }
    return t;
}

static bool accept(Parser *p, TokKind k) {
    if (pk(p) == k) {
        advance(p);
        return true;
    }
    return false;
}

static Node *mk(Parser *p, NodeKind k, Token *t) {
    return node_new(k, p->f, t->line, t->col, t->len > 0 ? t->len : 1);
}

static void perr_at(Parser *p, Token *t, const char *hint, const char *fmt, ...) {
    va_list ap;
    char *msg;
    if (p->panic) {
        return;
    }
    p->panic = true;
    p->nerr++;
    va_start(ap, fmt);
    msg = xvfmt(fmt, ap);
    va_end(ap);
    diag_error(p->f, t->line, t->col, t->len > 0 ? t->len : 1, hint, "%s", msg);
}

static const char *describe(Token *t) {
    switch (t->kind) {
    case T_IDENT:
        return xfmt("'%s'", t->sval);
    case T_INT:
    case T_FLOAT:
        return xfmt("number '%s'", t->text ? t->text : "");
    case T_STR:
    case T_STR_START:
        return "string";
    case T_DIRECTIVE:
        return xfmt("'@%s'", t->sval);
    default:
        return tok_name(t->kind);
    }
}

static bool expect(Parser *p, TokKind k, const char *ctx) {
    if (pk(p) == k) {
        advance(p);
        return true;
    }
    perr_at(p, peek(p), NULL, "expected %s %s, found %s", tok_name(k), ctx, describe(peek(p)));
    return false;
}

static void skip_nl(Parser *p) {
    while (pk(p) == T_NEWLINE) {
        advance(p);
    }
}

/* Skip to the next newline or closing brace at the current nesting level. */
static void resync(Parser *p) {
    int depth = 0;
    for (;;) {
        TokKind k = pk(p);
        if (k == T_EOF) {
            break;
        }
        if (depth == 0 && k == T_NEWLINE) {
            break;
        }
        if (depth == 0 && k == T_RBRACE) {
            break;
        }
        if (k == T_LBRACE || k == T_LPAREN || k == T_LBRACKET) {
            depth++;
        } else if (k == T_RBRACE || k == T_RPAREN || k == T_RBRACKET) {
            depth--;
            if (depth < 0) {
                depth = 0;
            }
        }
        advance(p);
    }
    p->panic = false;
}

static Node *parse_expr(Parser *p);
static Node *parse_type(Parser *p);
static Node *parse_block(Parser *p);
static Node *parse_stmt(Parser *p);
static Node *parse_pattern(Parser *p);
static Node *parse_type_inner(Parser *p);
static Node *parse_unary_inner(Parser *p);
static Node *parse_block_inner(Parser *p);
static Node *parse_pattern_inner(Parser *p);
static Node *parse_unary(Parser *p);

static char *expect_ident(Parser *p, const char *ctx) {
    if (pk(p) == T_IDENT) {
        return advance(p)->sval;
    }
    perr_at(p, peek(p), NULL, "expected a name %s, found %s", ctx, describe(peek(p)));
    return NULL;
}

/* Member names (after `fn` or `.`) may also be the keyword `in` (string.in). */
static char *expect_member(Parser *p, const char *ctx) {
    if (pk(p) == T_IN) {
        advance(p);
        return "in";
    }
    if (pk(p) == T_IDENT) {
        return advance(p)->sval;
    }
    perr_at(p, peek(p), NULL, "expected a name %s, found %s", ctx, describe(peek(p)));
    return NULL;
}

/* ---------- types ---------- */

static Node *parse_type_base(Parser *p) {
    Token *t = peek(p);
    Node *n;
    if (accept(p, T_LBRACKET)) {
        n = mk(p, N_TLIST, t);
        n->a = parse_type(p);
        expect(p, T_RBRACKET, "to close the list type");
        return n;
    }
    if (accept(p, T_LBRACE)) {
        n = mk(p, N_TMAP, t);
        n->a = parse_type(p);
        expect(p, T_COLON, "between map key and value types");
        n->b = parse_type(p);
        expect(p, T_RBRACE, "to close the map type");
        return n;
    }
    if (accept(p, T_LPAREN)) {
        n = parse_type(p);
        expect(p, T_RPAREN, "to close the type");
        return n;
    }
    if (pk(p) == T_IDENT) {
        advance(p);
        n = mk(p, N_TNAME, t);
        n->name = t->sval;
        if (pk(p) == T_DOT && peek2(p)->kind == T_IDENT) {
            advance(p);
            n->name2 = n->name; /* module qualifier */
            n->name = advance(p)->sval;
        }
        if (accept(p, T_LBRACKET)) {
            for (;;) {
                nl_push(&n->list, parse_type(p));
                if (!accept(p, T_COMMA)) {
                    break;
                }
            }
            expect(p, T_RBRACKET, "to close the type arguments");
        }
        return n;
    }
    perr_at(p, t, NULL, "expected a type, found %s", describe(t));
    n = mk(p, N_TNAME, t);
    n->name = "void";
    return n;
}

static Node *parse_type_inner(Parser *p) {
    Node *n = parse_type_base(p);
    for (;;) {
        Token *t = peek(p);
        if (t->kind == T_QUESTION) {
            Node *o = mk(p, N_TOPT, t);
            advance(p);
            o->a = n;
            node_span(o, n, o);
            n = o;
        } else if (t->kind == T_BANG) {
            Node *o = mk(p, N_TRES, t);
            advance(p);
            o->a = n;
            node_span(o, n, o);
            n = o;
        } else {
            break;
        }
    }
    return n;
}

/* ---------- expressions ---------- */

static Node *finish_span(Parser *p, Node *n, Token *start) {
    Token *last = &p->t[p->i > 0 ? p->i - 1 : 0];
    if (last->line == start->line) {
        n->line = start->line;
        n->col = start->col;
        n->len = last->col + last->len - start->col;
        if (n->len < 1) {
            n->len = 1;
        }
    }
    return n;
}

static Node *parse_string(Parser *p) {
    Token *t = advance(p);
    Node *n;
    if (t->kind == T_STR) {
        n = mk(p, N_STR, t);
        n->sval = t->sval;
        n->slen = t->slen;
        return n;
    }
    /* interpolated */
    n = mk(p, N_INTERP, t);
    {
        Node *s = mk(p, N_STR, t);
        s->sval = t->sval;
        s->slen = t->slen;
        nl_push(&n->list, s);
    }
    for (;;) {
        Token *pt;
        if (pk(p) == T_STR_MID || pk(p) == T_STR_END) {
            perr_at(p, peek(p), "put an expression between the braces, or escape the brace as \\{",
                    "empty interpolation in string");
        } else {
            nl_push(&n->list, parse_expr(p));
        }
        pt = peek(p);
        if (pt->kind == T_STR_MID || pt->kind == T_STR_END) {
            Node *s = mk(p, N_STR, pt);
            advance(p);
            s->sval = pt->sval;
            s->slen = pt->slen;
            nl_push(&n->list, s);
            if (pt->kind == T_STR_END) {
                break;
            }
        } else {
            perr_at(p, pt, "close the interpolation with '}'", "expected '}' to end the string interpolation, found %s",
                    describe(pt));
            /* skip to the end of the string */
            while (pk(p) != T_EOF && pk(p) != T_STR_END && pk(p) != T_NEWLINE) {
                advance(p);
            }
            accept(p, T_STR_END);
            break;
        }
    }
    finish_span(p, n, t);
    return n;
}

static Node *parse_if(Parser *p) {
    Token *t = advance(p);
    Node *n = mk(p, N_IF, t);
    expect(p, T_LPAREN, "after 'if' (conditions are written in parentheses)");
    n->a = parse_expr(p);
    expect(p, T_RPAREN, "to close the 'if' condition");
    n->b = parse_block(p);
    /* allow "}\nelse" */
    if (pk(p) == T_NEWLINE && peek2(p)->kind == T_ELSE) {
        advance(p);
    }
    if (accept(p, T_ELSE)) {
        if (pk(p) == T_IF) {
            Node *blk;
            Node *st;
            Node *inner;
            Token *it = peek(p);
            blk = mk(p, N_BLOCK, it);
            st = mk(p, N_EXPRSTMT, it);
            inner = parse_if(p);
            st->a = inner;
            st->line = inner->line;
            st->col = inner->col;
            st->len = inner->len;
            nl_push(&blk->list, st);
            n->c = blk;
        } else {
            n->c = parse_block(p);
        }
    }
    return n;
}

static Node *parse_arm_body(Parser *p) {
    if (pk(p) == T_LBRACE) {
        return parse_block(p);
    }
    {
        Token *t = peek(p);
        Node *blk = mk(p, N_BLOCK, t);
        Node *s = parse_stmt(p);
        if (s) {
            nl_push(&blk->list, s);
        }
        blk->flag = true; /* single-statement arm */
        return blk;
    }
}

static Node *parse_match(Parser *p) {
    Token *t = advance(p);
    Node *n = mk(p, N_MATCH, t);
    expect(p, T_LPAREN, "after 'match' (the subject is written in parentheses)");
    n->a = parse_expr(p);
    expect(p, T_RPAREN, "to close the 'match' subject");
    if (!expect(p, T_LBRACE, "to start the match arms")) {
        return n;
    }
    skip_nl(p);
    while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
        Token *at = peek(p);
        Node *arm = mk(p, N_ARM, at);
        int before = p->nerr;
        arm->a = parse_pattern(p);
        if (expect(p, T_FATARROW, "after the match pattern")) {
            arm->b = parse_arm_body(p);
        }
        if (p->nerr == before) {
            nl_push(&n->list, arm);
        }
        if (pk(p) != T_NEWLINE && pk(p) != T_RBRACE) {
            perr_at(p, peek(p), "put each match arm on its own line", "expected a newline after the match arm, found %s",
                    describe(peek(p)));
        }
        if (p->panic) {
            resync(p);
        }
        skip_nl(p);
    }
    expect(p, T_RBRACE, "to close the match");
    return n;
}

static bool is_typeish(Node *n) {
    if (n->paren) {
        return false;
    }
    if (n->kind == N_IDENT) {
        return true;
    }
    if (n->kind == N_FIELD && n->a->kind == N_IDENT && !n->a->paren) {
        return true;
    }
    return false;
}

static Node *parse_struct_lit(Parser *p, Node *typ) {
    Token *t = advance(p); /* { */
    Node *n = mk(p, N_STRUCTLIT, t);
    n->a = typ;
    skip_nl(p);
    while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
        Token *ft = peek(p);
        Node *fi = mk(p, N_FIELDINIT, ft);
        fi->name = expect_ident(p, "for a struct field");
        if (!fi->name) {
            break;
        }
        if (!expect(p, T_COLON, "after the field name")) {
            break;
        }
        skip_nl(p);
        fi->a = parse_expr(p);
        nl_push(&n->list, fi);
        skip_nl(p);
        if (!accept(p, T_COMMA)) {
            break;
        }
        skip_nl(p);
    }
    skip_nl(p);
    expect(p, T_RBRACE, "to close the struct literal");
    n->line = typ->line;
    n->col = typ->col;
    finish_span(p, n, &(Token){T_IDENT, typ->line, typ->col, 1, NULL, 0, 0, 0, NULL});
    return n;
}

static Node *parse_primary(Parser *p) {
    Token *t = peek(p);
    Node *n;
    switch (t->kind) {
    case T_INT:
        advance(p);
        n = mk(p, N_INT, t);
        n->ival = t->ival;
        n->text = t->text;
        return n;
    case T_FLOAT:
        advance(p);
        n = mk(p, N_FLOAT, t);
        n->fval = t->fval;
        n->text = t->text;
        return n;
    case T_TRUE:
    case T_FALSE:
        advance(p);
        n = mk(p, N_BOOL, t);
        n->ival = t->kind == T_TRUE;
        return n;
    case T_NONE:
        advance(p);
        return mk(p, N_NONE, t);
    case T_STR:
    case T_STR_START:
        return parse_string(p);
    case T_IDENT:
    case T_SELF:
        advance(p);
        n = mk(p, N_IDENT, t);
        n->name = t->kind == T_SELF ? "self" : t->sval;
        return n;
    case T_LPAREN:
        advance(p);
        n = parse_expr(p);
        expect(p, T_RPAREN, "to close the parenthesis");
        n->paren = true;
        return n;
    case T_LBRACKET:
        advance(p);
        n = mk(p, N_LIST, t);
        skip_nl(p);
        while (pk(p) != T_RBRACKET && pk(p) != T_EOF) {
            nl_push(&n->list, parse_expr(p));
            skip_nl(p);
            if (!accept(p, T_COMMA)) {
                break;
            }
            skip_nl(p);
        }
        expect(p, T_RBRACKET, "to close the list");
        return finish_span(p, n, t);
    case T_LBRACE:
        advance(p);
        n = mk(p, N_MAP, t);
        skip_nl(p);
        while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
            Node *pr = mk(p, N_PAIR, peek(p));
            pr->a = parse_expr(p);
            skip_nl(p);
            if (!expect(p, T_COLON, "between map key and value")) {
                break;
            }
            skip_nl(p);
            pr->b = parse_expr(p);
            nl_push(&n->list, pr);
            skip_nl(p);
            if (!accept(p, T_COMMA)) {
                break;
            }
            skip_nl(p);
        }
        skip_nl(p);
        expect(p, T_RBRACE, "to close the map");
        return finish_span(p, n, t);
    case T_IF:
        return parse_if(p);
    case T_MATCH:
        return parse_match(p);
    default:
        break;
    }
    perr_at(p, t, NULL, "expected an expression, found %s", describe(t));
    n = mk(p, N_INT, t);
    return n;
}

static Node *parse_postfix(Parser *p) {
    Token *start = peek(p);
    Node *n = parse_primary(p);
    for (;;) {
        Token *t = peek(p);
        if (t->kind == T_LPAREN) {
            Node *c = mk(p, N_CALL, t);
            advance(p);
            c->a = n;
            while (pk(p) != T_RPAREN && pk(p) != T_EOF) {
                nl_push(&c->list, parse_expr(p));
                if (!accept(p, T_COMMA)) {
                    break;
                }
            }
            expect(p, T_RPAREN, "to close the call arguments");
            n = finish_span(p, c, start);
        } else if (t->kind == T_LBRACKET) {
            Node *ix = mk(p, N_INDEX, t);
            advance(p);
            ix->a = n;
            ix->b = parse_expr(p);
            expect(p, T_RBRACKET, "to close the index");
            n = finish_span(p, ix, start);
        } else if (t->kind == T_DOT) {
            Node *f;
            Token *nt;
            advance(p);
            nt = peek(p);
            f = mk(p, N_FIELD, nt);
            f->a = n;
            if (nt->kind == T_IDENT || nt->kind == T_IN) {
                advance(p);
                f->name = nt->kind == T_IN ? "in" : nt->sval;
            } else if (nt->kind == T_INT) {
                perr_at(p, nt, NULL, "expected a field or method name after '.'");
                advance(p);
                f->name = "?";
            } else {
                perr_at(p, nt, NULL, "expected a field or method name after '.', found %s", describe(nt));
                f->name = "?";
            }
            n = f;
        } else if (t->kind == T_LBRACE && is_typeish(n) && t->line == p->t[p->i - 1].line) {
            n = parse_struct_lit(p, n);
        } else {
            break;
        }
    }
    return n;
}

static Node *parse_unary_inner(Parser *p) {
    Token *t = peek(p);
    if (t->kind == T_MINUS || t->kind == T_BANG || t->kind == T_TILDE) {
        Node *n = mk(p, N_UNARY, t);
        advance(p);
        n->op = (int)t->kind;
        n->a = parse_unary(p);
        node_span(n, n, n->a);
        n->line = t->line;
        n->col = t->col;
        return finish_span(p, n, t);
    }
    if (t->kind == T_TRY) {
        Node *n = mk(p, N_TRY, t);
        advance(p);
        n->a = parse_unary(p);
        return finish_span(p, n, t);
    }
    return parse_postfix(p);
}

static int binprec(TokKind k) {
    switch (k) {
    case T_OROR: return 1;
    case T_ANDAND: return 2;
    case T_EQ: case T_NE: case T_LT: case T_LE: case T_GT: case T_GE: return 3;
    case T_DOTDOTDOT: case T_DOTDOTLT: return 4;
    case T_PLUS: case T_MINUS: case T_PLUSW: case T_MINUSW: case T_PIPE: case T_CARET: return 5;
    case T_STAR: case T_SLASH: case T_PERCENT: case T_STARW: case T_AMP: case T_SHL: case T_SHR: return 6;
    default: return 0;
    }
}

static Node *parse_binary(Parser *p, int minprec) {
    Token *start = peek(p);
    Node *lhs = parse_unary(p);
    for (;;) {
        Token *t = peek(p);
        int prec = binprec(t->kind);
        Node *n;
        if (prec == 0 || prec < minprec) {
            break;
        }
        advance(p);
        if (t->kind == T_DOTDOTDOT || t->kind == T_DOTDOTLT) {
            n = mk(p, N_RANGE, t);
            n->flag = t->kind == T_DOTDOTDOT;
            n->a = lhs;
            n->b = parse_binary(p, prec + 1);
        } else {
            n = mk(p, N_BINARY, t);
            n->op = (int)t->kind;
            n->a = lhs;
            n->b = parse_binary(p, prec + 1);
        }
        /* error location for binary ops spans both operands */
        finish_span(p, n, start);
        lhs = n;
    }
    return lhs;
}

static Node *parse_expr(Parser *p) {
    return parse_binary(p, 1);
}

/* ---------- patterns ---------- */

static Node *parse_pattern_lit(Parser *p) {
    Token *t = peek(p);
    Node *n;
    if (t->kind == T_MINUS) {
        Token *nt = peek2(p);
        advance(p);
        if (nt->kind == T_INT || nt->kind == T_FLOAT) {
            Node *u = mk(p, N_UNARY, t);
            u->op = T_MINUS;
            u->a = parse_primary(p);
            return finish_span(p, u, t);
        }
        perr_at(p, nt, NULL, "expected a number after '-' in pattern");
        return mk(p, N_INT, t);
    }
    if (t->kind == T_INT || t->kind == T_FLOAT || t->kind == T_STR || t->kind == T_TRUE ||
        t->kind == T_FALSE) {
        return parse_primary(p);
    }
    if (t->kind == T_STR_START) {
        perr_at(p, t, NULL, "string patterns cannot contain interpolation");
        return parse_primary(p);
    }
    n = mk(p, N_INT, t);
    perr_at(p, t, NULL, "expected a pattern, found %s", describe(t));
    return n;
}

static void parse_subpatterns(Parser *p, Node *n) {
    if (accept(p, T_LPAREN)) {
        n->flag = true;
        while (pk(p) != T_RPAREN && pk(p) != T_EOF) {
            nl_push(&n->list, parse_pattern(p));
            if (!accept(p, T_COMMA)) {
                break;
            }
        }
        expect(p, T_RPAREN, "to close the pattern");
    }
}

static Node *parse_pattern1(Parser *p) {
    Token *t = peek(p);
    Node *n;
    if (t->kind == T_IDENT && str_eq(t->sval, "_")) {
        advance(p);
        return mk(p, N_PWILD, t);
    }
    if (t->kind == T_NONE) {
        advance(p);
        return mk(p, N_PNONE, t);
    }
    if (t->kind == T_DOT) {
        advance(p);
        n = mk(p, N_PVARIANT, peek(p));
        n->name = expect_ident(p, "for the enum variant");
        parse_subpatterns(p, n);
        return finish_span(p, n, t);
    }
    if (t->kind == T_IDENT) {
        Token *t2 = peek2(p);
        if (t2->kind == T_LPAREN && (str_eq(t->sval, "ok") || str_eq(t->sval, "err") || str_eq(t->sval, "some"))) {
            NodeKind k = str_eq(t->sval, "ok") ? N_POK : str_eq(t->sval, "err") ? N_PERR : N_PSOME;
            advance(p);
            advance(p);
            n = mk(p, k, t);
            n->a = parse_pattern(p);
            expect(p, T_RPAREN, "to close the pattern");
            return finish_span(p, n, t);
        }
        if (t2->kind == T_DOT) {
            /* Type.variant or mod.Type.variant */
            n = mk(p, N_PVARIANT, t);
            advance(p);
            advance(p);
            {
                char *a = t->sval;
                char *b = expect_ident(p, "for the enum variant");
                if (pk(p) == T_DOT) {
                    advance(p);
                    n->name2 = xfmt("%s.%s", a, b ? b : "?");
                    n->d = mk(p, N_TNAME, t);
                    n->d->name2 = a;
                    n->d->name = b;
                    n->name = expect_ident(p, "for the enum variant");
                } else {
                    n->d = mk(p, N_TNAME, t);
                    n->d->name = a;
                    n->name = b;
                }
            }
            parse_subpatterns(p, n);
            return finish_span(p, n, t);
        }
        if (t2->kind == T_LPAREN) {
            advance(p);
            perr_at(p, t, "write enum variants as Type.variant(...) or .variant(...)",
                    "unknown pattern '%s(...)'", t->sval);
            return mk(p, N_PWILD, t);
        }
        advance(p);
        n = mk(p, N_PBIND, t);
        n->name = t->sval;
        return n;
    }
    n = parse_pattern_lit(p);
    if (pk(p) == T_DOTDOTDOT || pk(p) == T_DOTDOTLT) {
        Token *rt = advance(p);
        Node *r = mk(p, N_PRANGE, rt);
        r->flag = rt->kind == T_DOTDOTDOT;
        r->a = n;
        r->b = parse_pattern_lit(p);
        finish_span(p, r, t);
        return r;
    }
    {
        Node *l = mk(p, N_PLIT, t);
        l->a = n;
        return finish_span(p, l, t);
    }
}

static Node *parse_pattern_inner(Parser *p) {
    Token *t = peek(p);
    Node *first = parse_pattern1(p);
    if (pk(p) == T_PIPE) {
        Node *o = mk(p, N_POR, t);
        nl_push(&o->list, first);
        while (accept(p, T_PIPE)) {
            nl_push(&o->list, parse_pattern1(p));
        }
        return finish_span(p, o, t);
    }
    return first;
}

/* Deeply nested input ((((((... or {{{{... from a fuzzer) would overflow the
   C stack: past MAX_DEPTH levels report once and skip the rest of the file. */
static Node *too_deep(Parser *p) {
    Token *t = peek(p);
    Node *n = mk(p, N_INT, t);
    perr_at(p, t, "split it into smaller expressions or functions", "nesting is too deep (more than %d levels)",
            MAX_DEPTH);
    while (pk(p) != T_EOF) {
        advance(p);
    }
    p->eof_reported = true;
    return n;
}

static Node *parse_type(Parser *p) {
    Node *n;
    if (p->depth >= MAX_DEPTH) {
        return too_deep(p);
    }
    p->depth++;
    n = parse_type_inner(p);
    p->depth--;
    return n;
}

static Node *parse_unary(Parser *p) {
    Node *n;
    if (p->depth >= MAX_DEPTH) {
        return too_deep(p);
    }
    p->depth++;
    n = parse_unary_inner(p);
    p->depth--;
    return n;
}

static Node *parse_block(Parser *p) {
    Node *n;
    if (p->depth >= MAX_DEPTH) {
        return too_deep(p);
    }
    p->depth++;
    n = parse_block_inner(p);
    p->depth--;
    return n;
}

static Node *parse_pattern(Parser *p) {
    Node *n;
    if (p->depth >= MAX_DEPTH) {
        return too_deep(p);
    }
    p->depth++;
    n = parse_pattern_inner(p);
    p->depth--;
    return n;
}

/* ---------- statements ---------- */

static bool at_stmt_end(Parser *p) {
    TokKind k = pk(p);
    return k == T_NEWLINE || k == T_RBRACE || k == T_EOF;
}

static bool is_assign_op(TokKind k) {
    return k == T_ASSIGN || k == T_PLUSEQ || k == T_MINUSEQ || k == T_STAREQ || k == T_SLASHEQ ||
           k == T_PERCENTEQ;
}

static bool is_lvalue(Node *n) {
    if (n->paren) {
        return false;
    }
    if (n->kind == N_IDENT) {
        return true;
    }
    if (n->kind == N_FIELD || n->kind == N_INDEX) {
        return is_lvalue(n->a);
    }
    return false;
}

static Node *parse_stmt(Parser *p) {
    Token *t = peek(p);
    Node *n;
    switch (t->kind) {
    case T_LET: {
        advance(p);
        n = mk(p, N_LET, t);
        n->flag = true;
        {
            Token *nt = peek(p);
            n->name = expect_ident(p, "after 'let'");
            n->line = nt->line;
            n->col = nt->col;
            n->len = nt->len;
        }
        if (accept(p, T_COLON)) {
            n->a = parse_type(p);
        }
        if (expect(p, T_ASSIGN, "in 'let' declaration (let needs a value)")) {
            n->b = parse_expr(p);
        }
        return n;
    }
    case T_RETURN:
        advance(p);
        n = mk(p, N_RETURN, t);
        if (!at_stmt_end(p)) {
            n->a = parse_expr(p);
        }
        return n;
    case T_BREAK:
        advance(p);
        return mk(p, N_BREAK, t);
    case T_CONTINUE:
        advance(p);
        return mk(p, N_CONTINUE, t);
    case T_WHILE:
        advance(p);
        n = mk(p, N_WHILE, t);
        expect(p, T_LPAREN, "after 'while' (conditions are written in parentheses)");
        n->a = parse_expr(p);
        expect(p, T_RPAREN, "to close the 'while' condition");
        n->b = parse_block(p);
        return n;
    case T_FOR: {
        Token *vt;
        advance(p);
        n = mk(p, N_FOR, t);
        expect(p, T_LPAREN, "after 'for'");
        vt = peek(p);
        n->name = expect_ident(p, "for the loop variable");
        n->d = mk(p, N_IDENT, vt);
        if (accept(p, T_COMMA)) {
            n->name2 = n->name;
            n->name = expect_ident(p, "for the loop value variable");
        }
        expect(p, T_IN, "in 'for' loop");
        n->a = parse_expr(p);
        expect(p, T_RPAREN, "to close the 'for' header");
        n->b = parse_block(p);
        return n;
    }
    case T_UNSAFE:
        advance(p);
        n = mk(p, N_UNSAFE, t);
        n->a = parse_block(p);
        return n;
    case T_IDENT:
        if (peek2(p)->kind == T_COLON) {
            /* typed declaration: name: Type = expr */
            advance(p);
            advance(p);
            n = mk(p, N_LET, t);
            n->name = t->sval;
            n->a = parse_type(p);
            if (expect(p, T_ASSIGN, "in declaration")) {
                n->b = parse_expr(p);
            }
            return n;
        }
        break;
    default:
        break;
    }
    {
        Node *e = parse_expr(p);
        Token *ot = peek(p);
        if (is_assign_op(ot->kind)) {
            advance(p);
            n = mk(p, N_ASSIGN, ot);
            n->op = (int)ot->kind;
            n->a = e;
            if (!is_lvalue(e)) {
                diag_error(p->f, e->line, e->col, e->len, NULL, "cannot assign to this expression");
                p->nerr++;
            }
            n->b = parse_expr(p);
            n->line = e->line;
            n->col = e->col;
            n->len = e->len;
            return n;
        }
        n = mk(p, N_EXPRSTMT, t);
        n->a = e;
        n->line = e->line;
        n->col = e->col;
        n->len = e->len;
        return n;
    }
}

static Node *parse_block_inner(Parser *p) {
    Token *t = peek(p);
    Node *b = mk(p, N_BLOCK, t);
    if (!expect(p, T_LBRACE, "to start a block")) {
        return b;
    }
    skip_nl(p);
    while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
        Node *s;
        int before = p->nerr;
        s = parse_stmt(p);
        if (!p->panic && !at_stmt_end(p)) {
            perr_at(p, peek(p), "put each statement on its own line",
                    "expected a newline after the statement, found %s", describe(peek(p)));
        }
        if (p->panic) {
            resync(p);
        }
        if (s && p->nerr == before) {
            nl_push(&b->list, s);
        }
        skip_nl(p);
    }
    {
        Token *close = peek(p);
        if (close->kind == T_EOF) {
            if (!p->eof_reported) {
                p->eof_reported = true;
                p->panic = false;
                perr_at(p, t, "add the matching '}'", "unclosed '{'");
            }
            return b;
        }
        if (expect(p, T_RBRACE, "to close the block")) {
            b->c = mk(p, N_BLOCK, close); /* location of '}' */
        }
    }
    return b;
}

/* ---------- declarations ---------- */

static void parse_params(Parser *p, Node *fn) {
    expect(p, T_LPAREN, "to start the parameter list");
    while (pk(p) != T_RPAREN && pk(p) != T_EOF) {
        Token *t = peek(p);
        Node *prm = mk(p, N_PARAM, t);
        if (t->kind == T_SELF) {
            advance(p);
            prm->name = "self";
            prm->flag = true;
            if (fn->list.len > 0) {
                perr_at(p, t, NULL, "'self' must be the first parameter");
            }
            fn->flag = true;
        } else {
            prm->name = expect_ident(p, "for the parameter");
            if (!prm->name) {
                break;
            }
            if (!expect(p, T_COLON, "after the parameter name (parameter types are required)")) {
                break;
            }
            prm->a = parse_type(p);
        }
        nl_push(&fn->list, prm);
        if (!accept(p, T_COMMA)) {
            break;
        }
    }
    expect(p, T_RPAREN, "to close the parameter list");
}

static void parse_tparams(Parser *p, Node *n) {
    if (accept(p, T_LBRACKET)) {
        while (pk(p) != T_RBRACKET && pk(p) != T_EOF) {
            Token *t = peek(p);
            Node *tp = mk(p, N_TNAME, t);
            tp->name = expect_ident(p, "for the type parameter");
            if (!tp->name) {
                break;
            }
            nl_push(&n->list2, tp);
            if (!accept(p, T_COMMA)) {
                break;
            }
        }
        expect(p, T_RBRACKET, "to close the type parameters");
    }
}

static Node *parse_fn(Parser *p, bool pub, bool ext, bool in_impc) {
    Token *t = advance(p); /* fn */
    Token *nt = peek(p);
    Node *n = mk(p, N_FN, nt);
    n->pub = pub;
    n->ext = ext;
    n->name = expect_member(p, "for the function");
    (void)t;
    if (n->name && pk(p) == T_DOT) {
        advance(p);
        n->name2 = n->name; /* receiver type */
        n->name = expect_member(p, "for the method");
    }
    parse_tparams(p, n);
    parse_params(p, n);
    if (accept(p, T_ARROW)) {
        n->a = parse_type(p);
    }
    if (ext || in_impc) {
        if (pk(p) == T_LBRACE) {
            perr_at(p, peek(p), NULL, "extern functions have no body");
        }
        return n;
    }
    n->b = parse_block(p);
    return n;
}

static Node *parse_struct(Parser *p, bool pub) {
    Node *n;
    advance(p);
    n = mk(p, N_STRUCT, peek(p));
    n->pub = pub;
    n->name = expect_ident(p, "for the struct");
    parse_tparams(p, n);
    if (!expect(p, T_LBRACE, "to start the struct fields")) {
        return n;
    }
    skip_nl(p);
    while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
        Token *ft = peek(p);
        Node *f = mk(p, N_PARAM, ft);
        f->name = expect_ident(p, "for the field");
        if (f->name && expect(p, T_COLON, "after the field name")) {
            f->a = parse_type(p);
            nl_push(&n->list, f);
        }
        if (!p->panic && !accept(p, T_COMMA) && pk(p) != T_NEWLINE && pk(p) != T_RBRACE) {
            perr_at(p, peek(p), NULL, "expected a newline after the field, found %s", describe(peek(p)));
        }
        if (p->panic) {
            resync(p);
        }
        skip_nl(p);
    }
    expect(p, T_RBRACE, "to close the struct");
    return n;
}

static Node *parse_enum(Parser *p, bool pub) {
    Node *n;
    advance(p);
    n = mk(p, N_ENUM, peek(p));
    n->pub = pub;
    n->name = expect_ident(p, "for the enum");
    parse_tparams(p, n);
    if (!expect(p, T_LBRACE, "to start the enum variants")) {
        return n;
    }
    skip_nl(p);
    while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
        Token *vt = peek(p);
        Node *v = mk(p, N_VARIANT, vt);
        v->name = expect_ident(p, "for the variant");
        if (v->name && accept(p, T_LPAREN)) {
            while (pk(p) != T_RPAREN && pk(p) != T_EOF) {
                Token *ft = peek(p);
                Node *f = mk(p, N_PARAM, ft);
                f->name = expect_ident(p, "for the variant field");
                if (!f->name || !expect(p, T_COLON, "after the variant field name")) {
                    break;
                }
                f->a = parse_type(p);
                nl_push(&v->list, f);
                if (!accept(p, T_COMMA)) {
                    break;
                }
            }
            expect(p, T_RPAREN, "to close the variant fields");
        }
        if (v->name) {
            nl_push(&n->list, v);
        }
        if (!p->panic && !accept(p, T_COMMA) && pk(p) != T_NEWLINE && pk(p) != T_RBRACE) {
            perr_at(p, peek(p), NULL, "expected a newline after the variant, found %s", describe(peek(p)));
        }
        if (p->panic) {
            resync(p);
        }
        skip_nl(p);
    }
    expect(p, T_RBRACE, "to close the enum");
    return n;
}

static Node *parse_impc(Parser *p, Token *t) {
    Node *n = mk(p, N_IMPC, t);
    if (pk(p) != T_STR) {
        perr_at(p, peek(p), "write @impc \"header.h\"", "expected a header name string after @impc");
        return n;
    }
    n->sval = advance(p)->sval;
    finish_span(p, n, t);
    if (pk(p) == T_LBRACE) {
        advance(p);
        skip_nl(p);
        while (pk(p) != T_RBRACE && pk(p) != T_EOF) {
            Token *dt = peek(p);
            bool pub = accept(p, T_PUB);
            Node *d = NULL;
            dt = peek(p);
            if (dt->kind == T_FN) {
                d = parse_fn(p, true, true, true);
            } else if (dt->kind == T_TYPE) {
                advance(p);
                d = mk(p, N_EXTERN_TYPE, peek(p));
                d->name = expect_ident(p, "for the C type");
            } else if (dt->kind == T_LET) {
                advance(p);
                d = mk(p, N_CONST, peek(p));
                d->name = expect_ident(p, "for the C constant");
                if (expect(p, T_COLON, "after the constant name (C constants need a type)")) {
                    d->a = parse_type(p);
                }
            } else {
                perr_at(p, dt, "an @impc block contains fn, type and let declarations",
                        "unexpected %s in @impc block", describe(dt));
            }
            (void)pub;
            if (d) {
                d->pub = true;
                d->ext = true;
                nl_push(&n->list, d);
            }
            if (!p->panic && !at_stmt_end(p)) {
                perr_at(p, peek(p), NULL, "expected a newline after the declaration, found %s", describe(peek(p)));
            }
            if (p->panic) {
                resync(p);
            }
            skip_nl(p);
        }
        expect(p, T_RBRACE, "to close the @impc block");
    }
    return n;
}

static Node *parse_decl(Parser *p) {
    Token *t = peek(p);
    bool pub = false;
    bool ext = false;
    if (t->kind == T_DIRECTIVE) {
        advance(p);
        if (str_eq(t->sval, "imp")) {
            Node *n = mk(p, N_IMP, t);
            if (pk(p) != T_STR) {
                perr_at(p, peek(p), "write @imp \"tz/io\" or @imp \"./file\"", "expected a module path string after @imp");
                return n;
            }
            n->sval = advance(p)->sval;
            return finish_span(p, n, t);
        }
        if (str_eq(t->sval, "impc")) {
            return parse_impc(p, t);
        }
        perr_at(p, t, "directives are @imp and @impc", "unknown directive '@%s'", t->sval);
        return NULL;
    }
    if (accept(p, T_PUB)) {
        pub = true;
    }
    if (accept(p, T_EXTERN)) {
        ext = true;
    }
    t = peek(p);
    switch (t->kind) {
    case T_FN:
        return parse_fn(p, pub, ext, false);
    case T_STRUCT:
        if (ext) {
            perr_at(p, t, "use 'extern type Name' for an opaque C type", "a struct cannot be extern");
        }
        return parse_struct(p, pub);
    case T_ENUM:
        if (ext) {
            perr_at(p, t, NULL, "an enum cannot be extern");
        }
        return parse_enum(p, pub);
    case T_TYPE: {
        Node *n;
        if (!ext) {
            perr_at(p, t, "write 'extern type Name' to declare a type implemented in C", "expected 'extern' before 'type'");
        }
        advance(p);
        n = mk(p, N_EXTERN_TYPE, peek(p));
        n->pub = pub;
        n->name = expect_ident(p, "for the extern type");
        return n;
    }
    case T_LET: {
        Node *n;
        advance(p);
        n = mk(p, N_CONST, peek(p));
        n->pub = pub;
        n->name = expect_ident(p, "for the constant");
        if (accept(p, T_COLON)) {
            n->a = parse_type(p);
        }
        if (expect(p, T_ASSIGN, "in constant declaration")) {
            n->b = parse_expr(p);
        }
        return n;
    }
    default:
        break;
    }
    if (t->kind == T_IDENT || t->kind == T_IF || t->kind == T_FOR || t->kind == T_WHILE) {
        perr_at(p, t, "statements go inside functions, e.g. fn main() { ... }",
                "expected a declaration (fn, struct, enum, let, @imp), found %s", describe(t));
    } else {
        perr_at(p, t, NULL, "expected a declaration (fn, struct, enum, let, @imp), found %s", describe(t));
    }
    return NULL;
}

Node *parse_file(SrcFile *f) {
    Parser p;
    TokList tl;
    Node *root;
    memset(&tl, 0, sizeof tl);
    lex_file(f, &tl);
    memset(&p, 0, sizeof p);
    p.f = f;
    p.t = tl.toks;
    p.n = tl.len;
    root = node_new(N_MODULE, f, 1, 1, 1);
    skip_nl(&p);
    while (pk(&p) != T_EOF) {
        int before = p.nerr;
        Node *d = parse_decl(&p);
        if (!p.panic && !at_stmt_end(&p)) {
            perr_at(&p, peek(&p), NULL, "expected a newline after the declaration, found %s", describe(peek(&p)));
        }
        if (p.panic) {
            resync(&p);
            if (pk(&p) == T_RBRACE) {
                advance(&p);
            }
        }
        if (d && p.nerr == before) {
            nl_push(&root->list, d);
        }
        skip_nl(&p);
    }
    return root;
}
