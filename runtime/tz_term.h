#ifndef TZ_TERM_H
#define TZ_TERM_H

#include "tz_runtime.h"

/* Externs of lib/tz/term.tz. */
bool tz_term_tty(int64_t stream);  /* 0 stdin, 1 stdout, 2 stderr */
int64_t tz_term_width(void);       /* terminal columns, else $COLUMNS, else 80 */
bool tz_term_echo(bool on);        /* show or hide what is typed; false if stdin is not a terminal */

#endif
