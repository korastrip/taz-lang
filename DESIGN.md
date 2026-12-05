# Taz — Design decisions

This file records every design decision. Sections 1–4 are the **shared contract**
between the people (and agents) working on the repo; change them only on purpose,
and note the change in the changelog at the bottom.

Priorities, in order: correctness, simplicity, speed.

## 1. Repository layout and ownership

| Path | Content | Owner |
|---|---|---|
| `grammar/` | `taz.peg`, `lexical.peg`, `syntax.peg` (source of truth) | compiler |
| `src/` | the `taz` compiler/driver, C99, libc only | compiler |
| `runtime/tz_runtime.h`, `runtime/tz_runtime.c` | core runtime: panic, checked arithmetic, str, builtin lists/opts/results, refcounting | compiler |
| `runtime/tz_<mod>.h/.c`, `runtime/platform_*.c` | C side of standard modules, OS isolation | stdlib |
| `lib/tz/*.tz` | standard modules written in Taz (except cli) | stdlib |
| `lib/tz/cli.tz`, `runtime/tz_cli.*` (if ever needed), `tests/run/std_cli*`, `docs/cli.md` | `tz/cli` argument-parsing module | cli |
| `bench/` | performance benchmarks vs C, Go, Rust, Python | bench |
| `tests/`, `fuzz/`, `scripts/`, `.github/` | golden tests, quality checks, fuzzer, CI | tests |
| `tree-sitter-taz/`, `editors/zed/` | tree-sitter grammar, Zed extension | editor |
| `README.md`, `DESIGN.md`, `coord/` | docs, coordination | everyone (append, don't rewrite others' parts) |
| `tests/bind/`, `tests/project/` | `taz bind` and `taz.toml` checks (`tests/bind/run.sh`, part of `make test`) | compiler |

Coordination files:
- `coord/BUGS.md`: bugs found (mostly by tests). Format: `- [ ] (owner) file/test: description`. Fixers flip to `[x]`.
- `coord/REQUESTS.md`: feature/ABI requests between owners, same format.
- `coord/STATUS.md`: each owner keeps one short section up to date: done / in progress / next.

Builds: `make` builds `build/taz`. Every owner builds into their own directory to avoid
clobbering others mid-build: `make BUILD=build/<owner>` (compiler, tests, stdlib, editor).
Agents do not commit; the lead commits at checkpoints.

## 2. Syntax decisions (beyond the spec)

- Keywords: `fn let if else while for in break continue return match struct enum pub extern type unsafe try true false none self`.
- Builtin names (not keywords): `int float bool str void ptr len ok err print`… (see 4.6).
- Return type annotation is optional: `fn f(x: int) -> int { … }`. Required for `extern fn` and for recursive functions whose type cannot be inferred.
- `match` takes a parenthesized subject, like `if`/`while`/`for`: `match (x) { … }`. Arms are `pattern => expr` or `pattern => { block }`, one per line. `_` is the wildcard.
- Patterns: literals, ranges (`1...9`, `0..<10`), `_`, bindings, enum variants `Shape.circle(r)` (or `.circle(r)` when the subject type is known), `ok(v)`, `err(e)`, `none`.
- Struct declaration: fields one per line `name: Type`. Literal: `Point{x: 1.0, y: 2.0}`.
- Enum declaration: variants one per line, `name` or `name(field: Type, …)`. Construction: `Shape.circle(1.0)`.
- Methods: `fn Point.norm(self) { … }`, called `p.norm()`.
- Generics use square brackets: `fn first[T](l: [T]) -> T? { … }`, `struct Box[T] { v: T }`, type `Box[int]`. Type arguments are inferred at call sites.
- Types: `int float bool str void`, `[T]`, `{K: V}`, `T?`, `T!`, `ptr[T]`, user types, `range`.
- Operators: `+ - * / %`, wrapping `+% -% *%`, `== != < <= > >=`, `&& || !`, `& | ^ << >> ~` (int only, shift count checked), `= += -= *= /= %=`, `...` `..<`, `.` `?` (postfix in types).
- `extern fn`/`extern type` declare things implemented in C (stdlib and bindings); bodyless.
- Integer literals: decimal, `0x`, `0b`, `_` separators. Float literals need a digit on both sides of `.` (`1.0`, not `1.`), optional exponent.
- String escapes: `\n \t \r \\ \" \{ \} \0 \u{XXXX}`.

## 3. Semantics decisions

- `len(s)` on `str` is the **byte** length (O(1)). `s[i]` is bounds-checked and returns the i-th **byte** as `int`. Unicode iteration lives in `tz/string` (`string.chars(s)` → `[str]`, `string.count(s)`).
- Lists and maps are reference types (shared, mutable, refcounted). `str` is an immutable refcounted value.
- `T?`: `none` literal; a plain `T` value converts implicitly to `T?` (the only implicit conversion).
- `T!`: the error payload is a `str` message. `err("msg")` builds an error; a plain `T` returned from a `T!` function is wrapped as success. `try e` unwraps or returns the error from the enclosing function (which must itself return some `U!`). `match (r) { ok(v) => … err(e) => … }`.
- `fn main()` may return nothing, `int` (exit code) or `void!` (on error: prints `error: <msg>` to stderr, exit 1).
- Panics (overflow, bounds, division by zero, failed float→int, unwrap of none): print `file:line: panic: <message>` to stderr, flush stdout first, then `_Exit(101)`.
- `int(x: float)` panics on NaN or out of range (this conversion is UB in C otherwise).
- Float division by zero follows IEEE 754 (no panic); int division/modulo by zero panics; `INT64_MIN / -1` panics.

## 4. C ABI contract (compiler ⇄ runtime ⇄ stdlib)

### 4.1 Type mangling
Mangled name `M(T)`: `int`→`int`, `float`→`float`, `bool`→`bool`, `str`→`str`, `void`→`void`,
`[T]`→`list_M(T)`, `{K: V}`→`map_M(K)_M(V)`, `T?`→`opt_M(T)`, `T!`→`res_M(T)`,
user type `Foo` of module `m`→`m_Foo` (`main_Foo` for the entry module), `range`→`range`.
C type of a Taz type: `int64_t`, `double`, `bool`, `tz_str`, `tz_list_M`, `tz_map_M`, `tz_opt_M`, `tz_res_M`, `tz_m_Foo`, `tz_range`.

### 4.2 Layouts
```c
typedef struct { const char *ptr; int64_t len; struct tz_strobj *obj; } tz_str; /* obj NULL = static literal; ptr[len] == '\0' always */
typedef struct tz_list_X_obj { int64_t rc; int64_t len; int64_t cap; X *data; } *tz_list_X; /* never NULL */
typedef struct { bool has; X value; } tz_opt_X;
typedef struct { bool ok; X value; tz_str err; } tz_res_X;   /* tz_res_void has no value */
typedef struct { int64_t start; int64_t end; bool inclusive; } tz_range;
```
Each generic instantiation is wrapped in `#ifndef TZ_DEF_<M> / #define TZ_DEF_<M> … #endif` so the runtime and
generated code may both define it safely. The runtime header predefines: `list_str list_int list_float list_bool
opt_int opt_float opt_bool opt_str res_void res_int res_float res_bool res_str res_list_str`.

### 4.3 Ownership
- Arguments are **borrowed**: the callee retains anything it stores.
- Return values are **owned** (+1): the caller releases.
- `tz_<X>_retain(x)` / `tz_<X>_release(x)` exist for every refcounted C type (`str`, lists, maps, opts/results containing refcounted values, user structs/enums with refcounted fields, extern types).

### 4.4 Modules and symbols
- Module `tz/io` has module name `io`. Exported symbol for `pub fn print` is `tz_io_print`; method `Db.query` of module `sqlite` is `tz_sqlite_Db_query`. Non-`pub` functions are `static`, named as in Taz (entry-module functions keep their plain names, e.g. `static int64_t carre(int64_t x)`).
- `extern fn` / `extern type` in module `m` are implemented in `runtime/tz_m.c` and **declared in `runtime/tz_m.h`**. The compiler does not emit prototypes for externs; the generated C of any module that uses `m` does `#include "tz_m.h"`.
- `extern type Db` in module `m` ⇒ the runtime header provides `typedef struct tz_m_Db_obj *tz_m_Db;` plus `tz_m_Db_retain` / `tz_m_Db_release`.
- Generic functions cannot be `extern`; write them in Taz.
- Entry point: the compiler emits `int main(int argc, char **argv)` that calls `tz_rt_init(argc, argv)`, the Taz main, then `tz_rt_exit()` and returns the exit code.

### 4.5 Runtime source discovery
`runtime/*` and `lib/tz/*.tz` are embedded into the `taz` binary at build time (generated `src/embedded.c`).
`TAZ_HOME=<repo>` overrides the embedded copy (dev mode: reads `$TAZ_HOME/runtime` and `$TAZ_HOME/lib`).
The cache key includes a hash of the runtime and stdlib sources, not just the version string.

### 4.6 Chaos
The driver passes `-DTZ_CHAOS=1` for `taz run` and `taz test`, `-DTZ_CHAOS=0` for `taz build` unless `--chaos`.
With `TZ_CHAOS=0`, `tz_chaos_fail` and `tz_chaos_delay` compile to nothing (`static` inline no-ops in `tz_chaos.h`).

## 5. Decisions log
(Each owner appends dated entries: `- 2026-12-01 (owner): decision — reason`.)

- 2026-12-01 (lead): `match` subject parenthesized — avoids ambiguity with struct literals `Name{…}`, consistent with `if`/`while`/`for`.
- 2026-12-01 (lead): generics use `[T]` — no `<` ambiguity with comparisons.
- 2026-12-01 (lead): error payload of `T!` is `str` — simplest useful choice for v1.
- 2026-12-01 (lead): panics exit with `_Exit(101)` after flushing stdout — avoids false leak reports under LeakSanitizer and keeps stdout intact for golden tests.
- 2026-12-01 (lead): no TinyCC or Valgrind on the lead's macOS machine; the tcc backend is implemented and tested in Linux CI, sanitizers (ASan/UBSan) are the local leak/UB check, Valgrind runs in Linux CI.
- 2026-12-01 (editor): tree-sitter newlines come from an external scanner that emits a terminator only where the parser accepts one, so continuation after an operator/comma or inside `(`/`[` falls out of the grammar. `}` newline `else` is accepted (the editor grammar is lenient; the compiler decides).
- 2026-12-01 (editor): in struct and map literals the editor grammar treats newlines as whitespace and requires commas between entries (spec: newline continues while a `{` is open); struct/enum declarations and match arms are newline- or comma-separated.
- 2026-12-01 (editor): Zed grammar is referenced as `repository = file://<repo>`, `rev = <commit>`, `path = "tree-sitter-taz"`; Zed only sees committed grammar sources, `editors/zed/update-grammar-rev.sh` updates the rev.
- 2026-12-01 (tests): `taz` exit codes — `taz check` (and the compile step of run/build/emit) exits 0 when clean, 1 when it reported diagnostics, 2 on usage errors; any other code or a signal is a crash. The fuzzer and tests/errors enforce it. A program run by `taz run` keeps its own exit code (101 = panic, 1 = `main() -> void!` error).
- 2026-12-01 (tests): golden tests run from inside their directory with the bare file name (`cd tests/run && taz run NAME.tz`), so diagnostics and panics read `NAME.tz:L:C` / `NAME.tz:L` — no absolute paths in expected files. Format documented in tests/README.md; `NAME.args` holds one argument per line.
- 2026-12-01 (tests): diagnostic layout used by tests/errors (reading of SPEC 4): `path:line:col: error: msg`, then 4 spaces + the source line verbatim, then 4 spaces + caret line (`^` at the 1-based byte column, `~` over the rest of the span), then optional `hint: …`; several diagnostics back to back, no summary line, all on stderr. This is what makes the SPEC example's `12:9` consistent with its indented display.
- 2026-12-01 (tests): pending tests — a first-line `// pending: reason` comment marks a test for a detail the spec leaves open; the runner reports it SKIP while failing and PASS (with a reminder) once it passes.
- 2026-12-01 (tests): unreachable-function check — functions named `dead_*` in tests/run programs must not appear in emitted C. "Plain int" check is a grep on generated (non-runtime) files with strings/comments stripped; `int main(int argc, char **argv)` is the only allowed use. Generated container helpers named `tz_list_*/tz_map_*/tz_opt_*/tz_res_*` are exempt from the `/* file.tz:N */` comment rule.
- 2026-12-01 (tests): sanitizer and fuzz builds of the compiler use `make BUILD=build/fuzz CFLAGS_EXTRA="-fsanitize=address,undefined -fno-sanitize-recover=all -g -O1"`; the fuzzer runs with `ASAN_OPTIONS=abort_on_error=1:detect_leaks=0` (leaks inside the short-lived compiler are not fuzz failures; leaks in compiled programs are caught by quality.sh).
- 2026-12-01 (tests): CI — Linux x86-64/ARM64 (gcc, clang, tcc, valgrind), macOS ARM64 (`macos-15`) and x86-64 (`macos-15-intel`), Windows x64/ARM64 with MSVC (`build.bat`, tests and `/W4 /WX` quality run under Git Bash). Timing check (scripts/bench_run.sh) reports only; `--strict` makes it fail.
- 2026-12-01 (stdlib): extern fns only take/return types predefined by tz_runtime.h plus the module's own extern types; a C call that must produce a composite (os.run, sqlite.open/prepare) returns an extern handle in an error state that the Taz side turns into `T!` — no stdlib header ever claims a `TZ_DEF_*` guard the compiler also emits.
- 2026-12-01 (stdlib): platform layer = `runtime/platform.h` + `platform_posix.c` + `platform_win32.c`; both .c files are always compiled and each is empty (one typedef) on the other OS. Error reasons are normalized strings (`no such file or directory`, …) so golden tests match on every OS; messages are `"<op> <subject>: <reason>"`.
- 2026-12-01 (stdlib): Windows: paths/env/args go through the W APIs with UTF-8⇄UTF-16 conversion; `os.args()` re-parses `GetCommandLineW()` (CommandLineToArgvW rules, no shell32 dependency); console output uses `WriteConsoleW` instead of changing the console code page (that would outlive the process); entropy from `rand_s` (no bcrypt/advapi link flag).
- 2026-12-01 (stdlib): C is used only for OS access, `<math.h>`, SQLite, the PRNG (needs uint64 arithmetic), and a few string primitives where C is needed for speed or tables: byte search (`findat`, `findlastraw`), `fromcode` (UTF-8 encoding), `join` (one allocation, makes split/replace/repeat O(n)), Unicode case tables (`upper`/`lower`), `parsefloat` (correct rounding needs strtod). Everything else (split, trim, UTF-8 iteration, parseint, path helpers, dates, JSON parse/dump) is Taz.
- 2026-12-01 (stdlib): `os.args()` excludes the program name; `os.exit` flushes and calls `_Exit` (same reason as panics); `os.run` gives the child the null device as stdin and reports a signal death as 128 + signo; a non-zero exit is not an error (it is in `Output.code`).
- 2026-12-01 (stdlib): `io.input(prompt) -> str?` (none at end of input, suits read loops); `io.readline() -> str!` for callers that want the error. Writing to stdout is not fallible in the API (like print in most languages).
- 2026-12-01 (stdlib): `fs.base`/`fs.dir` follow the POSIX basename/dirname utilities (`dir("a/b/")` = `a`), `fs.ext` follows Python (`.bashrc` has no extension); `fs.list` is sorted for deterministic output.
- 2026-12-01 (stdlib): `string.upper/lower` do simple, length-preserving case mapping for Latin, Greek, Cyrillic, Armenian (full Unicode tables are out of scope for v1); whitespace for trim/words is ASCII.
- 2026-12-01 (stdlib): JSON objects are `obj(keys: [str], vals: [Json])` (ordered, deterministic output) rather than a hash map; numbers that fit in int parse as `Json.int` so 64-bit ids round-trip; `dump` formats floats JavaScript-style (shortest round-trip digits, exponent only for e >= 21 or e <= -7).
- 2026-12-01 (stdlib): `chaos.fail(p)` returns `void!` (use `try chaos.fail(0.1)`); with `TZ_CHAOS=0` it is a `static inline` that returns ok and `delay` an empty inline. `chaos.shuffle` shuffles in place; `chaos.int` uses rejection sampling (unbiased).
- 2026-12-01 (stdlib): sqlite rows are materialized (`[Row]`, each row shares its column-name list) so a query never leaves a live statement behind; a `Stmt` keeps its `Db` alive. Missing column names panic, NULL reads as `""`/0.
- 2026-12-01 (stdlib): C unit tests in tests/runtime/ link against a private stub of the core runtime that counts live allocations (macOS has no LeakSanitizer); `sh tests/runtime/run.sh` builds with the strict flags + ASan/UBSan.
- 2026-12-01 (cli): tz/cli flag syntax — long names accept one or two dashes, shorts one dash only; value after `=` or as the next argument (always taken, even if it starts with `-`, Go-style, so negatives work); bool flags never take the next argument, accept `=true/false/1/0` and `--no-x`; quotes are never stripped (the shell does it). Short clustering only for bool shorts, the last letter may take the next argument; no attached short values (`-n5`), so typos like `-titel` stay "unknown flag" with a suggestion. A long name wins over a cluster.
- 2026-12-01 (cli): tz/cli structure — an `App` holds only lists/maps so methods on copies mutate the same command; definition mistakes panic; `parse(args) -> Matches!` is pure (help/version returned in `m.help`), `run()` prints and exits 0/2. A command with subcommands has no positionals; parent flags are global (accepted after the subcommand, stored in the parent's matches). Help, -h and --version are reserved names.

- 2026-12-01 (compiler): struct values are copied (value semantics); methods get a copy of self; lists/maps are shared. `m[k]` returns `V?`; `for (k in m)` iterates keys in insertion order, `for (k, v in m)` / `for (i, x in l)` also allowed.
- 2026-12-01 (compiler): a binding pattern on an optional subject binds the present value (`none => … / v => …`); `some(p)` also accepted. Every match must be exhaustive (`_ =>` for open types).
- 2026-12-01 (compiler): option/result constructors `tz_opt_M_some/none`, `tz_res_M_ok/err` take ownership of their argument (exception to "arguments are borrowed"). Runtime instantiations use guarded TZ_FWD_/TZ_DEF_/TZ_PROTO_/TZ_IMPL_ sections and the TZ_LIST_*/TZ_MAP_*/TZ_OPT_*/TZ_RES_* macros of tz_runtime.h.
- 2026-12-01 (compiler): builtins: len str int float ok err print assert panic; methods: list push/pop/insert/remove/clear/slice/contains, map get/has/remove/keys/values/clear, str slice, opt/res unwrap/or/is_*; params and loop/pattern variables are immutable; names cannot be redeclared in inner scopes.
- 2026-12-01 (compiler): raw C declarations go in an `@impc "h.h" { fn …; type …; let NAME: T }` block, with C scalar types c_int, c_uint, c_long, c_size, c_double… allowed only there.
- 2026-12-01 (bench): benchmarks print integer checksums only (floats via `int(x * 1e9)`); every program uses the same LCG and mod-1e9+7 hashes kept non-negative so Python's floor `%` matches C. Mandelbrot puts each product in its own statement (and `float64()` in Go) so no language fuses an FMA, which would change the checksum.
- 2026-12-01 (bench): maps use `m.has(k)` then `m[k]` (returns V, as lib/tz/json.tz does), and the other languages do the same three operations. Python is run 1-3 times only. Rust is measured twice: `-C opt-level=3`, and with `overflow-checks=on` as the reference cost of checked arithmetic.
- 2026-12-01 (compiler): generated files are `<module>.tz.c` / `<module>.tz.h` (a module named `string`, `math` or `time` must not shadow the C header of the same name). Container instantiations and struct/enum helpers are `static inline` and live in the generated headers behind TZ_PROTO_/TZ_IMPL_ guards (clang warns about unused static inline functions defined in a .c file, not in a header).
- 2026-12-01 (compiler): `m[k]` stays `V?` (tests and tz/cli rely on it); lib/tz/json.tz and bench/maps use `m[k].unwrap()`. `pub let` accepts arithmetic on number literals, folded at compile time with overflow checks. A module may define functions named `int`, `float`, `bool` (types keep their builtin meaning).
- 2026-12-01 (compiler): refcount lowering — expressions are borrowed or owned (+1); owned temporaries are released at the end of the statement, block locals at block end, and every live reference on return/break/continue/try. Sinks retain borrowed values. A match subject and the list iterated by `for` are retained for the duration; `for` over a map iterates snapshots of keys()/values(). List elements passed to user functions are retained during the call.
- 2026-12-01 (compiler): operands are evaluated left to right: an operand with side effects is stored in a temporary when a later operand also has side effects (C leaves the order unspecified). Assignments evaluate the right-hand side before the place.
- 2026-12-01 (compiler): float formatting is shortest round-trip, JavaScript-style: always a `.` or an exponent (`3.0`, `0.1`, `1e+21`, `1.5e-7`), `inf`, `-inf`, `nan`. `assert(c, msg)` panics with `assertion failed: msg`; `r.unwrap()` on an error panics with `unwrap of error: msg`. `main() -> int` exits with the code truncated to 0..255.
- 2026-12-01 (compiler): runtime/ and lib/tz/ are embedded in the binary by `src/tools/embed.c` at build time; `TAZ_HOME` replaces them by the files of a source tree. `taz run` caches the binary under a hash of the generated C, the runtime files, the version, the C compiler and the flags; C compiler search order is `TAZ_CC`, tcc, cc, gcc, clang, cl (`taz build` prefers cc/gcc/clang over tcc).
- 2026-12-01 (compiler): grammar/lexical.peg and grammar/syntax.peg are the source of truth (taz.peg = both, `make grammar`). Operator precedence is Go-style: `* / % *% & << >>` bind tighter than `+ - +% -% | ^`, then ranges, comparisons, `&&`, `||`. `}` newline `else` is accepted; `{` after `=>` starts a block; or-patterns and `for (k, v in m)` are part of the language.
- 2026-12-01 (compiler): an unannotated function that uses `try` returns a result (so `fn main() { x = try f() }` is `main() -> void!`); `try` is an error only in a function annotated with a non-result type. The parser caps nesting at 500 levels ("nesting is too deep").
- 2026-12-01 (compiler): C interop — declarations live in `@impc "h.h" { fn f(x: c_int) -> c_size / type T / let NAME: c_int }`; they are public members of the module that declares them. Arguments narrower than int are range-checked (`tz_c_range`, panics), unsigned 64-bit results that do not fit in int panic, `str` is passed as its NUL-terminated `const char *` and a `str` result is copied. Calls that take or return `ptr[T]` need `unsafe { }`. C scalar types are spelled `tz_c_int`... in generated C (typedefs in tz_runtime.h).
- 2026-12-01 (compiler): `taz.toml` next to the entry file: `links`, `includes`, `libdirs`, `cflags` (lists of strings); a key inside `[macos]`, `[linux]`, `[windows]` or `[unix]` replaces the top-level value on that platform. When linking fails and the program uses `@impc`, the error points to taz.toml.
- 2026-12-01 (compiler): `taz bind header.h` is a declaration reader, not a preprocessor: it binds prototypes, opaque struct typedefs, enum constants, scalar typedefs and numeric `#define`s, strips annotation macros (`API_AVAILABLE(...)`, `OF((...))`), and reports each skipped item on stderr (variadic functions, function pointers, globals, struct fields, non-numeric macros). `const char *` maps to `str`, other pointers to `ptr[T]`, `double` to `float`, `int64_t` to `int`.
- 2026-12-01 (compiler): `taz run` caches one object file per C file (key: its text, every header, compiler, flags), so the runtime and stdlib C files are compiled once per machine; editing a script recompiles only its generated modules.
- 2026-12-01 (compiler): performance — checked arithmetic (`tz_add_i64`...), `tz_index`, `tz_str_byte` and every builtin list/map/option/result instantiation are `static inline` in tz_runtime.h (out-of-line calls cost 2-3x on loops/structs). Overflow checks use the sign test on the unsigned result for + and -, and a 32-bit fast path for *. Interpolation hands its buffer to the new string without copying. List indexing is `l->data[tz_index(i, l->len, file, line)]`.
- 2026-12-01 (compiler): TinyCC is used through its command line (first in the compiler search), not libtcc: a cold `taz run` of a 200-line script takes 13 ms with tcc on Linux, and writing the binary keeps it cacheable (0.8 ms cached). Adding libtcc would save a few ms and a link-time dependency is not worth it.
- 2026-12-01 (compiler): on Windows the runtime puts stdout/stderr in binary mode: programs write "\n", never "\r\n", so golden files match byte for byte on every OS (the test scripts no longer strip "\r"). Float classification uses tz_isnan/tz_isfinite/tz_signbit (mingw's math.h macros trip -Wconversion).
- 2026-12-01 (compiler): `tz/color` returns styled strings (ANSI SGR sequences), so colors work in interpolation and with any print. It writes them only to terminals; `NO_COLOR` disables, `FORCE_COLOR`/`CLICOLOR_FORCE` force (no-color.org convention). `io.printc(s, style)` / `io.eprintc` exist because Taz has no optional parameters or overloads. Platform: `tz_pf_ansi_terminal` (isatty + TERM, Windows enables virtual terminal processing).
- 2026-12-01 (tests): `.gitattributes` keeps LF in sources and never converts files under tests/ (golden files are compared byte for byte; Windows checkouts used to get CRLF).
- 2026-12-01 (compiler): `taz lsp` is a Language Server Protocol server limited to diagnostics (full text sync). Each check runs `taz check --diagnostics OUT --text BUFFER PATH` in a child process: the compiler has global state and must not take the server down if it crashes. Positions are converted from bytes to UTF-16 columns; errors in imported modules are shown on line 1 with their location. The Zed extension (`editors/zed/src/taz.rs`) starts `taz lsp` from PATH or `lsp.taz.binary.path`.
- 2026-12-02 (lead): Taz is positioned as a language for command-line tools. Priorities follow from it: CLI features (shell completion, flags from the environment, config files, prompts, tables/progress, Ctrl-C, release builds) and an HTTP client (`tz/http`) come first; an HTTP server is out of scope for now (server sockets, concurrency and handlers as values are a lot of language and runtime work for a use case outside the niche).
- 2026-12-02 (compiler): `taz run` tries tcc first only on x86 (32 and 64 bit). tcc 0.9.27's ARM64 backend miscompiles a `bool` argument passed after a struct passed by value (`f(big, i == 0)` received true for every i; minimal C reproduction, x86-64 tcc is correct). On ARM64 the search starts at cc; `TAZ_CC=tcc` still forces it.
- 2026-12-02 (compiler): a `while`/`for` loop that calls no user or C function, uses no `push`/`pop`/`insert`/`remove`/`clear` and never reassigns a list variable keeps that list's `len` and `data` in C locals for the whole loop; reads and stores of non-refcounted elements go through them (`_d[tz_index(i, _n, ...)]`). Only locals declared before the loop qualify. Without it, a store into an `[int]` could alias `len` and the C compiler reloaded it at every bounds check. `tz_panic` is declared `noreturn, cold` and the checks are marked unlikely (`TZ_UNLIKELY`); bench/lists went from 1.5x to about 1.05x rust-ck.
- 2026-12-05 (compiler): `io.printf`, `io.eprintf` and `string.format` take a variable number of arguments, which ordinary Taz functions cannot: the checker recognises these three calls, requires a literal format, matches each `%` specifier with an argument (`%d %x %X %o` int, `%f %e %g` float, `%s %v` anything `str()` accepts, `%%`; flags `-0+ `, width, precision) and rewrites the call into an interpolation; a specifier with flags, width or precision becomes a call to `tz_fmt_int`/`tz_fmt_float`/`tz_fmt_str`. The `pub fn printf(format: str)` declarations in lib/tz exist for documentation and completion only.
- 2026-12-05 (compiler): an enum whose variants have no fields can be iterated (`for (c in Color)`, rewritten into the list literal of its variants) and converted to text (`str(c)`, `"{c}"`, `print(c)`, `%s`): the variant name, through a `switch` on the tag. Enums with payloads are refused with a hint.
- 2026-12-05 (tooling): a project is a folder with a `main.tz`; `taz run`, `taz build` and `taz check` use it when no file is named (`taz run a b` passes a and b to it), and `taz build` names the binary after the folder. `taz new NAME` writes main.tz, greet.tz (imported with `@imp "./greet"`), an empty taz.toml and a .gitignore.
- 2026-12-05 (tooling): `taz lsp` answers completion, hover, signature help and definition from `taz check --symbols OUT`, run in the same child process as the diagnostics: declarations of the file and the public ones of its imports (with signature, line, file and the `//` comment above), imports, and the locals of each function with the type the checker gave them. While the buffer does not parse, the server keeps the declarations and locals of the last check that produced them. Files of the project folder that are not imported are offered with an additionalTextEdit that inserts their `@imp` line.
- 2026-12-05 (tooling): the CLI colors its help, diagnostics (`error:` red, caret red, `hint:` cyan) and `taz test` results only when the stream is a terminal and NO_COLOR is unset (FORCE_COLOR forces); piped output and golden files are unchanged. Logo: an amber bar over an orange triangle (assets/logo.svg; in the terminal, three rows of half blocks).
- 2026-12-05 (tooling): `taz check` (and so the editor, through `taz lsp`) checks a file without `fn main` as a module meant to be imported: every declaration is still type-checked, only the "no main function" error is dropped. `main.tz`, `*_test.tz`, and `taz run`/`build`/`emit` still require main.
- 2026-12-05 (compiler): a C function declared `-> str` that returns NULL panics with "C function NAME returned NULL; declare it -> str? to get none" instead of dereferencing it; declared `-> str?`, NULL is none and any other pointer is copied into some(str) (e.g. `fn getenv(name: str) -> str?`).

## 6. Known limitations
- Reference counting does not collect cycles (v1). A list that contains itself, directly or through structs, leaks.
