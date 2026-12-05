# Taz standard library reference

Import a module with `@imp "tz/<name>"` and use its members as `<name>.member`.
Every fallible operation returns `T!` (error payload: a `str` message), so it works
with `try` and `match (r) { ok(v) => … err(e) => … }`. Strings are never mutated.

The Taz side of each module is `lib/tz/<name>.tz`; the C side (only where the OS or
C must be touched) is `runtime/tz_<name>.{h,c}`, and every OS-specific call lives in
`runtime/platform_posix.c` / `runtime/platform_win32.c` behind `runtime/platform.h`.

## tz/io

| Function | Description |
|---|---|
| `print(s: str)` | write `s` and a newline to stdout |
| `eprint(s: str)` | write `s` and a newline to stderr (stdout is flushed first) |
| `printc(s: str, style: str)` / `eprintc(s: str, style: str)` | same with a color style (`"bold green"`, see tz/color); plain text when the stream is not a terminal |
| `printf(format, args...)` | formatted output on stdout, no newline added (see below) |
| `eprintf(format, args...)` | same on stderr |
| `write(s: str)` | write `s` to stdout, no newline |
| `ewrite(s: str)` | write `s` to stderr, no newline |
| `flush()` | flush stdout and stderr |
| `input(prompt: str) -> str?` | print `prompt`, read one line; `none` at end of input |
| `readline() -> str!` | read one line (without `\n` / `\r\n`); error `end of input` at EOF |
| `readall() -> str!` | read the rest of stdin |

### Formats (`io.printf`, `io.eprintf`, `string.format`)

```
io.printf("%-8s %5.2f\n", name, price)     // "apples    1.50"
label = string.format("%03d/%d", i, total)  // "007/120"
```

The format is a string literal; the compiler checks the number and the types of
the arguments against it and turns the call into an interpolation, so there is
no runtime parsing.

| Specifier | Argument | Output |
|---|---|---|
| `%d` | int | decimal |
| `%x` `%X` `%o` | int | hexadecimal (lower / upper case), octal |
| `%f` | float | fixed point, 6 decimals unless a precision is given (`%.2f`) |
| `%e` `%g` | float | exponent notation, shortest of `%f`/`%e` |
| `%s` `%v` | int, float, bool, str, enum without payload | the same text as `str(x)`; a precision cuts it (`%.3s`) |
| `%%` | none | a percent sign |

Between `%` and the letter: flags `-` (align left), `0` (pad numbers with zeros),
`+` (always print the sign), space, then a width and a `.precision`. Widths count
UTF-8 characters for `%s`. `%d` with a float or `%f` with an int is a compile
error (convert with `float(n)` / `int(x)`).

On a Windows console, output is written as UTF-16 (`WriteConsoleW`) and input read
with `ReadConsoleW`, so UTF-8 text displays correctly without changing the code page.

## tz/color

Colors and styles for terminal output. Every function returns a `str`, so the
result goes anywhere a string goes:

```
io.print("status: {color.green("ok")}, {color.bold(color.red("2 failed"))}")
io.print(color.style(" FAIL ", "bold white on red"))
io.printc("done", "green")
```

| Function | Description |
|---|---|
| `red(s)`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, `gray`, `black` | foreground colors |
| `bold(s)`, `dim`, `italic`, `underline`, `inverse`, `strike` | text styles |
| `style(s: str, spec: str) -> str` | any combination: modifiers `bold dim italic underline blink inverse hidden strike`, colors `black red green yellow blue magenta cyan white gray`, `bright-<color>`, `#rrggbb` (24-bit), background `on <color>`; an unknown word panics |
| `rgb(s: str, r: int, g: int, b: int) -> str` | 24-bit foreground color (components clamped to 0..255) |
| `paint(s: str, spec: str, stream: int) -> str` | `style` for stream 1 (stdout) or 2 (stderr) |
| `enabled(stream: int) -> bool` | whether colors are written to that stream |
| `strip(s: str) -> str` | removes every ANSI escape sequence |
| `width(s: str) -> int` | number of characters once the escapes are removed (for alignment) |

Colors are written only when the stream is a terminal (and `TERM` is not
`dumb`): output redirected to a file or a pipe stays plain text. `NO_COLOR`
(non-empty) turns colors off, `FORCE_COLOR` or `CLICOLOR_FORCE` turns them on
(`0` turns them off). On Windows the console's ANSI mode is enabled on first
use. A colored string nested in another keeps the outer color after it.

## tz/http

HTTP and HTTPS requests through libcurl (`-lcurl` is added by `taz` when the
module is imported; on macOS and most Linux systems libcurl is already there,
`apt install libcurl4-openssl-dev` provides the headers). Redirects are
followed and compressed bodies decoded. Every HTTP status, 404 or 500
included, is a `Response`; only a request that could not be made is an error
(`GET <url>: Couldn't connect to server (detail)`, `Timeout was reached`...).

```
r = try http.get("https://api.github.com/users/korastrip")
if (r.ok()) {
  user = try r.json()
}
j = try http.getjson("https://example.com/data.json")    // error unless 2xx
r = try http.new("PATCH", url).header("Authorization: Bearer {token}").withbody(text).timeout(5000).send()
```

| Function | Description |
|---|---|
| `get(url) -> Response!`, `delete(url)` | |
| `post(url, body, contenttype) -> Response!`, `put(...)` | |
| `getjson(url) -> json.Json!` | GET with `Accept: application/json`, error unless 2xx, parse the body |
| `postjson(url, value: json.Json) -> Response!` | POST a JSON value |
| `new(method, url) -> Request` | a request to build on (30 s timeout) |
| `req.header("Name: value")`, `req.withbody(s)`, `req.timeout(ms)` | return a new `Request` (`timeout(0)` waits as long as needed) |
| `req.send() -> Response!` | |

`pub struct Response { status: int, headers: {str: str}, body: str }` with
`r.ok()` (2xx), `r.header(name) -> str?` (case-insensitive, repeated headers
joined with `, `), `r.json() -> json.Json!` and `r.check(method, url) -> void!`
(`err("GET <url>: HTTP 404")` unless 2xx).

## tz/term

Questions, tables and progress output for command-line tools.

| Function | Description |
|---|---|
| `confirm(question, def: bool) -> bool` | `Delete? [y/N]`; accepts y/yes/o/oui and n/no/non, asks again otherwise; `def` answers an empty line and the end of input |
| `ask(question, def: str) -> str` | `Name [demo]:`, trimmed; `def` for an empty line or the end of input |
| `password(prompt) -> str!` | reads a line without showing it (when stdin is a terminal); error at the end of input |
| `select(question, items: [str]) -> int!` | numbered menu; answer by number or by item text; returns the index |
| `table(header: [str], rows: [[str]]) -> str` | columns aligned by what shows on screen (colors and UTF-8 measured correctly), bold header; `[]` header for none |
| `progress(label, total) -> Progress` | bar on stderr: `p.set(n)`, `p.add(n)`, `p.finish()` |
| `spinner(label) -> Spinner` | `s.tick()` from the working loop, `s.done(message)` |
| `readkey() -> str?` | one key as soon as it is pressed, without Enter or echo (see below); `none` at the end of input |
| `pollkey(ms: int) -> str?` | same, waiting at most `ms` milliseconds: `none` when no key came in time (at the end of input it still waits `ms`, so a polling loop does not spin) |
| `live() -> Live` | a block of lines on stderr redrawn in place: `l.draw(text)`, `l.clear()` (erase it), `l.done()` (keep it, move below) |
| `tty(stream) -> bool` | stream 0, 1 or 2 is a terminal |
| `interactive() -> bool` | stdin is a terminal and stderr understands cursor movements: `readkey` and `live` can drive a key-by-key interface |
| `width() -> int` / `height() -> int` | terminal columns / rows (`$COLUMNS` / `$LINES`, then 80 / 24, when unknown) |

Questions read stdin line by line, so they work with piped answers too.
Progress bars, spinners and live blocks only draw when stderr is a terminal:
output redirected to a file stays clean.

`readkey` returns the character typed (`"a"`, `"É"`, `" "`) or the name of the
key: `enter`, `tab`, `shift-tab`, `backspace`, `delete`, `insert`, `esc`, `up`,
`down`, `left`, `right`, `home`, `end`, `pageup`, `pagedown`, `ctrl-a` …
`ctrl-z`. A name is never a single character, so `string.count(k) == 1` tells
text from keys. The terminal stays in key-by-key mode until a line is read
again (`io.input`, `term.ask`...) or the program ends, normally, through
`os.exit`, a panic or a signal: the terminal settings and the cursor are
always restored. Ctrl-C still interrupts the program; after
`os.catchinterrupt()` it comes back as the key `"ctrl-c"` instead. When stdin
is not a terminal, the bytes piped in are decoded the same way (`"\n"` is
`enter`, `ESC [ A` is `up`), so key-driven programs can be tested with a file
on stdin. On Windows the console's key events are translated to the same
names.

A search box in a few lines (`examples/search.tz` has the complete one):

```
screen = term.live()
query = ""
while (true) {
  screen.draw("Search: {query}\n{string.join(matching(query), "\n")}")
  k = term.readkey().or("esc")
  if (k == "enter" || k == "esc") {
    break
  } else if (k == "backspace" && query != "") {
    cs = string.chars(query)
    query = string.join(cs.slice(0, len(cs) - 1), "")
  } else if (string.count(k) == 1) {
    query += k
  }
}
screen.clear()
```

`Live.draw` cuts lines to the terminal width; keep the block shorter than
`height()`. The cursor is hidden while a block is shown.

`pollkey` is for screens that refresh on their own and still react to keys
at once: `if (term.pollkey(200).or("") == "q") { break }` both waits for the
next frame and catches the key.

Examples, each runnable with `taz run examples/<name>.tz` and usable without a
terminal (piped input, `< /dev/null`):

| Example | Shows |
|---|---|
| `search.tz` | fuzzy search bar: live filtering, highlighted matches, scrolling |
| `menu.tz` | arrow-key menu with submenus and letter shortcuts |
| `checklist.tz` | multi-select with a running total |
| `files.tz` | file picker / directory browser with filtering |
| `prompts.tz` | wizard: arrow-key menu, checkboxes, questions, summary table |
| `form.tz` | validated questions, password typed twice, flags that prefill fields |
| `loading.tz` | spinner, several progress bars at once, status lines |
| `timer.tz` | stopwatch refreshed with `pollkey`: clock, spinner, laps |
| `dashboard.tz` | live table with bars and a sparkline, quits on q or Ctrl-C |
| `logview.tz` | colored log levels, filtering, highlighting, `--follow` |
| `pager.tz` | full-screen pager with search |

## tz/fs

| Function | Description |
|---|---|
| `read(path: str) -> str!` | whole file contents (bytes, not validated as UTF-8) |
| `write(path: str, data: str) -> void!` | create or truncate, then write |
| `append(path: str, data: str) -> void!` | create if needed, append |
| `exists(path: str) -> bool` | anything exists at `path` (follows symlinks) |
| `isfile(path: str) -> bool` / `isdir(path: str) -> bool` | kind tests |
| `list(path: str) -> [str]!` | entry names of a directory, sorted bytewise, without `.`/`..` |
| `remove(path: str) -> void!` | remove a file or an empty directory |
| `mkdir(path: str) -> void!` | create one directory |
| `mkdirs(path: str) -> void!` | create a directory and its missing parents |
| `rename(from: str, to: str) -> void!` | move/rename, replacing `to` |
| `join(a: str, b: str) -> str` | `a/b` (no doubled separator; an empty side returns the other) |
| `base(path: str) -> str` | last element, like POSIX `basename`: `base("a/b/")` = `b`, `base("")` = `.` |
| `dir(path: str) -> str` | all but the last element, like POSIX `dirname`: `dir("a/b/")` = `a`, `dir("c")` = `.` |
| `ext(path: str) -> str` | extension with its dot: `ext("x.tar.gz")` = `.gz`, `ext(".bashrc")` = `""` |

Error messages are `"<op> <path>: <reason>"` with the same reasons on every OS:
`no such file or directory`, `permission denied`, `file exists`, `not a directory`,
`is a directory`, `directory not empty`, `empty path`, `path contains a NUL byte`, …
On Windows, `\` is also a separator for `base`/`dir`/`join`; paths go through the
wide-char API (UTF-8 ⇄ UTF-16).

## tz/string

Offsets are byte offsets (like `len(s)` and `s[i]`); `chars`, `count`, `codes` and
the pad functions count UTF-8 characters (an invalid byte counts as one character).

| Function | Description |
|---|---|
| `format(format, args...) -> str` | formatted text, same specifiers as `io.printf` |
| `in(s: str, sub: str) -> bool` | `sub` occurs in `s` |
| `prefix(s: str, p: str) -> bool` / `suffix(s: str, p: str) -> bool` | starts / ends with |
| `cutprefix(s: str, p: str) -> str` / `cutsuffix(s: str, p: str) -> str` | `s` without the prefix/suffix (unchanged if absent) |
| `find(s: str, sub: str) -> int?` / `findlast(s: str, sub: str) -> int?` | byte offset of the first / last occurrence |
| `split(s: str, sep: str) -> [str]` | `split("a,,b", ",")` = `["a", "", "b"]`; empty `sep` splits into characters |
| `lines(s: str) -> [str]` | lines without `\n`/`\r\n`; a final newline does not add an empty line |
| `words(s: str) -> [str]` | split on runs of ASCII whitespace |
| `join(parts: [str], sep: str) -> str` | concatenate with `sep` between parts |
| `trim(s: str) -> str`, `trimleft`, `trimright` | strip ASCII whitespace |
| `replace(s: str, old: str, new: str) -> str` | replace every occurrence (empty `old`: unchanged) |
| `repeat(s: str, n: int) -> str` | `n` copies (`n <= 0`: `""`) |
| `padleft(s: str, width: int, fill: str) -> str` / `padright` | pad to `width` characters with `fill` |
| `upper(s: str) -> str` / `lower(s: str) -> str` | simple case mapping: ASCII, Latin-1, Latin Extended-A, Latin Extended Additional, Greek, Cyrillic, Armenian, fullwidth; length-changing mappings (ß → SS) are not applied |
| `count(s: str) -> int` | number of UTF-8 characters |
| `chars(s: str) -> [str]` | the characters, each as a `str` |
| `codes(s: str) -> [int]` | Unicode code points (invalid byte → `0xFFFD`) |
| `fromcode(code: int) -> str` | UTF-8 encoding of a code point (invalid → U+FFFD) |
| `parseint(s: str) -> int!` | decimal with optional sign; errors `invalid integer`, `integer out of range` |
| `parsefloat(s: str) -> float!` | decimal / exponent notation, `inf`, `nan`; errors `invalid number`, `number out of range` |

## tz/math

| Name | Description |
|---|---|
| `pi`, `e`, `maxint`, `minint` | constants |
| `sqrt pow floor ceil round trunc fabs sin cos tan asin acos atan exp log log2 log10` | `float` functions from C `<math.h>` (`round` is half away from zero) |
| `atan2(y: float, x: float)`, `hypot(x: float, y: float)` | |
| `inf() -> float`, `nan() -> float`, `isnan(x: float) -> bool`, `isinf(x: float) -> bool` | |
| `abs(x: int) -> int` | panics on `minint` (overflow) |
| `min[T](a: T, b: T) -> T`, `max[T]`, `clamp[T](x: T, lo: T, hi: T) -> T` | generic over ordered types |
| `checkadd(a: int, b: int) -> int?`, `checksub`, `checkmul`, `checkdiv` | `none` on overflow (and on division by zero) instead of a panic |

## tz/os

| Function | Description |
|---|---|
| `args() -> [str]` | command-line arguments, without the program name |
| `env(name: str) -> str?` | environment variable |
| `setenv(name: str, value: str) -> void!` / `unsetenv(name: str) -> void!` | |
| `exit(code: int)` | flush stdout/stderr and exit immediately |
| `cwd() -> str!` / `chdir(path: str) -> void!` | working directory |
| `name() -> str` | `"linux"`, `"macos"`, `"windows"`, `"freebsd"` or `"unix"` |
| `catchinterrupt()` / `interrupted() -> bool` | after `catchinterrupt()`, Ctrl-C no longer kills the program: `interrupted()` becomes true, so a loop can stop and clean up (exit with 130 by convention) |
| `run(cmd: str, args: [str]) -> Output!` | run `cmd` (searched in `PATH`) with `args`, stdin from the null device, capture output; error only if it cannot start |
| `sh(cmd: str) -> Output!` | `run("sh", ["-c", cmd])`, or `cmd.exe /c` on Windows |

`pub struct Output { code: int, stdout: str, stderr: str }` — `code` is the exit
status, or 128 + signal number if the child was killed by a signal.

## tz/time

| Function | Description |
|---|---|
| `ns() -> int` / `ms() -> int` | monotonic clock (for measuring durations) |
| `sleep(ms: int)` | sleep (`ms <= 0`: no-op) |
| `unix() -> int` / `unixms() -> int` | wall-clock Unix time |
| `now() -> Date` / `utc() -> Date` | current local / UTC date and time |
| `fromunix(sec: int) -> Date` | UTC date of a Unix time |
| `d.unix() -> int` | back to Unix time |
| `d.iso() -> str` | `2026-12-01T17:50:00+01:00` |
| `d.format(fmt: str) -> str` | `%Y %y %m %d %e %H %I %M %S %L`(ms) `%p %j %a %A %b %B %z %:z %F %T %%`; unknown directives are copied |

`pub struct Date { year month day hour min sec nsec wday yday offset }` (all `int`;
`month` 1–12, `wday` 0 = Sunday, `yday` 1–366, `offset` seconds east of UTC).

## tz/json

```
pub enum Json { null, bool(v: bool), int(v: int), num(v: float), str(v: str),
                arr(v: [Json]), obj(keys: [str], vals: [Json]) }
```

Objects keep key order; a repeated key keeps its first position and last value.
Integers that fit in `int` parse as `Json.int`, other numbers as `Json.num`.

| Function | Description |
|---|---|
| `parse(s: str) -> Json!` | errors read `json: <what> at line L, column C`; nesting is limited to 512 levels |
| `dump(j: Json) -> str` | compact text; numbers use the shortest round-trip form (`1000`, `0.1`, `1e+21`); NaN/inf become `null` |
| `pretty(j: Json) -> str` | two-space indented text |
| `object() -> Json`, `array() -> Json` | empty containers |
| `strs(l: [str]) -> Json`, `ints(l: [int])`, `nums(l: [float])` | arrays from lists |
| `frommap(m: {str: Json}) -> Json` | object from a map, keys sorted |
| `j.set(key: str, v: Json)` / `j.add(v: Json)` | mutate an object / array in place (panic on another kind) |
| `j.get(key: str) -> Json?`, `j.at(i: int) -> Json?` | member / element |
| `j.size() -> int`, `j.keys() -> [str]`, `j.isnull() -> bool` | |
| `j.asbool() -> bool?`, `j.asint() -> int?`, `j.asnum() -> float?`, `j.asstr() -> str?` | typed views (`asint` accepts integral floats) |
| `j.aslist() -> [Json]?`, `j.asmap() -> {str: Json}?`, `j.strs() -> [str]?` | containers |

Structs are mapped by hand with these accessors (Taz has no reflection).

## tz/sqlite

Links with `-lsqlite3`. Pointers never reach Taz: `Db` is an extern type; the
database closes when the last reference to it (or to a pending query) goes away.

| Function | Description |
|---|---|
| `open(path: str) -> Db!` | open or create (`":memory:"` works) |
| `db.exec(sql: str) -> void!` | run one or more statements |
| `db.execwith(sql: str, args: [Value]) -> int!` | one statement with `?` parameters; returns changed rows |
| `db.query(sql: str) -> [Row]!` | one statement, all rows |
| `db.querywith(sql: str, args: [Value]) -> [Row]!` | same with parameters |
| `db.lastid() -> int`, `db.changes() -> int` | last inserted rowid, rows changed by the last statement |
| `row.get(col: str) -> Value` | raw value |
| `row.str(col: str) -> str` | text (numbers formatted, NULL → `""`) |
| `row.int(col: str) -> int`, `row.float(col: str) -> float` | numeric value (NULL / non-numeric text → 0) |
| `row.isnull(col: str) -> bool` | |

`pub enum Value { null, int(v: int), float(v: float), text(v: str), blob(v: str) }`,
`pub struct Row { cols: [str], vals: [Value] }`. A column name that does not exist
panics (`sqlite: no column named 'x'`). Errors read `sqlite: <SQLite message>`.

## tz/chaos

xoshiro256** seeded from OS entropy on first use; `seed(n)` makes runs reproducible
(the same seed gives the same sequence on every platform). Not for cryptography.

| Function | Description |
|---|---|
| `seed(n: int)` | reseed (splitmix64 expansion of `n`) |
| `int(r: range) -> int` | uniform in `r` (`1...6`, `0..<n`), unbiased; panics on an empty range |
| `float() -> float` | uniform in `[0, 1)` |
| `bool() -> bool` | fair coin |
| `pick[T](l: [T]) -> T` | random element; panics on an empty list |
| `shuffle[T](l: [T])` | in-place Fisher–Yates shuffle |
| `fail(p: float) -> void!` | error `chaos: injected failure` with probability `p` (`try chaos.fail(0.1)`) |
| `delay(r: range)` | sleep a random number of milliseconds in `r` |

`fail` and `delay` compile to nothing with `-DTZ_CHAOS=0` (`taz build` without
`--chaos`, DESIGN 4.6): `fail` then always succeeds.

- `tz/cli`: command-line parsing (flags, positionals, subcommands, help) — see [cli.md](cli.md)
