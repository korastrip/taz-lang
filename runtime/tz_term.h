#ifndef TZ_TERM_H
#define TZ_TERM_H

#include "tz_runtime.h"

/* Externs of lib/tz/term.tz. */
bool tz_term_tty(int64_t stream);  /* 0 stdin, 1 stdout, 2 stderr */
int64_t tz_term_width(void);       /* terminal columns, else $COLUMNS, else 80 */
int64_t tz_term_height(void);      /* terminal rows, else $LINES, else 24 */
bool tz_term_echo(bool on);        /* show or hide what is typed; false if stdin is not a terminal */
/* One key from stdin: a character as typed ("a", "é", " ") or a name
   ("enter", "up", "ctrl-a"...); none at end of input. */
tz_opt_str tz_term_readkey(void);
/* Same, waiting at most ms milliseconds; none if no key came in time. */
tz_opt_str tz_term_pollkey(int64_t ms);
bool tz_term_interactive(void);    /* stdin is a terminal and stderr shows ANSI sequences */
void tz_term_cursor(bool visible); /* on the stderr terminal */
bool tz_term_screen(void);         /* stderr shows ANSI sequences (live screens) */

#endif
