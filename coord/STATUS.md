# Status

## compiler
- not started

## stdlib
- done: runtime/platform.h + platform_posix.c + platform_win32.c (all OS calls), runtime/tz_{io,fs,string,math,os,time,json,sqlite,chaos}.{h,c}
- done: C unit tests `sh tests/runtime/run.sh` (strict flags + ASan/UBSan, stub runtime with leak counter): 8280 checks pass, 0 leaks
- done (unchecked, waiting for the checker): lib/tz/{io,fs,string,math,os,time,json,sqlite,chaos}.tz, reference in docs/stdlib.md
- waiting on compiler: see stdlib requests in coord/REQUESTS.md (keyword `in` as member name, builtin names as member names, extern ABI, driver linking)
- next: `taz check` each module as soon as the checker lands, then tests/run/std_*.tz goldens

## tests
- done: scripts/run_tests.sh (golden runner, format in tests/README.md, pending→SKIP, --bless), scripts/quality.sh (strict gcc/clang/cl, ASan+UBSan, valgrind, static checks on emitted C, determinism, dead code), fuzz/tzfuzz.c + scripts/fuzz.sh (soup + mutations, crash replay), scripts/bench_run.sh + tests/bench/, .github/workflows/ci.yml
- done: 113 run tests + 50 error tests written (not yet run: no compiler build yet)
- waiting on compiler: Makefile (test/quality targets, CFLAGS_EXTRA), build.bat, TAZ_CACHE_DIR, see coord/REQUESTS.md

## editor
- done: tree-sitter-taz/ (grammar.js + external scanner for newlines/nested comments/string content; 37 corpus tests pass; every .tz in examples/ lib/ tests/ parses clean via `tree-sitter-taz/script/parse-repo.sh`)
- done: editors/zed/ (extension.toml, config, highlights/brackets/indents/outline/textobjects/injections/runnables, tasks.json, README). Queries validated with `tree-sitter query`.
- lead: to try it in Zed, commit tree-sitter-taz/, run `editors/zed/update-grammar-rev.sh`, then `zed: install dev extension` -> editors/zed (see editors/zed/README.md)
- next: align with grammar/lexical.peg + syntax.peg once they exist; re-run parse-repo.sh as new .tz files land

## cli
- not started

## bench
- not started
