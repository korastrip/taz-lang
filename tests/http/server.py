"""Local HTTP server for tests/http/run.sh: echoes each request as JSON.
GET /status/N answers with status N; /redirect goes to /echo; /slow waits 3 s;
/json returns a small object; every other path echoes the request."""
import http.server, json, sys, time

class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def reply(self, code, body, ctype="application/json", extra=()):
        b = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(b)))
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(b)

    def handle_any(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n).decode() if n else ""
        if self.path.startswith("/status/"):
            return self.reply(int(self.path[8:]), '{"status": %s}' % self.path[8:])
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/echo?from=redirect")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if self.path == "/slow":
            time.sleep(3)
        if self.path == "/json":
            return self.reply(200, '{"name": "taz", "stars": 42, "tags": ["cli", "c"]}')
        echo = {"method": self.command, "path": self.path, "body": body,
                "x_test": self.headers.get("X-Test"), "content_type": self.headers.get("Content-Type")}
        self.reply(200, json.dumps(echo, sort_keys=True), extra=[("X-Multi", "a"), ("X-Multi", "b")])

    do_GET = do_POST = do_PUT = do_DELETE = do_PATCH = do_HEAD = handle_any

srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
print(srv.server_address[1], flush=True)
srv.serve_forever()
