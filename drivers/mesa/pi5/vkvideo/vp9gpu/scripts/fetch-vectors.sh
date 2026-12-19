#!/bin/bash
# Downloads the official libvpx VP9 test vectors (every vp9* entry of the
# pinned libvpx test/test_vectors.cc) with their .md5 files from the official
# WebM Project bucket and checks each against libvpx's test/test-data.sha1.
#   fetch-vectors.sh LIBVPX_SRC OUT_DIR [LIST_FILE]
set -euo pipefail
src=${1:?usage: fetch-vectors.sh LIBVPX_SRC OUT [LIST]}
out=${2:?}
list=${3:-}
BASE=https://storage.googleapis.com/downloads.webmproject.org/test_data/libvpx
mkdir -p "$out"
names=$( [ -n "$list" ] && cat "$list" || grep -o '"vp9[^"]*"' "$src/test/test_vectors.cc" | tr -d '"' | sort -u)
sha1() { if command -v sha1sum >/dev/null; then sha1sum "$1" | cut -d' ' -f1; else shasum -a 1 "$1" | cut -d' ' -f1; fi; }
n=0; bad=0
for v in $names; do
  for f in "$v" "$v.md5"; do
    want=$(grep -E "[ *]$f\$" "$src/test/test-data.sha1" | head -1 | cut -d' ' -f1)
    [ -n "$want" ] || { echo "no sha1 for $f"; bad=$((bad+1)); continue; }
    if [ ! -f "$out/$f" ] || [ "$(sha1 "$out/$f")" != "$want" ]; then
      curl -sSf --retry 3 -o "$out/$f.tmp" "$BASE/$f" || { echo "download failed: $f"; bad=$((bad+1)); continue; }
      mv "$out/$f.tmp" "$out/$f"
    fi
    if [ "$(sha1 "$out/$f")" != "$want" ]; then echo "sha1 mismatch: $f"; bad=$((bad+1)); fi
    n=$((n+1))
  done
done
echo "VERDICT $n files verified, $bad problems ($(du -sh "$out" | cut -f1))"
