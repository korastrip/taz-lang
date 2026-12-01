#!/bin/sh
# Point editors/zed/extension.toml at the latest commit of the taz repo that
# touched tree-sitter-taz/, and at this checkout via a file:// URL.
# Run it after committing grammar changes, then rebuild the dev extension in Zed.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
repo=$(git -C "$here" rev-parse --show-toplevel)
rev=$(git -C "$repo" log -1 --format=%H -- tree-sitter-taz)
if [ -z "$rev" ]; then
  echo "error: tree-sitter-taz/ is not committed yet; commit it first" >&2
  exit 1
fi
if ! git -C "$repo" diff --quiet HEAD -- tree-sitter-taz || \
   [ -n "$(git -C "$repo" ls-files --others --exclude-standard -- tree-sitter-taz)" ]; then
  echo "warning: tree-sitter-taz/ has uncommitted changes; Zed only sees committed files" >&2
fi
toml="$here/extension.toml"
tmp="$toml.tmp"
sed -e "s|^repository = .*|repository = \"file://$repo\"|" \
    -e "s|^rev = .*|rev = \"$rev\"|" "$toml" > "$tmp"
mv "$tmp" "$toml"
echo "extension.toml: repository = file://$repo, rev = $rev"
