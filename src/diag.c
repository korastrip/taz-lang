/* Source files and error reporting in the SPEC section 4 format:

   file.tz:12:9: error: cannot add int and str
       total = total + nom
               ^~~~~~~~~~~
   hint: convert with str(total) or int(nom)
*/
#include "taz.h"

int diag_errors = 0;
bool diag_quiet = false;
bool diag_color = false;

#define DC(code) (diag_color ? (code) : "")
FILE *diag_machine = NULL;

/* One diagnostic per line for tools (taz lsp): fields separated by tabs,
   tabs and newlines inside them replaced by spaces:
   path  line  col  len  message  hint */
static void machine_field(const char *s, bool last) {
    for (; s && *s; s++) {
        fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, diag_machine);
    }
    fputc(last ? '\n' : '\t', diag_machine);
}

static void machine_diag(const char *path, int line, int col, int len, const char *msg, const char *hint) {
    machine_field(path, false);
    fprintf(diag_machine, "%d\t%d\t%d\t", line, col, len);
    machine_field(msg, false);
    machine_field(hint ? hint : "", true);
}

SrcFile *src_new(const char *path, char *text, size_t len) {
    SrcFile *f = (SrcFile *)xcalloc(1, sizeof(SrcFile));
    Vec starts;
    size_t i;
    f->path = xstrdup(path);
    f->text = text;
    f->len = len;
    memset(&starts, 0, sizeof starts);
    f->line_starts = NULL;
    /* line_starts[k] = offset of line k+1 */
    {
        int n = 1;
        int k = 0;
        for (i = 0; i < len; i++) {
            if (text[i] == '\n') {
                n++;
            }
        }
        f->line_starts = (int *)xmalloc((size_t)(n + 1) * sizeof(int));
        f->line_starts[k++] = 0;
        for (i = 0; i < len; i++) {
            if (text[i] == '\n') {
                f->line_starts[k++] = (int)(i + 1);
            }
        }
        f->line_starts[k] = (int)len + 1;
        f->nlines = n;
    }
    return f;
}

const char *src_line(SrcFile *f, int line, int *len_out) {
    const char *s;
    int n;
    if (line < 1 || line > f->nlines) {
        *len_out = 0;
        return "";
    }
    s = f->text + f->line_starts[line - 1];
    n = 0;
    while ((size_t)(s - f->text) + (size_t)n < f->len && s[n] != '\n') {
        n++;
    }
    if (n > 0 && s[n - 1] == '\r') {
        n--;
    }
    *len_out = n;
    return s;
}

void diag_error(SrcFile *f, int line, int col, int len, const char *hint, const char *fmt, ...) {
    va_list ap;
    Buf b;
    diag_errors++;
    if (diag_machine) {
        char *msg;
        va_start(ap, fmt);
        msg = xvfmt(fmt, ap);
        va_end(ap);
        machine_diag(f ? f->path : "", line, col, len, msg, hint);
        return;
    }
    if (diag_quiet) {
        return;
    }
    buf_init(&b);
    va_start(ap, fmt);
    if (f) {
        buf_printf(&b, "%s%s:%d:%d:%s %serror:%s %s", DC("\033[1m"), f->path, line, col, DC("\033[0m"),
                   DC("\033[1;31m"), DC("\033[0m"), DC("\033[1m"));
    } else {
        buf_printf(&b, "%staz: error:%s %s", DC("\033[1;31m"), DC("\033[0m"), DC("\033[1m"));
    }
    buf_vprintf(&b, fmt, ap);
    va_end(ap);
    buf_puts(&b, DC("\033[0m"));
    buf_putc(&b, '\n');
    if (f && line >= 1 && line <= f->nlines) {
        int ll;
        const char *ls = src_line(f, line, &ll);
        int i;
        int c0 = col - 1;
        if (c0 < 0) {
            c0 = 0;
        }
        if (c0 > ll) {
            c0 = ll;
        }
        if (len < 1) {
            len = 1;
        }
        if (c0 + len > ll && ll > c0) {
            len = ll - c0;
        }
        if (len < 1) {
            len = 1;
        }
        /* very long lines (generated or minified code): show 160 bytes
           around the error, with "..." where the line was cut */
        if (ll > 160) {
            int from = c0 > 60 ? c0 - 60 : 0;
            int to;
            while (from > 0 && ((unsigned char)ls[from] & 0xC0) == 0x80) {
                from--; /* not in the middle of a UTF-8 sequence */
            }
            to = from + 160 < ll ? from + 160 : ll;
            while (to < ll && ((unsigned char)ls[to] & 0xC0) == 0x80) {
                to++;
            }
            if (c0 + len > to) {
                len = to - c0 > 0 ? to - c0 : 1;
            }
            buf_puts(&b, from > 0 ? "    ..." : "    ");
            buf_add(&b, ls + from, (size_t)(to - from));
            buf_puts(&b, to < ll ? "...\n    " : "\n    ");
            for (i = from > 0 ? -3 : 0; i < c0 - from; i++) {
                buf_putc(&b, ' ');
            }
        } else {
            buf_puts(&b, "    ");
            buf_add(&b, ls, (size_t)ll);
            buf_puts(&b, "\n    ");
            for (i = 0; i < c0; i++) {
                buf_putc(&b, ls[i] == '\t' ? '\t' : ' ');
            }
        }
        buf_puts(&b, DC("\033[1;31m"));
        buf_putc(&b, '^');
        for (i = 1; i < len; i++) {
            buf_putc(&b, '~');
        }
        buf_puts(&b, DC("\033[0m"));
        buf_putc(&b, '\n');
    }
    if (hint) {
        buf_printf(&b, "%shint:%s %s\n", DC("\033[1;36m"), DC("\033[0m"), hint);
    }
    fputs(buf_cstr(&b), stderr);
    buf_free(&b);
}

void diag_plain(const char *fmt, ...) {
    va_list ap;
    diag_errors++;
    if (diag_machine) {
        char *msg;
        va_start(ap, fmt);
        msg = xvfmt(fmt, ap);
        va_end(ap);
        machine_diag("", 0, 0, 0, msg, NULL);
        return;
    }
    if (diag_quiet) {
        return;
    }
    fprintf(stderr, "%staz: error:%s ", DC("\033[1;31m"), DC("\033[0m"));
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
