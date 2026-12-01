#!/bin/sh
# Parse every .tz file in the repo and list the ones with syntax errors.
# tests/errors/ holds intentionally invalid programs; their failures are
# reported separately and do not fail the script.
cd "$(dirname "$0")/.." || exit 1
root=..
files=$(find "$root/examples" "$root/lib" "$root/tests" -name '*.tz' 2>/dev/null | sort)
[ -z "$files" ] && { echo "no .tz files"; exit 0; }
fail=0
for f in $files; do
  if ! out=$(npx tree-sitter parse --quiet "$f" 2>/dev/null) || [ -n "$out" ]; then
    case "$f" in
      */tests/errors/*) echo "expected-error? $f" ;;
      *) echo "FAIL $f"; echo "$out" | head -5; fail=1 ;;
    esac
  fi
done
n=$(echo "$files" | wc -l | tr -d ' ')
[ $fail -eq 0 ] && echo "ok: $n files parsed"
exit $fail
