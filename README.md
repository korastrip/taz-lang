<p align="center"><img src="assets/logo.svg" width="96" alt="Taz logo"></p>

# Taz

Taz is a small, statically typed language for writing command-line tools. It
compiles to plain C99: you write it like a script and run it with `taz run`
(cached, the second run starts in a few milliseconds), then `taz build` gives
you a native binary of a few dozen kilobytes that needs nothing installed.
Argument parsing with subcommands and help (`tz/cli`), colors (`tz/color`),
files, processes and JSON are in the standard library.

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
  io.print("gros total : {total}")
}
```

`carre` becomes this C, overflow check included:

```c
/* reference.tz:3 */
static int64_t carre(int64_t x) {
    return tz_mul_i64(x, x, "reference.tz", 4);
}
```

## Install

You need a C99 compiler (cc, gcc, clang or MSVC cl). Nothing else.

```sh
git clone <this repo> taz && cd taz
make                 # builds build/taz, with runtime/ and lib/tz/ embedded
cp build/taz /usr/local/bin/
taz --version
```

`make test` runs the golden tests, `make quality` compiles every test program
with `-Wall -Wextra -Wpedantic -Wconversion -Werror` and runs it under ASan and
UBSan, `make fuzz` throws random sources at the parser and checker.

## Commands

| Command | What it does |
|---|---|
| `taz new name` | create a project: `name/main.tz`, `name/greet.tz` (imported by main), `name/taz.toml` |
| `taz run [file.tz] [args]` | compile if the source changed, then run; `./main.tz` when no file is given |
| `taz file.tz [args]` | same; lets a script start with `#!/usr/bin/env taz` |
| `taz build [file.tz] [-o app]` | optimized binary (`-O2`), named after the file or the project folder by default; `--chaos` keeps fault injection, `--static` links everything in (Linux) |
| `taz emit file.tz -o dir/` | write the generated C plus the runtime files it needs |
| `taz check [file.tz]` | parse and type-check only; a file without `fn main` is checked as a module (only `main.tz` and `*_test.tz` need a main) |
| `taz bind header.h [-o out.tz]` | write Taz declarations for a C header |
| `taz lsp` | language server: errors as you type, completion (keywords, functions, types, module members, struct fields and methods, enum variants, files to import), hover, signature help, go to definition |
| `taz test [dir]` | run every `*_test.tz` under dir |

Exit codes: 0 on success, 1 when the compiler reported errors, 2 for usage
errors. A program run by `taz run` keeps its own exit code (101 after a panic).

Environment variables:

- `TAZ_CC` picks the C compiler. Otherwise taz tries tcc, cc, gcc, clang, cl.
- `TAZ_CACHE_DIR` moves the cache (default `$XDG_CACHE_HOME/taz`,
  `~/Library/Caches/taz` or `%LOCALAPPDATA%\taz`).
- `TAZ_HOME=<repo>` reads `runtime/` and `lib/tz/` from a source tree instead of
  the copies built into the binary. Useful when you work on the standard library.

## A five-minute tour

Save this as `tour.tz` and run `taz run tour.tz`.

```
@imp "tz/io"
@imp "tz/string"

struct Point {
  x: float
  y: float
}

fn Point.norm(self) -> float {
  self.x * self.x + self.y * self.y
}

enum Shape {
  circle(r: float)
  rect(w: float, h: float)
}

fn area(s: Shape) -> float {
  match (s) {
    .circle(r) => 3.14159 * r * r
    .rect(w, h) => w * h
  }
}

fn parse_age(s: str) -> int! {
  if (s == "") {
    return err("empty age")
  }
  len(s) * 10
}

fn first[T](l: [T]) -> T? {
  if (len(l) == 0) {
    return none
  }
  l[0]
}

fn main() -> void! {
  names = ["ada", "linus", "grace"]
  names.push("ken")
  ages: {str: int} = {}
  for (i, n in names) {
    ages[n] = 30 + i
  }
  for (n in names) {
    match (ages[n]) {
      none => io.print("{n}: ?")
      age => io.print("{n}: {age}")
    }
  }
  io.print(string.join(names, ", "))
  p = Point{x: 3.0, y: 4.0}
  io.print("norm {p.norm()}")
  io.print("area {area(Shape.rect(2.0, 3.0))}")
  io.print("first {first(names).or("none")}")
  a = try parse_age("abc")
  io.print("age {a}")
  b = try parse_age("")
  io.print("never printed {b}")
}
```

It prints the names and ages, `norm 25.0`, `area 6.0`, `first ada`, `age 30`,
then `error: empty age` on stderr and exits with status 1. Here is what each
part shows.

**Variables.** The first assignment declares a variable and fixes its type.
`let` makes it immutable. Types are inferred; annotate only when the compiler
cannot guess, as with the empty map `ages: {str: int} = {}`.

**Statements end at the end of the line.** No semicolons. A line that ends with
an operator or a comma, or sits inside `(` or `[`, continues on the next one.

**Types.** `int` is a 64-bit integer, `float` a double, `str` an immutable UTF-8
string. `[T]` is a list, `{K: V}` a map, `T?` an optional, `T!` a result whose
error is a string. There are no implicit conversions: write `float(n)` or
`int(x)`. The one exception is that a `T` is accepted where a `T?` is expected.

**Arithmetic is checked.** Overflow, division by zero, an index out of bounds or
`int(x)` on a float too large for an int stops the program with the file and line:

```
script.tz:12: panic: integer overflow
```

Use `+%`, `-%` and `*%` when you want wrapping.

**Strings.** `"{expr}"` interpolates. `len(s)` and `s[i]` work on bytes;
`tz/string` has `split`, `join`, `trim`, `replace`, UTF-8 iteration and more.

**Structs and enums.** Structs are values: assigning one copies it. Methods are
declared as `fn Type.name(self)`. Enum variants carry fields, and `match` must
cover every case (use `_ =>` for the rest).

**Errors.** A function returning `T!` returns either a value or `err("message")`.
`try f()` returns the error to the caller. In a function without a return type,
`try` makes it return a result, so `main` reports the error and exits with 1.
Use `match (r) { ok(v) => ... err(e) => ... }` to handle it in place.

**Optionals.** `m[k]` on a map returns `V?`. `match` with `none => ...` and a
name pattern unwraps it, and `.or(default)` gives a fallback.

**Formatted output.** `io.printf("%-10s %6.2f\n", name, price)` and
`string.format("%03d", n)` take C-style specifiers (`%d %x %f %.2f %s %v %5d %-8s`);
the format must be a literal, and the compiler checks the arguments against it.

**Iterating an enum.** When no variant carries fields, `for (c in Color)` runs
over the variants in order, and `str(c)` or `"{c}"` gives the variant's name.

**Generics.** `fn first[T](l: [T]) -> T?` is compiled once per element type you
use it with. There is no runtime dispatch.

**Modules.** `@imp "tz/io"` imports a standard module, `@imp "./util"` the file
`util.tz` next to yours (`@imp "./cmd/add"` for one in a subfolder; its members
are then `add.x`). A project is a folder with a `main.tz`: `taz new app` creates
one, and `taz run`, `taz build` and `taz check` use `./main.tz` when no file is
given. Only `pub` declarations are visible from outside.
Standard modules: io, fs, string, math, os, time, json, http, sqlite, chaos, color, term and cli
(see [docs/stdlib.md](docs/stdlib.md) and [docs/cli.md](docs/cli.md)).

**Memory.** Strings, lists and maps are reference counted and freed as soon as
the last reference goes away. Lists and maps are shared, so a function can fill
a list it receives. Reference cycles are not collected; a list that contains
itself, directly or through structs, leaks.

## Calling C

Declare what you use from a header in an `@impc` block and call it directly:

```
@imp "tz/io"
@impc "zlib.h" {
  fn zlibVersion() -> str
}

fn main() {
  io.print(zlibVersion())
}
```

C integer types are written `c_int`, `c_size`, `c_ulong`...; Taz checks the
range when it narrows an `int`. A `str` goes to C as a `const char *`, and a
`str` result is copied; declare a result that may be NULL as `str?` (NULL is
`none`), a NULL for a plain `str` stops the program with a clear message. Raw pointers have the type `ptr[T]` and can only be
used inside `unsafe { }`. `taz bind zlib.h -o z.tz` writes such a block for a
whole header and lists what it could not translate.

Libraries to link go in a `taz.toml` next to the program:

```toml
links = ["z"]
includes = ["third_party/include"]

[windows]
links = ["zlib"]      # replaces the value above on Windows
```

`tz/sqlite` is a complete wrapper written this way: it hides the pointers,
frees handles automatically and turns error codes into `T!` results.

## Look at the C

```sh
taz emit tour.tz -o out/
cc -std=c99 out/*.c -lm -o tour
```

`out/` holds one `<module>.tz.c` and `<module>.tz.h` per Taz module plus the
runtime. Every function starts with a `/* file.tz:line */` comment, temporaries
are named `_t1`, `_t2`, and only code reachable from `main` is emitted. The
same input always produces the same bytes.

## Repository

| Path | Content |
|---|---|
| `grammar/` | PEG grammar (`lexical.peg`, `syntax.peg`, `taz.peg`) |
| `src/` | the compiler and driver, C99 |
| `runtime/` | C runtime and the C side of the standard modules |
| `lib/tz/` | standard modules written in Taz |
| `tests/`, `fuzz/`, `scripts/` | golden tests, quality checks, fuzzer |
| `bench/` | benchmarks against C, Go, Rust and Python ([results](bench/RESULTS.md)) |
| `editors/zed/`, `tree-sitter-taz/` | Zed extension (highlighting, errors through `taz lsp`) |

Design decisions are recorded in [DESIGN.md](DESIGN.md); the original
specification is [docs/SPEC.md](docs/SPEC.md).
