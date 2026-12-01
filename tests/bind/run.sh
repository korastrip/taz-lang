#!/bin/sh
# taz bind and taz.toml checks.
# usage: tests/bind/run.sh <path-to-taz>
#   1. `taz bind tests/bind/sample.h` must print sample.tz.expected on stdout and
#      sample.err.expected on stderr.
#   2. every tests/project/*/main.tz (a project with a taz.toml) must run and
#      print its expected.out.
set -u
TAZ=$1
case "$TAZ" in /*) ;; *) TAZ=$(pwd)/$TAZ ;; esac
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TAZ_HOME=$ROOT
export TAZ_HOME
TMP=$(mktemp -d 2>/dev/null || mktemp -d -t tazbind)
trap 'rm -rf "$TMP"' EXIT
TAZ_CACHE_DIR=$TMP/cache
export TAZ_CACHE_DIR
fail=0
cd "$ROOT/tests" || exit 2
"$TAZ" bind bind/sample.h >"$TMP/out" 2>"$TMP/err"
if cmp -s "$TMP/out" bind/sample.tz.expected && cmp -s "$TMP/err" bind/sample.err.expected; then
    echo "PASS bind/sample"
else
    echo "FAIL bind/sample"
    diff -u bind/sample.tz.expected "$TMP/out"
    diff -u bind/sample.err.expected "$TMP/err"
    fail=1
fi
for d in project/*/; do
    name=$(basename "$d")
    if "$TAZ" run "$d/main.tz" >"$TMP/out" 2>"$TMP/err" && cmp -s "$TMP/out" "$d/expected.out"; then
        echo "PASS project/$name"
    else
        echo "FAIL project/$name"
        cat "$TMP/err"
        diff -u "$d/expected.out" "$TMP/out"
        fail=1
    fi
done
exit $fail
