/* Win32 implementation of platform.h. Paths, environment and the command line
   go through the wide-char (UTF-16) APIs and are converted from/to UTF-8. */
#ifdef _WIN32

#define _CRT_RAND_S
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

#include "platform.h"

static void pf_term_restore(void); /* shows a cursor hidden by tz_pf_cursor */

/* ---- UTF-8 <-> UTF-16 ---- */

/* Owned, NUL-terminated wide copy of s (tz_free it), or NULL if s is not valid UTF-8. */
static wchar_t *pf_wide(tz_str s) {
    int n;
    wchar_t *w;
    if (s.len > 0x3FFFFFFF) {
        return NULL;
    }
    if (s.len == 0) {
        w = (wchar_t *)tz_alloc(sizeof(wchar_t));
        w[0] = 0;
        return w;
    }
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.ptr, (int)s.len, NULL, 0);
    if (n <= 0) {
        return NULL;
    }
    w = (wchar_t *)tz_alloc(sizeof(wchar_t) * ((size_t)n + 1));
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.ptr, (int)s.len, w, n);
    w[n] = 0;
    return w;
}

static tz_str pf_utf8_n(const wchar_t *w, int len) {
    int n;
    char *buf;
    tz_str r;
    if (len <= 0) {
        return tz_str_lit("", 0);
    }
    n = WideCharToMultiByte(CP_UTF8, 0, w, len, NULL, 0, NULL, NULL);
    if (n <= 0) {
        return tz_str_lit("", 0);
    }
    buf = (char *)tz_alloc((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, len, buf, n, NULL, NULL);
    r = tz_str_from_bytes(buf, (int64_t)n);
    tz_free(buf);
    return r;
}

static tz_str pf_utf8(const wchar_t *w) {
    return pf_utf8_n(w, (int)wcslen(w));
}

/* ---- errors ---- */

static const char *pf_reason(DWORD e) {
    switch (e) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
    case ERROR_BAD_NETPATH: return "no such file or directory";
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return "permission denied";
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: return "file exists";
    case ERROR_DIRECTORY: return "not a directory";
    case ERROR_DIR_NOT_EMPTY: return "directory not empty";
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return "no space left on device";
    case ERROR_WRITE_PROTECT: return "read-only file system";
    case ERROR_FILENAME_EXCED_RANGE: return "file name too long";
    case ERROR_INVALID_NAME:
    case ERROR_INVALID_PARAMETER: return "invalid argument";
    case ERROR_BAD_EXE_FORMAT: return "exec format error";
    default: return "system error";
    }
}

static bool pf_fail(const char *op, tz_str subject, DWORD e, tz_str *err) {
    *err = tz_pf_errmsg(op, subject, pf_reason(e));
    return false;
}

/* Converts a path, reporting empty/NUL/invalid UTF-8 as errors. */
static wchar_t *pf_path(const char *op, tz_str path, tz_str *err) {
    wchar_t *w;
    if (path.len == 0) {
        *err = tz_pf_errmsg(op, path, "empty path");
        return NULL;
    }
    if (tz_pf_has_nul(path)) {
        *err = tz_pf_errmsg(op, path, "path contains a NUL byte");
        return NULL;
    }
    w = pf_wide(path);
    if (w == NULL) {
        *err = tz_pf_errmsg(op, path, "path is not valid UTF-8");
    }
    return w;
}

/* ---- files ---- */

bool tz_pf_read_file(tz_str path, tz_str *out, tz_str *err) {
    char chunk[65536];
    tz_strbuf b;
    HANDLE h;
    DWORD attr;
    wchar_t *w = pf_path("read", path, err);
    if (w == NULL) {
        return false;
    }
    attr = GetFileAttributesW(w);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        tz_free(w);
        *err = tz_pf_errmsg("read", path, "is a directory");
        return false;
    }
    h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    tz_free(w);
    if (h == INVALID_HANDLE_VALUE) {
        return pf_fail("read", path, GetLastError(), err);
    }
    tz_strbuf_init(&b);
    for (;;) {
        DWORD n = 0;
        if (!ReadFile(h, chunk, (DWORD)sizeof chunk, &n, NULL)) {
            DWORD e = GetLastError();
            CloseHandle(h);
            tz_str_release(tz_strbuf_finish(&b));
            return pf_fail("read", path, e, err);
        }
        if (n == 0) {
            break;
        }
        tz_strbuf_add_cstr(&b, chunk, (int64_t)n);
    }
    CloseHandle(h);
    *out = tz_strbuf_finish(&b);
    return true;
}

bool tz_pf_write_file(tz_str path, tz_str data, bool append, tz_str *err) {
    const char *op = append ? "append" : "write";
    const char *p = data.ptr;
    int64_t left = data.len;
    HANDLE h;
    wchar_t *w = pf_path(op, path, err);
    if (w == NULL) {
        return false;
    }
    h = CreateFileW(w, append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, NULL,
                    append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    tz_free(w);
    if (h == INVALID_HANDLE_VALUE) {
        return pf_fail(op, path, GetLastError(), err);
    }
    while (left > 0) {
        DWORD want = left > (int64_t)1 << 30 ? (DWORD)1 << 30 : (DWORD)left;
        DWORD n = 0;
        if (!WriteFile(h, p, want, &n, NULL)) {
            DWORD e = GetLastError();
            CloseHandle(h);
            return pf_fail(op, path, e, err);
        }
        p += n;
        left -= (int64_t)n;
    }
    if (!CloseHandle(h)) {
        return pf_fail(op, path, GetLastError(), err);
    }
    return true;
}

int64_t tz_pf_kind(tz_str path) {
    DWORD attr;
    wchar_t *w;
    if (path.len == 0 || tz_pf_has_nul(path)) {
        return 0;
    }
    w = pf_wide(path);
    if (w == NULL) {
        return 0;
    }
    attr = GetFileAttributesW(w);
    tz_free(w);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        return 0;
    }
    if ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return 2;
    }
    if ((attr & FILE_ATTRIBUTE_DEVICE) != 0) {
        return 3;
    }
    return 1;
}

bool tz_pf_list_dir(tz_str path, tz_list_str out, tz_str *err) {
    WIN32_FIND_DATAW fd;
    HANDLE h;
    DWORD attr;
    size_t n;
    wchar_t *pattern;
    wchar_t *w = pf_path("list", path, err);
    if (w == NULL) {
        return false;
    }
    attr = GetFileAttributesW(w);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        tz_free(w);
        return pf_fail("list", path, e, err);
    }
    if ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        tz_free(w);
        *err = tz_pf_errmsg("list", path, "not a directory");
        return false;
    }
    n = wcslen(w);
    pattern = (wchar_t *)tz_alloc(sizeof(wchar_t) * (n + 3));
    memcpy(pattern, w, sizeof(wchar_t) * n);
    if (n > 0 && w[n - 1] != L'\\' && w[n - 1] != L'/') {
        pattern[n++] = L'\\';
    }
    pattern[n++] = L'*';
    pattern[n] = 0;
    tz_free(w);
    h = FindFirstFileW(pattern, &fd);
    tz_free(pattern);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND) {
            return true;
        }
        return pf_fail("list", path, e, err);
    }
    do {
        if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
            tz_str name = pf_utf8(fd.cFileName);
            tz_list_str_push(out, name);
            tz_str_release(name);
        }
    } while (FindNextFileW(h, &fd));
    {
        DWORD e = GetLastError();
        FindClose(h);
        if (e != ERROR_NO_MORE_FILES) {
            return pf_fail("list", path, e, err);
        }
    }
    return true;
}

bool tz_pf_remove(tz_str path, tz_str *err) {
    DWORD attr;
    BOOL ok;
    wchar_t *w = pf_path("remove", path, err);
    if (w == NULL) {
        return false;
    }
    attr = GetFileAttributesW(w);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        tz_free(w);
        return pf_fail("remove", path, e, err);
    }
    ok = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0 ? RemoveDirectoryW(w) : DeleteFileW(w);
    tz_free(w);
    if (!ok) {
        return pf_fail("remove", path, GetLastError(), err);
    }
    return true;
}

bool tz_pf_mkdir(tz_str path, tz_str *err) {
    BOOL ok;
    wchar_t *w = pf_path("mkdir", path, err);
    if (w == NULL) {
        return false;
    }
    ok = CreateDirectoryW(w, NULL);
    tz_free(w);
    if (!ok) {
        return pf_fail("mkdir", path, GetLastError(), err);
    }
    return true;
}

bool tz_pf_rename(tz_str from, tz_str to, tz_str *err) {
    BOOL ok;
    wchar_t *wf = pf_path("rename", from, err);
    wchar_t *wt;
    if (wf == NULL) {
        return false;
    }
    wt = pf_path("rename", to, err);
    if (wt == NULL) {
        tz_free(wf);
        return false;
    }
    ok = MoveFileExW(wf, wt, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    tz_free(wf);
    tz_free(wt);
    if (!ok) {
        return pf_fail("rename", from, GetLastError(), err);
    }
    return true;
}

bool tz_pf_cwd(tz_str *out, tz_str *err) {
    DWORD n = GetCurrentDirectoryW(0, NULL);
    wchar_t *buf;
    DWORD got;
    if (n == 0) {
        return pf_fail("cwd", tz_str_lit("", 0), GetLastError(), err);
    }
    buf = (wchar_t *)tz_alloc(sizeof(wchar_t) * (size_t)n);
    got = GetCurrentDirectoryW(n, buf);
    if (got == 0 || got >= n) {
        tz_free(buf);
        return pf_fail("cwd", tz_str_lit("", 0), GetLastError(), err);
    }
    *out = pf_utf8_n(buf, (int)got);
    tz_free(buf);
    return true;
}

bool tz_pf_chdir(tz_str path, tz_str *err) {
    BOOL ok;
    wchar_t *w = pf_path("chdir", path, err);
    if (w == NULL) {
        return false;
    }
    ok = SetCurrentDirectoryW(w);
    tz_free(w);
    if (!ok) {
        return pf_fail("chdir", path, GetLastError(), err);
    }
    return true;
}

bool tz_pf_is_windows(void) {
    return true;
}

/* ---- process environment ---- */

/* Splits the command line like CommandLineToArgvW (UCRT rules), skipping argv[0]. */
tz_list_str tz_pf_args(void) {
    tz_list_str l = tz_list_str_new();
    const wchar_t *p = GetCommandLineW();
    size_t cap = wcslen(p) + 1;
    wchar_t *arg = (wchar_t *)tz_alloc(sizeof(wchar_t) * cap);
    /* argv[0]: up to the next space, or a quoted string with no escapes. */
    if (*p == L'"') {
        p++;
        while (*p != 0 && *p != L'"') {
            p++;
        }
        if (*p == L'"') {
            p++;
        }
    } else {
        while (*p != 0 && *p != L' ' && *p != L'\t') {
            p++;
        }
    }
    for (;;) {
        size_t n = 0;
        bool quoted = false;
        while (*p == L' ' || *p == L'\t') {
            p++;
        }
        if (*p == 0) {
            break;
        }
        while (*p != 0 && (quoted || (*p != L' ' && *p != L'\t'))) {
            if (*p == L'\\') {
                size_t bs = 0;
                while (*p == L'\\') {
                    bs++;
                    p++;
                }
                if (*p == L'"') {
                    size_t k;
                    for (k = 0; k < bs / 2; k++) {
                        arg[n++] = L'\\';
                    }
                    if (bs % 2 == 1) {
                        arg[n++] = L'"';
                        p++;
                    }
                } else {
                    size_t k;
                    for (k = 0; k < bs; k++) {
                        arg[n++] = L'\\';
                    }
                }
            } else if (*p == L'"') {
                if (quoted && p[1] == L'"') {
                    arg[n++] = L'"';
                    p += 2;
                } else {
                    quoted = !quoted;
                    p++;
                }
            } else {
                arg[n++] = *p++;
            }
        }
        {
            tz_str a = pf_utf8_n(arg, (int)n);
            tz_list_str_push(l, a);
            tz_str_release(a);
        }
    }
    tz_free(arg);
    return l;
}

bool tz_pf_getenv(tz_str name, tz_str *out) {
    wchar_t *w;
    wchar_t *buf;
    DWORD n;
    DWORD got;
    if (name.len == 0 || tz_pf_has_nul(name)) {
        return false;
    }
    w = pf_wide(name);
    if (w == NULL) {
        return false;
    }
    SetLastError(0);
    n = GetEnvironmentVariableW(w, NULL, 0);
    if (n == 0) {
        bool found = GetLastError() != ERROR_ENVVAR_NOT_FOUND;
        tz_free(w);
        if (found) {
            *out = tz_str_lit("", 0);
        }
        return found;
    }
    buf = (wchar_t *)tz_alloc(sizeof(wchar_t) * (size_t)n);
    got = GetEnvironmentVariableW(w, buf, n);
    tz_free(w);
    if (got >= n) {
        tz_free(buf);
        return false;
    }
    *out = pf_utf8_n(buf, (int)got);
    tz_free(buf);
    return true;
}

static bool pf_check_env_name(const char *op, tz_str name, tz_str *err) {
    if (name.len == 0 || tz_pf_has_nul(name) || memchr(name.ptr, '=', (size_t)name.len) != NULL) {
        *err = tz_pf_errmsg(op, name, "invalid variable name");
        return false;
    }
    return true;
}

static bool pf_setenv(const char *op, tz_str name, const tz_str *value, tz_str *err) {
    wchar_t *wn;
    wchar_t *wv = NULL;
    BOOL ok;
    if (!pf_check_env_name(op, name, err)) {
        return false;
    }
    if (value != NULL && tz_pf_has_nul(*value)) {
        *err = tz_pf_errmsg(op, name, "value contains a NUL byte");
        return false;
    }
    wn = pf_wide(name);
    if (value != NULL) {
        wv = pf_wide(*value);
    }
    if (wn == NULL || (value != NULL && wv == NULL)) {
        tz_free(wn);
        tz_free(wv);
        *err = tz_pf_errmsg(op, name, "not valid UTF-8");
        return false;
    }
    ok = SetEnvironmentVariableW(wn, wv);
    tz_free(wn);
    tz_free(wv);
    if (!ok) {
        return pf_fail(op, name, GetLastError(), err);
    }
    return true;
}

bool tz_pf_setenv(tz_str name, tz_str value, tz_str *err) {
    return pf_setenv("setenv", name, &value, err);
}

bool tz_pf_unsetenv(tz_str name, tz_str *err) {
    return pf_setenv("unsetenv", name, NULL, err);
}

void tz_pf_exit(int64_t code) {
    fflush(stdout);
    fflush(stderr);
    pf_term_restore();
    _Exit(code >= INT32_MIN && code <= INT32_MAX ? (int)code : 1);
}

/* ---- processes ---- */

static bool pf_needs_quotes(const wchar_t *a) {
    if (*a == 0) {
        return true;
    }
    for (; *a != 0; a++) {
        if (*a == L' ' || *a == L'\t' || *a == L'\n' || *a == L'\v' || *a == L'"') {
            return true;
        }
    }
    return false;
}

/* Appends one argument quoted per the CommandLineToArgvW rules. */
static void pf_append_arg(wchar_t *dst, size_t *n, const wchar_t *a) {
    if (!pf_needs_quotes(a)) {
        while (*a != 0) {
            dst[(*n)++] = *a++;
        }
        return;
    }
    dst[(*n)++] = L'"';
    for (;;) {
        size_t bs = 0;
        size_t k;
        while (*a == L'\\') {
            bs++;
            a++;
        }
        if (*a == 0) {
            for (k = 0; k < bs * 2; k++) {
                dst[(*n)++] = L'\\';
            }
            break;
        }
        if (*a == L'"') {
            for (k = 0; k < bs * 2 + 1; k++) {
                dst[(*n)++] = L'\\';
            }
            dst[(*n)++] = L'"';
        } else {
            for (k = 0; k < bs; k++) {
                dst[(*n)++] = L'\\';
            }
            dst[(*n)++] = *a;
        }
        a++;
    }
    dst[(*n)++] = L'"';
}

typedef struct {
    HANDLE h;
    tz_strbuf buf;
} pf_reader;

static void pf_read_all(HANDLE h, tz_strbuf *b) {
    char chunk[16384];
    for (;;) {
        DWORD n = 0;
        if (!ReadFile(h, chunk, (DWORD)sizeof chunk, &n, NULL) || n == 0) {
            break; /* ERROR_BROKEN_PIPE: the child closed its end */
        }
        tz_strbuf_add_cstr(b, chunk, (int64_t)n);
    }
}

static DWORD WINAPI pf_reader_main(LPVOID arg) {
    pf_reader *r = (pf_reader *)arg;
    pf_read_all(r->h, &r->buf);
    return 0;
}

bool tz_pf_run(tz_list_str argv, tz_pf_proc *res, tz_str *err) {
    int64_t argc = tz_list_str_len(argv);
    int64_t i;
    tz_str cmd;
    wchar_t **wargs;
    wchar_t *line;
    size_t cap = 1;
    size_t n = 0;
    SECURITY_ATTRIBUTES sa;
    HANDLE out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL, nul = INVALID_HANDLE_VALUE;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    BOOL created;
    DWORD create_err = 0;
    DWORD code = 1;
    HANDLE thread;
    pf_reader er;
    tz_strbuf ob;

    if (argc == 0) {
        *err = tz_err_cstr("run: empty command");
        return false;
    }
    cmd = tz_list_str_get(argv, 0, "platform_win32.c", __LINE__);
    if (cmd.len == 0) {
        *err = tz_err_cstr("run: empty command");
        return false;
    }
    wargs = (wchar_t **)tz_alloc(sizeof(wchar_t *) * (size_t)argc);
    for (i = 0; i < argc; i++) {
        tz_str a = tz_list_str_get(argv, i, "platform_win32.c", __LINE__);
        wargs[i] = tz_pf_has_nul(a) ? NULL : pf_wide(a);
        if (wargs[i] == NULL) {
            int64_t k;
            for (k = 0; k < i; k++) {
                tz_free(wargs[k]);
            }
            tz_free(wargs);
            *err = tz_pf_errmsg("run", cmd, "argument contains a NUL byte or invalid UTF-8");
            return false;
        }
        /* Worst case: every char is a quote preceded by backslashes doubled, plus quotes and a space. */
        cap += wcslen(wargs[i]) * 2 + 3;
    }
    line = (wchar_t *)tz_alloc(sizeof(wchar_t) * cap);
    for (i = 0; i < argc; i++) {
        if (i > 0) {
            line[n++] = L' ';
        }
        pf_append_arg(line, &n, wargs[i]);
        tz_free(wargs[i]);
    }
    line[n] = 0;
    tz_free(wargs);

    sa.nLength = (DWORD)sizeof sa;
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&err_r, &err_w, &sa, 0)) {
        DWORD e = GetLastError();
        if (out_r != NULL) {
            CloseHandle(out_r);
            CloseHandle(out_w);
        }
        tz_free(line);
        return pf_fail("run", cmd, e, err);
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);
    nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);

    memset(&si, 0, sizeof si);
    si.cb = (DWORD)sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = out_w;
    si.hStdError = err_w;
    memset(&pi, 0, sizeof pi);
    created = CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_UNICODE_ENVIRONMENT, NULL, NULL, &si, &pi);
    if (!created) {
        create_err = GetLastError();
    }
    tz_free(line);
    CloseHandle(out_w);
    CloseHandle(err_w);
    if (nul != INVALID_HANDLE_VALUE) {
        CloseHandle(nul);
    }
    if (!created) {
        CloseHandle(out_r);
        CloseHandle(err_r);
        return pf_fail("run", cmd, create_err, err);
    }
    CloseHandle(pi.hThread);

    er.h = err_r;
    tz_strbuf_init(&er.buf);
    tz_strbuf_init(&ob);
    thread = CreateThread(NULL, 0, pf_reader_main, &er, 0, NULL);
    if (thread == NULL) {
        /* No second thread: read sequentially (may block if stderr fills; rare). */
        pf_read_all(out_r, &ob);
        pf_read_all(err_r, &er.buf);
    } else {
        pf_read_all(out_r, &ob);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    CloseHandle(out_r);
    CloseHandle(err_r);
    WaitForSingleObject(pi.hProcess, INFINITE);
    if (!GetExitCodeProcess(pi.hProcess, &code)) {
        code = 1;
    }
    CloseHandle(pi.hProcess);
    res->code = (int64_t)code;
    res->out = tz_strbuf_finish(&ob);
    res->err = tz_strbuf_finish(&er.buf);
    return true;
}

/* ---- clocks ---- */

int64_t tz_pf_mono_ns(void) {
    LARGE_INTEGER freq;
    LARGE_INTEGER now;
    int64_t f;
    int64_t c;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    f = (int64_t)freq.QuadPart;
    c = (int64_t)now.QuadPart;
    return (c / f) * 1000000000 + ((c % f) * 1000000000) / f;
}

void tz_pf_sleep_ms(int64_t ms) {
    while (ms > 0) {
        DWORD step = ms > 0x7FFFFFFF ? (DWORD)0x7FFFFFFF : (DWORD)ms;
        Sleep(step);
        ms -= (int64_t)step;
    }
}

static int64_t pf_filetime_100ns(const FILETIME *ft) {
    return (int64_t)(((uint64_t)ft->dwHighDateTime << 32) | (uint64_t)ft->dwLowDateTime);
}

#define PF_EPOCH_DIFF_100NS INT64_C(116444736000000000)

void tz_pf_wall(int64_t *sec, int64_t *nsec) {
    FILETIME ft;
    int64_t t;
    GetSystemTimeAsFileTime(&ft);
    t = pf_filetime_100ns(&ft) - PF_EPOCH_DIFF_100NS;
    *sec = t / 10000000;
    *nsec = (t % 10000000) * 100;
}

int64_t tz_pf_utc_offset(int64_t unix_sec) {
    FILETIME ft;
    FILETIME lft;
    SYSTEMTIME utc;
    SYSTEMTIME local;
    int64_t t = unix_sec * 10000000 + PF_EPOCH_DIFF_100NS;
    if (t < 0) {
        return 0;
    }
    ft.dwLowDateTime = (DWORD)((uint64_t)t & 0xFFFFFFFFu);
    ft.dwHighDateTime = (DWORD)((uint64_t)t >> 32);
    if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTime(NULL, &utc, &local) ||
        !SystemTimeToFileTime(&local, &lft)) {
        return 0;
    }
    return (pf_filetime_100ns(&lft) - t) / 10000000;
}

void tz_pf_entropy(uint8_t *buf, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned int v = 0;
        size_t k;
        if (rand_s(&v) != 0) {
            v = (unsigned int)((uint64_t)tz_pf_mono_ns() * UINT64_C(0x9E3779B97F4A7C15) >> 32) ^ (unsigned int)i;
        }
        for (k = 0; k < 4 && i < n; k++, i++) {
            buf[i] = (uint8_t)(v >> (8 * k));
        }
    }
}

/* ---- standard streams ---- */

static bool pf_console(HANDLE h) {
    DWORD mode;
    return h != NULL && h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode);
}

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

bool tz_pf_isatty(int64_t stream) {
    DWORD which = stream == 0 ? STD_INPUT_HANDLE : stream == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    return pf_console(GetStdHandle(which));
}

int64_t tz_pf_term_width(void) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info) ||
        GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &info)) {
        return (int64_t)(info.srWindow.Right - info.srWindow.Left + 1);
    }
    return 0;
}

int64_t tz_pf_term_height(void) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info) ||
        GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &info)) {
        return (int64_t)(info.srWindow.Bottom - info.srWindow.Top + 1);
    }
    return 0;
}

bool tz_pf_set_echo(bool on) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    tz_pf_raw_input(false);
    if (h == NULL || h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) {
        return false;
    }
    if (on) {
        mode |= ENABLE_ECHO_INPUT;
    } else {
        mode &= ~(DWORD)ENABLE_ECHO_INPUT;
    }
    return SetConsoleMode(h, mode) != 0;
}

static volatile LONG pf_interrupted = 0;
static volatile LONG pf_ctrl_count = 0; /* caught Ctrl-C presses, to end a key read */

static BOOL WINAPI pf_on_ctrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        InterlockedExchange(&pf_interrupted, 1);
        InterlockedIncrement(&pf_ctrl_count);
        return TRUE;
    }
    return FALSE;
}

static volatile LONG pf_catching = 0;

void tz_pf_catch_interrupt(void) {
    InterlockedExchange(&pf_catching, 1);
    SetConsoleCtrlHandler(pf_on_ctrl, TRUE);
}

bool tz_pf_interrupted(void) {
    return InterlockedCompareExchange(&pf_interrupted, 0, 0) != 0;
}

/* ---- raw input and cursor (tz/term readkey) ----
   Console keys are read as input events (no line editing, no echo) and turned
   into the bytes a POSIX terminal would send: UTF-8 text, \r, 8, ESC and VT
   sequences for arrows and the editing keys. The console input mode is left
   as it is; only a hidden cursor needs restoring at exit. */

static volatile LONG pf_hidden = 0;
static bool pf_hooks = false;
static unsigned char pf_kbuf[8];
static int pf_kpos = 0;
static int pf_klen = 0;
static wchar_t pf_khigh = 0; /* pending high surrogate */

static void pf_term_restore(void) {
    if (InterlockedExchange(&pf_hidden, 0) != 0) {
        fputs("\033[?25h", stderr);
        fflush(stderr);
    }
}

static BOOL WINAPI pf_on_ctrl_restore(DWORD type) {
    (void)type;
    if (InterlockedCompareExchange(&pf_catching, 0, 0) == 0) {
        pf_term_restore();
    }
    return FALSE; /* let the next handler (or the default one) act */
}

static void pf_term_hooks(void) {
    if (pf_hooks) {
        return;
    }
    pf_hooks = true;
    atexit(pf_term_restore);
    tz_rt_panic_hook(pf_term_restore);
    SetConsoleCtrlHandler(pf_on_ctrl_restore, TRUE);
}

bool tz_pf_raw_input(bool on) {
    if (on) {
        return pf_console(GetStdHandle(STD_INPUT_HANDLE));
    }
    return true;
}

static void pf_kput(const char *bytes) {
    pf_kpos = 0;
    pf_klen = (int)strlen(bytes);
    memcpy(pf_kbuf, bytes, (size_t)pf_klen);
}

static void pf_kput_code(uint32_t c) {
    pf_kpos = 0;
    if (c < 0x80) {
        pf_kbuf[0] = (unsigned char)c;
        pf_klen = 1;
    } else if (c < 0x800) {
        pf_kbuf[0] = (unsigned char)(0xC0 | (c >> 6));
        pf_kbuf[1] = (unsigned char)(0x80 | (c & 0x3F));
        pf_klen = 2;
    } else if (c < 0x10000) {
        pf_kbuf[0] = (unsigned char)(0xE0 | (c >> 12));
        pf_kbuf[1] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
        pf_kbuf[2] = (unsigned char)(0x80 | (c & 0x3F));
        pf_klen = 3;
    } else {
        pf_kbuf[0] = (unsigned char)(0xF0 | (c >> 18));
        pf_kbuf[1] = (unsigned char)(0x80 | ((c >> 12) & 0x3F));
        pf_kbuf[2] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
        pf_kbuf[3] = (unsigned char)(0x80 | (c & 0x3F));
        pf_klen = 4;
    }
}

/* Turns a key-down event into bytes in pf_kbuf; false if it gives none. */
static bool pf_key_bytes(const KEY_EVENT_RECORD *k) {
    wchar_t ch = k->uChar.UnicodeChar;
    switch (k->wVirtualKeyCode) {
    case VK_UP: pf_kput("\033[A"); return true;
    case VK_DOWN: pf_kput("\033[B"); return true;
    case VK_RIGHT: pf_kput("\033[C"); return true;
    case VK_LEFT: pf_kput("\033[D"); return true;
    case VK_HOME: pf_kput("\033[H"); return true;
    case VK_END: pf_kput("\033[F"); return true;
    case VK_INSERT: pf_kput("\033[2~"); return true;
    case VK_DELETE: pf_kput("\033[3~"); return true;
    case VK_PRIOR: pf_kput("\033[5~"); return true;
    case VK_NEXT: pf_kput("\033[6~"); return true;
    }
    if (ch == 0) {
        return false; /* Shift, Ctrl, function keys... */
    }
    if (ch >= 0xD800 && ch < 0xDC00) {
        pf_khigh = ch;
        return false;
    }
    if (ch >= 0xDC00 && ch < 0xE000) {
        uint32_t c;
        if (pf_khigh == 0) {
            return false;
        }
        c = 0x10000u + (((uint32_t)pf_khigh - 0xD800u) << 10) + ((uint32_t)ch - 0xDC00u);
        pf_khigh = 0;
        pf_kput_code(c);
        return true;
    }
    pf_khigh = 0;
    pf_kput_code((uint32_t)ch);
    return true;
}

int tz_pf_read_byte(int64_t timeout_ms) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD start = GetTickCount();
    LONG ctrl = InterlockedCompareExchange(&pf_ctrl_count, 0, 0);
    if (pf_kpos < pf_klen) {
        return pf_kbuf[pf_kpos++];
    }
    if (!pf_console(h)) {
        int r = getc(stdin);
        return r == EOF ? -1 : r;
    }
    for (;;) {
        INPUT_RECORD rec;
        DWORD n = 0;
        DWORD slice = 100;
        DWORD w;
        if (timeout_ms >= 0) {
            DWORD spent = GetTickCount() - start;
            if ((int64_t)spent >= timeout_ms) {
                return -2;
            }
            if ((int64_t)(timeout_ms - (int64_t)spent) < (int64_t)slice) {
                slice = (DWORD)(timeout_ms - (int64_t)spent);
            }
        }
        /* waits in slices so that a caught Ctrl-C ends the read */
        w = WaitForSingleObject(h, slice);
        if (InterlockedCompareExchange(&pf_ctrl_count, 0, 0) != ctrl) {
            return 3;
        }
        if (w == WAIT_TIMEOUT) {
            continue;
        }
        if (w != WAIT_OBJECT_0 || !ReadConsoleInputW(h, &rec, 1, &n)) {
            return -1;
        }
        if (n == 1 && rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown &&
            pf_key_bytes(&rec.Event.KeyEvent)) {
            return pf_kbuf[pf_kpos++];
        }
    }
}

void tz_pf_cursor(bool visible) {
    if (!tz_pf_ansi_terminal(2)) {
        return;
    }
    if (visible) {
        if (InterlockedExchange(&pf_hidden, 0) != 0) {
            tz_pf_write(2, tz_str_lit("\033[?25h", 6));
        }
    } else if (InterlockedExchange(&pf_hidden, 1) == 0) {
        pf_term_hooks();
        fflush(stderr);
        tz_pf_write(2, tz_str_lit("\033[?25l", 6));
    }
}

bool tz_pf_ansi_terminal(int64_t stream) {
    HANDLE h = GetStdHandle(stream == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    DWORD mode;
    if (h == NULL || h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) {
        return false;
    }
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) {
        return true;
    }
    /* Windows 10 and later understand ANSI sequences once this is set */
    return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}

void tz_pf_write(int64_t stream, tz_str s) {
    FILE *f = stream == 2 ? stderr : stdout;
    HANDLE h = GetStdHandle(stream == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    if (s.len == 0) {
        return;
    }
    if (pf_console(h)) {
        wchar_t *w = pf_wide(s);
        if (w != NULL) {
            const wchar_t *p = w;
            size_t left = wcslen(w);
            fflush(f);
            while (left > 0) {
                DWORD done = 0;
                DWORD want = left > 8192 ? 8192 : (DWORD)left;
                if (!WriteConsoleW(h, p, want, &done, NULL) || done == 0) {
                    break;
                }
                p += done;
                left -= done;
            }
            tz_free(w);
            return;
        }
    }
    fwrite(s.ptr, 1, (size_t)s.len, f);
}

/* Console input is read as UTF-16 and converted; a line may arrive in pieces. */
static wchar_t g_con_buf[4096];
static DWORD g_con_len = 0;
static DWORD g_con_pos = 0;

static int pf_console_line(HANDLE h, tz_str *out) {
    tz_strbuf b;
    bool any = false;
    tz_strbuf_init(&b);
    for (;;) {
        DWORD start;
        if (g_con_pos >= g_con_len) {
            g_con_pos = 0;
            g_con_len = 0;
            if (!ReadConsoleW(h, g_con_buf, (DWORD)(sizeof g_con_buf / sizeof g_con_buf[0]), &g_con_len, NULL)) {
                tz_str_release(tz_strbuf_finish(&b));
                return -1;
            }
            if (g_con_len == 0) {
                break;
            }
            /* Ctrl+Z at the start of a line means end of input. */
            if (!any && g_con_buf[0] == 0x1A) {
                g_con_len = 0;
                break;
            }
        }
        any = true;
        start = g_con_pos;
        while (g_con_pos < g_con_len && g_con_buf[g_con_pos] != L'\n') {
            g_con_pos++;
        }
        {
            tz_str piece = pf_utf8_n(g_con_buf + start, (int)(g_con_pos - start));
            tz_strbuf_add_str(&b, piece);
            tz_str_release(piece);
        }
        if (g_con_pos < g_con_len) {
            g_con_pos++; /* skip '\n' */
            break;
        }
    }
    if (!any) {
        tz_str_release(tz_strbuf_finish(&b));
        return 0;
    }
    if (b.len > 0 && b.data[b.len - 1] == '\r') {
        b.len--;
    }
    *out = tz_strbuf_finish(&b);
    return 1;
}

int tz_pf_read_line(tz_str *out) {
    char chunk[4096];
    int64_t n = 0;
    bool any = false;
    tz_strbuf b;
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    if (pf_console(h)) {
        return pf_console_line(h, out);
    }
    tz_strbuf_init(&b);
    for (;;) {
        int c = getc(stdin);
        if (c == EOF) {
            if (ferror(stdin)) {
                tz_str_release(tz_strbuf_finish(&b));
                return -1;
            }
            break;
        }
        any = true;
        if (c == '\n') {
            break;
        }
        chunk[n++] = (char)c;
        if (n == (int64_t)sizeof chunk) {
            tz_strbuf_add_cstr(&b, chunk, n);
            n = 0;
        }
    }
    if (!any) {
        tz_str_release(tz_strbuf_finish(&b));
        return 0;
    }
    tz_strbuf_add_cstr(&b, chunk, n);
    /* Text-mode stdin already maps CRLF to LF; strip a stray CR anyway. */
    if (b.len > 0 && b.data[b.len - 1] == '\r') {
        b.len--;
    }
    *out = tz_strbuf_finish(&b);
    return 1;
}

bool tz_pf_read_stdin(tz_str *out, tz_str *err) {
    char chunk[65536];
    tz_strbuf b;
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    tz_strbuf_init(&b);
    if (pf_console(h)) {
        tz_str line;
        int r;
        bool first = true;
        while ((r = pf_console_line(h, &line)) > 0) {
            if (!first) {
                tz_strbuf_add_cstr(&b, "\n", 1);
            }
            first = false;
            tz_strbuf_add_str(&b, line);
            tz_str_release(line);
        }
        if (r < 0) {
            tz_str_release(tz_strbuf_finish(&b));
            *err = tz_err_cstr("read stdin: input error");
            return false;
        }
        *out = tz_strbuf_finish(&b);
        return true;
    }
    for (;;) {
        size_t n = fread(chunk, 1, sizeof chunk, stdin);
        if (n > 0) {
            tz_strbuf_add_cstr(&b, chunk, (int64_t)n);
        }
        if (n < sizeof chunk) {
            if (ferror(stdin)) {
                tz_str_release(tz_strbuf_finish(&b));
                *err = tz_err_cstr("read stdin: input error");
                return false;
            }
            break;
        }
    }
    *out = tz_strbuf_finish(&b);
    return true;
}

#else
typedef int tz_platform_win32_unused;
#endif
