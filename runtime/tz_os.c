#include "platform.h"
#include "tz_os.h"

struct tz_os_Proc_obj {
    int64_t rc;
    bool ok;
    tz_str fail;
    tz_pf_proc res;
};

tz_list_str tz_os_args(void) {
    return tz_pf_args();
}

tz_opt_str tz_os_env(tz_str name) {
    tz_opt_str r;
    r.value = tz_str_lit("", 0);
    r.has = tz_pf_getenv(name, &r.value);
    return r;
}

tz_res_void tz_os_setenv(tz_str name, tz_str value) {
    tz_str err = tz_str_lit("", 0);
    if (tz_pf_setenv(name, value, &err)) {
        return tz_res_void_ok();
    }
    return tz_res_void_err(err);
}

tz_res_void tz_os_unsetenv(tz_str name) {
    tz_str err = tz_str_lit("", 0);
    if (tz_pf_unsetenv(name, &err)) {
        return tz_res_void_ok();
    }
    return tz_res_void_err(err);
}

void tz_os_exit(int64_t code) {
    tz_pf_exit(code);
}

tz_res_str tz_os_cwd(void) {
    tz_res_str r;
    r.value = tz_str_lit("", 0);
    r.err = tz_str_lit("", 0);
    r.ok = tz_pf_cwd(&r.value, &r.err);
    return r;
}

tz_res_void tz_os_chdir(tz_str path) {
    tz_str err = tz_str_lit("", 0);
    if (tz_pf_chdir(path, &err)) {
        return tz_res_void_ok();
    }
    return tz_res_void_err(err);
}

tz_str tz_os_name(void) {
#if defined(_WIN32)
    return tz_str_lit("windows", 7);
#elif defined(__APPLE__)
    return tz_str_lit("macos", 5);
#elif defined(__linux__)
    return tz_str_lit("linux", 5);
#elif defined(__FreeBSD__)
    return tz_str_lit("freebsd", 7);
#else
    return tz_str_lit("unix", 4);
#endif
}

void tz_os_Proc_retain(tz_os_Proc p) {
    p->rc++;
}

void tz_os_Proc_release(tz_os_Proc p) {
    if (--p->rc > 0) {
        return;
    }
    tz_str_release(p->fail);
    tz_str_release(p->res.out);
    tz_str_release(p->res.err);
    tz_free(p);
}

tz_os_Proc tz_os_spawn(tz_str cmd, tz_list_str args) {
    tz_os_Proc p = (tz_os_Proc)tz_alloc(sizeof *p);
    tz_list_str argv = tz_list_str_new();
    int64_t n = tz_list_str_len(args);
    int64_t i;
    p->rc = 1;
    p->fail = tz_str_lit("", 0);
    p->res.code = 0;
    p->res.out = tz_str_lit("", 0);
    p->res.err = tz_str_lit("", 0);
    tz_list_str_push(argv, cmd);
    for (i = 0; i < n; i++) {
        tz_list_str_push(argv, tz_list_str_get(args, i, "tz/os", 0));
    }
    p->ok = tz_pf_run(argv, &p->res, &p->fail);
    tz_list_str_release(argv);
    return p;
}

bool tz_os_procok(tz_os_Proc p) {
    return p->ok;
}

tz_str tz_os_procfail(tz_os_Proc p) {
    tz_str_retain(p->fail);
    return p->fail;
}

int64_t tz_os_proccode(tz_os_Proc p) {
    return p->res.code;
}

tz_str tz_os_procout(tz_os_Proc p) {
    tz_str_retain(p->res.out);
    return p->res.out;
}

tz_str tz_os_procerr(tz_os_Proc p) {
    tz_str_retain(p->res.err);
    return p->res.err;
}

void tz_os_catchinterrupt(void) {
    tz_pf_catch_interrupt();
}

bool tz_os_interrupted(void) {
    return tz_pf_interrupted();
}
