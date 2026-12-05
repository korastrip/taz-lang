/* OS services used by the driver: processes, files, directories.
   POSIX and Win32 implementations in sys.c. */
#ifndef TAZ_SYS_H
#define TAZ_SYS_H

#include "util.h"

void sys_init(void);
void sys_binary_stdin(void); /* Windows: no "\r\n" translation on stdin */ /* Windows: stdout/stderr in binary mode (no "\r\n") */
bool sys_mkdirs(const char *path);
bool sys_exists(const char *path);
bool sys_rename(const char *from, const char *to);
bool sys_which(const char *prog);
long sys_pid(void);
const char *sys_exe_suffix(void);
char *sys_default_cache_dir(void);
char *sys_self_path(void);              /* path of the running taz, or NULL */
int sys_run(char **argv);               /* run and wait; exit status (128+sig on signal), -1 if it cannot start */
int sys_exec(const char *path, char **argv); /* replace the process (POSIX) or run and return its status */
bool sys_color(int fd);                /* fd (1 or 2) is a terminal that takes ANSI colors, and NO_COLOR is unset */
char *sys_cwd(void);                   /* current directory, or "." */
void sys_find_files(const char *dir, const char *suffix, Vec *out); /* sorted, recursive */

/* runtime/ and lib/ files embedded at build time (src/embedded.c); NULL if absent. */
char *embedded_file(const char *path, size_t *len);

#endif
