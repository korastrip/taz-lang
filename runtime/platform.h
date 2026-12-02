#ifndef TZ_PLATFORM_H
#define TZ_PLATFORM_H

/* OS isolation layer for the standard library. Implemented by
   platform_posix.c (everything but Windows) and platform_win32.c (_WIN32).
   Both files are always compiled; each one is empty on the other platform.

   Conventions: strings are UTF-8 tz_str (borrowed in, owned out). Functions
   that can fail return true on success, or false and store an owned error
   message in *err. Error reasons are normalized across platforms
   ("no such file or directory", "permission denied", ...). */

#include <string.h>

#include "tz_runtime.h"

/* Files and directories. */
bool tz_pf_read_file(tz_str path, tz_str *out, tz_str *err);
bool tz_pf_write_file(tz_str path, tz_str data, bool append, tz_str *err);
int64_t tz_pf_kind(tz_str path); /* 0 missing, 1 file, 2 directory, 3 other */
bool tz_pf_list_dir(tz_str path, tz_list_str out, tz_str *err); /* appends names, unsorted, no . or .. */
bool tz_pf_remove(tz_str path, tz_str *err); /* file or empty directory */
bool tz_pf_mkdir(tz_str path, tz_str *err);
bool tz_pf_rename(tz_str from, tz_str to, tz_str *err);
bool tz_pf_cwd(tz_str *out, tz_str *err);
bool tz_pf_chdir(tz_str path, tz_str *err);
bool tz_pf_is_windows(void);

/* Process environment. */
tz_list_str tz_pf_args(void); /* program arguments, without argv[0] */
bool tz_pf_getenv(tz_str name, tz_str *out);
bool tz_pf_setenv(tz_str name, tz_str value, tz_str *err);
bool tz_pf_unsetenv(tz_str name, tz_str *err);
void tz_pf_exit(int64_t code); /* flushes stdout/stderr, does not return */

typedef struct {
    int64_t code; /* exit status, or 128 + signal number */
    tz_str out;
    tz_str err;
} tz_pf_proc;

/* Runs argv[0] (searched in PATH) with argv[1..], stdin from the null device,
   stdout and stderr captured. On success the caller owns res->out/res->err. */
bool tz_pf_run(tz_list_str argv, tz_pf_proc *res, tz_str *err);

/* Clocks. */
int64_t tz_pf_mono_ns(void);
void tz_pf_sleep_ms(int64_t ms);
void tz_pf_wall(int64_t *sec, int64_t *nsec); /* Unix time */
int64_t tz_pf_utc_offset(int64_t unix_sec);   /* local time zone offset, seconds east of UTC */

/* Fills buf with OS entropy; falls back to a clock/address mix if unavailable. */
void tz_pf_entropy(uint8_t *buf, size_t n);

/* Standard streams. */
void tz_pf_write(int64_t stream, tz_str s); /* stream 1 = stdout, 2 = stderr; UTF-8 console on Windows */
/* true if the stream is a terminal that understands ANSI escape sequences
   (on Windows, enables virtual terminal processing on the console). */
bool tz_pf_ansi_terminal(int64_t stream);
int tz_pf_read_line(tz_str *out); /* 1 line (without \n or \r\n), 0 end of input, -1 error */

/* Terminals (tz/term) and interrupts (tz/os). */
bool tz_pf_isatty(int64_t stream);   /* 0 stdin, 1 stdout, 2 stderr */
int64_t tz_pf_term_width(void);      /* columns of the terminal on stdout or stderr, 0 if unknown */
bool tz_pf_set_echo(bool on);        /* echo of typed characters on stdin; false if stdin is not a terminal */
void tz_pf_catch_interrupt(void);    /* Ctrl-C sets a flag instead of killing the process */
bool tz_pf_interrupted(void);        /* true once Ctrl-C was pressed after tz_pf_catch_interrupt */
bool tz_pf_read_stdin(tz_str *out, tz_str *err);
int64_t tz_pf_term_height(void);     /* rows of the terminal on stdout or stderr, 0 if unknown */

/* Single keys (tz/term readkey). Raw input turns off line editing and echo on
   a stdin terminal (Ctrl-C still interrupts); it stays on until turned off,
   until a line is read (tz_pf_read_line, tz_pf_read_stdin, tz_pf_set_echo),
   or until the process exits, a fatal signal or a panic included. Returns
   false if stdin is not a terminal. */
bool tz_pf_raw_input(bool on);
/* Next byte of stdin: 0..255, -1 at end of input, -2 if nothing arrived within
   timeout_ms (only on a terminal; elsewhere it waits). timeout_ms < 0 waits.
   A Windows console delivers keys as UTF-8 and VT sequences (ESC [ A...).
   Returns 3 (Ctrl-C) when a read is cut by a Ctrl-C after
   tz_pf_catch_interrupt. */
int tz_pf_read_byte(int64_t timeout_ms);
/* Hides or shows the cursor of the stderr terminal; a hidden cursor is shown
   again when the process exits. */
void tz_pf_cursor(bool visible);

/* Portable helpers shared by the platform files and tz_<mod>.c files. */
static inline bool tz_pf_has_nul(tz_str s) {
    return s.len > 0 && memchr(s.ptr, 0, (size_t)s.len) != NULL;
}

/* "<op> <subject>: <reason>" as an owned str. */
static inline tz_str tz_pf_errmsg(const char *op, tz_str subject, const char *reason) {
    tz_strbuf b;
    tz_strbuf_init(&b);
    tz_strbuf_add_cstr(&b, op, (int64_t)strlen(op));
    tz_strbuf_add_cstr(&b, " ", 1);
    tz_strbuf_add_str(&b, subject);
    tz_strbuf_add_cstr(&b, ": ", 2);
    tz_strbuf_add_cstr(&b, reason, (int64_t)strlen(reason));
    return tz_strbuf_finish(&b);
}

#endif
