#ifndef TZ_IO_H
#define TZ_IO_H

#include "tz_runtime.h"

/* Externs of lib/tz/io.tz. */
void tz_io_write(tz_str s);
void tz_io_ewrite(tz_str s);
void tz_io_flush(void);
tz_res_str tz_io_readline(void);
tz_res_str tz_io_readall(void);

#endif
