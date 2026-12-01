# Taz — Compiler Build Prompt (original specification)

1 déc. 2026 · Karibsen Studio

## 1. Role and mission

Design and implement Taz, a high-level scripting language that compiles to clean, portable, low-level C, from scratch, in a single coherent repository.

Taz must feel like a scripting language to write and run, and like hand-written C once compiled. Every design decision serves three priorities, in this order:

1. Correctness: the generated C is free of undefined behavior and compiles without a single warning.
2. Simplicity: the syntax is small, regular and readable by someone who has never seen Taz.
3. Speed: `taz run script.tz` starts in milliseconds, and compiled programs run at native C speed.

Work incrementally. After each milestone, the project must build, all tests must pass, and you must report what was done, what was decided, and what remains. When a design question is not settled by this prompt, pick the simplest option consistent with the priorities above, document it in DESIGN.md, and keep going rather than stopping to ask.

## 2. Language design

Taz source files use the `.tz` extension and UTF-8 encoding. The syntax uses braces and parentheses like C, but no semicolons. This reference program must parse, type-check, compile and run:

```
@imp "tz/io"

fn carre(x: int) {
  x * x
}

fn main() {
  total = 0
  for (i in 1...10) {
    total += carre(i)
  }
  if (total > 100) {
    io.print("gros total : {total}")
  } else {
    io.print("petit total")
  }
}
```

Rules:
- Blocks are delimited by `{ }`. Conditions of if, while and for are wrapped in parentheses.
- No semicolons. A newline ends a statement, except when the line ends with a binary operator or comma, or when a `(`, `[` or `{` is still open. Then the statement continues on the next line.
- Functions are declared with `fn`. Parameter types are written; return types are inferred. The last expression of a block is its value; `return` exists for early exits.
- Variables are declared by first assignment (`total = 0`). Reassigning with a different type is a compile error. `let` declares an immutable binding.
- Ranges follow Swift: `a...b` is closed (includes b), `a..<b` is half-open. Ranges are usable in for loops and as values.
- String interpolation uses `{expr}` inside double quotes; `\{` escapes a literal brace.
- Comments are `//` and nestable `/* */`. Reject Unicode bidirectional control characters in source, as protection against Trojan Source attacks.
- Directives start with `@`: `@imp "tz/io"` imports a Taz module, `@impc "stdio.h"` imports a C header (section 7).
- Control flow: if/else, while, for (x in iterable), break, continue, match on values and enum variants.
- Data: struct for records, enum for tagged unions with payloads, methods via `fn Type.name(self)`.

Array literals use square brackets and commas: `nums = [1, 2, 3]`, indexed with `nums[0]`. An array holds exactly one element type, inferred from its elements: `[1, 2, 3]` is `[int]`, and `[1, "deux"]` is a compile error. An empty `[]` takes its type from context, such as an annotation (`noms: [str] = []`) or the parameter it is passed to.

## 3. Type system and semantics

Taz is statically typed with local type inference. Users rarely write types, but every value has a concrete type at compile time, so the compiler can emit plain C scalars and structs instead of boxed dynamic values.

| Taz type | C representation | Notes |
|---|---|---|
| int | int64_t | Default integer type |
| float | double | Default float type |
| bool | bool (stdbool.h) | |
| str | tz_str struct (pointer + length) | Immutable, UTF-8, refcounted |
| [T] | tz_list_T struct | Growable array, one inferred element type, refcounted |
| {K: V} | tz_map_K_V struct | Hash map, refcounted |
| T? | struct with has flag + value | Optional, no null pointers |
| struct, enum | C struct / tagged union | Generated per type |

Semantics to enforce:
- Integer overflow is never undefined behavior. Arithmetic on int is checked and aborts with a clear message and source location on overflow. Provide explicit wrapping operators (`+%`, `-%`, `*%`) for when wrapping is wanted.
- Bounds checks on list and string indexing, with the same clear abort. Division by zero aborts too.
- Memory is managed by reference counting with deterministic release. Document the cycle limitation; a cycle collector is out of scope for v1.
- No implicit conversions between int and float; use `float(x)` and `int(x)`.
- Errors: functions that can fail return `T!` (result type). The `try` keyword propagates an error to the caller; `match` handles it explicitly.
- Generics: generic functions and types are monomorphized, producing one C function per concrete type used. No runtime type dispatch.

## 4. Compiler architecture

The compiler itself is written in portable C99, with no dependencies beyond the C standard library, so it starts instantly and builds anywhere a C compiler exists. The pipeline runs in five stages:

1. Grammar: the full syntax is specified in `grammar/taz.peg`, a PEG grammar using the notation `Rule = A | B`, `*`, `+`, `?`, `!` (negative lookahead), `&` (positive lookahead), `'literal'` and `[char-class]`. Split it into `lexical.peg` (tokens, comments, numbers, strings) and `syntax.peg` (expressions, statements, declarations). The grammar is the source of truth for the language.
2. Parser: a hand-written recursive-descent parser that follows the grammar rule by rule, with precedence climbing for binary operators. Every AST node carries its file, line and column. On a syntax error, report it, resynchronize at the next newline or closing brace, and keep parsing so that one run reports all errors.
3. Resolver and type checker: resolve names and imports, infer types, monomorphize generics, and check every rule in section 3. Produce a fully typed AST.
4. Lowering: desugar ranges, string interpolation, try, match and methods into a small set of core constructs, and insert refcount operations and runtime checks explicitly.
5. C code generation: emit one .c and one .h per Taz module, plus the runtime, following the quality bar in section 5.

Error messages must show the file, line, column, the offending source line with a caret under the problem, and one sentence of explanation in plain English. Example:

```
script.tz:12:9: error: cannot add int and str
    total = total + nom
            ^~~~~~~~~~~
hint: convert with str(total) or int(nom)
```

## 5. Generated C quality bar

The generated C must look like code a careful human wrote. It is a product, not an intermediate artifact. Every rule below is verified automatically in CI:

- Standard C99 only. No compiler extensions, no `__builtin_*`, no GNU statement expressions. Overflow checks are written in portable C (compare against INT64_MAX/INT64_MIN before the operation).
- Zero warnings with gcc and clang using `-std=c99 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`, and with MSVC at `/W4 /WX`.
- Zero undefined behavior: every test program runs clean under `-fsanitize=address,undefined` and under Valgrind with no leaks.
- Fixed-width types from stdint.h everywhere; never plain int or long for Taz values.
- Readable output: 4-space indentation, one statement per line, Taz variable names preserved, generated temporaries named `_t1`, `_t2`. Each function is preceded by a `/* script.tz:12 */` comment pointing to its source.
- Namespacing: every exported symbol is prefixed `tz_<module>_` (so io.print becomes `tz_io_print`). Internal functions are static.
- No dead code: only functions reachable from main are emitted.
- Determinism: the same input always produces byte-identical output.

For reference, the program in section 2 should compile to C equivalent to this, plus the overflow check on x * x:

```c
static int64_t carre(int64_t x) {
    return tz_mul_i64(x, x, "script.tz", 4);
}
```

## 6. Toolchain

A single `taz` executable drives everything. Running a script must feel as instant as running a shell script.

| Command | What it does |
|---|---|
| `taz run file.tz [args]` | Compile if needed, then run. Fast path for development |
| `taz build file.tz -o app` | Optimized native binary via the system C compiler at -O2 |
| `taz emit file.tz -o out/` | Write the generated .c and .h files for inspection |
| `taz check file.tz` | Parse and type-check only, no codegen |
| `taz bind header.h` | Generate Taz declarations from a C header (section 7) |
| `taz test` | Run every `*_test.tz` file in the project |

Speed requirements for `taz run`:
- Cache: store the compiled binary in a per-user cache directory (`$XDG_CACHE_HOME/taz`, `~/Library/Caches/taz`, `%LOCALAPPDATA%\taz`), keyed by a hash of the source, its imports, the compiler version and the flags. An unchanged script runs without recompiling.
- TinyCC backend: when tcc or libtcc is available, use it for taz run, compiling in memory without writing files. Fall back to cc, gcc, clang or MSVC cl, detected in that order.
- Targets: a cold taz run of a 200-line script under 150 ms with TinyCC; a cached run under 10 ms of overhead.
- Shebang: support `#!/usr/bin/env taz` as the first line, so `./script.tz` works on Unix.
- Platforms: Linux, macOS and Windows (x86-64 and ARM64) are first-class. Isolate every OS-specific call in `runtime/platform_*.c`.

## 7. Modules, C interop and bindings

C libraries are never rewritten in Taz. Taz calls C at zero cost, and wraps it in idiomatic modules where it matters.

- Taz modules: `@imp "tz/io"` imports the standard module io; `@imp "./utils"` imports a local file. Members are accessed as `io.print`. A module exports only names marked `pub`. Circular imports are a compile error.
- Raw C imports: `@impc "sqlite3.h"` makes the functions, constants and types of that header callable directly. Translate it into a plain `#include` in the generated C.
- Type mapping: `int64_t` ↔ `int`, `double` ↔ `float`, `const char*` ↔ `str` (with an explicit, copying conversion), and raw pointers as an opaque `ptr[T]` type usable only inside blocks marked `unsafe { }`.
- `taz bind`: parse a C header (functions, structs, enums, #define constants) and generate a .tz declaration file. Use a small built-in C declaration parser; skip and report what it cannot handle rather than failing.
- Linking: a `taz.toml` project file lists C libraries to link (`links = ["sqlite3"]`), extra include paths and per-platform overrides. taz run and taz build pass them to the C compiler.
- Idiomatic wrappers: write one complete reference wrapper, `tz/sqlite`, to prove the pattern. It hides pointers, frees resources automatically and turns error codes into `T!` results:

```
@imp "tz/sqlite"

fn main() {
  db = try sqlite.open("app.db")
  for (row in try db.query("SELECT nom FROM users")) {
    io.print(row.str("nom"))
  }
}
```

## 8. Standard library scope

The v1 standard library is small, consistent and fully tested. Each module is written in Taz where possible, and in C inside `runtime/` only where it must touch the OS.

| Module | Contents |
|---|---|
| tz/io | print, eprint, input, reading and writing stdin/stdout |
| tz/fs | Read and write files, list directories, path helpers |
| tz/string | in, prefix, suffix, split, join, trim, find, replace, repeat, pad, case conversion, UTF-8 iteration |
| tz/math | Common functions and constants, checked integer helpers |
| tz/os | Arguments, environment variables, exit codes, running processes |
| tz/time | Monotonic clock, sleep, wall-clock date and time |
| tz/json | Parse and serialize JSON into Taz maps, lists and structs |
| tz/sqlite | Reference C wrapper (section 7) |
| tz/chaos | Randomness and controlled disorder: random numbers, pick, shuffle, seeds, fault injection for tests |

All fallible operations return `T!`. Naming is short, lowercase and verb-first (`fs.read`, `string.split`). No module may depend on a third-party library other than SQLite for tz/sqlite.

tz/string covers everyday text work in one place: `string.in(s, "lo")` tests for a substring, `string.prefix(s, "http")` and `string.suffix(s, ".tz")` test the start and end, and prefix/suffix also have cut variants (`string.cutprefix`, `string.cutsuffix`) that return the string without it. All functions are UTF-8 aware and never mutate their input.

tz/chaos is the module that lives up to the language's name: it is where everything random and disorderly happens. It provides `chaos.int(1...6)`, `chaos.float()`, `chaos.pick(list)`, `chaos.shuffle(list)` and `chaos.seed(n)` for reproducible runs, using a fast, portable PRNG (xoshiro256**) seeded from the OS by default. It also offers chaos-engineering helpers for tests: `chaos.fail(0.1)` makes a call fail 10% of the time and `chaos.delay(10...200)` adds random latency in milliseconds, so programs can be tested against unreliable conditions. These helpers are compiled out entirely in `taz build` unless `--chaos` is passed.

## 9. Testing, verification and milestones

Nothing is done until it is tested. Maintain three test suites from the first milestone:
- Golden tests: `tests/run/*.tz` with expected stdout, and `tests/errors/*.tz` with the expected error message. Run with `make test`.
- C quality checks: compile every generated file with the strict flags of section 5, then run each program under sanitizers and Valgrind.
- Fuzzing: feed random and mutated sources to the parser and checker; the compiler must never crash, only report errors.

Milestones, each ending with a passing build and a short report:
1. Skeleton: repo layout, Makefile, the PEG grammar files, a lexer, and `taz check` on the reference program.
2. Core language: parser, type checker and codegen for int, float, bool, functions, if, while, for with ranges. The reference program in section 2 runs.
3. Toolchain: taz run with caching and TinyCC, taz build, taz emit, shebang support.
4. Data: str with interpolation, lists, maps, structs, enums, match, optionals, refcounting.
5. Errors and modules: T!, try, @imp, pub, and the first standard modules (io, string, math, fs, os).
6. C interop: @impc, unsafe, taz.toml linking, taz bind, and the tz/sqlite wrapper.
7. Polish: remaining standard modules, generics, error message quality pass, Windows and macOS CI.

Deliver a README.md with install steps and a five-minute tour, and keep DESIGN.md updated with every decision made along the way.
