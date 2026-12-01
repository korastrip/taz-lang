#!/bin/sh
# Measures `taz run` start-up against the SPEC section 6 targets, on
# tests/bench/bench200.tz (~200 lines):
#   cold run (empty cache, compile + run): < 150 ms with TinyCC
#   cached run overhead (cached `taz run` minus running the built binary): < 10 ms
#
# usage: scripts/bench_run.sh [--strict] <path-to-taz> [runs]
#   --strict: exit 1 when a target is missed (default: report only, since shared CI
#             machines are noisy and the cold target only applies with TinyCC)
# env: CC (to build the timing helper)

set -u
STRICT=0
if [ "${1:-}" = --strict ]; then STRICT=1; shift; fi
[ $# -ge 1 ] || { echo "usage: $0 [--strict] <path-to-taz> [runs]" >&2; exit 2; }
TAZ=$1
RUNS=${2:-10}
case "$TAZ" in
    /*) ;;
    *) TAZ=$(pwd)/$TAZ ;;
esac
[ -x "$TAZ" ] || { echo "error: taz executable not found: $TAZ" >&2; exit 2; }

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TAZ_HOME=$ROOT
export TAZ_HOME
TMP=$(mktemp -d 2>/dev/null || mktemp -d -t tazbench)
trap 'rm -rf "$TMP"' EXIT
CC=${CC:-cc}
"$CC" -std=c99 -O2 -o "$TMP/timeit" "$ROOT/tests/bench/timeit.c" || exit 2

SCRIPT=$ROOT/tests/bench/bench200.tz
LINES=$(wc -l <"$SCRIPT" | tr -d ' ')
cd "$ROOT/tests/bench" || exit 2

# Correctness first.
TAZ_CACHE_DIR=$TMP/cache-check XDG_CACHE_HOME=$TMP/cache-check "$TAZ" run bench200.tz >"$TMP/out" 2>"$TMP/err"
if ! cmp -s "$TMP/out" bench200.out; then
    echo "error: bench200.tz output differs from bench200.out:" >&2
    diff -u bench200.out "$TMP/out" | head -n 20 >&2
    head -n 20 "$TMP/err" >&2
    exit 1
fi

if command -v tcc >/dev/null 2>&1; then BACKEND="tcc available"; else BACKEND="no tcc (cc fallback)"; fi

# Cold: a fresh cache directory per run.
set -- $("$TMP/timeit" -c "$TMP/cold" "$RUNS" "$TAZ" run bench200.tz)
COLD_MIN=$1; COLD_MED=$2
if [ -z "$(ls -A "$TMP/cold/0" 2>/dev/null)" ]; then
    echo "warning: taz did not write to TAZ_CACHE_DIR/XDG_CACHE_HOME; the cold numbers may be cached runs" >&2
fi

# Cached: warm a cache, then time repeated runs.
WARM=$TMP/warm
TAZ_CACHE_DIR=$WARM XDG_CACHE_HOME=$WARM "$TAZ" run bench200.tz >/dev/null 2>&1
set -- $(TAZ_CACHE_DIR=$WARM XDG_CACHE_HOME=$WARM "$TMP/timeit" "$RUNS" "$TAZ" run bench200.tz)
CACHED_MIN=$1; CACHED_MED=$2

# Native baseline: the same program built ahead of time.
if "$TAZ" build bench200.tz -o "$TMP/bench200" >"$TMP/build.log" 2>&1; then
    set -- $("$TMP/timeit" "$RUNS" "$TMP/bench200")
    NATIVE_MIN=$1; NATIVE_MED=$2
else
    echo "warning: taz build failed, overhead measured against 0 ms:" >&2
    head -n 5 "$TMP/build.log" >&2
    NATIVE_MIN=0; NATIVE_MED=0
fi

OVERHEAD=$(awk -v a="$CACHED_MED" -v b="$NATIVE_MED" 'BEGIN { printf "%.2f", a - b }')
COLD_OK=$(awk -v a="$COLD_MED" 'BEGIN { print (a < 150) ? "ok" : "MISSED" }')
OVER_OK=$(awk -v a="$OVERHEAD" 'BEGIN { print (a < 10) ? "ok" : "MISSED" }')

echo "taz run benchmark: $LINES-line script, $RUNS runs each, $BACKEND, $(uname -sm)"
echo "  cold run      min $COLD_MIN ms  median $COLD_MED ms   target < 150 ms (TinyCC): $COLD_OK"
echo "  cached run    min $CACHED_MIN ms  median $CACHED_MED ms"
echo "  native binary min $NATIVE_MIN ms  median $NATIVE_MED ms"
echo "  cached overhead (median) $OVERHEAD ms   target < 10 ms: $OVER_OK"

if [ $STRICT -eq 1 ]; then
    [ "$OVER_OK" = ok ] || exit 1
    if [ "$COLD_OK" != ok ] && command -v tcc >/dev/null 2>&1; then exit 1; fi
fi
exit 0
