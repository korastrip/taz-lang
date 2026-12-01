/* taz driver: check, emit, run, build, test. */
#include "taz.h"
#include "sys.h"

/* ------------------------------------------------------------ runtime sources */

/* runtime/ and lib/ come from $TAZ_HOME when set (development), else from
   the copy embedded in the binary at build time. */
static char *home_file(const char *sub, const char *name, size_t *len) {
    const char *home = getenv("TAZ_HOME");
    if (home && home[0]) {
        return read_file(xfmt("%s/%s/%s", home, sub, name), len);
    }
    return embedded_file(xfmt("%s/%s", sub, name), len);
}

const char *std_lib_source(const char *name, size_t *len) {
    return home_file("lib/tz", xfmt("%s.tz", name), len);
}

bool runtime_has_file(const char *name) {
    return home_file("runtime", name, NULL) != NULL;
}

/* ------------------------------------------------------------ compile to C */

typedef struct {
    Vec files;    /* OutFile*: generated + runtime */
    bool sqlite;
    bool curl;
} Emitted;

static bool compile_to_c(const char *path, Emitted *em) {
    Vec rt;
    int i;
    if (!load_program(path)) {
        return false;
    }
    if (!load_project_file(path)) {
        return false;
    }
    if (!check_program()) {
        return false;
    }
    memset(em, 0, sizeof *em);
    gen_program(&em->files);
    memset(&rt, 0, sizeof rt);
    gen_runtime_files(&rt);
    for (i = 0; i < rt.len; i++) {
        size_t len = 0;
        char *text = home_file("runtime", (char *)rt.items[i], &len);
        OutFile *f;
        if (!text) {
            diag_plain("runtime file '%s' not found (set TAZ_HOME to the taz source tree)", (char *)rt.items[i]);
            return false;
        }
        f = (OutFile *)xcalloc(1, sizeof(OutFile));
        f->name = (char *)rt.items[i];
        f->text = text;
        vec_push(&em->files, f);
    }
    for (i = 0; i < prog.modules.len; i++) {
        Module *m = (Module *)prog.modules.items[i];
        if (m->is_std && str_eq(m->name, "sqlite")) {
            em->sqlite = true;
        }
        if (m->is_std && str_eq(m->name, "http")) {
            em->curl = true;
        }
    }
    return true;
}

static bool write_files(const char *dir, Emitted *em) {
    int i;
    if (!sys_mkdirs(dir)) {
        diag_plain("cannot create directory '%s'", dir);
        return false;
    }
    for (i = 0; i < em->files.len; i++) {
        OutFile *f = (OutFile *)em->files.items[i];
        char *p = xfmt("%s/%s", dir, f->name);
        if (!write_file(p, f->text, strlen(f->text))) {
            diag_plain("cannot write '%s'", p);
            return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------ C compiler */

/* tcc is the fastest compiler for `taz run`, but only its x86-64 backend is
   reliable: tcc 0.9.27 on ARM64 miscompiles a bool argument passed after a
   large struct (see DESIGN.md). Elsewhere taz starts the search at cc. */
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define TAZ_TRY_TCC "tcc"
#else
#define TAZ_TRY_TCC "cc"
#endif

static const char *find_cc(void) {
    static const char *found = NULL;
    static const char *const cands[] = {TAZ_TRY_TCC, "cc", "gcc", "clang", "cl", NULL};
    const char *env = getenv("TAZ_CC");
    int i;
    if (env && env[0]) {
        return env;
    }
    if (found) {
        return found;
    }
    for (i = 0; cands[i]; i++) {
        if (sys_which(cands[i])) {
            found = cands[i];
            return found;
        }
    }
    return NULL;
}

static bool is_cl(const char *cc) {
    const char *b = strrchr(cc, '/');
    b = b ? b + 1 : cc;
    return str_eq(b, "cl") || str_eq(b, "cl.exe");
}

static char *cache_dir(void);

static uint64_t hash_headers(Emitted *em) {
    uint64_t h = HASH_INIT;
    int i;
    for (i = 0; i < em->files.len; i++) {
        OutFile *f = (OutFile *)em->files.items[i];
        if (str_ends(f->name, ".h")) {
            h = hash_fnv(h, f->name, strlen(f->name) + 1);
            h = hash_fnv(h, f->text, strlen(f->text) + 1);
        }
    }
    return h;
}

/* Compile every .c of em (already written to dir) into exe. With a gcc-like
   compiler each file becomes a cached object (key: its text, every header,
   the compiler and the flags), so the runtime and stdlib C files are compiled
   once and a cold `taz run` only compiles the generated modules. */
static bool link_static = false; /* taz build --static */

static bool cc_build(const char *cc, const char *dir, Emitted *em, const char *exe, bool optimize, bool chaos) {
    Vec argv;
    int i;
    int rc;
    memset(&argv, 0, sizeof argv);
    vec_push(&argv, (void *)cc);
    if (is_cl(cc)) {
        vec_push(&argv, "-nologo");
        vec_push(&argv, optimize ? "-O2" : "-Od");
        vec_push(&argv, "-W0");
        vec_push(&argv, chaos ? "-DTZ_CHAOS=1" : "-DTZ_CHAOS=0");
        vec_push(&argv, "-D_CRT_SECURE_NO_WARNINGS");
        vec_push(&argv, xfmt("-I%s", dir));
        for (i = 0; i < em->files.len; i++) {
            OutFile *f = (OutFile *)em->files.items[i];
            if (str_ends(f->name, ".c")) {
                vec_push(&argv, xfmt("%s/%s", dir, f->name));
            }
        }
        for (i = 0; i < prog.incdirs.len; i++) {
            vec_push(&argv, xfmt("-I%s", (char *)prog.incdirs.items[i]));
        }
        for (i = 0; i < prog.cflags.len; i++) {
            vec_push(&argv, prog.cflags.items[i]);
        }
        vec_push(&argv, xfmt("-Fe:%s", exe));
        vec_push(&argv, xfmt("-Fo:%s/", dir));
        if (prog.links.len || prog.libdirs.len || em->sqlite || em->curl) {
            vec_push(&argv, "-link");
            for (i = 0; i < prog.libdirs.len; i++) {
                vec_push(&argv, xfmt("-LIBPATH:%s", (char *)prog.libdirs.items[i]));
            }
            for (i = 0; i < prog.links.len; i++) {
                vec_push(&argv, xfmt("%s.lib", (char *)prog.links.items[i]));
            }
            if (em->sqlite) {
                vec_push(&argv, "sqlite3.lib");
            }
            if (em->curl) {
                vec_push(&argv, "libcurl.lib");
            }
        }
    } else {
        const char *opt = optimize ? "-O2" : "-O0";
        const char *def = chaos ? "-DTZ_CHAOS=1" : "-DTZ_CHAOS=0";
        uint64_t hh = hash_headers(em);
        char *objdir = xfmt("%s/obj", cache_dir());
        Vec objs;
        memset(&objs, 0, sizeof objs);
        sys_mkdirs(objdir);
        for (i = 0; i < em->files.len; i++) {
            OutFile *f = (OutFile *)em->files.items[i];
            uint64_t h;
            char *obj;
            if (!str_ends(f->name, ".c")) {
                continue;
            }
            h = hash_fnv(hh, f->text, strlen(f->text) + 1);
            h = hash_fnv(h, cc, strlen(cc) + 1);
            h = hash_fnv(h, opt, strlen(opt) + 1);
            h = hash_fnv(h, def, strlen(def) + 1);
            h = hash_fnv(h, TAZ_VERSION, strlen(TAZ_VERSION) + 1);
            obj = xfmt("%s/%016llx.o", objdir, (unsigned long long)h);
            if (!sys_exists(obj)) {
                char *tmpo = xfmt("%s.%ld.tmp", obj, sys_pid());
                Vec cargs;
                int k;
                memset(&cargs, 0, sizeof cargs);
                vec_push(&cargs, (void *)cc);
                vec_push(&cargs, "-std=c99");
                vec_push(&cargs, (void *)opt);
                vec_push(&cargs, "-w");
                vec_push(&cargs, (void *)def);
                vec_push(&cargs, xfmt("-I%s", dir));
                for (k = 0; k < prog.incdirs.len; k++) {
                    vec_push(&cargs, xfmt("-I%s", (char *)prog.incdirs.items[k]));
                }
                for (k = 0; k < prog.cflags.len; k++) {
                    vec_push(&cargs, prog.cflags.items[k]);
                }
                vec_push(&cargs, "-c");
                vec_push(&cargs, xfmt("%s/%s", dir, f->name));
                vec_push(&cargs, "-o");
                vec_push(&cargs, tmpo);
                vec_push(&cargs, NULL);
                rc = sys_run((char **)cargs.items);
                if (rc != 0 || !sys_rename(tmpo, obj)) {
                    diag_plain("C compilation of %s failed (%s exited with %d); this is a bug in taz", f->name, cc, rc);
                    return false;
                }
            }
            vec_push(&objs, obj);
        }
        for (i = 0; i < objs.len; i++) {
            vec_push(&argv, objs.items[i]);
        }
        vec_push(&argv, "-o");
        vec_push(&argv, (void *)exe);
        if (link_static) {
            vec_push(&argv, "-static");
        }
        for (i = 0; i < prog.libdirs.len; i++) {
            vec_push(&argv, xfmt("-L%s", (char *)prog.libdirs.items[i]));
        }
        for (i = 0; i < prog.links.len; i++) {
            vec_push(&argv, xfmt("-l%s", (char *)prog.links.items[i]));
        }
        if (em->sqlite) {
            vec_push(&argv, "-lsqlite3");
        }
        if (em->curl) {
            vec_push(&argv, "-lcurl");
        }
        vec_push(&argv, "-lm");
    }
    vec_push(&argv, NULL);
    rc = sys_run((char **)argv.items);
    if (rc != 0) {
        int k;
        bool impc = false;
        for (k = 0; k < prog.modules.len; k++) {
            if (((Module *)prog.modules.items[k])->impc.len) {
                impc = true;
            }
        }
        if (impc) {
            diag_plain("linking failed (%s exited with %d); list the C libraries the program uses in a taz.toml "
                       "next to it, e.g. links = [\"z\"]",
                       cc, rc);
        } else {
            diag_plain("C compilation failed (%s exited with %d); this is a bug in taz", cc, rc);
        }
        return false;
    }
    return true;
}

/* ------------------------------------------------------------ cache */

static char *cache_dir(void) {
    const char *d = getenv("TAZ_CACHE_DIR");
    if (d && d[0]) {
        return xstrdup(d);
    }
    return sys_default_cache_dir();
}

static char *hex64(uint64_t h) {
    return xfmt("%016llx", (unsigned long long)h);
}

static uint64_t hash_build(Emitted *em, const char *cc, const char *flags) {
    uint64_t h = HASH_INIT;
    int i;
    h = hash_fnv(h, TAZ_VERSION, strlen(TAZ_VERSION) + 1);
    h = hash_fnv(h, cc, strlen(cc) + 1);
    h = hash_fnv(h, flags, strlen(flags) + 1);
    for (i = 0; i < em->files.len; i++) {
        OutFile *f = (OutFile *)em->files.items[i];
        h = hash_fnv(h, f->name, strlen(f->name) + 1);
        h = hash_fnv(h, f->text, strlen(f->text) + 1);
    }
    for (i = 0; i < prog.links.len; i++) {
        h = hash_fnv(h, prog.links.items[i], strlen((char *)prog.links.items[i]) + 1);
    }
    for (i = 0; i < prog.incdirs.len; i++) {
        h = hash_fnv(h, prog.incdirs.items[i], strlen((char *)prog.incdirs.items[i]) + 1);
    }
    for (i = 0; i < prog.libdirs.len; i++) {
        h = hash_fnv(h, prog.libdirs.items[i], strlen((char *)prog.libdirs.items[i]) + 1);
    }
    for (i = 0; i < prog.cflags.len; i++) {
        h = hash_fnv(h, prog.cflags.items[i], strlen((char *)prog.cflags.items[i]) + 1);
    }
    return h;
}

/* ------------------------------------------------------------ commands */

static int usage(void) {
    fputs("usage: taz run file.tz [args...]     compile (cached) and run\n"
          "       taz file.tz [args...]         same as run (for #!/usr/bin/env taz)\n"
          "       taz build file.tz -o app [--chaos] [--static]\n"
          "       taz emit file.tz -o dir\n"
          "       taz check file.tz\n"
          "       taz bind header.h [-o out.tz]  Taz declarations for a C header\n"
          "       taz lsp                       language server (diagnostics) on stdin/stdout\n"
          "       taz test [dir]                run every *_test.tz\n"
          "       taz --version\n",
          stderr);
    return 2;
}

static int compile_fail(void) {
    return diag_errors ? 1 : 2;
}

/* taz check [--diagnostics OUT] [--text FILE] file.tz
   --diagnostics writes one diagnostic per line to OUT (used by taz lsp);
   --text checks the content of FILE as if it were file.tz (unsaved buffer). */
static int cmd_check(int argc, char **argv) {
    const char *src = NULL;
    const char *diags = NULL;
    const char *textfile = NULL;
    FILE *df = NULL;
    bool ok;
    int i;
    for (i = 0; i < argc; i++) {
        if (str_eq(argv[i], "--diagnostics") && i + 1 < argc) {
            diags = argv[++i];
        } else if (str_eq(argv[i], "--text") && i + 1 < argc) {
            textfile = argv[++i];
        } else if (!src) {
            src = argv[i];
        } else {
            return usage();
        }
    }
    if (!src) {
        return usage();
    }
    if (diags) {
        df = fopen(diags, "wb");
        if (!df) {
            fprintf(stderr, "taz: error: cannot write '%s'\n", diags);
            return 2;
        }
        diag_machine = df;
    }
    if (textfile) {
        size_t len = 0;
        char *text = read_file(textfile, &len);
        if (!text) {
            fprintf(stderr, "taz: error: cannot read '%s'\n", textfile);
            return 2;
        }
        ok = load_program_text(src, text, len);
    } else {
        ok = load_program(src);
    }
    if (ok) {
        ok = check_program();
    }
    if (df) {
        fclose(df);
    }
    if (!ok) {
        return diag_errors ? 1 : 2;
    }
    return 0;
}

static int cmd_emit(int argc, char **argv) {
    const char *src = NULL;
    const char *out = NULL;
    Emitted em;
    int i;
    for (i = 0; i < argc; i++) {
        if (str_eq(argv[i], "-o") && i + 1 < argc) {
            out = argv[++i];
        } else if (!src) {
            src = argv[i];
        } else {
            return usage();
        }
    }
    if (!src || !out) {
        return usage();
    }
    if (!compile_to_c(src, &em)) {
        return compile_fail();
    }
    return write_files(out, &em) ? 0 : 1;
}

static int cmd_build(int argc, char **argv) {
    const char *src = NULL;
    const char *out = NULL;
    bool chaos = false;
    Emitted em;
    const char *cc;
    char *dir;
    int i;
    for (i = 0; i < argc; i++) {
        if (str_eq(argv[i], "-o") && i + 1 < argc) {
            out = argv[++i];
        } else if (str_eq(argv[i], "--chaos")) {
            chaos = true;
        } else if (str_eq(argv[i], "--static")) {
            link_static = true;
        } else if (!src) {
            src = argv[i];
        } else {
            return usage();
        }
    }
    if (!src || !out) {
        return usage();
    }
    if (!compile_to_c(src, &em)) {
        return compile_fail();
    }
    cc = getenv("TAZ_CC");
    if (!cc || !cc[0]) {
        /* optimized builds prefer the system compiler over tcc */
        static const char *const cands[] = {"cc", "gcc", "clang", "cl", "tcc", NULL};
        cc = NULL;
        for (i = 0; cands[i]; i++) {
            if (sys_which(cands[i])) {
                cc = cands[i];
                break;
            }
        }
    }
    if (!cc) {
        diag_plain("no C compiler found (tried tcc, cc, gcc, clang, cl); set TAZ_CC");
        return 1;
    }
    dir = xfmt("%s/build-%s", cache_dir(), hex64(hash_build(&em, cc, chaos ? "build-chaos" : "build")));
    if (!write_files(dir, &em)) {
        return 1;
    }
    return cc_build(cc, dir, &em, out, true, chaos) ? 0 : 1;
}

static int cmd_run(int argc, char **argv) {
    Emitted em;
    const char *cc;
    char *base;
    char *exe;
    if (argc < 1) {
        return usage();
    }
    if (!compile_to_c(argv[0], &em)) {
        return compile_fail();
    }
    cc = find_cc();
    if (!cc) {
        diag_plain("no C compiler found (tried tcc, cc, gcc, clang, cl); set TAZ_CC");
        return 1;
    }
    base = xfmt("%s/%s", cache_dir(), hex64(hash_build(&em, cc, "run")));
    exe = xfmt("%s%s", base, sys_exe_suffix());
    if (!sys_exists(exe)) {
        char *dir = xfmt("%s.src", base);
        char *tmpexe = xfmt("%s.%ld.tmp%s", base, (long)sys_pid(), sys_exe_suffix());
        if (!write_files(dir, &em)) {
            return 1;
        }
        if (!cc_build(cc, dir, &em, tmpexe, false, true)) {
            return 1;
        }
        if (!sys_rename(tmpexe, exe)) {
            diag_plain("cannot write '%s'", exe);
            return 1;
        }
    }
    fflush(stdout);
    fflush(stderr);
    argv[0] = exe;
    return sys_exec(exe, argv);
}

static int cmd_test(int argc, char **argv) {
    const char *dir = argc > 0 ? argv[0] : ".";
    Vec files;
    int i;
    int failed = 0;
    char *self = sys_self_path();
    memset(&files, 0, sizeof files);
    sys_find_files(dir, "_test.tz", &files);
    if (files.len == 0) {
        fprintf(stderr, "taz test: no *_test.tz file under %s\n", dir);
        return 1;
    }
    for (i = 0; i < files.len; i++) {
        char *f = (char *)files.items[i];
        char *args[4];
        int rc;
        args[0] = self ? self : "taz";
        args[1] = "run";
        args[2] = f;
        args[3] = NULL;
        rc = sys_run(args);
        printf("%s %s\n", rc == 0 ? "PASS" : "FAIL", f);
        if (rc != 0) {
            failed++;
        }
    }
    printf("%d passed, %d failed\n", files.len - failed, failed);
    return failed ? 1 : 0;
}

int main(int argc, char **argv) {
    sys_init();
    if (argc < 2) {
        return usage();
    }
    if (str_eq(argv[1], "--version") || str_eq(argv[1], "version")) {
        printf("taz %s\n", TAZ_VERSION);
        return 0;
    }
    if (str_eq(argv[1], "-h") || str_eq(argv[1], "--help") || str_eq(argv[1], "help")) {
        usage();
        return 0;
    }
    if (str_eq(argv[1], "check")) {
        return cmd_check(argc - 2, argv + 2);
    }
    if (str_eq(argv[1], "emit")) {
        return cmd_emit(argc - 2, argv + 2);
    }
    if (str_eq(argv[1], "build")) {
        return cmd_build(argc - 2, argv + 2);
    }
    if (str_eq(argv[1], "run")) {
        return cmd_run(argc - 2, argv + 2);
    }
    if (str_eq(argv[1], "lsp")) {
        return lsp_main(argv[0]);
    }
    if (str_eq(argv[1], "bind")) {
        if (argc == 3) {
            return bind_header(argv[2], NULL);
        }
        if (argc == 5 && str_eq(argv[3], "-o")) {
            return bind_header(argv[2], argv[4]);
        }
        return usage();
    }
    if (str_eq(argv[1], "test")) {
        return cmd_test(argc - 2, argv + 2);
    }
    if (str_ends(argv[1], ".tz")) {
        return cmd_run(argc - 1, argv + 1);
    }
    fprintf(stderr, "taz: unknown command '%s'\n", argv[1]);
    return usage();
}
