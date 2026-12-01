# Status

## compiler
- done: lexer, parser (depth cap), checker, runtime/tz_runtime.c, src/codegen.c, driver (check/emit/run cached/build/test/bind), taz.toml, taz bind, @impc/unsafe/ptr, embedded runtime + stdlib (TAZ_HOME overrides), grammar/*.peg, build.bat (untested: no Windows here), README.
- tests: 177 golden (0 pending), tests/bind + tests/project, quality.sh 128/128 (clang strict -O0/-O2, ASan+UBSan, determinism), fuzz 4000 inputs clean, 0 leaks (macOS `leaks --atExit`) on every test program.
- perf (bench/RESULTS.md): within 0-25% of Rust with overflow checks except lists (1.44x, see coord/BUGS.md).
- not done: libtcc in-memory backend (tcc CLI is used when installed; no tcc on this Mac), Windows/CI runs, language server.

## stdlib
- done: runtime/platform.h + platform_posix.c + platform_win32.c (all OS calls; win32 written but not compiled: no Windows toolchain here), runtime/tz_{io,fs,string,math,os,time,json,sqlite,chaos}.{h,c}
- done: C unit tests `sh tests/runtime/run.sh` (strict flags + ASan/UBSan, stub runtime with leak counter, TZ_CHAOS=0 compile check): 8295 checks pass, 0 leaks. `run.sh real` links runtime/tz_runtime.c once it exists.
- done (not yet checked by the compiler): lib/tz/*.tz (all parse with tree-sitter-taz), goldens tests/run/std_{io,string,math,fs,os,time,json,sqlite,chaos}.* marked `// pending:`; reference docs/stdlib.md
- waiting on compiler: stdlib requests in coord/REQUESTS.md (keyword `in` as member name, builtin names as member names, extern ABI, driver linking of tz_<mod>.c + platform files + -lm/-lsqlite3)
- next: `TAZ_HOME=$PWD build/stdlib/taz check` each module, fix, then drop the pending markers

## tests
- done: scripts/run_tests.sh (golden runner, format in tests/README.md, pending->SKIP, --bless), scripts/quality.sh (strict gcc/clang/cl, ASan+UBSan, valgrind, static checks on emitted C, determinism, dead_* check), fuzz/tzfuzz.c + scripts/fuzz.sh (token soup, mutations, deep nesting, crash replay), scripts/bench_run.sh + tests/bench/ (bench200.tz, timeit.c), .github/workflows/ci.yml
- tests written: 123 run tests (21 marked pending), 48 error tests (4 pending). NOT YET RUN against the real compiler: no Makefile/driver existed when I stopped. Runner, quality checks and fuzzer were validated with fake taz binaries only.
- error .err wording is my guess (layout matches src/diag.c); expect to review then `--bless` once the compiler runs
- waiting on compiler: Makefile (test/quality targets, CC, CFLAGS_EXTRA), build.bat, TAZ_CACHE_DIR, emit copying the runtime, nesting-depth cap; see coord/REQUESTS.md

## editor
- done: tree-sitter-taz/ (grammar.js + external scanner for newlines/nested comments/string content; 37 corpus tests pass; every .tz in examples/ lib/ tests/ parses clean via `tree-sitter-taz/script/parse-repo.sh`)
- done: editors/zed/ (extension.toml, config, highlights/brackets/indents/outline/textobjects/injections/runnables, tasks.json, README). Queries validated with `tree-sitter query`.
- lead: to try it in Zed, commit tree-sitter-taz/, run `editors/zed/update-grammar-rev.sh`, then `zed: install dev extension` -> editors/zed (see editors/zed/README.md)
- done (compiler, 2026-12-01): aligned with grammar/syntax.peg (Go-style precedence, @impc blocks); corpus 37/37, every repo .tz parses. To do: commit, then editors/zed/update-grammar-rev.sh.

## cli
- done: lib/tz/cli.tz compiles and runs; goldens tests/run/std_cli_{flags,sub,run,greet}; examples/cli_todo.tz.

## bench
- done: bench/{fib,loops,mandelbrot,nbody,strings,lists,maps,structs,hello}/main.{tz,go,c,rs,py}, all non-Taz outputs match; runner `bench/run.sh [--quick] [--no-python] [name…]` (TAZ=…) → bench/RESULTS.md (runtime, startup/dev loop, build time, binary size; Taz n/a when it can't build)
- done: first RESULTS.md with C/Go/Rust/rust-ck/Python baselines (Taz n/a: no compiler build yet)
- next: once `make BUILD=build/bench` produces taz, rerun, inspect `bench/.build/<name>/emit/`, file perf bugs
