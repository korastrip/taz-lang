#include <stdio.h>

#include "platform.h"
#include "tz_io.h"

static tz_res_str io_ok(tz_str s) {
    tz_res_str r;
    r.ok = true;
    r.value = s;
    r.err = tz_str_lit("", 0);
    return r;
}

static tz_res_str io_err(tz_str msg) {
    tz_res_str r;
    r.ok = false;
    r.value = tz_str_lit("", 0);
    r.err = msg;
    return r;
}

void tz_io_write(tz_str s) {
    tz_pf_write(1, s);
}

void tz_io_ewrite(tz_str s) {
    fflush(stdout);
    tz_pf_write(2, s);
}

void tz_io_flush(void) {
    fflush(stdout);
    fflush(stderr);
}

tz_res_str tz_io_readline(void) {
    tz_str line;
    int r;
    fflush(stdout);
    r = tz_pf_read_line(&line);
    if (r > 0) {
        return io_ok(line);
    }
    return io_err(tz_err_cstr(r == 0 ? "end of input" : "read stdin: input error"));
}

tz_res_str tz_io_readall(void) {
    tz_str s;
    tz_str e;
    fflush(stdout);
    if (tz_pf_read_stdin(&s, &e)) {
        return io_ok(s);
    }
    return io_err(e);
}
