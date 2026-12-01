#!/usr/bin/env python3
"""Taz benchmark runner: builds every bench/<name>/main.{tz,go,c,rs,py},
checks that all outputs match, times N runs (median + min) and writes
bench/RESULTS.md.

usage: bench/run.sh [--quick] [--no-python] [name ...]
env:   TAZ=<path to taz> (default: build/bench/taz), CC (default: cc)
"""
import os, platform, shutil, statistics, subprocess, sys, time, datetime

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(HERE, ".build")
LANGS = ["taz", "c", "go", "rust", "rust-ck", "python"]

args = sys.argv[1:]
QUICK = "--quick" in args
NOPY = "--no-python" in args
names = [a for a in args if not a.startswith("--")]
RUNS = 3 if QUICK else 10
PYRUNS = 1 if QUICK else 3
TAZ = os.environ.get("TAZ", os.path.join(ROOT, "build/bench/taz"))
CC = os.environ.get("CC", "cc")
ENV = dict(os.environ, TAZ_HOME=ROOT)

def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, env=ENV, **kw)

def build(name, lang):
    """Returns (cmd, build_seconds, binary_path) or raises RuntimeError(reason)."""
    d = os.path.join(HERE, name)
    o = os.path.join(OUT, name)
    os.makedirs(o, exist_ok=True)
    exe = os.path.join(o, lang)
    if lang == "python":
        return [sys.executable, os.path.join(d, "main.py")], 0.0, None
    if lang == "taz":
        if not os.access(TAZ, os.X_OK):
            raise RuntimeError("no taz binary at %s" % os.path.relpath(TAZ, ROOT))
        cmd = [TAZ, "build", "main.tz", "-o", exe]
        sh([TAZ, "emit", "main.tz", "-o", os.path.join(o, "emit")], cwd=d)
    elif lang == "c":
        cmd = [CC, "-std=c99", "-O2", "-o", exe, "main.c", "-lm"]
    elif lang == "go":
        cmd = ["go", "build", "-o", exe, "main.go"]
    elif lang == "rust":
        cmd = ["rustc", "-C", "opt-level=3", "-o", exe, "main.rs"]
    elif lang == "rust-ck":
        cmd = ["rustc", "-C", "opt-level=3", "-C", "overflow-checks=on", "-o", exe, "main.rs"]
    t = time.perf_counter()
    r = sh(cmd, cwd=d)
    dt = time.perf_counter() - t
    if r.returncode != 0:
        msg = (r.stderr or r.stdout).strip().splitlines()
        raise RuntimeError("build failed: " + (msg[0][:80] if msg else "exit %d" % r.returncode))
    return [exe], dt, exe

def timeit(cmd, runs, cwd=None):
    ts = []
    out = None
    for _ in range(runs):
        t = time.perf_counter()
        r = subprocess.run(cmd, capture_output=True, text=True, env=ENV, cwd=cwd)
        ts.append((time.perf_counter() - t) * 1000)
        if r.returncode != 0:
            raise RuntimeError("exit %d: %s" % (r.returncode, r.stderr.strip()[:80]))
        out = r.stdout
    return statistics.median(ts), min(ts), out

def fmt(ms):
    return "%.0f" % ms if ms >= 100 else "%.1f" % ms

def main():
    os.makedirs(OUT, exist_ok=True)
    benches = sorted(n for n in os.listdir(HERE)
                     if os.path.isfile(os.path.join(HERE, n, "main.c")) and n != "hello")
    if names:
        benches = [b for b in benches if b in names]
    langs = [l for l in LANGS if not (NOPY and l == "python")]
    res, builds, sizes = {}, {}, {}
    for b in benches:
        expected = None
        for lang in langs:
            try:
                cmd, bt, exe = build(b, lang)
                builds[(b, lang)] = bt
                if exe:
                    sizes[(b, lang)] = os.path.getsize(exe)
                runs = PYRUNS if lang == "python" else RUNS
                med, mn, out = timeit(cmd, runs, cwd=os.path.join(HERE, b))
                if expected is None and lang == "c":
                    expected = out
                if expected is not None and out != expected:
                    raise RuntimeError("wrong output %r (C: %r)" % (out.strip(), expected.strip()))
                res[(b, lang)] = (med, mn)
            except RuntimeError as e:
                res[(b, lang)] = str(e)
            print("%-11s %-8s %s" % (b, lang, res[(b, lang)]), flush=True)
    startup = startup_table(langs)
    write_results(benches, langs, res, builds, sizes, startup)

def startup_table(langs):
    rows = []
    d = os.path.join(HERE, "hello")
    for lang in langs:
        try:
            cmd, _, _ = build("hello", lang)
            med, mn, _ = timeit(cmd, 20, cwd=d)
            rows.append(("hello, %s binary" % lang if lang != "python" else "python3 main.py", med, mn))
        except RuntimeError as e:
            rows.append(("hello, %s binary" % lang, str(e), None))
    go_cache_warm = timeit(["go", "run", "main.go"], 1, cwd=d)
    med, mn, _ = timeit(["go", "run", "main.go"], 10, cwd=d)
    rows.append(("go run main.go (cached)", med, mn))
    # edited source each run: Go rebuilds and relinks main
    ts = []
    for i in range(5):
        p = os.path.join(OUT, "hello", "edit%d.go" % i)
        with open(os.path.join(d, "main.go")) as f:
            src = f.read()
        with open(p, "w") as f:
            f.write(src + "\n// edit %d %f\n" % (i, time.time()))
        t = time.perf_counter()
        subprocess.run(["go", "run", p], capture_output=True)
        ts.append((time.perf_counter() - t) * 1000)
    rows.append(("go run (source edited each run)", statistics.median(ts), min(ts)))
    if os.access(TAZ, os.X_OK):
        cache = os.path.join(OUT, "tazcache")
        env = dict(ENV, TAZ_CACHE_DIR=cache, XDG_CACHE_HOME=cache)
        shutil.rmtree(cache, ignore_errors=True)
        ts = []
        for i in range(5):
            shutil.rmtree(cache, ignore_errors=True)
            t = time.perf_counter()
            r = subprocess.run([TAZ, "run", "main.tz"], capture_output=True, cwd=d, env=env)
            ts.append((time.perf_counter() - t) * 1000)
        if r.returncode == 0:
            rows.append(("taz run cold (empty cache, cc fallback, no tcc)", statistics.median(ts), min(ts)))
            ts = []
            for i in range(20):
                t = time.perf_counter()
                subprocess.run([TAZ, "run", "main.tz"], capture_output=True, cwd=d, env=env)
                ts.append((time.perf_counter() - t) * 1000)
            rows.append(("taz run cached", statistics.median(ts), min(ts)))
        else:
            rows.append(("taz run", "n/a (taz run failed)", None))
    else:
        rows.append(("taz run cold / cached", "n/a (no taz binary)", None))
    return rows

def machine():
    def q(cmd):
        try:
            return subprocess.run(cmd, capture_output=True, text=True).stdout.strip().splitlines()[0]
        except Exception:
            return "?"
    cpu = q(["sysctl", "-n", "machdep.cpu.brand_string"]) if sys.platform == "darwin" else platform.processor()
    return [
        "- Date: %s" % datetime.date.today().isoformat(),
        "- Machine: %s, %s %s, %s" % (cpu, platform.system(), platform.release(), platform.machine()),
        "- C: `%s` (`-std=c99 -O2`)" % q([CC, "--version"]),
        "- Go: `%s`" % q(["go", "version"]),
        "- Rust: `%s` (`-C opt-level=3`; rust-ck adds `-C overflow-checks=on`)" % q(["rustc", "--version"]),
        "- Python: `%s`" % q([sys.executable, "--version"]),
        "- Runs: %d per compiled program, %d for Python (%s mode); times are wall clock incl. process start" %
        (RUNS, PYRUNS, "quick" if QUICK else "full"),
    ]

def write_results(benches, langs, res, builds, sizes, startup):
    L = ["# Taz benchmark results", "", "Generated by `bench/run.sh`. Do not edit by hand.", ""]
    L += machine() + ["", "## Runtime (median ms, min in parentheses)", ""]
    L.append("| benchmark | " + " | ".join(langs) + " | Taz/Go | Taz/C |")
    L.append("|---" * (len(langs) + 3) + "|")
    for b in benches:
        cells = []
        for l in langs:
            v = res.get((b, l))
            cells.append("%s (%s)" % (fmt(v[0]), fmt(v[1])) if isinstance(v, tuple) else "n/a (%s)" % v)
        t, g, c = res.get((b, "taz")), res.get((b, "go")), res.get((b, "c"))
        rg = "%.2fx" % (t[0] / g[0]) if isinstance(t, tuple) and isinstance(g, tuple) else "n/a"
        rc = "%.2fx" % (t[0] / c[0]) if isinstance(t, tuple) and isinstance(c, tuple) else "n/a"
        L.append("| %s | %s | %s | %s |" % (b, " | ".join(cells), rg, rc))
    L += ["", "Go/C ratio for reference:", ""]
    for b in benches:
        g, c = res.get((b, "go")), res.get((b, "c"))
        if isinstance(g, tuple) and isinstance(c, tuple):
            L.append("- %s: Go %.2fx C" % (b, g[0] / c[0]))
    L += ["", "## Startup / dev loop (hello world, ms)", "", "| what | median | min |", "|---|---|---|"]
    for name, med, mn in startup:
        if isinstance(med, str):
            L.append("| %s | %s | |" % (name, med))
        else:
            L.append("| %s | %s | %s |" % (name, fmt(med), fmt(mn)))
    L += ["", "## Build time (s, one build) and binary size (KiB, unstripped)", "",
          "| benchmark | " + " | ".join(l for l in langs if l != "python") + " |",
          "|---" * len([l for l in langs if l != "python"]) + "|---|"]
    for b in benches:
        cells = []
        for l in langs:
            if l == "python":
                continue
            if (b, l) in builds:
                cells.append("%.2f s / %d KiB" % (builds[(b, l)], sizes[(b, l)] // 1024))
            else:
                cells.append("n/a")
        L.append("| %s | %s |" % (b, " | ".join(cells)))
    L += ["", "Go build times are with a warm Go build cache (std already compiled)."]
    # The hand-written analysis section (from "## Analysis" on) is kept across reruns.
    path = os.path.join(HERE, "RESULTS.md")
    if os.path.exists(path):
        with open(path) as f:
            old = f.read()
        i = old.find("\n## Analysis")
        if i >= 0:
            L += [old[i:].rstrip()]
    with open(path, "w") as f:
        f.write("\n".join(L) + "\n")
    print("wrote bench/RESULTS.md")

if __name__ == "__main__":
    main()
