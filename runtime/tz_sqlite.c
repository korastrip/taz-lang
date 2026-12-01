#include <limits.h>
#include <sqlite3.h>
#include <string.h>

#include "platform.h"
#include "tz_sqlite.h"

struct tz_sqlite_Db_obj {
    int64_t rc;
    sqlite3 *db; /* NULL when open failed */
    tz_str err;
};

struct tz_sqlite_Stmt_obj {
    int64_t rc;
    tz_sqlite_Db db;
    sqlite3_stmt *st; /* NULL when prepare failed or the SQL was empty */
    tz_str err;
};

void tz_sqlite_Db_retain(tz_sqlite_Db db) {
    db->rc++;
}

void tz_sqlite_Db_release(tz_sqlite_Db db) {
    if (--db->rc > 0) {
        return;
    }
    if (db->db != NULL) {
        sqlite3_close(db->db);
    }
    tz_str_release(db->err);
    tz_free(db);
}

void tz_sqlite_Stmt_retain(tz_sqlite_Stmt st) {
    st->rc++;
}

void tz_sqlite_Stmt_release(tz_sqlite_Stmt st) {
    if (--st->rc > 0) {
        return;
    }
    if (st->st != NULL) {
        sqlite3_finalize(st->st);
    }
    tz_str_release(st->err);
    tz_sqlite_Db_release(st->db);
    tz_free(st);
}

static tz_str sq_msg(const char *prefix, sqlite3 *db, int code) {
    const char *m = db != NULL ? sqlite3_errmsg(db) : sqlite3_errstr(code);
    tz_strbuf b;
    tz_strbuf_init(&b);
    tz_strbuf_add_cstr(&b, prefix, (int64_t)strlen(prefix));
    tz_strbuf_add_cstr(&b, m, (int64_t)strlen(m));
    return tz_strbuf_finish(&b);
}

tz_sqlite_Db tz_sqlite_dbopen(tz_str path) {
    tz_sqlite_Db d = (tz_sqlite_Db)tz_alloc(sizeof *d);
    int code;
    d->rc = 1;
    d->db = NULL;
    d->err = tz_str_lit("", 0);
    if (tz_pf_has_nul(path)) {
        d->err = tz_pf_errmsg("sqlite.open", path, "path contains a NUL byte");
        return d;
    }
    code = sqlite3_open_v2(path.ptr, &d->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
    if (code != SQLITE_OK) {
        tz_str why = sq_msg("", d->db, code);
        d->err = tz_pf_errmsg("sqlite.open", path, why.ptr);
        tz_str_release(why);
        if (d->db != NULL) {
            sqlite3_close(d->db);
            d->db = NULL;
        }
        return d;
    }
    sqlite3_extended_result_codes(d->db, 0);
    return d;
}

bool tz_sqlite_dbok(tz_sqlite_Db db) {
    return db->db != NULL;
}

tz_str tz_sqlite_dberr(tz_sqlite_Db db) {
    tz_str_retain(db->err);
    return db->err;
}

static bool sq_closed(tz_sqlite_Db db, tz_res_void *r) {
    if (db->db == NULL) {
        *r = tz_res_void_err(tz_err_cstr("sqlite: database is not open"));
        return true;
    }
    return false;
}

tz_res_void tz_sqlite_dbexec(tz_sqlite_Db db, tz_str sql) {
    tz_res_void r;
    char *msg = NULL;
    int code;
    if (sq_closed(db, &r)) {
        return r;
    }
    if (tz_pf_has_nul(sql)) {
        return tz_res_void_err(tz_err_cstr("sqlite: SQL contains a NUL byte"));
    }
    code = sqlite3_exec(db->db, sql.ptr, NULL, NULL, &msg);
    if (code != SQLITE_OK) {
        tz_str e;
        if (msg != NULL) {
            e = tz_str_concat(tz_str_lit("sqlite: ", 8), tz_str_lit(msg, (int64_t)strlen(msg)));
            sqlite3_free(msg);
        } else {
            e = sq_msg("sqlite: ", db->db, code);
        }
        return tz_res_void_err(e);
    }
    return tz_res_void_ok();
}

int64_t tz_sqlite_changes(tz_sqlite_Db db) {
    return db->db != NULL ? (int64_t)sqlite3_changes(db->db) : 0;
}

int64_t tz_sqlite_lastid(tz_sqlite_Db db) {
    return db->db != NULL ? (int64_t)sqlite3_last_insert_rowid(db->db) : 0;
}

tz_sqlite_Stmt tz_sqlite_prepare(tz_sqlite_Db db, tz_str sql) {
    tz_sqlite_Stmt s = (tz_sqlite_Stmt)tz_alloc(sizeof *s);
    const char *tail = NULL;
    int code;
    s->rc = 1;
    s->db = db;
    tz_sqlite_Db_retain(db);
    s->st = NULL;
    s->err = tz_str_lit("", 0);
    if (db->db == NULL) {
        s->err = tz_err_cstr("sqlite: database is not open");
        return s;
    }
    if (sql.len > INT_MAX) {
        s->err = tz_err_cstr("sqlite: SQL too long");
        return s;
    }
    code = sqlite3_prepare_v2(db->db, sql.ptr, (int)sql.len, &s->st, &tail);
    if (code != SQLITE_OK) {
        s->err = sq_msg("sqlite: ", db->db, code);
        if (s->st != NULL) {
            sqlite3_finalize(s->st);
            s->st = NULL;
        }
        return s;
    }
    if (s->st == NULL) {
        s->err = tz_err_cstr("sqlite: empty statement");
        return s;
    }
    while (tail != NULL && tail < sql.ptr + sql.len &&
           (*tail == ' ' || *tail == '\n' || *tail == '\t' || *tail == '\r' || *tail == ';')) {
        tail++;
    }
    if (tail != NULL && tail < sql.ptr + sql.len) {
        sqlite3_finalize(s->st);
        s->st = NULL;
        s->err = tz_err_cstr("sqlite: query contains more than one statement (use db.exec)");
    }
    return s;
}

bool tz_sqlite_stok(tz_sqlite_Stmt st) {
    return st->st != NULL;
}

tz_str tz_sqlite_sterr(tz_sqlite_Stmt st) {
    tz_str_retain(st->err);
    return st->err;
}

static tz_res_void sq_bind_result(tz_sqlite_Stmt st, int code) {
    if (code == SQLITE_OK) {
        return tz_res_void_ok();
    }
    if (code == SQLITE_RANGE) {
        return tz_res_void_err(tz_err_cstr("sqlite: parameter index out of range"));
    }
    return tz_res_void_err(sq_msg("sqlite: ", st->db->db, code));
}

static bool sq_bind_check(tz_sqlite_Stmt st, int64_t i, tz_res_void *r) {
    if (st->st == NULL) {
        *r = tz_res_void_err(tz_err_cstr("sqlite: statement is not prepared"));
        return false;
    }
    if (i < 1 || i > (int64_t)sqlite3_bind_parameter_count(st->st)) {
        *r = tz_res_void_err(tz_err_cstr("sqlite: parameter index out of range"));
        return false;
    }
    return true;
}

tz_res_void tz_sqlite_bindnull(tz_sqlite_Stmt st, int64_t i) {
    tz_res_void r;
    if (!sq_bind_check(st, i, &r)) {
        return r;
    }
    return sq_bind_result(st, sqlite3_bind_null(st->st, (int)i));
}

tz_res_void tz_sqlite_bindint(tz_sqlite_Stmt st, int64_t i, int64_t v) {
    tz_res_void r;
    if (!sq_bind_check(st, i, &r)) {
        return r;
    }
    return sq_bind_result(st, sqlite3_bind_int64(st->st, (int)i, (sqlite3_int64)v));
}

tz_res_void tz_sqlite_bindfloat(tz_sqlite_Stmt st, int64_t i, double v) {
    tz_res_void r;
    if (!sq_bind_check(st, i, &r)) {
        return r;
    }
    return sq_bind_result(st, sqlite3_bind_double(st->st, (int)i, v));
}

tz_res_void tz_sqlite_bindtext(tz_sqlite_Stmt st, int64_t i, tz_str v) {
    tz_res_void r;
    if (!sq_bind_check(st, i, &r)) {
        return r;
    }
    if (v.len > INT_MAX) {
        return tz_res_void_err(tz_err_cstr("sqlite: value too long"));
    }
    return sq_bind_result(st, sqlite3_bind_text(st->st, (int)i, v.ptr, (int)v.len, SQLITE_TRANSIENT));
}

tz_res_void tz_sqlite_bindblob(tz_sqlite_Stmt st, int64_t i, tz_str v) {
    tz_res_void r;
    if (!sq_bind_check(st, i, &r)) {
        return r;
    }
    if (v.len > INT_MAX) {
        return tz_res_void_err(tz_err_cstr("sqlite: value too long"));
    }
    return sq_bind_result(st, sqlite3_bind_blob(st->st, (int)i, v.ptr, (int)v.len, SQLITE_TRANSIENT));
}

tz_res_bool tz_sqlite_step(tz_sqlite_Stmt st) {
    tz_res_bool r;
    int code;
    r.ok = false;
    r.value = false;
    r.err = tz_str_lit("", 0);
    if (st->st == NULL) {
        r.err = tz_err_cstr("sqlite: statement is not prepared");
        return r;
    }
    code = sqlite3_step(st->st);
    if (code == SQLITE_ROW || code == SQLITE_DONE) {
        r.ok = true;
        r.value = code == SQLITE_ROW;
        return r;
    }
    r.err = sq_msg("sqlite: ", st->db->db, code);
    return r;
}

static bool sq_col(tz_sqlite_Stmt st, int64_t i) {
    return st->st != NULL && i >= 0 && i < (int64_t)sqlite3_column_count(st->st);
}

int64_t tz_sqlite_colcount(tz_sqlite_Stmt st) {
    return st->st != NULL ? (int64_t)sqlite3_column_count(st->st) : 0;
}

tz_str tz_sqlite_colname(tz_sqlite_Stmt st, int64_t i) {
    const char *n;
    if (!sq_col(st, i)) {
        return tz_str_lit("", 0);
    }
    n = sqlite3_column_name(st->st, (int)i);
    return n != NULL ? tz_str_from_cstr(n) : tz_str_lit("", 0);
}

int64_t tz_sqlite_coltype(tz_sqlite_Stmt st, int64_t i) {
    if (!sq_col(st, i)) {
        return 5;
    }
    switch (sqlite3_column_type(st->st, (int)i)) {
    case SQLITE_INTEGER: return 1;
    case SQLITE_FLOAT: return 2;
    case SQLITE_TEXT: return 3;
    case SQLITE_BLOB: return 4;
    default: return 5;
    }
}

int64_t tz_sqlite_colint(tz_sqlite_Stmt st, int64_t i) {
    return sq_col(st, i) ? (int64_t)sqlite3_column_int64(st->st, (int)i) : 0;
}

double tz_sqlite_colfloat(tz_sqlite_Stmt st, int64_t i) {
    return sq_col(st, i) ? sqlite3_column_double(st->st, (int)i) : 0.0;
}

tz_str tz_sqlite_coltext(tz_sqlite_Stmt st, int64_t i) {
    const void *p;
    int n;
    if (!sq_col(st, i)) {
        return tz_str_lit("", 0);
    }
    if (sqlite3_column_type(st->st, (int)i) == SQLITE_BLOB) {
        p = sqlite3_column_blob(st->st, (int)i);
    } else {
        p = sqlite3_column_text(st->st, (int)i);
    }
    n = sqlite3_column_bytes(st->st, (int)i);
    if (p == NULL || n <= 0) {
        return tz_str_lit("", 0);
    }
    return tz_str_from_bytes((const char *)p, (int64_t)n);
}
