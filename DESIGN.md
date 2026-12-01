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
| `lib/tz/*.tz` | standard modules written in Taz | stdlib |
| `tests/`, `fuzz/`, `scripts/`, `.github/` | golden tests, quality checks, fuzzer, CI | tests |
| `tree-sitter-taz/`, `editors/zed/` | tree-sitter grammar, Zed extension | editor |
| `README.md`, `DESIGN.md`, `coord/` | docs, coordination | everyone (append, don't rewrite others' parts) |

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

## 6. Known limitations
- Reference counting does not collect cycles (v1). A list that contains itself, directly or through structs, leaks.
