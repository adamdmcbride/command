#!/bin/bash
# Prepares the patched libvpx used for CPU parsing.
#   fetch.sh DIR    -> DIR/libvpx at the pinned commit with patches/series applied
# DIR/libvpx may already be a clone (copied from the Mac); otherwise it is
# cloned from the official upstream. Licence files are checked by sha256.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
dir=${1:?usage: fetch.sh DIR}
URL=https://chromium.googlesource.com/webm/libvpx
COMMIT=6df3ec34557879fff673706f4a1d9fbd0f3a6f0e   # v1.17.0
mkdir -p "$dir"
cd "$dir"
if [ ! -d libvpx/.git ]; then
  git clone --quiet "$URL" libvpx
fi
cd libvpx
git cat-file -e "$COMMIT^{commit}" 2>/dev/null || git fetch --quiet "$URL" "$COMMIT"
git checkout --quiet -f "$COMMIT"
git clean -qfd
echo "8267348d5af1262c11d1a08de2f5afc77457755f1ac658627dd9acf71011d615  LICENSE" | sha256sum -c --quiet
echo "cc3273e0694ea5896145e0677699b53471b03ea43021ddc50e7923fbb9f5023c  PATENTS" | sha256sum -c --quiet
while read -r p; do
  [ -z "$p" ] && continue
  git apply --whitespace=nowarn "$here/patches/$p"
done < "$here/patches/series"
echo "libvpx $COMMIT patched: $(cat "$here/patches/series" | tr '\n' ' ')"
