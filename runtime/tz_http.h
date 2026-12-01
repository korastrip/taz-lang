#ifndef TZ_HTTP_H
#define TZ_HTTP_H

#include "tz_runtime.h"

/* Externs of lib/tz/http.tz (link with -lcurl). A request returns a handle
   that holds either the response or the error; no pointer reaches Taz. */
typedef struct tz_http_Reply_obj *tz_http_Reply;
void tz_http_Reply_retain(tz_http_Reply r);
void tz_http_Reply_release(tz_http_Reply r);

/* headers: "Name: value" lines; timeout_ms <= 0 means no timeout. */
tz_http_Reply tz_http_perform(tz_str method, tz_str url, tz_list_str headers, tz_str body, int64_t timeout_ms);
bool tz_http_replyok(tz_http_Reply r);
tz_str tz_http_replyerr(tz_http_Reply r);
int64_t tz_http_replystatus(tz_http_Reply r);
tz_str tz_http_replybody(tz_http_Reply r);
tz_list_str tz_http_replyheaders(tz_http_Reply r); /* "Name: value" lines of the final response */

#endif
