#!/bin/sh
# Fuzz `taz check` with random and mutated sources (see fuzz/tzfuzz.c).
#
# usage: scripts/fuzz.sh <path-to-taz> [iterations] [seed]
#
# 1. Builds fuzz/tzfuzz with the system C compiler (into $FUZZ_BUILD, default build/fuzz-tool).
# 2. Replays every saved crash in fuzz/crashes/*.tz (regressions).
# 3. Runs <iterations> (default 2000) generated inputs; new failures are saved to
#    fuzz/crashes/crash-<seed>-<iteration>.tz with a .txt reason next to them.
#
# For memory errors to be caught, fuzz a sanitizer build of the compiler:
#   make BUILD=build/fuzz CFLAGS_EXTRA="-fsanitize=address,undefined -fno-sanitize-recover=all -g -O1"
#   scripts/fuzz.sh build/fuzz/taz 20000
# env: FUZZ_TIMEOUT (seconds per input, default 10), CC

set -u
[ $# -ge 1 ] || { echo "usage: $0 <path-to-taz> [iterations] [seed]" >&2; exit 2; }
TAZ=$1
ITER=${2:-2000}
SEED=${3:-}
case "$TAZ" in
    /*) ;;
    *) TAZ=$(pwd)/$TAZ ;;
esac
[ -x "$TAZ" ] || { echo "error: taz executable not found: $TAZ" >&2; exit 2; }

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TAZ_HOME=$ROOT
export TAZ_HOME
OUT=${FUZZ_BUILD:-$ROOT/build/fuzz-tool}
CC=${CC:-cc}
mkdir -p "$OUT"
if [ ! -x "$OUT/tzfuzz" ] || [ "$ROOT/fuzz/tzfuzz.c" -nt "$OUT/tzfuzz" ]; then
    "$CC" -std=c99 -O2 -Wall -Wextra -o "$OUT/tzfuzz" "$ROOT/fuzz/tzfuzz.c" || exit 2
fi

# Sanitizer reports must end the process with a signal or show up on stderr; leaks
# in the compiler process itself are not fuzzing failures.
ASAN_OPTIONS=abort_on_error=1:detect_leaks=0:allocator_may_return_null=1
UBSAN_OPTIONS=abort_on_error=1:print_stacktrace=1
export ASAN_OPTIONS UBSAN_OPTIONS

status=0
if ls "$ROOT"/fuzz/crashes/*.tz >/dev/null 2>&1; then
    echo "== replaying saved crashes"
    "$OUT/tzfuzz" -r -t "${FUZZ_TIMEOUT:-10}" "$TAZ" "$ROOT"/fuzz/crashes/*.tz || status=1
fi

echo "== fuzzing"
set -- -n "$ITER" -t "${FUZZ_TIMEOUT:-10}" -o "$ROOT/fuzz/crashes"
[ -n "$SEED" ] && set -- "$@" -s "$SEED"
"$OUT/tzfuzz" "$@" "$TAZ" "$ROOT"/tests/run/*.tz "$ROOT"/tests/errors/*.tz \
    "$ROOT"/examples/*.tz || status=1
exit $status
