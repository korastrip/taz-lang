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

def at(i, method, line, col):
    send({"jsonrpc": "2.0", "id": i, "method": "textDocument/" + method,
          "params": {"textDocument": {"uri": uri}, "position": {"line": line, "character": col}}})
    return recv()["result"]

def labels(res, kind=None):
    return [x["label"] for x in res["items"] if kind is None or x["kind"] == kind]

prog = ('@imp "tz/io"\n\n// A point.\nstruct Point {\n  x: int\n  y: int\n}\n\n'
        '// Squared norm.\nfn Point.norm(self) -> int {\n  self.x * self.x + self.y * self.y\n}\n\n'
        'enum Color {\n  red\n  green\n}\n\nfn main() {\n  p = Point{x: 1, y: 2}\n  names = ["a"]\n  io.print("{p.norm()}")\n}\n')
change(uri, 6, prog, "program for completion:")
lines = prog.split("\n")
def typed(version, text, title):
    l = lines[:]
    l.insert(22, text)
    change(uri, version, "\n".join(l), title)
typed(7, "  p.", "typing p.:")
print("complete p.:", labels(at(10, "completion", 22, 4)))
typed(8, "  io.pr", "typing io.pr:")
print("complete io. (functions):", labels(at(11, "completion", 22, 7), 3))
typed(9, "  names.", "typing names.:")
print("complete names.:", labels(at(12, "completion", 22, 8)))
typed(10, "  Color.", "typing Color.:")
print("complete Color.:", labels(at(13, "completion", 22, 8)))
typed(11, "  n", "typing n:")
print("complete n (variables):", labels(at(14, "completion", 22, 3), 6))
change(uri, 12, prog.replace('@imp "tz/io"', '@imp "', 1), "typing @imp:")
print("complete @imp:", labels(at(15, "completion", 0, 6)))
change(uri, 13, prog, "program again:")
print("hover norm:", at(16, "hover", 21, 15)["contents"]["value"])
print("hover p:", at(17, "hover", 19, 2)["contents"]["value"])
print("definition norm:", at(18, "definition", 21, 15)["range"]["start"])
send({"jsonrpc": "2.0", "method": "textDocument/didClose", "params": {"textDocument": {"uri": uri}}})
diagnostics("didClose:")
send({"jsonrpc": "2.0", "id": 2, "method": "textDocument/formatting", "params": {}})
print("unsupported request:", recv()["error"]["code"])
send({"jsonrpc": "2.0", "id": 3, "method": "shutdown"})
print("shutdown:", recv()["result"])
send({"jsonrpc": "2.0", "method": "exit"})
print("exit status:", p.wait())
