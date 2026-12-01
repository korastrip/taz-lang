#ifndef TZ_FS_H
#define TZ_FS_H

#include "tz_runtime.h"

/* Externs of lib/tz/fs.tz. */
tz_res_str tz_fs_read(tz_str path);
tz_res_void tz_fs_write(tz_str path, tz_str data);
tz_res_void tz_fs_append(tz_str path, tz_str data);
bool tz_fs_exists(tz_str path);
bool tz_fs_isfile(tz_str path);
bool tz_fs_isdir(tz_str path);
tz_res_list_str tz_fs_list(tz_str path);
tz_res_void tz_fs_remove(tz_str path);
tz_res_void tz_fs_mkdir(tz_str path);
tz_res_void tz_fs_rename(tz_str from, tz_str to);
bool tz_fs_backslash(void);

#endif
