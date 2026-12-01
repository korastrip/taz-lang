# Status

## compiler
- done: lexer (newline rules, nested comments, bidi/UTF-8 rejection, interpolation tokens, shebang), parser with error recovery, resolver + type checker (inference, let, T?/T!/try, structs, enums, match + exhaustiveness, methods, lists, maps, modules/pub/circular imports, generics, @impc blocks), runtime/tz_runtime.h rewritten (macro-based list/map/opt/res instantiations, all old names kept), Makefile (`make BUILD=build/compiler`, test/quality/fuzz/clean, CFLAGS_EXTRA/LDFLAGS_EXTRA).
- works: `TAZ_HOME=$PWD build/compiler/taz check file.tz` (reference.tz and most tests/run pass check).
- NOT done: runtime/tz_runtime.c (missing!), codegen (src/codegen.c), run/build/emit/test/bind, cache, embedding, taz.toml, grammar/*.peg. `taz run` does not work yet.
- next: tz_runtime.c, codegen, driver run/emit, grammar files.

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
- next: align with grammar/lexical.peg + syntax.peg once they exist; re-run parse-repo.sh as new .tz files land

## cli
- done (unchecked, no compiler yet): lib/tz/cli.tz (flags str/int/float/bool/list, short aliases, 1 or 2 dashes, `=` or next-arg values, --no-x, bool clusters, required, positionals arg/optarg/rest, nested subcommands with global parent flags, generated help/usage/--version, errors with edit-distance suggestions, parse/run/runwith/fail), API doc docs/cli.md
- not done: tests/run/std_cli* goldens, examples/cli_todo.tz (stopped early on coordinator request)
- next: `taz check lib/tz/cli.tz` once the checker lands, then goldens (all flag spellings, subcommands, errors, help) and the todo example

## bench
- done: bench/{fib,loops,mandelbrot,nbody,strings,lists,maps,structs,hello}/main.{tz,go,c,rs,py}, all non-Taz outputs match; runner `bench/run.sh [--quick] [--no-python] [name…]` (TAZ=…) → bench/RESULTS.md (runtime, startup/dev loop, build time, binary size; Taz n/a when it can't build)
- done: first RESULTS.md with C/Go/Rust/rust-ck/Python baselines (Taz n/a: no compiler build yet)
- next: once `make BUILD=build/bench` produces taz, rerun, inspect `bench/.build/<name>/emit/`, file perf bugs
