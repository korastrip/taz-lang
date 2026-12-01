# Taz tests

Three suites (SPEC section 9). All scripts are POSIX sh and take the path of the
`taz` binary to test. They set `TAZ_HOME=<repo>` so the live `runtime/` and `lib/`
files are used instead of the copies embedded in the binary.

| Command | What it does |
|---|---|
| `scripts/run_tests.sh build/taz [filter...]` | golden tests (`make test`) |
| `scripts/quality.sh build/taz [filter...]` | strict C compilation, sanitizers, Valgrind, static checks on emitted C (`make quality`) |
| `scripts/fuzz.sh build/taz [iterations]` | random and mutated sources fed to `taz check` |
| `scripts/bench_run.sh build/taz` | cold and cached `taz run` timings against the SPEC targets |

A filter is a substring of the test name (`run/core_arith`, `errors/let_assign`):
`scripts/run_tests.sh build/taz panic_ errors/` runs every panic test and every error test.

## Run tests: `tests/run/NAME.tz`

The runner `cd`s into `tests/run/` and executes `taz run NAME.tz [args]`.

| File | Meaning |
|---|---|
| `NAME.tz` | the program |
| `NAME.out` | expected stdout, byte for byte. If absent, the program must print nothing. |
| `NAME.args` | command-line arguments, **one per line** (an empty line is an empty argument) |
| `NAME.stdin` | fed to stdin (otherwise stdin is `/dev/null`) |
| `NAME.code` | expected exit code (default `0`); `101` for panics, `1` for `main() -> void!` errors |
| `NAME.requires` | C headers the test needs, one per line (e.g. `sqlite3.h`); the test is skipped when the C compiler cannot find one |
| `NAME.err` | expected stderr, byte for byte. If absent, stderr is not compared. |

Panic tests use `NAME.code` = `101` and `NAME.err` = `NAME.tz:LINE: panic: MESSAGE`
(DESIGN.md 3). Stdout printed before the panic must still appear in `NAME.out`.

`shebang_*` tests are also copied to a temporary directory, made executable and run
directly as `./NAME.tz` with `taz` on `PATH`; stdout and exit code must match.

Helper modules imported by a test live in a subdirectory (`tests/run/mod_basic/util.tz`,
imported as `@imp "./mod_basic/util"`). Only top-level `*.tz` files are tests.

## Error tests: `tests/errors/NAME.tz`

The runner `cd`s into `tests/errors/` and executes `taz check NAME.tz`. It must exit
with status **1** (0 = no error found, anything else = crash) and print exactly
`NAME.err` on stderr. Diagnostic format (SPEC section 4):

```
NAME.tz:LINE:COL: error: one sentence
    the offending source line, verbatim
    ^~~~~~ under the span (COL is 1-based, in bytes)
hint: optional sentence
```

Several diagnostics are printed back to back (see `syntax_multiple`).

## Pending tests

A test whose first line (or second line, after a shebang) is

```
// pending: reason
```

covers something the spec leaves open and the compiler has not decided yet. If it
fails it is reported as `SKIP`, not `FAIL`. If it passes it is reported as `PASS`
with a reminder to remove the marker. The marker is a real comment, so it counts in
line numbers.

## Updating expected files

`scripts/run_tests.sh --bless build/taz FILTER` overwrites the expected files of the
failing, non-pending tests matching FILTER with the actual output. Use it only after
reading the diff and agreeing the new output is right (typically when the compiler
settles on the wording of a diagnostic).

## Conventions checked by `scripts/quality.sh`

- Any function named `dead_*` in a `tests/run` program must not appear in the emitted C
  (SPEC 5: only functions reachable from main are emitted).
- Programs that exit with 101 (panics) are exempt from the leak check.

## Exit codes of `taz`

`taz check`: 0 = ok, 1 = diagnostics, 2 = usage error. Anything else (or a signal)
is a crash, and the fuzzer reports it.
