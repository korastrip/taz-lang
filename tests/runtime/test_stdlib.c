/* C-level unit tests for the stdlib runtime (runtime/tz_<mod>.c + platform).
   Build and run with tests/runtime/run.sh. */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "stub_runtime.h"
#include "tz_chaos.h"
#include "tz_fs.h"
#include "tz_io.h"
#include "tz_json.h"
#include "tz_math.h"
#include "tz_os.h"
#include "tz_sqlite.h"
#include "tz_string.h"
#include "tz_time.h"

static int g_fail = 0;
static int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_fail++;                                                            \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

static tz_str S(const char *s) {
    return tz_str_lit(s, (int64_t)strlen(s));
}

static bool eq(tz_str a, const char *b) {
    return tz_str_eq(a, S(b));
}

/* Checks and releases an owned string. */
static void check_str(tz_str got, const char *want, int line) {
    g_checks++;
    if (!eq(got, want)) {
        g_fail++;
        fprintf(stderr, "test_stdlib.c:%d: got \"%s\", want \"%s\"\n", line, got.ptr, want);
    }
    tz_str_release(got);
}
#define CHECK_STR(got, want) check_str((got), (want), __LINE__)

static void check_err(tz_str err, const char *want, int line) {
    check_str(err, want, line);
}

static tz_range R(int64_t a, int64_t b, bool incl) {
    tz_range r;
    r.start = a;
    r.end = b;
    r.inclusive = incl;
    return r;
}

static void test_string(void) {
    tz_list_str l;
    tz_res_float f;
    int64_t cp;
    char enc[4];

    CHECK(tz_string_findat(S("hello world"), S("o"), 0) == 4);
    CHECK(tz_string_findat(S("hello world"), S("o"), 5) == 7);
    CHECK(tz_string_findat(S("hello world"), S("o"), 8) == -1);
    CHECK(tz_string_findat(S("hello"), S(""), 2) == 2);
    CHECK(tz_string_findat(S("hello"), S(""), 6) == -1);
    CHECK(tz_string_findat(S("hello"), S("hello!"), 0) == -1);
    CHECK(tz_string_findat(S("aaab"), S("ab"), 0) == 2);
    CHECK(tz_string_findat(S("abc"), S("c"), -4) == 2);
    CHECK(tz_string_findlastraw(S("a.b.c"), S(".")) == 3);
    CHECK(tz_string_findlastraw(S("abc"), S("")) == 3);
    CHECK(tz_string_findlastraw(S("abc"), S("x")) == -1);
    CHECK(tz_string_findlastraw(S("ab"), S("abc")) == -1);

    l = tz_list_str_new();
    CHECK_STR(tz_string_join(l, S(", ")), "");
    tz_list_str_push(l, S("a"));
    CHECK_STR(tz_string_join(l, S(", ")), "a");
    tz_list_str_push(l, S("b"));
    tz_list_str_push(l, S(""));
    tz_list_str_push(l, S("c"));
    CHECK_STR(tz_string_join(l, S(", ")), "a, b, , c");
    CHECK_STR(tz_string_join(l, S("")), "abc");
    tz_list_str_release(l);

    CHECK_STR(tz_string_upper(S("Hello, World! 123")), "HELLO, WORLD! 123");
    CHECK_STR(tz_string_lower(S("Hello, World! 123")), "hello, world! 123");
    CHECK_STR(tz_string_upper(S("été à Noël ÿ")), "ÉTÉ À NOËL Ÿ");
    CHECK_STR(tz_string_lower(S("ÉTÉ À NOËL Ÿ")), "été à noël ÿ");
    CHECK_STR(tz_string_upper(S("straße ×÷")), "STRAßE ×÷");
    CHECK_STR(tz_string_upper(S("αβγ ως")), "ΑΒΓ ΩΣ");
    CHECK_STR(tz_string_lower(S("ΑΒΓ ΩΣ")), "αβγ ωσ");
    CHECK_STR(tz_string_upper(S("привет ёж")), "ПРИВЕТ ЁЖ");
    CHECK_STR(tz_string_lower(S("ПРИВЕТ ЁЖ")), "привет ёж");
    CHECK_STR(tz_string_upper(S("łódź ĺ ž")), "ŁÓDŹ Ĺ Ž");
    CHECK_STR(tz_string_lower(S("ŁÓDŹ Ĺ Ž")), "łódź ĺ ž");
    CHECK_STR(tz_string_upper(S("việt")), "VIỆT");
    CHECK_STR(tz_string_upper(S("日本 ok")), "日本 OK");
    CHECK_STR(tz_string_upper(S("a\xff" "b\xc3")), "A\xff" "B\xc3");
    CHECK_STR(tz_string_upper(S("")), "");

    CHECK_STR(tz_string_fromcode(65), "A");
    CHECK_STR(tz_string_fromcode(0xE9), "é");
    CHECK_STR(tz_string_fromcode(0x20AC), "€");
    CHECK_STR(tz_string_fromcode(0x1F600), "\xF0\x9F\x98\x80");
    CHECK_STR(tz_string_fromcode(0xD800), "\xEF\xBF\xBD");
    CHECK_STR(tz_string_fromcode(-1), "\xEF\xBF\xBD");
    CHECK_STR(tz_string_fromcode(0x110000), "\xEF\xBF\xBD");

    CHECK(tz_utf8_decode("\xC0\x80", 2, &cp) == 1 && cp == -1);       /* overlong */
    CHECK(tz_utf8_decode("\xED\xA0\x80", 3, &cp) == 1 && cp == -1);   /* surrogate */
    CHECK(tz_utf8_decode("\xE2\x82\xAC", 3, &cp) == 3 && cp == 0x20AC);
    CHECK(tz_utf8_decode("\xE2\x82", 2, &cp) == 1 && cp == -1);       /* truncated */
    CHECK(tz_utf8_decode("\xF4\x90\x80\x80", 4, &cp) == 1 && cp == -1); /* > U+10FFFF */
    CHECK(tz_utf8_encode(0x7F, enc) == 1 && enc[0] == 0x7F);

    f = tz_string_parsefloat(S("3.25"));
    CHECK(f.ok && f.value == 3.25);
    f = tz_string_parsefloat(S("-1e3"));
    CHECK(f.ok && f.value == -1000.0);
    f = tz_string_parsefloat(S(".5"));
    CHECK(f.ok && f.value == 0.5);
    f = tz_string_parsefloat(S("5."));
    CHECK(f.ok && f.value == 5.0);
    f = tz_string_parsefloat(S("+7"));
    CHECK(f.ok && f.value == 7.0);
    f = tz_string_parsefloat(S("0.1"));
    CHECK(f.ok && f.value == 0.1);
    f = tz_string_parsefloat(S("-inf"));
    CHECK(f.ok && isinf(f.value) && f.value < 0);
    f = tz_string_parsefloat(S("NaN"));
    CHECK(f.ok && isnan(f.value));
    f = tz_string_parsefloat(S("1e-400"));
    CHECK(f.ok && f.value == 0.0);
    f = tz_string_parsefloat(S("1e400"));
    CHECK(!f.ok);
    check_err(f.err, "number out of range", __LINE__);
    {
        const char *bad[] = {"", "-", ".", "e5", "1e", "1e+", " 1", "1 ", "0x10", "1.2.3", "infx", "1,5", "--1"};
        size_t i;
        for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            f = tz_string_parsefloat(S(bad[i]));
            CHECK(!f.ok);
            if (!f.ok) {
                check_err(f.err, "invalid number", __LINE__);
            }
        }
    }
    {
        /* Embedded NUL must not be accepted as end of number. */
        tz_str withnul = tz_str_lit("12\0" "3", 4);
        f = tz_string_parsefloat(withnul);
        CHECK(!f.ok);
        tz_str_release(f.err);
    }
}

static void test_fs(const char *dir) {
    char path[512];
    char sub[512];
    char moved[512];
    tz_str p;
    tz_str d;
    tz_res_str rs;
    tz_res_void rv;
    tz_res_list_str rl;

    snprintf(path, sizeof path, "%s/a.txt", dir);
    snprintf(sub, sizeof sub, "%s/sub", dir);
    snprintf(moved, sizeof moved, "%s/b.txt", dir);
    p = S(path);
    d = S(dir);

    CHECK(tz_fs_isdir(d));
    CHECK(!tz_fs_isfile(d));
    CHECK(!tz_fs_exists(p));
    rs = tz_fs_read(p);
    CHECK(!rs.ok);
    {
        char want[600];
        snprintf(want, sizeof want, "read %s: no such file or directory", path);
        check_err(rs.err, want, __LINE__);
    }
    rv = tz_fs_write(p, S("héllo\n"));
    CHECK(rv.ok);
    rv = tz_fs_append(p, S("world\0!"));
    CHECK(rv.ok);
    rv = tz_fs_append(p, tz_str_lit("x\0y", 3));
    CHECK(rv.ok);
    CHECK(tz_fs_exists(p) && tz_fs_isfile(p) && !tz_fs_isdir(p));
    rs = tz_fs_read(p);
    CHECK(rs.ok && rs.value.len == 15 && memcmp(rs.value.ptr, "héllo\nworldx\0y", 15) == 0);
    if (rs.ok) {
        tz_str_release(rs.value);
    }
    rv = tz_fs_write(p, S(""));
    CHECK(rv.ok);
    rs = tz_fs_read(p);
    CHECK(rs.ok && rs.value.len == 0);

    rs = tz_fs_read(d);
    CHECK(!rs.ok);
    if (!rs.ok) {
        CHECK(rs.err.len > 14 && memcmp(rs.err.ptr + rs.err.len - 14, "is a directory", 14) == 0);
        tz_str_release(rs.err);
    }
    rs = tz_fs_read(S(""));
    CHECK(!rs.ok);
    check_err(rs.err, "read : empty path", __LINE__);
    rs = tz_fs_read(tz_str_lit("a\0b", 3));
    CHECK(!rs.ok);
    tz_str_release(rs.err);

    rv = tz_fs_mkdir(S(sub));
    CHECK(rv.ok);
    rv = tz_fs_mkdir(S(sub));
    CHECK(!rv.ok);
    {
        char want[600];
        snprintf(want, sizeof want, "mkdir %s: file exists", sub);
        check_err(rv.err, want, __LINE__);
    }
    rv = tz_fs_rename(p, S(moved));
    CHECK(rv.ok && !tz_fs_exists(p) && tz_fs_isfile(S(moved)));
    rv = tz_fs_write(p, S("z"));
    CHECK(rv.ok);

    rl = tz_fs_list(d);
    CHECK(rl.ok);
    if (rl.ok) {
        CHECK(rl.value->len == 3);
        if (rl.value->len == 3) {
            CHECK(eq(rl.value->data[0], "a.txt"));
            CHECK(eq(rl.value->data[1], "b.txt"));
            CHECK(eq(rl.value->data[2], "sub"));
        }
        tz_list_str_release(rl.value);
    }
    rl = tz_fs_list(p);
    CHECK(!rl.ok);
    if (!rl.ok) {
        tz_str_release(rl.err);
    }

    {
        char inner[600];
        snprintf(inner, sizeof inner, "%s/f", sub);
        rv = tz_fs_write(S(inner), S("1"));
        CHECK(rv.ok);
        rv = tz_fs_remove(S(sub));
        CHECK(!rv.ok);
        if (!rv.ok) {
            char want[600];
            snprintf(want, sizeof want, "remove %s: directory not empty", sub);
            check_err(rv.err, want, __LINE__);
        }
        rv = tz_fs_remove(S(inner));
        CHECK(rv.ok);
    }
    rv = tz_fs_remove(S(sub));
    CHECK(rv.ok);
    rv = tz_fs_remove(p);
    CHECK(rv.ok);
    rv = tz_fs_remove(S(moved));
    CHECK(rv.ok);
    rv = tz_fs_remove(p);
    CHECK(!rv.ok);
    tz_str_release(rv.err);
    rl = tz_fs_list(d);
    CHECK(rl.ok && rl.value->len == 0);
    if (rl.ok) {
        tz_list_str_release(rl.value);
    }
    CHECK(!tz_fs_backslash());
}

static void test_os(const char *dir) {
    tz_opt_str o;
    tz_res_void rv;
    tz_res_str rs;
    tz_list_str args;
    tz_os_Proc p;

    o = tz_os_env(S("TZ_STDLIB_TEST_VAR"));
    CHECK(!o.has);
    rv = tz_os_setenv(S("TZ_STDLIB_TEST_VAR"), S("été=1"));
    CHECK(rv.ok);
    o = tz_os_env(S("TZ_STDLIB_TEST_VAR"));
    CHECK(o.has);
    if (o.has) {
        CHECK_STR(o.value, "été=1");
    }
    rv = tz_os_setenv(S("BAD=NAME"), S("x"));
    CHECK(!rv.ok);
    check_err(rv.err, "setenv BAD=NAME: invalid variable name", __LINE__);
    rv = tz_os_setenv(S(""), S("x"));
    CHECK(!rv.ok);
    tz_str_release(rv.err);
    rv = tz_os_unsetenv(S("TZ_STDLIB_TEST_VAR"));
    CHECK(rv.ok);
    o = tz_os_env(S("TZ_STDLIB_TEST_VAR"));
    CHECK(!o.has);
    o = tz_os_env(S(""));
    CHECK(!o.has);

    args = tz_os_args();
    CHECK(args->len == 2);
    if (args->len == 2) {
        CHECK(eq(args->data[0], "first arg"));
        CHECK(eq(args->data[1], "é"));
    }
    tz_list_str_release(args);

    CHECK_STR(tz_os_name(), "macos");

    rs = tz_os_cwd();
    CHECK(rs.ok && rs.value.len > 0);
    if (rs.ok) {
        tz_str old = rs.value;
        rv = tz_os_chdir(S(dir));
        CHECK(rv.ok);
        rs = tz_os_cwd();
        CHECK(rs.ok);
        if (rs.ok) {
            /* macOS may resolve /var to /private/var. */
            CHECK(tz_string_findat(rs.value, S("tzstd"), 0) >= 0);
            tz_str_release(rs.value);
        }
        rv = tz_os_chdir(old);
        CHECK(rv.ok);
        tz_str_release(old);
    }
    rv = tz_os_chdir(S("/definitely/not/here"));
    CHECK(!rv.ok);
    check_err(rv.err, "chdir /definitely/not/here: no such file or directory", __LINE__);

    args = tz_list_str_new();
    tz_list_str_push(args, S("-c"));
    tz_list_str_push(args, S("printf 'out %s' \"$1\"; printf 'err' >&2; exit 3"));
    tz_list_str_push(args, S("sh"));
    tz_list_str_push(args, S("a b"));
    p = tz_os_spawn(S("sh"), args);
    CHECK(tz_os_procok(p));
    CHECK(tz_os_proccode(p) == 3);
    CHECK_STR(tz_os_procout(p), "out a b");
    CHECK_STR(tz_os_procerr(p), "err");
    CHECK_STR(tz_os_procfail(p), "");
    tz_os_Proc_release(p);
    tz_list_str_release(args);

    /* Large output on both streams must not deadlock. */
    args = tz_list_str_new();
    tz_list_str_push(args, S("-c"));
    tz_list_str_push(args, S("i=0; while [ $i -lt 2000 ]; do echo 0123456789012345678901234567890123456789012345678901234567890123456789; "
                             "echo abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij >&2; i=$((i+1)); done"));
    p = tz_os_spawn(S("sh"), args);
    CHECK(tz_os_procok(p) && tz_os_proccode(p) == 0);
    {
        tz_str out = tz_os_procout(p);
        tz_str err = tz_os_procerr(p);
        CHECK(out.len == 2000 * 71);
        CHECK(err.len == 2000 * 71);
        tz_str_release(out);
        tz_str_release(err);
    }
    tz_os_Proc_release(p);
    tz_list_str_release(args);

    /* stdin is the null device; a signal maps to 128 + signo. */
    args = tz_list_str_new();
    tz_list_str_push(args, S("-c"));
    tz_list_str_push(args, S("cat; kill -9 $$"));
    p = tz_os_spawn(S("sh"), args);
    CHECK(tz_os_procok(p) && tz_os_proccode(p) == 137);
    tz_os_Proc_release(p);
    tz_list_str_release(args);

    args = tz_list_str_new();
    p = tz_os_spawn(S("tz-no-such-command"), args);
    CHECK(!tz_os_procok(p));
    CHECK_STR(tz_os_procfail(p), "run tz-no-such-command: no such file or directory");
    tz_os_Proc_release(p);
    p = tz_os_spawn(S(""), args);
    CHECK(!tz_os_procok(p));
    CHECK_STR(tz_os_procfail(p), "run: empty command");
    tz_os_Proc_release(p);
    tz_list_str_release(args);
}

static void test_time(void) {
    int64_t a = tz_time_ns();
    int64_t b;
    int64_t w = tz_time_wallns();
    tz_time_sleep(30);
    tz_time_sleep(-5);
    b = tz_time_ns();
    CHECK(b - a >= 30000000);
    CHECK(b - a < 2000000000);
    CHECK(w > INT64_C(1700000000) * 1000000000);
    setenv("TZ", "UTC", 1);
    CHECK(tz_time_offset(0) == 0);
    setenv("TZ", "Europe/Paris", 1);
    CHECK(tz_time_offset(INT64_C(1767225600)) == 3600);  /* 2026-01-01, CET */
    CHECK(tz_time_offset(INT64_C(1782864000)) == 7200);  /* 2026-07-01, CEST */
    setenv("TZ", "America/New_York", 1);
    CHECK(tz_time_offset(INT64_C(1767225600)) == -18000);
    unsetenv("TZ");
}

static void test_json(void) {
    CHECK_STR(tz_json_fmtnum(0.0), "0");
    CHECK_STR(tz_json_fmtnum(-0.0), "-0");
    CHECK_STR(tz_json_fmtnum(1.0), "1");
    CHECK_STR(tz_json_fmtnum(0.1), "0.1");
    CHECK_STR(tz_json_fmtnum(-2.5), "-2.5");
    CHECK_STR(tz_json_fmtnum(1.0 / 3.0), "0.3333333333333333");
    CHECK_STR(tz_json_fmtnum(1e21), "1e+21");
    CHECK_STR(tz_json_fmtnum(1e20), "100000000000000000000");
    CHECK_STR(tz_json_fmtnum(1000.0), "1000");
    CHECK_STR(tz_json_fmtnum(1.2345678901234567e19), "12345678901234567000");
    CHECK_STR(tz_json_fmtnum(1e-7), "1e-7");
    CHECK_STR(tz_json_fmtnum(1.5e-6), "0.0000015");
    CHECK_STR(tz_json_fmtnum(-1.5e300), "-1.5e+300");
    CHECK_STR(tz_json_fmtnum(1.7976931348623157e308), "1.7976931348623157e+308");
    CHECK_STR(tz_json_fmtnum(123.456), "123.456");
    CHECK_STR(tz_json_fmtnum(123456789.0), "123456789");
    CHECK_STR(tz_json_fmtnum(5e-324), "5e-324");
    CHECK_STR(tz_json_fmtnum(HUGE_VAL), "null");
    CHECK_STR(tz_json_fmtnum((double)NAN), "null");
}

static void test_math(void) {
    CHECK(tz_math_sqrt(16.0) == 4.0);
    CHECK(tz_math_pow(2.0, 10.0) == 1024.0);
    CHECK(tz_math_floor(-1.5) == -2.0);
    CHECK(tz_math_ceil(-1.5) == -1.0);
    CHECK(tz_math_round(2.5) == 3.0 && tz_math_round(-2.5) == -3.0);
    CHECK(tz_math_trunc(-2.7) == -2.0);
    CHECK(tz_math_fabs(-3.0) == 3.0);
    CHECK(fabs(tz_math_sin(0.0)) < 1e-15 && tz_math_cos(0.0) == 1.0);
    CHECK(fabs(tz_math_atan2(1.0, 1.0) - 0.7853981633974483) < 1e-15);
    CHECK(tz_math_log2(8.0) == 3.0 && tz_math_log10(1000.0) == 3.0);
    CHECK(fabs(tz_math_exp(1.0) - 2.718281828459045) < 1e-15);
    CHECK(tz_math_hypot(3.0, 4.0) == 5.0);
    CHECK(isinf(tz_math_inf()) && isnan(tz_math_nan()));
}

static void test_chaos(void) {
    int64_t a[8];
    int i;
    bool seen[7] = {false, false, false, false, false, false, false};
    bool t = false;
    bool f = false;
    tz_res_void rv;

    /* Reference sequences computed independently (Python xoshiro256** + splitmix64). */
    tz_chaos_seed(42);
    CHECK(tz_chaos_int(R(1, 100, true)) == 43);
    CHECK(tz_chaos_int(R(1, 100, true)) == 3);
    CHECK(tz_chaos_int(R(1, 100, true)) == 10);
    CHECK(tz_chaos_int(R(1, 100, true)) == 94);
    CHECK(tz_chaos_int(R(1, 100, true)) == 77);
    tz_chaos_seed(-7);
    CHECK(tz_chaos_int(R(1, 6, true)) == 5);
    CHECK(tz_chaos_int(R(1, 6, true)) == 5);
    CHECK(tz_chaos_int(R(1, 6, true)) == 6);
    CHECK(tz_chaos_int(R(1, 6, true)) == 2);
    CHECK(tz_chaos_int(R(1, 6, true)) == 2);
    tz_chaos_seed(42);
    for (i = 0; i < 8; i++) {
        a[i] = tz_chaos_int(R(INT64_MIN, INT64_MAX, true));
    }
    tz_chaos_seed(42);
    for (i = 0; i < 8; i++) {
        CHECK(tz_chaos_int(R(INT64_MIN, INT64_MAX, true)) == a[i]);
    }
    tz_chaos_seed(-7);
    for (i = 0; i < 2000; i++) {
        int64_t v = tz_chaos_int(R(1, 6, true));
        double x = tz_chaos_float();
        int64_t w = tz_chaos_int(R(-3, 2, false));
        int64_t z = tz_chaos_below(3);
        CHECK(v >= 1 && v <= 6);
        CHECK(w >= -3 && w < 2);
        CHECK(z >= 0 && z < 3);
        CHECK(x >= 0.0 && x < 1.0);
        if (v >= 1 && v <= 6) {
            seen[v] = true;
        }
        if (tz_chaos_bool()) {
            t = true;
        } else {
            f = true;
        }
    }
    for (i = 1; i <= 6; i++) {
        CHECK(seen[i]);
    }
    CHECK(t && f);
    CHECK(tz_chaos_int(R(5, 5, true)) == 5);
    CHECK(tz_chaos_int(R(INT64_MAX - 1, INT64_MAX, true)) >= INT64_MAX - 1);
    CHECK(tz_chaos_int(R(INT64_MIN, INT64_MIN + 1, false)) == INT64_MIN);

    rv = tz_chaos_fail(0.0);
    CHECK(rv.ok);
    rv = tz_chaos_fail(1.0);
    CHECK(!rv.ok);
    if (!rv.ok) {
        check_err(rv.err, "chaos: injected failure", __LINE__);
    }
    {
        int64_t t0 = tz_time_ns();
        tz_chaos_delay(R(20, 25, false));
        CHECK(tz_time_ns() - t0 >= 20000000);
    }
}

static void test_sqlite(const char *dir) {
    tz_sqlite_Db db;
    tz_sqlite_Stmt st;
    tz_res_void rv;
    tz_res_bool rb;
    char path[512];

    db = tz_sqlite_dbopen(S(":memory:"));
    CHECK(tz_sqlite_dbok(db));
    CHECK_STR(tz_sqlite_dberr(db), "");
    rv = tz_sqlite_dbexec(db, S("CREATE TABLE users(id INTEGER PRIMARY KEY, nom TEXT, score REAL, data BLOB);"
                                "INSERT INTO users(nom, score) VALUES ('Zoé', 1.5), ('Max', NULL);"));
    CHECK(rv.ok);
    CHECK(tz_sqlite_changes(db) == 2);
    CHECK(tz_sqlite_lastid(db) == 2);
    rv = tz_sqlite_dbexec(db, S("INSERT INTO nope VALUES (1)"));
    CHECK(!rv.ok);
    check_err(rv.err, "sqlite: no such table: nope", __LINE__);

    st = tz_sqlite_prepare(db, S("INSERT INTO users(nom, score, data) VALUES (?, ?, ?)"));
    CHECK(tz_sqlite_stok(st));
    rv = tz_sqlite_bindtext(st, 1, tz_str_lit("Al\0i", 4));
    CHECK(rv.ok);
    rv = tz_sqlite_bindfloat(st, 2, 2.25);
    CHECK(rv.ok);
    rv = tz_sqlite_bindblob(st, 3, tz_str_lit("a\0b", 3));
    CHECK(rv.ok);
    rv = tz_sqlite_bindint(st, 4, 1);
    CHECK(!rv.ok);
    check_err(rv.err, "sqlite: parameter index out of range", __LINE__);
    rv = tz_sqlite_bindnull(st, 0);
    CHECK(!rv.ok);
    tz_str_release(rv.err);
    rb = tz_sqlite_step(st);
    CHECK(rb.ok && !rb.value);
    tz_sqlite_Stmt_release(st);

    st = tz_sqlite_prepare(db, S("SELECT id, nom, score, data, 7 AS n FROM users WHERE id >= ? ORDER BY id"));
    CHECK(tz_sqlite_stok(st));
    rv = tz_sqlite_bindint(st, 1, 1);
    CHECK(rv.ok);
    CHECK(tz_sqlite_colcount(st) == 5);
    CHECK_STR(tz_sqlite_colname(st, 1), "nom");
    CHECK_STR(tz_sqlite_colname(st, 4), "n");
    CHECK_STR(tz_sqlite_colname(st, 9), "");
    /* The database handle is released early: the statement keeps it alive. */
    tz_sqlite_Db_release(db);
    rb = tz_sqlite_step(st);
    CHECK(rb.ok && rb.value);
    CHECK(tz_sqlite_coltype(st, 0) == 1 && tz_sqlite_colint(st, 0) == 1);
    CHECK(tz_sqlite_coltype(st, 1) == 3);
    CHECK_STR(tz_sqlite_coltext(st, 1), "Zoé");
    CHECK(tz_sqlite_coltype(st, 2) == 2 && tz_sqlite_colfloat(st, 2) == 1.5);
    CHECK(tz_sqlite_coltype(st, 3) == 5);
    CHECK_STR(tz_sqlite_coltext(st, 3), "");
    rb = tz_sqlite_step(st);
    CHECK(rb.ok && rb.value);
    CHECK(tz_sqlite_coltype(st, 2) == 5);
    CHECK_STR(tz_sqlite_coltext(st, 1), "Max");
    rb = tz_sqlite_step(st);
    CHECK(rb.ok && rb.value);
    {
        tz_str nom = tz_sqlite_coltext(st, 1);
        tz_str data = tz_sqlite_coltext(st, 3);
        CHECK(nom.len == 4 && memcmp(nom.ptr, "Al\0i", 4) == 0);
        CHECK(tz_sqlite_coltype(st, 3) == 4 && data.len == 3 && memcmp(data.ptr, "a\0b", 3) == 0);
        tz_str_release(nom);
        tz_str_release(data);
    }
    rb = tz_sqlite_step(st);
    CHECK(rb.ok && !rb.value);
    CHECK(tz_sqlite_coltype(st, 99) == 5 && tz_sqlite_colint(st, -1) == 0);
    tz_sqlite_Stmt_release(st);

    db = tz_sqlite_dbopen(S(":memory:"));
    st = tz_sqlite_prepare(db, S("SELEC 1"));
    CHECK(!tz_sqlite_stok(st));
    CHECK_STR(tz_sqlite_sterr(st), "sqlite: near \"SELEC\": syntax error");
    rb = tz_sqlite_step(st);
    CHECK(!rb.ok);
    tz_str_release(rb.err);
    rv = tz_sqlite_bindint(st, 1, 1);
    CHECK(!rv.ok);
    tz_str_release(rv.err);
    CHECK(tz_sqlite_colcount(st) == 0);
    tz_sqlite_Stmt_release(st);
    st = tz_sqlite_prepare(db, S("SELECT 1; SELECT 2"));
    CHECK(!tz_sqlite_stok(st));
    CHECK_STR(tz_sqlite_sterr(st), "sqlite: query contains more than one statement (use db.exec)");
    tz_sqlite_Stmt_release(st);
    st = tz_sqlite_prepare(db, S("SELECT 1;  \n"));
    CHECK(tz_sqlite_stok(st));
    tz_sqlite_Stmt_release(st);
    st = tz_sqlite_prepare(db, S("  "));
    CHECK(!tz_sqlite_stok(st));
    CHECK_STR(tz_sqlite_sterr(st), "sqlite: empty statement");
    tz_sqlite_Stmt_release(st);
    st = tz_sqlite_prepare(db, S("SELECT 1 + 'a' WHERE abs(-9223372036854775807 - 1)"));
    CHECK(tz_sqlite_stok(st));
    rb = tz_sqlite_step(st);
    CHECK(!rb.ok);
    check_err(rb.err, "sqlite: integer overflow", __LINE__);
    tz_sqlite_Stmt_release(st);
    tz_sqlite_Db_release(db);

    snprintf(path, sizeof path, "%s/missing/x.db", dir);
    db = tz_sqlite_dbopen(S(path));
    CHECK(!tz_sqlite_dbok(db));
    {
        char want[600];
        snprintf(want, sizeof want, "sqlite.open %s: unable to open database file", path);
        CHECK_STR(tz_sqlite_dberr(db), want);
    }
    rv = tz_sqlite_dbexec(db, S("SELECT 1"));
    CHECK(!rv.ok);
    check_err(rv.err, "sqlite: database is not open", __LINE__);
    st = tz_sqlite_prepare(db, S("SELECT 1"));
    CHECK(!tz_sqlite_stok(st));
    tz_sqlite_Stmt_release(st);
    tz_sqlite_Db_release(db);
}

static void test_io(const char *dir) {
    char path[512];
    FILE *f;
    tz_res_str r;
    snprintf(path, sizeof path, "%s/stdin.txt", dir);
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    fputs("first\r\nsecond\n\nthi\rrd\nlast", f);
    fclose(f);
    CHECK(freopen(path, "rb", stdin) != NULL);
    r = tz_io_readline();
    CHECK(r.ok);
    if (r.ok) {
        CHECK_STR(r.value, "first");
    }
    r = tz_io_readline();
    CHECK(r.ok);
    if (r.ok) {
        CHECK_STR(r.value, "second");
    }
    r = tz_io_readline();
    CHECK(r.ok);
    if (r.ok) {
        CHECK_STR(r.value, "");
    }
    r = tz_io_readline();
    CHECK(r.ok);
    if (r.ok) {
        CHECK_STR(r.value, "thi\rrd");
    }
    r = tz_io_readall();
    CHECK(r.ok);
    if (r.ok) {
        CHECK_STR(r.value, "last");
    }
    r = tz_io_readline();
    CHECK(!r.ok);
    check_err(r.err, "end of input", __LINE__);
    r = tz_io_readall();
    CHECK(r.ok && r.value.len == 0);
    tz_io_write(S("io: write ok\n"));
    tz_io_ewrite(S(""));
    tz_io_flush();
    remove(path);
}

int main(int argc, char **argv) {
    const char *dir;
    tz_rt_init(argc, argv);
    if (argc < 2) {
        fprintf(stderr, "usage: test_stdlib TMPDIR [args...]\n");
        return 2;
    }
    dir = argv[1];
    /* os.args() must skip argv[0]; drop the TMPDIR argument too. */
    tz_rt_init(argc - 1, argv + 1);

    test_string();
    test_fs(dir);
    test_os(dir);
    test_time();
    test_json();
    test_math();
    test_chaos();
    test_sqlite(dir);
    test_io(dir);

    CHECK(tz_stub_live == 0);
    if (tz_stub_live != 0) {
        fprintf(stderr, "leak: %lld live allocations\n", (long long)tz_stub_live);
    }
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
