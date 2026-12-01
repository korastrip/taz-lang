#!/bin/sh
# taz lsp: replays tests/lsp/session.py and compares with session.expected.
# usage: tests/lsp/run.sh <path-to-taz>   (skipped when python3 is missing)
set -u
TAZ=$1
case "$TAZ" in /*) ;; *) TAZ=$(pwd)/$TAZ ;; esac
DIR=$(cd "$(dirname "$0")" && pwd)
TAZ_HOME=$(cd "$DIR/../.." && pwd)
export TAZ_HOME
if ! command -v python3 >/dev/null 2>&1; then
    echo "SKIP lsp/session (needs python3)"
    exit 0
fi
TMP=$(mktemp -d 2>/dev/null || mktemp -d -t tazlsp)
trap 'rm -rf "$TMP"' EXIT
TAZ_CACHE_DIR=$TMP
export TAZ_CACHE_DIR
if python3 "$DIR/session.py" "$TAZ" >"$TMP/out" 2>&1 && cmp -s "$DIR/session.expected" "$TMP/out"; then
    echo "PASS lsp/session"
else
    echo "FAIL lsp/session"
    diff -u "$DIR/session.expected" "$TMP/out"
    exit 1
fi
