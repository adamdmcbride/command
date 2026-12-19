#!/bin/bash
# Fetches AOMedia av1-xbox-one at the pinned commit, checks the licence files,
# copies libav1/ into DEST/libav1 and applies patches/series.
#   fetch.sh DEST
# The commit id pins the tree (git checks every object against it); the sha256
# values below pin the licence texts we record in README.md.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
dest=${1:?usage: fetch.sh DEST}
URL=https://aomedia.googlesource.com/av1-xbox-one
COMMIT=b5c61563b48625c261a8d627cfa928896fd10b13
mkdir -p "$dest"
src=$dest/av1-xbox-one
if [ ! -d "$src/.git" ]; then
  git clone --quiet "$URL" "$src"
fi
git -C "$src" -c advice.detachedHead=false checkout --quiet "$COMMIT"
[ "$(git -C "$src" rev-parse HEAD)" = "$COMMIT" ]
( cd "$src" && sha256sum -c --quiet - ) <<'EOF'
1ce09d2ab0fc31c1c2e8ba319e69c107e55a577ef58f238f002343d36acfb363  LICENSE.txt
4764a286d8b2faeaf42f4418e7d7a28d58fc8fd4d00a3d0a7f44b0a4099de7f2  libav1/LICENSE
f094e0f3b851a25fd80f177c07065214007adf128538c1178c257233b582844f  libav1/PATENTS
EOF
rm -rf "$dest/libav1"
cp -R "$src/libav1" "$dest/libav1"
cp "$src/LICENSE.txt" "$dest/libav1/LICENSE.txt"
cd "$dest/libav1"
while read -r p; do
  case "$p" in ''|'#'*) continue ;; esac
  git apply -p1 "$here/patches/$p"
done < "$here/patches/series"
echo "fetch.sh: $COMMIT patched into $dest/libav1"
