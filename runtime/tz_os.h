#ifndef TZ_OS_H
#define TZ_OS_H

#include "tz_runtime.h"

/* Externs of lib/tz/os.tz. */
tz_list_str tz_os_args(void);
tz_opt_str tz_os_env(tz_str name);
tz_res_void tz_os_setenv(tz_str name, tz_str value);
tz_res_void tz_os_unsetenv(tz_str name);
void tz_os_exit(int64_t code);
tz_res_str tz_os_cwd(void);
tz_res_void tz_os_chdir(tz_str path);
tz_str tz_os_name(void);
void tz_os_catchinterrupt(void);  /* Ctrl-C sets a flag (os.interrupted) instead of killing the process */
bool tz_os_interrupted(void);

/* extern type Proc: the finished (or failed to start) child process of os.run. */
typedef struct tz_os_Proc_obj *tz_os_Proc;
void tz_os_Proc_retain(tz_os_Proc p);
void tz_os_Proc_release(tz_os_Proc p);
tz_os_Proc tz_os_spawn(tz_str cmd, tz_list_str args);
bool tz_os_procok(tz_os_Proc p);
tz_str tz_os_procfail(tz_os_Proc p);
int64_t tz_os_proccode(tz_os_Proc p);
tz_str tz_os_procout(tz_os_Proc p);
tz_str tz_os_procerr(tz_os_Proc p);

#endif
