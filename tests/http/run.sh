#!/bin/sh
# tz/http against a local server (tests/http/server.py).
# usage: tests/http/run.sh <path-to-taz>   (skipped without python3 or libcurl)
set -u
TAZ=$1
case "$TAZ" in /*) ;; *) TAZ=$(pwd)/$TAZ ;; esac
DIR=$(cd "$(dirname "$0")" && pwd)
TAZ_HOME=$(cd "$DIR/../.." && pwd)
export TAZ_HOME
if ! command -v python3 >/dev/null 2>&1; then
    echo "SKIP http/client (needs python3)"; exit 0
fi
printf '#include <curl/curl.h>\n' >"${TMPDIR:-/tmp}/tz_curl_probe.c"
if ! ${CC:-cc} -E "${TMPDIR:-/tmp}/tz_curl_probe.c" >/dev/null 2>&1; then
    echo "SKIP http/client (needs libcurl headers)"; exit 0
fi
TMP=$(mktemp -d 2>/dev/null || mktemp -d -t tazhttp)
TAZ_CACHE_DIR=$TMP/cache
export TAZ_CACHE_DIR
python3 "$DIR/server.py" >"$TMP/port" &
SRV=$!
trap 'kill $SRV 2>/dev/null; wait $SRV 2>/dev/null; rm -rf "$TMP"' EXIT
i=0
# python3 can take several seconds to start on a cold CI runner
while [ ! -s "$TMP/port" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i + 1)); done
PORT=$(head -n 1 "$TMP/port")
if [ -z "$PORT" ]; then
    echo "FAIL http/client (the test server did not start within 30 s)"
    exit 1
fi
if "$TAZ" run "$DIR/client.tz" "$PORT" 2>&1 | sed -e "s/127.0.0.1:$PORT/127.0.0.1:PORT/g" -e 's/: error \(.*\) (.*)$/: error \1/'  >"$TMP/out" &&
    cmp -s "$DIR/client.expected" "$TMP/out"; then
    echo "PASS http/client"
else
    echo "FAIL http/client"
    diff -u "$DIR/client.expected" "$TMP/out"
    exit 1
fi
