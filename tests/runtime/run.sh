#!/bin/sh
# Builds and runs the stdlib C unit tests with strict flags and sanitizers.
# usage: tests/runtime/run.sh [stub|real]
#   stub (default): link against tests/runtime/stub_runtime.c (counts leaks)
#   real: link against runtime/tz_runtime.c once the compiler agent ships it
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
MODE=${1:-stub}
OUT=${TMPDIR:-/tmp}/tz_stdlib_test.$$
mkdir -p "$OUT/tzstd"
trap 'rm -rf "$OUT"' EXIT
CC=${CC:-cc}
FLAGS="-std=c99 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
MODS="io fs string math os time json sqlite chaos"
SRCS="$ROOT/runtime/platform_posix.c $ROOT/runtime/platform_win32.c"
for m in $MODS; do SRCS="$SRCS $ROOT/runtime/tz_$m.c"; done
if [ "$MODE" = real ]; then
    RT="$ROOT/runtime/tz_runtime.c $ROOT/tests/runtime/live_real.c"
else
    RT="$ROOT/tests/runtime/stub_runtime.c"
fi
LIBS="-lsqlite3 -lm"
$CC $FLAGS -I"$ROOT/runtime" -I"$ROOT/tests/runtime" -o "$OUT/test_stdlib" \
    "$ROOT/tests/runtime/test_stdlib.c" $SRCS $RT $LIBS
# Chaos compiled out: the header alone must compile cleanly with TZ_CHAOS=0.
$CC $FLAGS -DTZ_CHAOS=0 -I"$ROOT/runtime" -c -o "$OUT/chaos_off.o" "$ROOT/runtime/tz_chaos.c"
$CC $FLAGS -DTZ_CHAOS=0 -I"$ROOT/runtime" -c -o "$OUT/chaos_off_test.o" "$ROOT/tests/runtime/test_chaos_off.c"
"$OUT/test_stdlib" "$OUT/tzstd" "first arg" "é"
