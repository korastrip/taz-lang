#ifndef TZ_SQLITE_H
#define TZ_SQLITE_H

#include "tz_runtime.h"

/* Externs of lib/tz/sqlite.tz (link with -lsqlite3). Handles never expose
   raw pointers to Taz: a failed open/prepare yields a handle in an error
   state (dbok/stok false, dberr/sterr give the message). Releasing the last
   reference closes the database / finalizes the statement; a statement keeps
   its database alive. */
typedef struct tz_sqlite_Db_obj *tz_sqlite_Db;
typedef struct tz_sqlite_Stmt_obj *tz_sqlite_Stmt;
void tz_sqlite_Db_retain(tz_sqlite_Db db);
void tz_sqlite_Db_release(tz_sqlite_Db db);
void tz_sqlite_Stmt_retain(tz_sqlite_Stmt st);
void tz_sqlite_Stmt_release(tz_sqlite_Stmt st);

tz_sqlite_Db tz_sqlite_dbopen(tz_str path);
bool tz_sqlite_dbok(tz_sqlite_Db db);
tz_str tz_sqlite_dberr(tz_sqlite_Db db);
tz_res_void tz_sqlite_dbexec(tz_sqlite_Db db, tz_str sql);
int64_t tz_sqlite_changes(tz_sqlite_Db db);
int64_t tz_sqlite_lastid(tz_sqlite_Db db);

tz_sqlite_Stmt tz_sqlite_prepare(tz_sqlite_Db db, tz_str sql);
bool tz_sqlite_stok(tz_sqlite_Stmt st);
tz_str tz_sqlite_sterr(tz_sqlite_Stmt st);
tz_res_void tz_sqlite_bindnull(tz_sqlite_Stmt st, int64_t i); /* i is 1-based */
tz_res_void tz_sqlite_bindint(tz_sqlite_Stmt st, int64_t i, int64_t v);
tz_res_void tz_sqlite_bindfloat(tz_sqlite_Stmt st, int64_t i, double v);
tz_res_void tz_sqlite_bindtext(tz_sqlite_Stmt st, int64_t i, tz_str v);
tz_res_void tz_sqlite_bindblob(tz_sqlite_Stmt st, int64_t i, tz_str v);
tz_res_bool tz_sqlite_step(tz_sqlite_Stmt st); /* true: a row is ready; false: done */
int64_t tz_sqlite_colcount(tz_sqlite_Stmt st);
tz_str tz_sqlite_colname(tz_sqlite_Stmt st, int64_t i); /* i is 0-based */
int64_t tz_sqlite_coltype(tz_sqlite_Stmt st, int64_t i); /* 1 int, 2 float, 3 text, 4 blob, 5 null */
int64_t tz_sqlite_colint(tz_sqlite_Stmt st, int64_t i);
double tz_sqlite_colfloat(tz_sqlite_Stmt st, int64_t i);
tz_str tz_sqlite_coltext(tz_sqlite_Stmt st, int64_t i); /* text or blob bytes */

#endif
