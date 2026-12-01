/* Lexer: follows grammar/lexical.peg.

   Newline rule (SPEC 2): a newline ends a statement, except when the line
   ends with a binary operator or a comma, or when a '(' or '[' (or a string
   interpolation '{') is still open. Inside '{ }' newlines are emitted and the
   parser skips them where a literal (map, struct) allows it.

   String interpolation is lexed into T_STR_START expr (T_STR_MID expr)* T_STR_END. */
#include "taz.h"

typedef enum { BR_PAREN, BR_BRACKET, BR_BRACE, BR_INTERP } BrKind;

typedef struct {
    SrcFile *f;
    const char *s;
    size_t n;
    size_t i;
    int line;
    size_t line_start;
    TokList *out;
    BrKind stack[256];
    int depth;
    int overflow; /* brackets beyond the stack */
} Lexer;

static const char *const tok_names[T__COUNT] = {
    "end of file", "newline", "identifier", "integer", "float", "string", "string",
    "string", "string", "directive",
    "'fn'", "'let'", "'if'", "'else'", "'while'", "'for'", "'in'", "'break'",
    "'continue'", "'return'", "'match'", "'struct'", "'enum'", "'pub'", "'extern'",
    "'type'", "'unsafe'", "'try'", "'true'", "'false'", "'none'", "'self'",
    "'('", "')'", "'['", "']'", "'{'", "'}'", "','", "':'", "'.'", "'->'", "'=>'",
    "'?'", "'!'", "'+'", "'-'", "'*'", "'/'", "'%'", "'+%'", "'-%'", "'*%'",
    "'=='", "'!='", "'<'", "'<='", "'>'", "'>='", "'&&'", "'||'", "'&'", "'|'",
    "'^'", "'~'", "'<<'", "'>>'", "'='", "'+='", "'-='", "'*='", "'/='", "'%='",
    "'...'", "'..<'"};

const char *tok_name(TokKind k) {
    if ((int)k < 0 || k >= T__COUNT) {
        return "token";
    }
    return tok_names[k];
}

static const struct {
    const char *word;
    TokKind kind;
} keywords[] = {
    {"fn", T_FN}, {"let", T_LET}, {"if", T_IF}, {"else", T_ELSE}, {"while", T_WHILE},
    {"for", T_FOR}, {"in", T_IN}, {"break", T_BREAK}, {"continue", T_CONTINUE},
    {"return", T_RETURN}, {"match", T_MATCH}, {"struct", T_STRUCT}, {"enum", T_ENUM},
    {"pub", T_PUB}, {"extern", T_EXTERN}, {"type", T_TYPE}, {"unsafe", T_UNSAFE},
    {"try", T_TRY}, {"true", T_TRUE}, {"false", T_FALSE}, {"none", T_NONE},
    {"self", T_SELF}, {NULL, T_EOF}};

static int col_of(Lexer *L, size_t pos) {
    return (int)(pos - L->line_start) + 1;
}

static void lerr(Lexer *L, size_t pos, int len, const char *hint, const char *msg) {
    diag_error(L->f, L->line, col_of(L, pos), len, hint, "%s", msg);
}

static Token *push_tok(Lexer *L, TokKind k, size_t start, size_t end) {
    Token *t;
    TokList *tl = L->out;
    if (tl->len == tl->cap) {
        tl->cap = tl->cap ? tl->cap * 2 : 256;
        tl->toks = (Token *)xrealloc(tl->toks, (size_t)tl->cap * sizeof(Token));
    }
    t = &tl->toks[tl->len++];
    memset(t, 0, sizeof *t);
    t->kind = k;
    t->line = L->line;
    t->col = col_of(L, start);
    t->len = (int)(end - start);
    return t;
}

static TokKind last_kind(Lexer *L) {
    if (L->out->len == 0) {
        return T_NEWLINE;
    }
    return L->out->toks[L->out->len - 1].kind;
}

/* Tokens after which a line break does not end the statement. */
static bool continues_line(TokKind k) {
    switch (k) {
    case T_PLUS: case T_MINUS: case T_STAR: case T_SLASH: case T_PERCENT:
    case T_PLUSW: case T_MINUSW: case T_STARW: case T_EQ: case T_NE: case T_LT:
    case T_LE: case T_GT: case T_GE: case T_ANDAND: case T_OROR: case T_AMP:
    case T_PIPE: case T_CARET: case T_SHL: case T_SHR: case T_ASSIGN:
    case T_PLUSEQ: case T_MINUSEQ: case T_STAREQ: case T_SLASHEQ: case T_PERCENTEQ:
    case T_DOTDOTDOT: case T_DOTDOTLT: case T_COMMA: case T_DOT: case T_FATARROW:
    case T_ARROW:
        return true;
    default:
        return false;
    }
}

static void newline(Lexer *L, size_t pos) {
    bool suppress = false;
    if (L->overflow == 0 && L->depth > 0) {
        BrKind top = L->stack[L->depth - 1];
        if (top == BR_PAREN || top == BR_BRACKET || top == BR_INTERP) {
            suppress = true;
        }
    }
    if (!suppress) {
        TokKind lk = last_kind(L);
        if (lk != T_NEWLINE && !continues_line(lk) && lk != T_LBRACE) {
            push_tok(L, T_NEWLINE, pos, pos);
        }
    }
}

static void bump_line(Lexer *L, size_t nl_pos) {
    L->line++;
    L->line_start = nl_pos + 1;
}

static void br_push(Lexer *L, BrKind k) {
    if (L->overflow || L->depth == (int)(sizeof L->stack / sizeof L->stack[0])) {
        L->overflow++;
        return;
    }
    L->stack[L->depth++] = k;
}

static void br_pop(Lexer *L) {
    if (L->overflow) {
        L->overflow--;
        return;
    }
    if (L->depth > 0) {
        L->depth--;
    }
}

/* Decode one UTF-8 sequence; returns its length or 0 if invalid. */
static int utf8_decode(const unsigned char *p, size_t avail, uint32_t *cp) {
    if (avail == 0) {
        return 0;
    }
    if (p[0] < 0x80) {
        *cp = p[0];
        return 1;
    }
    if ((p[0] & 0xE0) == 0xC0) {
        if (avail < 2 || (p[1] & 0xC0) != 0x80) {
            return 0;
        }
        *cp = ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
        return *cp >= 0x80 ? 2 : 0;
    }
    if ((p[0] & 0xF0) == 0xE0) {
        if (avail < 3 || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) {
            return 0;
        }
        *cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) |
              (uint32_t)(p[2] & 0x3F);
        if (*cp < 0x800 || (*cp >= 0xD800 && *cp <= 0xDFFF)) {
            return 0;
        }
        return 3;
    }
    if ((p[0] & 0xF8) == 0xF0) {
        if (avail < 4 || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 ||
            (p[3] & 0xC0) != 0x80) {
            return 0;
        }
        *cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
              ((uint32_t)(p[2] & 0x3F) << 6) | (uint32_t)(p[3] & 0x3F);
        if (*cp < 0x10000 || *cp > 0x10FFFF) {
            return 0;
        }
        return 4;
    }
    return 0;
}

static bool is_bidi(uint32_t cp) {
    return (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069) ||
           cp == 0x200E || cp == 0x200F || cp == 0x061C;
}

/* Validate UTF-8 and reject bidi controls (Trojan Source). Returns false on error. */
static bool validate_source(SrcFile *f) {
    const unsigned char *p = (const unsigned char *)f->text;
    size_t i = 0;
    int line = 1;
    size_t ls = 0;
    bool ok = true;
    while (i < f->len) {
        uint32_t cp;
        int k;
        if (p[i] == '\n') {
            line++;
            ls = i + 1;
            i++;
            continue;
        }
        if (p[i] < 0x80) {
            if (p[i] == 0) {
                diag_error(f, line, (int)(i - ls) + 1, 1, NULL, "NUL byte in source file");
                ok = false;
            }
            i++;
            continue;
        }
        k = utf8_decode(p + i, f->len - i, &cp);
        if (k == 0) {
            diag_error(f, line, (int)(i - ls) + 1, 1, "Taz source files must be UTF-8",
                       "invalid UTF-8 byte 0x%02X", (unsigned)p[i]);
            ok = false;
            i++;
            continue;
        }
        if (is_bidi(cp)) {
            diag_error(f, line, (int)(i - ls) + 1, 1,
                       "bidirectional controls can make code look different from what "
                       "it does (Trojan Source); remove it",
                       "Unicode bidirectional control character U+%04X is not allowed",
                       (unsigned)cp);
            ok = false;
        }
        i += (size_t)k;
    }
    return ok;
}

static void utf8_encode(Buf *b, uint32_t cp) {
    if (cp < 0x80) {
        buf_putc(b, (char)cp);
    } else if (cp < 0x800) {
        buf_putc(b, (char)(0xC0 | (cp >> 6)));
        buf_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        buf_putc(b, (char)(0xE0 | (cp >> 12)));
        buf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        buf_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else {
        buf_putc(b, (char)(0xF0 | (cp >> 18)));
        buf_putc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        buf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        buf_putc(b, (char)(0x80 | (cp & 0x3F)));
    }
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

/* Lex string text starting at L->i (just after '"' or the closing '}' of an
   interpolation). first: true when this is the start of the string literal. */
static void lex_string_part(Lexer *L, size_t tok_start, bool first) {
    Buf b;
    buf_init(&b);
    for (;;) {
        char c;
        if (L->i >= L->n || L->s[L->i] == '\n') {
            lerr(L, tok_start, (int)(L->i - tok_start), "close it with '\"' on the same line; use \\n for a newline",
                 "unterminated string literal");
            {
                Token *t = push_tok(L, first ? T_STR : T_STR_END, tok_start, L->i);
                t->slen = (int64_t)b.len;
                t->sval = buf_take(&b);
            }
            return;
        }
        c = L->s[L->i];
        if (c == '"') {
            Token *t;
            L->i++;
            t = push_tok(L, first ? T_STR : T_STR_END, tok_start, L->i);
            t->slen = (int64_t)b.len;
            t->sval = buf_take(&b);
            return;
        }
        if (c == '{') {
            Token *t;
            L->i++;
            t = push_tok(L, first ? T_STR_START : T_STR_MID, tok_start, L->i);
            t->slen = (int64_t)b.len;
            t->sval = buf_take(&b);
            br_push(L, BR_INTERP);
            return;
        }
        if (c == '\\') {
            size_t esc = L->i;
            char e = L->i + 1 < L->n ? L->s[L->i + 1] : '\0';
            L->i += 2;
            switch (e) {
            case 'n': buf_putc(&b, '\n'); break;
            case 't': buf_putc(&b, '\t'); break;
            case 'r': buf_putc(&b, '\r'); break;
            case '\\': buf_putc(&b, '\\'); break;
            case '"': buf_putc(&b, '"'); break;
            case '{': buf_putc(&b, '{'); break;
            case '}': buf_putc(&b, '}'); break;
            case '0': buf_putc(&b, '\0'); break;
            case 'u': {
                uint32_t cp = 0;
                int nd = 0;
                bool bad = false;
                if (L->i < L->n && L->s[L->i] == '{') {
                    L->i++;
                    while (L->i < L->n && hexval(L->s[L->i]) >= 0 && nd < 7) {
                        cp = cp * 16 + (uint32_t)hexval(L->s[L->i]);
                        L->i++;
                        nd++;
                    }
                    if (L->i < L->n && L->s[L->i] == '}' && nd >= 1 && nd <= 6) {
                        L->i++;
                    } else {
                        bad = true;
                    }
                } else {
                    bad = true;
                }
                if (bad) {
                    lerr(L, esc, (int)(L->i - esc), "write it as \\u{XXXX} with 1 to 6 hex digits",
                         "malformed unicode escape");
                } else if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
                    lerr(L, esc, (int)(L->i - esc), NULL, "invalid unicode code point in escape");
                } else if (is_bidi(cp)) {
                    lerr(L, esc, (int)(L->i - esc),
                         "bidirectional controls can make text look different from what it is (Trojan Source)",
                         "Unicode bidirectional control character is not allowed");
                } else {
                    utf8_encode(&b, cp);
                }
                break;
            }
            default:
                if (e == '\n' || e == '\0') {
                    L->i = esc + 1;
                }
                lerr(L, esc, 2, "valid escapes are \\n \\t \\r \\\\ \\\" \\{ \\} \\0 \\u{XXXX}",
                     "unknown escape sequence in string");
                break;
            }
            continue;
        }
        buf_putc(&b, c);
        L->i++;
    }
}

static void lex_number(Lexer *L) {
    size_t start = L->i;
    const char *s = L->s;
    uint64_t v = 0;
    bool overflow = false;
    bool is_float = false;
    Buf digits;
    Token *t;
    buf_init(&digits);
    if (s[L->i] == '0' && L->i + 1 < L->n && (s[L->i + 1] == 'x' || s[L->i + 1] == 'X' ||
                                               s[L->i + 1] == 'b' || s[L->i + 1] == 'B')) {
        int base = (s[L->i + 1] == 'x' || s[L->i + 1] == 'X') ? 16 : 2;
        int nd = 0;
        L->i += 2;
        while (L->i < L->n) {
            char c = s[L->i];
            int d;
            if (c == '_') {
                L->i++;
                continue;
            }
            d = hexval(c);
            if (d < 0 || d >= base) {
                if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
                    lerr(L, L->i, 1, NULL, base == 2 ? "invalid digit in binary literal"
                                                     : "invalid digit in hex literal");
                    L->i++;
                    continue;
                }
                break;
            }
            if (v > (UINT64_MAX - (uint64_t)d) / (uint64_t)base) {
                overflow = true;
            }
            v = v * (uint64_t)base + (uint64_t)d;
            nd++;
            L->i++;
        }
        if (nd == 0) {
            lerr(L, start, (int)(L->i - start), NULL, "missing digits after number prefix");
        }
        t = push_tok(L, T_INT, start, L->i);
        if (overflow || v > (uint64_t)INT64_MAX) {
            if (!overflow && v == (uint64_t)INT64_MAX + 1) {
                t->ival = v;
            } else {
                lerr(L, start, (int)(L->i - start), "int is a signed 64-bit integer",
                     "integer literal is too large");
                v = 0;
            }
        }
        t->ival = v;
        t->text = xstrndup(s + start, L->i - start);
        buf_free(&digits);
        return;
    }
    while (L->i < L->n && ((s[L->i] >= '0' && s[L->i] <= '9') || s[L->i] == '_')) {
        if (s[L->i] != '_') {
            int d = s[L->i] - '0';
            if (v > (UINT64_MAX - (uint64_t)d) / 10) {
                overflow = true;
            }
            v = v * 10 + (uint64_t)d;
            buf_putc(&digits, s[L->i]);
        }
        L->i++;
    }
    if (L->i < L->n && s[L->i] == '.' && (L->i + 1 >= L->n || !(s[L->i + 1] == '.' || (s[L->i + 1] >= '0' && s[L->i + 1] <= '9') ||
                                                            (s[L->i + 1] >= 'a' && s[L->i + 1] <= 'z') ||
                                                            (s[L->i + 1] >= 'A' && s[L->i + 1] <= 'Z') || s[L->i + 1] == '_'))) {
        /* "1." : a float literal needs digits on both sides of the dot */
        lerr(L, start, (int)(L->i + 1 - start), xfmt("write %.*s.0", (int)(L->i - start), s + start),
             "a float literal needs a digit after the dot");
        L->i++;
    } else if (L->i + 1 < L->n && s[L->i] == '.' && s[L->i + 1] >= '0' && s[L->i + 1] <= '9') {
        is_float = true;
        buf_putc(&digits, '.');
        L->i++;
        while (L->i < L->n && ((s[L->i] >= '0' && s[L->i] <= '9') || s[L->i] == '_')) {
            if (s[L->i] != '_') {
                buf_putc(&digits, s[L->i]);
            }
            L->i++;
        }
        if (L->i < L->n && (s[L->i] == 'e' || s[L->i] == 'E')) {
            size_t save = L->i;
            size_t j = L->i + 1;
            if (j < L->n && (s[j] == '+' || s[j] == '-')) {
                j++;
            }
            if (j < L->n && s[j] >= '0' && s[j] <= '9') {
                buf_putc(&digits, 'e');
                if (s[save + 1] == '-' || s[save + 1] == '+') {
                    buf_putc(&digits, s[save + 1]);
                }
                L->i = j;
                while (L->i < L->n && s[L->i] >= '0' && s[L->i] <= '9') {
                    buf_putc(&digits, s[L->i]);
                    L->i++;
                }
            }
        }
    }
    if (L->i < L->n && ((s[L->i] >= 'a' && s[L->i] <= 'z') || (s[L->i] >= 'A' && s[L->i] <= 'Z'))) {
        size_t bad = L->i;
        while (L->i < L->n && ((s[L->i] >= 'a' && s[L->i] <= 'z') || (s[L->i] >= 'A' && s[L->i] <= 'Z') ||
                               (s[L->i] >= '0' && s[L->i] <= '9') || s[L->i] == '_')) {
            L->i++;
        }
        lerr(L, bad, (int)(L->i - bad), NULL, "invalid suffix on number literal");
    }
    if (is_float) {
        t = push_tok(L, T_FLOAT, start, L->i);
        t->fval = strtod(buf_cstr(&digits), NULL);
        t->text = buf_take(&digits);
        return;
    }
    t = push_tok(L, T_INT, start, L->i);
    if (overflow || v > (uint64_t)INT64_MAX + 1) {
        lerr(L, start, (int)(L->i - start), "int is a signed 64-bit integer; use a float for larger values",
             "integer literal is too large");
        v = 0;
    }
    t->ival = v;
    t->text = buf_take(&digits);
}

static bool skip_block_comment(Lexer *L, bool *had_newline) {
    size_t start = L->i;
    int start_line = L->line;
    size_t start_ls = L->line_start;
    int depth = 0;
    while (L->i < L->n) {
        if (L->s[L->i] == '/' && L->i + 1 < L->n && L->s[L->i + 1] == '*') {
            depth++;
            L->i += 2;
            continue;
        }
        if (L->s[L->i] == '*' && L->i + 1 < L->n && L->s[L->i + 1] == '/') {
            depth--;
            L->i += 2;
            if (depth == 0) {
                return true;
            }
            continue;
        }
        if (L->s[L->i] == '\n') {
            *had_newline = true;
            bump_line(L, L->i);
        }
        L->i++;
    }
    diag_error(L->f, start_line, (int)(start - start_ls) + 1, 2, "close it with */ (block comments nest)",
               "unterminated block comment");
    return false;
}

static bool is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_ident_char(char c) {
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

void lex_file(SrcFile *f, TokList *out) {
    Lexer L;
    memset(&L, 0, sizeof L);
    L.f = f;
    L.s = f->text;
    L.n = f->len;
    L.line = 1;
    L.out = out;
    if (!validate_source(f)) {
        push_tok(&L, T_EOF, 0, 0);
        return;
    }
    /* shebang */
    if (L.n >= 2 && L.s[0] == '#' && L.s[1] == '!') {
        while (L.i < L.n && L.s[L.i] != '\n') {
            L.i++;
        }
    }
    while (L.i < L.n) {
        char c = L.s[L.i];
        size_t st = L.i;
        if (c == ' ' || c == '\t' || c == '\r') {
            L.i++;
            continue;
        }
        if (c == '\n') {
            newline(&L, L.i);
            bump_line(&L, L.i);
            L.i++;
            continue;
        }
        if (c == '/' && L.i + 1 < L.n && L.s[L.i + 1] == '/') {
            while (L.i < L.n && L.s[L.i] != '\n') {
                L.i++;
            }
            continue;
        }
        if (c == '/' && L.i + 1 < L.n && L.s[L.i + 1] == '*') {
            bool nl = false;
            size_t at = L.i;
            skip_block_comment(&L, &nl);
            if (nl) {
                newline(&L, at);
            }
            continue;
        }
        if (is_ident_start(c)) {
            Token *t;
            int k;
            char *word;
            while (L.i < L.n && is_ident_char(L.s[L.i])) {
                L.i++;
            }
            word = xstrndup(L.s + st, L.i - st);
            for (k = 0; keywords[k].word; k++) {
                if (str_eq(keywords[k].word, word)) {
                    break;
                }
            }
            t = push_tok(&L, keywords[k].word ? keywords[k].kind : T_IDENT, st, L.i);
            t->sval = word;
            continue;
        }
        if (c >= '0' && c <= '9') {
            lex_number(&L);
            continue;
        }
        if (c == '"') {
            L.i++;
            lex_string_part(&L, st, true);
            continue;
        }
        if (c == '@') {
            Token *t;
            L.i++;
            while (L.i < L.n && is_ident_char(L.s[L.i])) {
                L.i++;
            }
            if (L.i == st + 1) {
                lerr(&L, st, 1, "directives are @imp and @impc", "expected a directive name after '@'");
                continue;
            }
            t = push_tok(&L, T_DIRECTIVE, st, L.i);
            t->sval = xstrndup(L.s + st + 1, L.i - st - 1);
            continue;
        }
        {
            TokKind k = T_EOF;
            size_t len = 1;
            char d = L.i + 1 < L.n ? L.s[L.i + 1] : '\0';
            char e = L.i + 2 < L.n ? L.s[L.i + 2] : '\0';
            switch (c) {
            case '(': k = T_LPAREN; br_push(&L, BR_PAREN); break;
            case ')': k = T_RPAREN; br_pop(&L); break;
            case '[': k = T_LBRACKET; br_push(&L, BR_BRACKET); break;
            case ']': k = T_RBRACKET; br_pop(&L); break;
            case '{': k = T_LBRACE; br_push(&L, BR_BRACE); break;
            case '}':
                if (!L.overflow && L.depth > 0 && L.stack[L.depth - 1] == BR_INTERP) {
                    br_pop(&L);
                    L.i++;
                    lex_string_part(&L, st, false);
                    continue;
                }
                k = T_RBRACE;
                br_pop(&L);
                break;
            case ',': k = T_COMMA; break;
            case ':': k = T_COLON; break;
            case '?': k = T_QUESTION; break;
            case '~': k = T_TILDE; break;
            case '^': k = T_CARET; break;
            case '.':
                if (d == '.' && e == '.') {
                    k = T_DOTDOTDOT;
                    len = 3;
                } else if (d == '.' && e == '<') {
                    k = T_DOTDOTLT;
                    len = 3;
                } else {
                    k = T_DOT;
                }
                break;
            case '-':
                if (d == '>') { k = T_ARROW; len = 2; }
                else if (d == '%') { k = T_MINUSW; len = 2; }
                else if (d == '=') { k = T_MINUSEQ; len = 2; }
                else { k = T_MINUS; }
                break;
            case '+':
                if (d == '%') { k = T_PLUSW; len = 2; }
                else if (d == '=') { k = T_PLUSEQ; len = 2; }
                else { k = T_PLUS; }
                break;
            case '*':
                if (d == '%') { k = T_STARW; len = 2; }
                else if (d == '=') { k = T_STAREQ; len = 2; }
                else { k = T_STAR; }
                break;
            case '/':
                if (d == '=') { k = T_SLASHEQ; len = 2; }
                else { k = T_SLASH; }
                break;
            case '%':
                if (d == '=') { k = T_PERCENTEQ; len = 2; }
                else { k = T_PERCENT; }
                break;
            case '=':
                if (d == '=') { k = T_EQ; len = 2; }
                else if (d == '>') { k = T_FATARROW; len = 2; }
                else { k = T_ASSIGN; }
                break;
            case '!':
                if (d == '=') { k = T_NE; len = 2; }
                else { k = T_BANG; }
                break;
            case '<':
                if (d == '=') { k = T_LE; len = 2; }
                else if (d == '<') { k = T_SHL; len = 2; }
                else { k = T_LT; }
                break;
            case '>':
                if (d == '=') { k = T_GE; len = 2; }
                else if (d == '>') { k = T_SHR; len = 2; }
                else { k = T_GT; }
                break;
            case '&':
                if (d == '&') { k = T_ANDAND; len = 2; }
                else { k = T_AMP; }
                break;
            case '|':
                if (d == '|') { k = T_OROR; len = 2; }
                else { k = T_PIPE; }
                break;
            default:
                break;
            }
            if (k == T_EOF) {
                uint32_t cp = 0;
                int ul = utf8_decode((const unsigned char *)L.s + L.i, L.n - L.i, &cp);
                if (ul <= 0) {
                    ul = 1;
                }
                if (c == ';') {
                    lerr(&L, L.i, 1, "Taz statements end at the end of the line", "unexpected ';'");
                } else {
                    diag_error(L.f, L.line, col_of(&L, L.i), ul, NULL, "unexpected character '%.*s'",
                               ul, L.s + L.i);
                }
                L.i += (size_t)ul;
                continue;
            }
            L.i += len;
            push_tok(&L, k, st, L.i);
        }
    }
    if (last_kind(&L) != T_NEWLINE) {
        push_tok(&L, T_NEWLINE, L.i, L.i);
    }
    push_tok(&L, T_EOF, L.i, L.i);
}
