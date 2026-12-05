/* Core data structures of the Taz compiler: source files, diagnostics,
   tokens, AST, types, modules and function instances. */
#ifndef TAZ_H
#define TAZ_H

#include "util.h"

/* ---------- Source files and diagnostics ---------- */

typedef struct SrcFile {
    char *path;    /* as shown in diagnostics */
    char *text;    /* NUL-terminated */
    size_t len;
    int *line_starts;
    int nlines;
} SrcFile;

SrcFile *src_new(const char *path, char *text, size_t len);
const char *src_line(SrcFile *f, int line, int *len_out);

extern int diag_errors;
extern bool diag_quiet;
extern bool diag_color; /* ANSI colors on stderr (a terminal, NO_COLOR unset) */
extern FILE *diag_machine; /* when set, diagnostics are written there, one per line (taz lsp) */
void diag_error(SrcFile *f, int line, int col, int len, const char *hint, const char *fmt, ...);
void diag_plain(const char *fmt, ...); /* "taz: error: ..." without location */

/* ---------- Tokens ---------- */

typedef enum {
    T_EOF,
    T_NEWLINE,
    T_IDENT,
    T_INT,
    T_FLOAT,
    T_STR,       /* complete string without interpolation */
    T_STR_START, /* text before the first {expr} */
    T_STR_MID,   /* text between two {expr} */
    T_STR_END,   /* text after the last {expr} */
    T_DIRECTIVE, /* @name */
    /* keywords */
    T_FN, T_LET, T_IF, T_ELSE, T_WHILE, T_FOR, T_IN, T_BREAK, T_CONTINUE, T_RETURN,
    T_MATCH, T_STRUCT, T_ENUM, T_PUB, T_EXTERN, T_TYPE, T_UNSAFE, T_TRY, T_TRUE,
    T_FALSE, T_NONE, T_SELF,
    /* punctuation */
    T_LPAREN, T_RPAREN, T_LBRACKET, T_RBRACKET, T_LBRACE, T_RBRACE, T_COMMA, T_COLON,
    T_DOT, T_ARROW, T_FATARROW, T_QUESTION, T_BANG,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT, T_PLUSW, T_MINUSW, T_STARW,
    T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE, T_ANDAND, T_OROR,
    T_AMP, T_PIPE, T_CARET, T_TILDE, T_SHL, T_SHR,
    T_ASSIGN, T_PLUSEQ, T_MINUSEQ, T_STAREQ, T_SLASHEQ, T_PERCENTEQ,
    T_DOTDOTDOT, T_DOTDOTLT,
    T__COUNT
} TokKind;

typedef struct {
    TokKind kind;
    int line;
    int col;
    int len;
    char *sval;     /* identifiers, directive names, string pieces (decoded) */
    int64_t slen;   /* byte length of decoded string pieces */
    uint64_t ival;  /* integer literal magnitude */
    double fval;
    char *text;     /* raw source text of numbers */
} Token;

typedef struct {
    Token *toks;
    int len;
    int cap;
} TokList;

void lex_file(SrcFile *f, TokList *out);
const char *tok_name(TokKind k);

/* ---------- AST ---------- */

typedef enum {
    /* expressions */
    N_INT, N_FLOAT, N_BOOL, N_STR, N_INTERP, N_NONE, N_IDENT, N_UNARY, N_BINARY,
    N_CALL, N_INDEX, N_FIELD, N_STRUCTLIT, N_FIELDINIT, N_LIST, N_MAP, N_PAIR,
    N_RANGE, N_IF, N_MATCH, N_ARM, N_TRY, N_BLOCK, N_COERCE,
    /* statements */
    N_EXPRSTMT, N_LET, N_ASSIGN, N_RETURN, N_BREAK, N_CONTINUE, N_WHILE, N_FOR, N_UNSAFE,
    /* types */
    N_TNAME, N_TLIST, N_TMAP, N_TOPT, N_TRES,
    /* patterns */
    N_PWILD, N_PBIND, N_PLIT, N_PRANGE, N_PVARIANT, N_PNONE, N_POK, N_PERR, N_PSOME, N_POR,
    /* declarations */
    N_FN, N_PARAM, N_STRUCT, N_ENUM, N_VARIANT, N_EXTERN_TYPE, N_IMP, N_IMPC, N_CONST,
    N_MODULE
} NodeKind;

typedef struct Node Node;
typedef struct Type Type;
typedef struct Decl Decl;
typedef struct Module Module;
typedef struct FnInst FnInst;
typedef struct Local Local;

typedef struct {
    Node **items;
    int len;
    int cap;
} NodeList;

void nl_push(NodeList *l, Node *n);

/* Call kinds (Node.ck) */
enum {
    CK_NONE,
    CK_FN,       /* direct call of FnInst (free function, static method or method) */
    CK_BUILTIN,  /* builtin function, Node.bi */
    CK_METHOD_BI,/* builtin method on list/map/str/opt/res, Node.bi */
    CK_VARIANT,  /* enum variant constructor */
    CK_CFN       /* raw C function from an @impc block */
};

/* Builtins (Node.bi) */
enum {
    BI_NONE,
    BI_LEN, BI_STR, BI_INT, BI_FLOAT, BI_OK, BI_ERR, BI_PRINT, BI_ASSERT, BI_PANIC,
    BI_SOME,
    BI_FMT,   /* one %-specifier of a format, Node.name = flags, ival = width, idx = precision, op = conversion */
    BI_WRITE, /* io.printf / io.eprintf: write a str without newline, Node.op = 1 or 2 */
    /* methods */
    BM_PUSH, BM_POP, BM_INSERT, BM_REMOVE, BM_CLEAR, BM_SLICE, BM_CONTAINS,
    BM_GET, BM_HAS, BM_KEYS, BM_VALUES, BM_DEL,
    BM_UNWRAP, BM_OR, BM_IS_OK, BM_IS_ERR, BM_IS_NONE, BM_IS_SOME, BM_ERRMSG,
    BM_CPTR
};

/* Coercion kinds (Node.ck for N_COERCE) */
enum {
    CO_OPT_WRAP,  /* T -> T? */
    CO_OPT_NONE,  /* none -> T? */
    CO_RES_OK,    /* T -> T! */
    CO_RES_ERR,   /* err(...) -> T!  (a is the err call) */
    CO_RES_VOID_OK, /* (void value) -> void! */
    CO_RETYPE     /* empty list/map literal gets its concrete type */
};

/* Identifier resolution (Node.rk) */
enum {
    RK_NONE, RK_LOCAL, RK_FN, RK_MODULE, RK_TYPE, RK_CONST, RK_CCONST
};

struct Node {
    NodeKind kind;
    int line;
    int col;
    int len;
    SrcFile *file;
    int op;            /* token kind of operator / NL flags */
    char *name;
    char *name2;
    Node *a;
    Node *b;
    Node *c;
    Node *d;
    NodeList list;
    NodeList list2;
    uint64_t ival;
    double fval;
    char *sval;
    int64_t slen;
    char *text;
    bool flag;         /* let: immutable; range: inclusive; fn: has self; ... */
    bool pub;
    bool ext;
    bool paren;
    /* semantic info filled by the checker */
    Type *type;
    int rk;
    int ck;
    int bi;
    int idx;
    Local *local;
    Local *local2;
    FnInst *fn;
    Decl *decl;
    Module *mod;
    Type *aux;         /* extra type info (e.g. enum type of a variant) */
};

Node *node_new(NodeKind k, SrcFile *f, int line, int col, int len);
Node *node_clone(Node *n);
void node_span(Node *n, Node *from, Node *to); /* n covers from..to on from's line */

/* ---------- Types ---------- */

typedef enum {
    TY_ERROR, TY_VOID, TY_INT, TY_FLOAT, TY_BOOL, TY_STR, TY_RANGE,
    TY_NONE,    /* type of literal none before coercion */
    TY_ERRANY,  /* type of err(...) before coercion */
    TY_UNKNOWN, /* element of [] / {} before coercion */
    TY_LIST, TY_MAP, TY_OPT, TY_RES,
    TY_STRUCT, TY_ENUM, TY_EXTERN, TY_PTR, TY_PARAM,
    TY_CSCALAR  /* C scalar type (c_int ...) used only in @impc declarations */
} TypeKind;

typedef struct {
    char *name;
    int nfields;
    char **fnames;
    Type **ftypes;
} Variant;

struct Type {
    TypeKind kind;
    Type *elem;     /* list elem, opt/res inner, map value, ptr target */
    Type *key;      /* map key */
    Decl *decl;     /* struct/enum/extern/param */
    Type **args;    /* generic instance arguments */
    int nargs;
    int id;
    char *mangle;   /* DESIGN 4.1 mangled name */
    char *cname;    /* C type */
    /* struct instance */
    bool body_done;
    bool body_busy;
    int nfields;
    char **fnames;
    Type **ftypes;
    /* enum instance */
    int nvariants;
    Variant *variants;
    int rc_state;   /* 0 unknown, 1 no, 2 yes */
    char *ctext;    /* C scalar: C type text */
};

extern Type *ty_error, *ty_void, *ty_int, *ty_float, *ty_bool, *ty_str, *ty_range;
extern Type *ty_none, *ty_errany, *ty_unknown;

void types_init(void);
Type *ty_list(Type *elem);
Type *ty_map(Type *key, Type *val);
Type *ty_opt(Type *elem);
Type *ty_res(Type *elem);
Type *ty_ptr(Type *elem);
Type *ty_param(Decl *d);
Type *ty_cscalar(const char *name, const char *ctext, bool is_float);
Type *ty_named(TypeKind k, Decl *d, Type **args, int nargs);
char *ty_str_of(Type *t);   /* Taz spelling */
const char *ty_mangle(Type *t);
const char *ty_c(Type *t);
bool ty_is_rc(Type *t);
bool ty_has_unknown(Type *t);
bool ty_is_numeric(Type *t);
void type_complete(Type *t); /* fill struct fields / enum variants of an instance */
Type *ty_subst(Type *t, Decl **params, Type **args, int n);

/* ---------- Declarations, modules, functions ---------- */

typedef enum { D_FN, D_STRUCT, D_ENUM, D_EXTERN_TYPE, D_CONST, D_CFN, D_CTYPE, D_CCONST, D_TPARAM } DeclKind;

struct Decl {
    DeclKind kind;
    char *name;
    Module *mod;
    Node *node;
    bool pub;
    /* fn */
    char *recv;         /* receiver type name for methods */
    Decl *recv_decl;
    bool has_self;
    bool is_extern;
    int ntparams;
    Decl **tparams;
    Vec insts;          /* FnInst* or Type* instances */
    /* struct / enum */
    StrMap methods;     /* name -> Decl (fn) */
    /* const */
    Type *ctype;
    bool checking;
    Node *cvalue;       /* folded literal */
    /* raw C function: C types of params / return */
    char *csym;
};

struct Module {
    char *name;        /* module name used in symbols (io, sqlite, main) */
    char *key;         /* canonical path */
    char *dir;         /* directory used to resolve ./imports */
    SrcFile *file;
    Node *root;
    StrMap decls;      /* name -> Decl */
    StrMap imports;    /* alias -> Module */
    Vec impc;          /* char* headers */
    Vec order;         /* Decl* in source order */
    bool is_entry;
    bool is_std;
    int state;         /* 0 new, 1 loading, 2 loaded */
    bool has_runtime_h;/* runtime/tz_<name>.h exists */
    int index;
};

struct Local {
    char *name;
    char *cname;
    Type *type;
    bool is_let;
    bool is_param;
    bool is_self;
    int line;
    int nreads;        /* codegen: number of reads (unused locals get a (void) cast) */
};

struct FnInst {
    Decl *decl;
    Type **targs;
    int ntargs;
    Module *emit_mod;   /* module whose .c contains this function */
    Node *node;         /* fn node (cloned for generic instances) */
    Type **ptypes;
    Local **params;
    int nparams;
    Type *ret;
    Type *recv_type;
    int state;          /* 0 new, 1 return type known (annotated), 2 checking, 3 done */
    bool checked;
    char *cname;
    bool reachable;
    bool external;      /* referenced from another C file */
    Vec calls;          /* FnInst* */
    Vec rets;           /* return value nodes (for coercion) */
    int ntemps;
};

typedef struct {
    Vec modules;       /* Module*, dependencies before dependents */
    Module *entry;
    Vec fninsts;       /* all FnInst* */
    Vec types;         /* all named/generic types created */
    Vec links;         /* char*: -l libraries from taz.toml */
    Vec incdirs;
    Vec libdirs;
    Vec cflags;
    bool chaos;
} Program;

extern Program prog;

/* parser */
Node *parse_file(SrcFile *f);

/* loader + checker */
const char *std_lib_source(const char *name, size_t *len); /* lib/tz/<name>.tz */
bool runtime_has_file(const char *name);
bool load_program(const char *path);
/* Same, with the entry file's text given (unsaved editor buffer); path is
   still used for diagnostics and to resolve "./" imports. */
bool load_program_text(const char *path, char *text, size_t len);
int lsp_main(const char *self); /* taz lsp: language server on stdin/stdout */
void lsp_dump_symbols(FILE *f); /* taz check --symbols: what completion and hover need */
bool load_project_file(const char *entry_path); /* taz.toml next to the entry file */
bool check_program(void);
/* taz check on a file that has no fn main: check it as a module that other
   files import instead of reporting a missing main (not for main.tz and
   *_test.tz, which are programs). */
extern bool check_module_ok;
Type *resolve_c_type(Decl *d, Node *tnode); /* type of an @impc declaration (C scalars kept) */
char *c_ident(const char *name);

/* codegen: one .c and .h per module */
typedef struct {
    char *name;
    char *text;
} OutFile;
void gen_program(Vec *out_files); /* OutFile*, generated module files */
void gen_runtime_files(Vec *names);

/* taz bind: Taz declarations for a C header; outpath NULL = stdout. */
int bind_header(const char *path, const char *outpath); /* char*: runtime/ files the program needs (.c and .h) */

#endif
