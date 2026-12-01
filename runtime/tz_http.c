/* C side of tz/http: one blocking request with libcurl's easy interface. */
#define CURL_DISABLE_TYPECHECK 1
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

#include "tz_http.h"

struct tz_http_Reply_obj {
    int64_t rc;
    bool ok;
    tz_str err;
    int64_t status;
    tz_str body;
    tz_list_str headers;
};

void tz_http_Reply_retain(tz_http_Reply r) {
    r->rc++;
}

void tz_http_Reply_release(tz_http_Reply r) {
    if (--r->rc > 0) {
        return;
    }
    tz_str_release(r->err);
    tz_str_release(r->body);
    tz_list_str_release(r->headers);
    tz_free(r);
}

static tz_http_Reply reply_new(void) {
    tz_http_Reply r = (tz_http_Reply)tz_alloc(sizeof *r);
    r->rc = 1;
    r->ok = false;
    r->err = tz_str_lit("", 0);
    r->status = 0;
    r->body = tz_str_lit("", 0);
    r->headers = tz_list_str_new();
    return r;
}

static size_t on_body(char *data, size_t size, size_t n, void *user) {
    tz_strbuf *b = (tz_strbuf *)user;
    size_t len = size * n;
    tz_strbuf_add_cstr(b, data, (int64_t)len);
    return len;
}

/* Header lines arrive one by one, for every response of a redirect chain:
   a status line starts a new set. */
static size_t on_header(char *data, size_t size, size_t n, void *user) {
    tz_list_str hs = (tz_list_str)user;
    size_t len = size * n;
    size_t l = len;
    while (l > 0 && (data[l - 1] == '\r' || data[l - 1] == '\n')) {
        l--;
    }
    if (l >= 5 && memcmp(data, "HTTP/", 5) == 0) {
        tz_list_str_clear(hs);
    } else if (l > 0 && memchr(data, ':', l) != NULL) {
        tz_str line = tz_str_from_bytes(data, (int64_t)l);
        tz_list_str_push(hs, line);
        tz_str_release(line);
    }
    return len;
}

static bool http_init(void) {
    static int state = 0; /* 0 not tried, 1 ok, 2 failed */
    if (state == 0) {
        state = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK ? 1 : 2;
    }
    return state == 1;
}

static char *cstr_copy(tz_str s) {
    char *p = (char *)tz_alloc((size_t)s.len + 1);
    memcpy(p, s.ptr, (size_t)s.len);
    p[s.len] = '\0';
    return p;
}

static void fail(tz_http_Reply r, tz_str method, tz_str url, const char *why) {
    tz_strbuf b;
    tz_strbuf_init(&b);
    tz_strbuf_add_str(&b, method);
    tz_strbuf_add_cstr(&b, " ", 1);
    tz_strbuf_add_str(&b, url);
    tz_strbuf_add_cstr(&b, ": ", 2);
    tz_strbuf_add_cstr(&b, why, (int64_t)strlen(why));
    tz_str_release(r->err);
    r->err = tz_strbuf_finish(&b);
}

tz_http_Reply tz_http_perform(tz_str method, tz_str url, tz_list_str headers, tz_str body, int64_t timeout_ms) {
    tz_http_Reply r = reply_new();
    CURL *c;
    CURLcode rc;
    struct curl_slist *hl = NULL;
    tz_strbuf out;
    char *curl_url;
    char *curl_method;
    char errbuf[CURL_ERROR_SIZE];
    long status = 0;
    int64_t i;

    if (memchr(url.ptr, '\0', (size_t)url.len) || memchr(method.ptr, '\0', (size_t)method.len)) {
        fail(r, method, url, "contains a NUL byte");
        return r;
    }
    if (!http_init() || (c = curl_easy_init()) == NULL) {
        fail(r, method, url, "cannot initialize libcurl");
        return r;
    }
    curl_url = cstr_copy(url);
    curl_method = cstr_copy(method);
    errbuf[0] = '\0';
    tz_strbuf_init(&out);
    for (i = 0; i < headers->len; i++) {
        char *h = cstr_copy(headers->data[i]);
        struct curl_slist *nl = curl_slist_append(hl, h);
        tz_free(h);
        if (nl == NULL) {
            break;
        }
        hl = nl;
    }
    curl_easy_setopt(c, CURLOPT_URL, curl_url);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, curl_method);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "taz/" "0.1");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, (void *)&out);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, (void *)r->headers);
    if (hl != NULL) {
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    }
    if (strcmp(curl_method, "HEAD") == 0) {
        curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    } else if (body.len > 0 || strcmp(curl_method, "POST") == 0 || strcmp(curl_method, "PUT") == 0 ||
               strcmp(curl_method, "PATCH") == 0) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body.len);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.ptr);
    }
    if (timeout_ms > 0) {
        curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
    }
    rc = curl_easy_perform(c);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        r->ok = true;
        r->status = (int64_t)status;
        tz_str_release(r->body);
        r->body = tz_strbuf_finish(&out);
    } else {
        tz_str ignored = tz_strbuf_finish(&out);
        tz_str_release(ignored);
        /* the stable reason of the error code, then libcurl's detail */
        const char *why = curl_easy_strerror(rc);
        if (errbuf[0] && strcmp(errbuf, why) != 0) {
            size_t n = strlen(errbuf);
            char *both = (char *)tz_alloc(strlen(why) + n + 4);
            while (n > 0 && (errbuf[n - 1] == '\n' || errbuf[n - 1] == '.')) {
                errbuf[--n] = '\0';
            }
            strcpy(both, why);
            strcat(both, " (");
            strcat(both, errbuf);
            strcat(both, ")");
            fail(r, method, url, both);
            tz_free(both);
        } else {
            fail(r, method, url, why);
        }
    }
    curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    tz_free(curl_url);
    tz_free(curl_method);
    return r;
}

bool tz_http_replyok(tz_http_Reply r) {
    return r->ok;
}

tz_str tz_http_replyerr(tz_http_Reply r) {
    tz_str_retain(r->err);
    return r->err;
}

int64_t tz_http_replystatus(tz_http_Reply r) {
    return r->status;
}

tz_str tz_http_replybody(tz_http_Reply r) {
    tz_str_retain(r->body);
    return r->body;
}

tz_list_str tz_http_replyheaders(tz_http_Reply r) {
    tz_list_str_retain(r->headers);
    return r->headers;
}
