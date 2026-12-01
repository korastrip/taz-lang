"""Drives `taz lsp` through a session and prints what a client would see.
usage: python3 session.py <path-to-taz>   (compared with session.expected)"""
import json, os, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
p = subprocess.Popen([sys.argv[1], "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

def send(o):
    b = json.dumps(o).encode()
    p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(b) + b)
    p.stdin.flush()

def recv():
    h = b""
    while not h.endswith(b"\r\n\r\n"):
        c = p.stdout.read(1)
        if not c:
            return None
        h += c
    n = int([l for l in h.decode().split("\r\n") if l.lower().startswith("content-length")][0].split(":")[1])
    return json.loads(p.stdout.read(n))

def diagnostics(title):
    m = recv()
    print(title)
    ds = m["params"]["diagnostics"]
    for d in ds:
        r = d["range"]
        msg = d["message"].replace(here + os.sep, "").replace(here + "/", "").replace("\n", " | ")
        print("  %d:%d-%d:%d %s" % (r["start"]["line"], r["start"]["character"], r["end"]["line"], r["end"]["character"], msg))
    if not ds:
        print("  (none)")

def change(uri, version, text, title):
    send({"jsonrpc": "2.0", "method": "textDocument/didChange",
          "params": {"textDocument": {"uri": uri, "version": version}, "contentChanges": [{"text": text}]}})
    diagnostics(title)

uri = "file://" + here.replace(" ", "%20") + "/%C3%A9t%C3%A9%20test.tz"  # "été test.tz"
send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"capabilities": {}}})
print("initialize:", json.dumps(recv()["result"]["capabilities"], sort_keys=True))
send({"jsonrpc": "2.0", "method": "initialized", "params": {}})
bad = '@imp "tz/io"\n\nfn carre() -> str {\n  return 3;\n}\n\nfn main() {\n  io.print(carre());\n}\n'
send({"jsonrpc": "2.0", "method": "textDocument/didOpen",
      "params": {"textDocument": {"uri": uri, "languageId": "taz", "version": 1, "text": bad}}})
diagnostics("didOpen, semicolons:")
change(uri, 2, bad.replace(";", ""), "semicolons removed:")
change(uri, 3, '@imp "tz/io"\n\nfn main() {\n  io.print("é" + x)\n}\n', "after a two-byte character:")
change(uri, 4, '@imp "./util"\n\nfn main() {\n  x = util.helper()\n}\n', "error in an imported module:")
change(uri, 5, '@imp "tz/io"\n\nfn main() {\n  io.print("ok")\n}\n', "valid:")
send({"jsonrpc": "2.0", "method": "textDocument/didClose", "params": {"textDocument": {"uri": uri}}})
diagnostics("didClose:")
send({"jsonrpc": "2.0", "id": 2, "method": "textDocument/hover", "params": {}})
print("unsupported request:", recv()["error"]["code"])
send({"jsonrpc": "2.0", "id": 3, "method": "shutdown"})
print("shutdown:", recv()["result"])
send({"jsonrpc": "2.0", "method": "exit"})
print("exit status:", p.wait())
