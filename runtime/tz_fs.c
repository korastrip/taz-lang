#include <stdlib.h>

#include "platform.h"
#include "tz_fs.h"

static tz_res_void fs_void(bool ok, tz_str err) {
    return ok ? tz_res_void_ok() : tz_res_void_err(err);
}

tz_res_str tz_fs_read(tz_str path) {
    tz_res_str r;
    r.value = tz_str_lit("", 0);
    r.err = tz_str_lit("", 0);
    r.ok = tz_pf_read_file(path, &r.value, &r.err);
    return r;
}

tz_res_void tz_fs_write(tz_str path, tz_str data) {
    tz_str err = tz_str_lit("", 0);
    bool ok = tz_pf_write_file(path, data, false, &err);
    return fs_void(ok, err);
}

tz_res_void tz_fs_append(tz_str path, tz_str data) {
    tz_str err = tz_str_lit("", 0);
    bool ok = tz_pf_write_file(path, data, true, &err);
    return fs_void(ok, err);
}

bool tz_fs_exists(tz_str path) {
    return tz_pf_kind(path) != 0;
}

bool tz_fs_isfile(tz_str path) {
    return tz_pf_kind(path) == 1;
}

bool tz_fs_isdir(tz_str path) {
    return tz_pf_kind(path) == 2;
}

static int fs_cmp(const void *a, const void *b) {
    return (int)tz_str_cmp(*(const tz_str *)a, *(const tz_str *)b);
}

tz_res_list_str tz_fs_list(tz_str path) {
    tz_res_list_str r;
    tz_list_str l = tz_list_str_new();
    r.err = tz_str_lit("", 0);
    r.ok = tz_pf_list_dir(path, l, &r.err);
    if (!r.ok) {
        tz_list_str_release(l);
        r.value = NULL;
        return r;
    }
    if (l->len > 1) {
        qsort(l->data, (size_t)l->len, sizeof(tz_str), fs_cmp);
    }
    r.value = l;
    return r;
}

tz_res_void tz_fs_remove(tz_str path) {
    tz_str err = tz_str_lit("", 0);
    bool ok = tz_pf_remove(path, &err);
    return fs_void(ok, err);
}

tz_res_void tz_fs_mkdir(tz_str path) {
    tz_str err = tz_str_lit("", 0);
    bool ok = tz_pf_mkdir(path, &err);
    return fs_void(ok, err);
}

tz_res_void tz_fs_rename(tz_str from, tz_str to) {
    tz_str err = tz_str_lit("", 0);
    bool ok = tz_pf_rename(from, to, &err);
    return fs_void(ok, err);
}

bool tz_fs_backslash(void) {
    return tz_pf_is_windows();
}
