#!/bin/sh
# Golden test runner for Taz. POSIX sh. See tests/README.md for the format.
#
# usage: scripts/run_tests.sh [-v] [--bless] <path-to-taz> [filter...]
#   filter: substring matched against "run/NAME" or "errors/NAME"
#   -v       print stdout/stderr of failing tests in full
#   --bless  overwrite expected files of FAILING, non-pending tests with the
#            actual output (review the result before keeping it)
# env: TAZ_TEST_TIMEOUT (seconds per test, default 30)

set -u

usage() {
    echo "usage: $0 [-v] [--bless] <path-to-taz> [filter...]" >&2
    exit 2
}

VERBOSE=0
BLESS=0
while [ $# -gt 0 ]; do
    case "$1" in
        -v) VERBOSE=1; shift ;;
        --bless) BLESS=1; shift ;;
        -h|--help) usage ;;
        *) break ;;
    esac
done
[ $# -ge 1 ] || usage
TAZ=$1
shift

case "$TAZ" in
    /*) ;;
    *) TAZ=$(pwd)/$TAZ ;;
esac
if [ ! -x "$TAZ" ]; then
    echo "error: taz executable not found: $TAZ" >&2
    exit 2
fi

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TAZ_HOME=$ROOT
export TAZ_HOME
TIMEOUT=${TAZ_TEST_TIMEOUT:-30}

TMP=$(mktemp -d 2>/dev/null || mktemp -d -t taztests)
[ -n "$TMP" ] || { echo "error: mktemp failed" >&2; exit 2; }
trap 'rm -rf "$TMP"' EXIT
trap 'rm -rf "$TMP"; exit 130' INT TERM
# Private compile cache so tests never touch (or depend on) the user's cache.
TAZ_CACHE_DIR=$TMP/cache
XDG_CACHE_HOME=$TMP/cache
export TAZ_CACHE_DIR XDG_CACHE_HOME

# Taz programs write "\n" on every OS (stdout is in binary mode on Windows),
# so output is compared byte for byte everywhere (str_escapes prints a "\r").
STRIP_CR=0

if [ -t 1 ]; then
    C_RED=$(printf '\033[31m'); C_GRN=$(printf '\033[32m')
    C_YEL=$(printf '\033[33m'); C_OFF=$(printf '\033[0m')
else
    C_RED=; C_GRN=; C_YEL=; C_OFF=
fi

PASS=0; FAIL=0; SKIP=0; NOWPASS=0
FAILED_LIST=
NOWPASS_LIST=

# run_timeout SECS IN OUT ERR cmd... ; sets RC (124 on timeout)
run_timeout() {
    _t=$1; _in=$2; _out=$3; _err=$4
    shift 4
    rm -f "$TMP/timedout"
    "$@" <"$_in" >"$_out" 2>"$_err" &
    _pid=$!
    (
        _n=0
        while [ $_n -lt "$_t" ]; do
            sleep 1
            kill -0 $_pid 2>/dev/null || exit 0
            _n=$((_n + 1))
        done
        : >"$TMP/timedout"
        kill -9 $_pid 2>/dev/null
    ) >/dev/null 2>&1 &
    _wd=$!
    wait $_pid
    RC=$?
    kill $_wd 2>/dev/null
    wait $_wd 2>/dev/null
    if [ -f "$TMP/timedout" ]; then RC=124; fi
    if [ $STRIP_CR -eq 1 ]; then
        tr -d '\r' <"$_out" >"$_out.lf" && mv "$_out.lf" "$_out"
        tr -d '\r' <"$_err" >"$_err.lf" && mv "$_err.lf" "$_err"
    fi
}

matches_filter() {
    [ $# -gt 1 ] || return 0
    _name=$1
    shift
    for _f in "$@"; do
        case "$_name" in
            *"$_f"*) return 0 ;;
        esac
    done
    return 1
}

# NAME.requires lists C headers a test needs (one per line, e.g. sqlite3.h).
# Prints the first one the C compiler cannot find; the test is then skipped.
missing_requirement() {
    [ -f "$1" ] || return 0
    _cc=${TAZ_CC:-}
    if [ -z "$_cc" ]; then
        for _c in tcc cc gcc clang; do
            if command -v "$_c" >/dev/null 2>&1; then _cc=$_c; break; fi
        done
    fi
    [ -n "$_cc" ] || return 0
    while IFS= read -r _h || [ -n "$_h" ]; do
        _h=$(printf '%s' "$_h" | tr -d '\r ')
        [ -n "$_h" ] || continue
        printf '#include <%s>\n' "$_h" >"$TMP/req.c"
        if ! "$_cc" -E "$TMP/req.c" >/dev/null 2>&1; then
            echo "$_h"
            return 0
        fi
    done <"$1"
}

pending_reason() {
    # First line "// pending: reason" (after an optional shebang line).
    sed -n '1,2p' "$1" | sed -n 's|^// *pending: *||p' | head -n 1
}

show_diff() {
    # show_diff LABEL EXPECTED ACTUAL
    echo "    --- $1: expected / +++ actual"
    diff -u "$2" "$3" | sed '1,2d; s/^/    /' | head -n 60
}

report() {
    # report NAME STATUS(0 ok) PENDING_REASON DETAILS_FILE
    _name=$1; _ok=$2; _pend=$3; _det=$4
    if [ -n "$_pend" ]; then
        if [ "$_ok" -eq 0 ]; then
            NOWPASS=$((NOWPASS + 1)); PASS=$((PASS + 1))
            NOWPASS_LIST="$NOWPASS_LIST $_name"
            echo "${C_GRN}PASS${C_OFF} $_name (pending marker can be removed)"
        else
            SKIP=$((SKIP + 1))
            echo "${C_YEL}SKIP${C_OFF} $_name (pending: $_pend)"
        fi
        return
    fi
    if [ "$_ok" -eq 0 ]; then
        PASS=$((PASS + 1))
        echo "${C_GRN}PASS${C_OFF} $_name"
    else
        FAIL=$((FAIL + 1))
        FAILED_LIST="$FAILED_LIST $_name"
        echo "${C_RED}FAIL${C_OFF} $_name"
        cat "$_det"
    fi
}

run_test() {
    # run_test FILE.tz
    _src=$1
    _dir=$(dirname "$_src")
    _base=$(basename "$_src" .tz)
    _name="run/$_base"
    matches_filter "$_name" ${FILTERS:+$FILTERS} || return 0
    _pend=$(pending_reason "$_src")
    _miss=$(missing_requirement "$_dir/$_base.requires")
    if [ -n "$_miss" ]; then
        SKIP=$((SKIP + 1))
        echo "${C_YEL}SKIP${C_OFF} $_name (needs $_miss)"
        return 0
    fi
    _det=$TMP/details
    : >"$_det"
    _ok=0

    _stdin=/dev/null
    [ -f "$_dir/$_base.stdin" ] && _stdin=$_dir/$_base.stdin
    _code=0
    [ -f "$_dir/$_base.code" ] && _code=$(tr -d ' \r\n' <"$_dir/$_base.code")

    # Arguments: one per line in NAME.args (allows spaces inside an argument).
    set --
    if [ -f "$_dir/$_base.args" ]; then
        while IFS= read -r _a || [ -n "$_a" ]; do
            set -- "$@" "$_a"
        done <"$_dir/$_base.args"
    fi

    (cd "$_dir" && run_timeout "$TIMEOUT" "$_stdin" "$TMP/out" "$TMP/err" \
        "$TAZ" run "$_base.tz" "$@"; echo "$RC" >"$TMP/rc")
    RC=$(cat "$TMP/rc")

    if [ "$RC" -eq 124 ]; then
        _ok=1
        echo "    timed out after ${TIMEOUT}s" >>"$_det"
    else
        if [ "$RC" != "$_code" ]; then
            _ok=1
            echo "    exit code: expected $_code, got $RC" >>"$_det"
        fi
        if [ -f "$_dir/$_base.out" ]; then
            if ! cmp -s "$_dir/$_base.out" "$TMP/out"; then
                _ok=1
                show_diff stdout "$_dir/$_base.out" "$TMP/out" >>"$_det"
            fi
        elif [ -s "$TMP/out" ]; then
            _ok=1
            echo "    no $_base.out file but the program printed:" >>"$_det"
            sed 's/^/    | /' "$TMP/out" | head -n 20 >>"$_det"
        fi
        if [ -f "$_dir/$_base.err" ]; then
            if ! cmp -s "$_dir/$_base.err" "$TMP/err"; then
                _ok=1
                show_diff stderr "$_dir/$_base.err" "$TMP/err" >>"$_det"
            fi
        elif [ "$RC" != "$_code" ] && [ -s "$TMP/err" ]; then
            echo "    stderr:" >>"$_det"
            sed 's/^/    | /' "$TMP/err" | head -n 30 >>"$_det"
        fi
    fi
    # shebang_* tests are also executed directly (./NAME.tz) with taz on PATH;
    # stdout and exit code must match (stderr paths may differ).
    case "$_base" in
        shebang_*)
            if [ $STRIP_CR -eq 0 ] && [ "$RC" -ne 124 ]; then
                mkdir -p "$TMP/sb"
                cp "$_src" "$TMP/sb/$_base.tz"
                chmod +x "$TMP/sb/$_base.tz"
                mkdir -p "$TMP/bin"
                ln -sf "$TAZ" "$TMP/bin/taz"
                (cd "$TMP/sb" && PATH="$TMP/bin:$PATH" run_timeout "$TIMEOUT" "$_stdin" \
                    "$TMP/out2" "$TMP/err2" "./$_base.tz" "$@"; echo "$RC" >"$TMP/rc2")
                _rc2=$(cat "$TMP/rc2")
                if [ "$_rc2" != "$_code" ]; then
                    _ok=1
                    echo "    ./$_base.tz: exit code: expected $_code, got $_rc2" >>"$_det"
                    sed 's/^/    | /' "$TMP/err2" | head -n 10 >>"$_det"
                fi
                if [ -f "$_dir/$_base.out" ] && ! cmp -s "$_dir/$_base.out" "$TMP/out2"; then
                    _ok=1
                    show_diff "stdout of ./$_base.tz" "$_dir/$_base.out" "$TMP/out2" >>"$_det"
                fi
            fi
            ;;
    esac
    if [ $_ok -ne 0 ] && [ $VERBOSE -eq 1 ]; then
        { echo "    full stdout:"; sed 's/^/    | /' "$TMP/out"
          echo "    full stderr:"; sed 's/^/    | /' "$TMP/err"; } >>"$_det"
    fi
    if [ $_ok -ne 0 ] && [ $BLESS -eq 1 ] && [ -z "$_pend" ] && [ "$RC" -ne 124 ]; then
        cp "$TMP/out" "$_dir/$_base.out"
        if [ "$RC" -ne 0 ]; then
            echo "$RC" >"$_dir/$_base.code"
            cp "$TMP/err" "$_dir/$_base.err"
        fi
        echo "    (blessed: expected files overwritten)" >>"$_det"
    fi
    report "$_name" $_ok "$_pend" "$_det"
}

error_test() {
    _src=$1
    _dir=$(dirname "$_src")
    _base=$(basename "$_src" .tz)
    _name="errors/$_base"
    matches_filter "$_name" ${FILTERS:+$FILTERS} || return 0
    _pend=$(pending_reason "$_src")
    _det=$TMP/details
    : >"$_det"
    _ok=0

    (cd "$_dir" && run_timeout "$TIMEOUT" /dev/null "$TMP/out" "$TMP/err" \
        "$TAZ" check "$_base.tz"; echo "$RC" >"$TMP/rc")
    RC=$(cat "$TMP/rc")

    if [ "$RC" -eq 124 ]; then
        _ok=1
        echo "    timed out after ${TIMEOUT}s" >>"$_det"
    else
        if [ "$RC" -eq 0 ]; then
            _ok=1
            echo "    taz check exited 0, expected a diagnostic" >>"$_det"
        elif [ "$RC" -ne 1 ]; then
            _ok=1
            echo "    taz check exited $RC (diagnostics must exit 1; >1 suggests a crash)" >>"$_det"
        fi
        if [ -f "$_dir/$_base.err" ]; then
            if ! cmp -s "$_dir/$_base.err" "$TMP/err"; then
                _ok=1
                show_diff stderr "$_dir/$_base.err" "$TMP/err" >>"$_det"
            fi
        else
            _ok=1
            echo "    missing $_base.err" >>"$_det"
        fi
    fi
    if [ $_ok -ne 0 ] && [ $BLESS -eq 1 ] && [ -z "$_pend" ] && [ "$RC" -eq 1 ]; then
        cp "$TMP/err" "$_dir/$_base.err"
        echo "    (blessed: expected file overwritten)" >>"$_det"
    fi
    report "$_name" $_ok "$_pend" "$_det"
}

FILTERS="$*"
for f in "$ROOT"/tests/run/*.tz; do
    [ -f "$f" ] && run_test "$f"
done
RUN_PASS=$PASS; RUN_FAIL=$FAIL; RUN_SKIP=$SKIP
for f in "$ROOT"/tests/errors/*.tz; do
    [ -f "$f" ] && error_test "$f"
done
ERR_PASS=$((PASS - RUN_PASS)); ERR_FAIL=$((FAIL - RUN_FAIL)); ERR_SKIP=$((SKIP - RUN_SKIP))

echo
echo "run:    $RUN_PASS passed, $RUN_FAIL failed, $RUN_SKIP skipped"
echo "errors: $ERR_PASS passed, $ERR_FAIL failed, $ERR_SKIP skipped"
if [ $NOWPASS -gt 0 ]; then
    echo "pending tests that now pass (remove the marker):$NOWPASS_LIST"
fi
if [ $FAIL -gt 0 ]; then
    echo "${C_RED}FAILED${C_OFF} ($FAIL):$FAILED_LIST"
    exit 1
fi
echo "${C_GRN}OK${C_OFF}: $PASS passed, $SKIP skipped"
exit 0
