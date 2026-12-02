#!/bin/sh
# C quality checks on the code emitted for every tests/run program (SPEC section 5).
#
# usage: scripts/quality.sh <path-to-taz> [filter...]
#
# For each tests/run/NAME.tz:
#   1. `taz emit` twice into two directories: the outputs must be byte-identical.
#   2. Static checks on the emitted C (heuristic greps, see check_static below):
#      no __builtin / __attribute__ / asm / typeof / statement expressions ({ ... }),
#      no plain int/long/short/unsigned in generated module files (int main(int argc,
#      char **argv) is allowed), 4-space indentation and no tabs, a /* file.tz:N */
#      comment right before every function definition, and no function named dead_*
#      (tests mark unreachable functions with that prefix).
#   3. Compile with every available C compiler (gcc, clang; cl on Windows) at
#      -std=c99 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror (-O0 and -O2),
#      MSVC: /W4 /WX.
#   4. Build with -fsanitize=address,undefined -fno-sanitize-recover=all, run, and
#      check stdout and exit code still match and no sanitizer report was printed.
#   5. When valgrind exists: run under valgrind --leak-check=full --error-exitcode
#      (leak check disabled for tests expected to panic with exit code 101).
#
# env: QUALITY_CC="gcc clang"  compilers to use (default: whatever exists)
#      QUALITY_NO_SAN=1         skip the sanitizer step
#      QUALITY_NO_VALGRIND=1    skip valgrind even if installed
#      TAZ_TEST_TIMEOUT         seconds per program run (default 60)

set -u

[ $# -ge 1 ] || { echo "usage: $0 <path-to-taz> [filter...]" >&2; exit 2; }
TAZ=$1
shift
case "$TAZ" in
    /*) ;;
    *) TAZ=$(pwd)/$TAZ ;;
esac
[ -x "$TAZ" ] || { echo "error: taz executable not found: $TAZ" >&2; exit 2; }

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TAZ_HOME=$ROOT
export TAZ_HOME
TIMEOUT=${TAZ_TEST_TIMEOUT:-60}
FILTERS="$*"

TMP=$(mktemp -d 2>/dev/null || mktemp -d -t tazquality)
[ -n "$TMP" ] || { echo "error: mktemp failed" >&2; exit 2; }
trap 'rm -rf "$TMP"' EXIT
trap 'rm -rf "$TMP"; exit 130' INT TERM
TAZ_CACHE_DIR=$TMP/cache
XDG_CACHE_HOME=$TMP/cache
export TAZ_CACHE_DIR XDG_CACHE_HOME

WINDOWS=0
case "$(uname -s 2>/dev/null)" in
    MINGW*|MSYS*|CYGWIN*) WINDOWS=1 ;;
esac
EXE=
[ $WINDOWS -eq 1 ] && EXE=.exe

STRICT="-std=c99 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
DEFS="-DTZ_CHAOS=1"

# ---- compiler detection -------------------------------------------------------
is_clang() { "$1" --version 2>/dev/null | grep -qi clang; }
if [ -n "${QUALITY_CC:-}" ]; then
    CCS=$QUALITY_CC
else
    CCS=
    if command -v gcc >/dev/null 2>&1 && ! is_clang gcc; then CCS="gcc"; fi
    for v in 15 14 13 12; do
        if [ -z "$CCS" ] && command -v gcc-$v >/dev/null 2>&1; then CCS="gcc-$v"; fi
    done
    if command -v clang >/dev/null 2>&1; then CCS="$CCS clang"; fi
    if [ $WINDOWS -eq 1 ] && command -v cl >/dev/null 2>&1; then CCS="$CCS cl"; fi
    if [ -z "$CCS" ] && command -v cc >/dev/null 2>&1; then CCS=cc; fi
fi
[ -n "$CCS" ] || { echo "error: no C compiler found" >&2; exit 2; }

SANCC=
if [ "${QUALITY_NO_SAN:-0}" != 1 ] && [ $WINDOWS -eq 0 ]; then
    printf 'int main(void) { return 0; }\n' >"$TMP/probe.c"
    for c in clang $CCS; do
        [ "$c" = cl ] && continue
        if "$c" $SAN "$TMP/probe.c" -o "$TMP/probe" >/dev/null 2>&1 && "$TMP/probe"; then
            SANCC=$c
            break
        fi
    done
fi
VALGRIND=
if [ "${QUALITY_NO_VALGRIND:-0}" != 1 ] && command -v valgrind >/dev/null 2>&1; then
    VALGRIND=valgrind
fi
LIBS=
[ $WINDOWS -eq 0 ] && LIBS=-lm

echo "compilers: $CCS"
echo "sanitizers: ${SANCC:-none}   valgrind: ${VALGRIND:-none}"
case "$(uname -s)" in
    Linux) ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ;;
    *) ASAN_OPTIONS=abort_on_error=0 ;;
esac
UBSAN_OPTIONS=print_stacktrace=1
export ASAN_OPTIONS UBSAN_OPTIONS

# ---- helpers -----------------------------------------------------------------
run_timeout() {
    # run_timeout SECS IN OUT ERR cmd... ; sets RC (124 on timeout)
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
    [ -f "$TMP/timedout" ] && RC=124
}

matches_filter() {
    [ -n "$FILTERS" ] || return 0
    for _f in $FILTERS; do
        case "$1" in *"$_f"*) return 0 ;; esac
    done
    return 1
}

is_runtime_file() {
    # Files that come from runtime/ (as opposed to generated module code).
    [ -f "$ROOT/runtime/$(basename "$1")" ]
}

note() { echo "    $*" >>"$DET"; }

# Static checks over one emitted directory. Appends problems to $DET.
check_static() {
    _d=$1
    _bad=0
    for _f in "$_d"/*.c "$_d"/*.h; do
        [ -f "$_f" ] || continue
        _b=$(basename "$_f")
        # Forbidden extensions, in every file (runtime included). String literals are
        # stripped first so Taz strings like "({" do not trigger.
        _hits=$(sed -E 's/"([^"\\]|\\.)*"/""/g' "$_f" |
            grep -nE '__builtin|__attribute__|__typeof__|typeof[[:space:]]*\(|(^|[^A-Za-z0-9_])(__)?asm(__)?[[:space:]]*\(|\(\{|__extension__|#[[:space:]]*pragma[[:space:]]+GCC' | head -n 5)
        if [ -n "$_hits" ]; then
            note "$_b: compiler extension:"
            echo "$_hits" | sed 's/^/      /' >>"$DET"
            _bad=1
        fi
        is_runtime_file "$_f" && continue
        # Plain C integer types in generated code (heuristic: strings and comments
        # stripped; "int main(int argc, char **argv)" allowed).
        _hits=$(sed -E 's/"([^"\\]|\\.)*"/""/g; s|/\*.*\*/||g; s|//.*$||' "$_f" |
            grep -nE '(^|[^A-Za-z0-9_])(int|long|short|unsigned|signed)([^A-Za-z0-9_]|$)' |
            grep -vE 'int main\(int argc, char \*\*argv\)' | head -n 5)
        if [ -n "$_hits" ]; then
            note "$_b: plain C integer type in generated code (use stdint.h types):"
            echo "$_hits" | sed 's/^/      /' >>"$DET"
            _bad=1
        fi
        # Indentation: spaces only, multiples of 4 (block comment continuation
        # lines " * ..." excepted).
        _hits=$(awk '
            /^[ \t]*$/ { next }
            {
                match($0, /^[ \t]*/)
                lead = substr($0, 1, RLENGTH)
                rest = substr($0, RLENGTH + 1)
                if (index(lead, "\t") > 0) { print FNR ": tab in indentation"; next }
                if (substr(rest, 1, 1) == "*") next
                if (RLENGTH % 4 != 0) print FNR ": indentation of " RLENGTH " spaces"
            }' "$_f" | head -n 5)
        if [ -n "$_hits" ]; then
            note "$_b: indentation is not 4 spaces:"
            echo "$_hits" | sed 's/^/      /' >>"$DET"
            _bad=1
        fi
        # Source comment before every function definition.
        case "$_b" in *.c) ;; *) continue ;; esac
        _hits=$(awk '
            function isdef(line, nextl) {
                if (line !~ /^[A-Za-z_]/) return 0
                if (line ~ /^(typedef|struct|union|enum|extern|#|if|else|for|while|do|switch|return)[^A-Za-z0-9_]/) return 0
                if (line !~ /\(/) return 0
                if (line ~ /;[ \t]*$/ || line ~ /=/) return 0
                if (line ~ /\{[ \t]*$/) return 1
                if (nextl ~ /^\{[ \t]*$/) return 1
                return 0
            }
            { lines[NR] = $0 }
            END {
                prev = ""
                for (i = 1; i <= NR; i++) {
                    l = lines[i]
                    if (isdef(l, lines[i + 1])) {
                        if (l ~ /(^|[ *])main\(/ || l ~ /tz_(list|map|opt|res)_/) { prev = l; continue }
                        if (prev !~ /^\/\* .*\.tz:[0-9]+ \*\/$/)
                            print i ": " l
                    }
                    if (l !~ /^[ \t]*$/) prev = l
                }
            }' "$_f" | head -n 5)
        if [ -n "$_hits" ]; then
            note "$_b: function without a /* file.tz:N */ comment right before it:"
            echo "$_hits" | sed 's/^/      /' >>"$DET"
            _bad=1
        fi
    done
    return $_bad
}

# ---- per test ----------------------------------------------------------------
# Programs run from tests/run like in run_tests.sh (std_os checks the cwd).
cd "$ROOT/tests/run" || exit 2
PASS=0; FAIL=0; SKIP=0
FAILED_LIST=

for src in "$ROOT"/tests/run/*.tz; do
    [ -f "$src" ] || continue
    base=$(basename "$src" .tz)
    matches_filter "run/$base" || continue
    pend=$(sed -n '1,2p' "$src" | sed -n 's|^// *pending: *||p' | head -n 1)
    # NAME.requires: C headers the test needs; skip when the compiler lacks one.
    miss=
    if [ -f "$ROOT/tests/run/$base.requires" ]; then
        qcc=$(echo $CCS | awk '{print $1}')
        while IFS= read -r h || [ -n "$h" ]; do
            h=$(printf '%s' "$h" | tr -d '\r ')
            [ -n "$h" ] || continue
            printf '#include <%s>\n' "$h" >"$TMP/req.c"
            if [ "$qcc" = cl ]; then
                cl -nologo -E "$TMP/req.c" >/dev/null 2>&1 || { miss=$h; break; }
            elif ! "$qcc" -E "$TMP/req.c" >/dev/null 2>&1; then miss=$h; break; fi
        done <"$ROOT/tests/run/$base.requires"
    fi
    if [ -n "$miss" ]; then
        SKIP=$((SKIP + 1)); echo "SKIP run/$base (needs $miss)"; continue
    fi
    W=$TMP/$base
    mkdir -p "$W/a" "$W/b"
    DET=$W/details
    : >"$DET"
    ok=0

    stdin=/dev/null
    [ -f "$ROOT/tests/run/$base.stdin" ] && stdin=$ROOT/tests/run/$base.stdin
    code=0
    [ -f "$ROOT/tests/run/$base.code" ] && code=$(tr -d ' \r\n' <"$ROOT/tests/run/$base.code")
    set --
    if [ -f "$ROOT/tests/run/$base.args" ]; then
        while IFS= read -r a || [ -n "$a" ]; do set -- "$@" "$a"; done <"$ROOT/tests/run/$base.args"
    fi

    # 1. emit + determinism
    if ! (cd "$ROOT/tests/run" && "$TAZ" emit "$base.tz" -o "$W/a" >"$W/emit.log" 2>&1); then
        if [ -n "$pend" ]; then
            SKIP=$((SKIP + 1)); echo "SKIP run/$base (pending: $pend)"; continue
        fi
        note "taz emit failed:"; sed 's/^/      /' "$W/emit.log" | head -n 20 >>"$DET"
        FAIL=$((FAIL + 1)); FAILED_LIST="$FAILED_LIST $base"
        echo "FAIL run/$base"; cat "$DET"; continue
    fi
    (cd "$ROOT/tests/run" && "$TAZ" emit "$base.tz" -o "$W/b" >/dev/null 2>&1)
    if ! diff -r "$W/a" "$W/b" >"$W/det.diff" 2>&1; then
        ok=1; note "emit is not deterministic:"; head -n 20 "$W/det.diff" | sed 's/^/      /' >>"$DET"
    fi
    if ! ls "$W/a"/*.c >/dev/null 2>&1; then
        ok=1; note "taz emit produced no .c file in the output directory"
    fi

    # 2. static checks
    check_static "$W/a" || ok=1
    for fn in $(sed -n 's/^[[:space:]]*\(pub[[:space:]]\{1,\}\)\{0,1\}fn[[:space:]]\{1,\}\(dead_[A-Za-z0-9_]*\).*/\2/p' "$src"); do
        if grep -l "$fn" "$W/a"/*.c "$W/a"/*.h >/dev/null 2>&1; then
            ok=1; note "unreachable function $fn was emitted"
        fi
    done

    # Sources to compile: everything emitted; if the runtime was not copied
    # (see coord/REQUESTS.md), fall back to runtime/ in the repo.
    SRCS=$(ls "$W/a"/*.c 2>/dev/null | tr '\n' ' ')
    INC="-I$W/a"
    if [ ! -f "$W/a/tz_runtime.c" ]; then
        INC="$INC -I$ROOT/runtime"
        for r in "$ROOT"/runtime/tz_*.c; do
            [ -f "$r" ] || continue
            h=$(basename "$r" .c).h
            if [ "$h" = tz_runtime.h ] || grep -q "\"$h\"" "$W/a"/*.c "$W/a"/*.h 2>/dev/null; then
                SRCS="$SRCS $r"
            fi
        done
        for r in "$ROOT"/runtime/platform_*.c; do
            [ -f "$r" ] || continue
            case "$(basename "$r")" in
                *win*) [ $WINDOWS -eq 1 ] && SRCS="$SRCS $r" ;;
                *) [ $WINDOWS -eq 0 ] && SRCS="$SRCS $r" ;;
            esac
        done
    fi
    LINK=$LIBS
    if grep -q 'sqlite3\.h' "$W/a"/*.c "$W/a"/*.h 2>/dev/null; then LINK="$LINK -lsqlite3"; fi
    if grep -q 'curl/curl\.h' "$W/a"/*.c 2>/dev/null; then LINK="$LINK -lcurl"; fi

    # 3. strict compilation with every compiler
    if [ -n "$SRCS" ]; then
    for c in $CCS; do
        if [ "$c" = cl ]; then
            CLSRCS=$SRCS; CLINC=$INC
            if command -v cygpath >/dev/null 2>&1; then
                CLSRCS=$(for x in $SRCS; do cygpath -m "$x"; done | tr '\n' ' ')
                CLINC=$(for x in $INC; do echo "-I$(cygpath -m "${x#-I}")"; done | tr '\n' ' ')
            fi
            if ! (cd "$W" && cl -nologo -W4 -WX -std:c11 -D_CRT_SECURE_NO_WARNINGS $DEFS $CLINC $CLSRCS -Fe:"prog_cl.exe" >"$W/cc.log" 2>&1); then
                ok=1; note "cl -W4 -WX failed:"; grep -v '^[A-Za-z_0-9]*\.c$' "$W/cc.log" | head -n 20 | sed 's/^/      /' >>"$DET"
                continue
            fi
            run_timeout "$TIMEOUT" "$stdin" "$W/out" "$W/err" "$W/prog_cl.exe" "$@"
            if [ "$RC" != "$code" ] || { [ -f "$ROOT/tests/run/$base.out" ] && ! cmp -s "$ROOT/tests/run/$base.out" "$W/out"; }; then
                ok=1; note "MSVC build: wrong output or exit code ($RC, expected $code)"
            fi
            continue
        fi
        for opt in -O0 -O2; do
            if ! "$c" $STRICT $opt $DEFS $INC $SRCS $LINK -o "$W/prog_$c$EXE" >"$W/cc.log" 2>&1; then
                ok=1; note "$c $opt strict build failed:"; head -n 30 "$W/cc.log" | sed 's/^/      /' >>"$DET"
                break
            fi
        done
    done

    # 4. sanitizers
    if [ -n "$SANCC" ]; then
        if "$SANCC" -std=c99 -g -O1 $SAN $DEFS $INC $SRCS $LINK -o "$W/prog_san" >"$W/cc.log" 2>&1; then
            run_timeout "$TIMEOUT" "$stdin" "$W/out" "$W/err" "$W/prog_san" "$@"
            if grep -qE 'Sanitizer|runtime error:' "$W/err"; then
                ok=1; note "sanitizer report:"; head -n 30 "$W/err" | sed 's/^/      /' >>"$DET"
            elif [ "$RC" != "$code" ]; then
                ok=1; note "sanitized run: exit code $RC, expected $code"; head -n 10 "$W/err" | sed 's/^/      /' >>"$DET"
            fi
            if [ -f "$ROOT/tests/run/$base.out" ] && ! cmp -s "$ROOT/tests/run/$base.out" "$W/out"; then
                ok=1; note "sanitized run: stdout differs from $base.out"
                diff -u "$ROOT/tests/run/$base.out" "$W/out" | sed '1,2d' | head -n 20 | sed 's/^/      /' >>"$DET"
            fi
        else
            ok=1; note "$SANCC sanitizer build failed:"; head -n 20 "$W/cc.log" | sed 's/^/      /' >>"$DET"
        fi
    fi

    # 5. valgrind
    if [ -n "$VALGRIND" ]; then
        vc=$(echo $CCS | awk '{print $1}')
        if "$vc" -std=c99 -g -O0 $DEFS $INC $SRCS $LINK -o "$W/prog_vg" >"$W/cc.log" 2>&1; then
            leak="--leak-check=full --errors-for-leak-kinds=definite,indirect,possible"
            [ "$code" = 101 ] && leak="--leak-check=no"
            run_timeout "$TIMEOUT" "$stdin" "$W/out" "$W/err" \
                valgrind -q $leak --error-exitcode=99 "$W/prog_vg" "$@"
            if [ "$RC" = 99 ] || grep -q '^==[0-9]*==' "$W/err"; then
                ok=1; note "valgrind report:"; grep '^==' "$W/err" | head -n 30 | sed 's/^/      /' >>"$DET"
            elif [ "$RC" != "$code" ]; then
                ok=1; note "valgrind run: exit code $RC, expected $code"
            fi
        fi
    fi
    fi

    if [ $ok -eq 0 ]; then
        PASS=$((PASS + 1)); echo "PASS run/$base"
    elif [ -n "$pend" ]; then
        SKIP=$((SKIP + 1)); echo "SKIP run/$base (pending: $pend)"
    else
        FAIL=$((FAIL + 1)); FAILED_LIST="$FAILED_LIST $base"
        echo "FAIL run/$base"; cat "$DET"
    fi
    rm -rf "$W"
done

echo
echo "quality: $PASS passed, $FAIL failed, $SKIP skipped"
if [ $FAIL -gt 0 ]; then
    echo "FAILED ($FAIL):$FAILED_LIST"
    exit 1
fi
exit 0
