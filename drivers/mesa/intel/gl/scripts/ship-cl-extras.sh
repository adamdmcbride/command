#!/bin/bash
# Mac: copy the LLVM runtime deps the capsule lacks (Debian trixie amd64 libedit2, libz3-4, libxml2,
# libicu76, and their own deps) out of Codex's verified OpenCL kit pack into this lane's CL kit.
#   ship-cl-extras.sh KITDIR      (read-only use of ~/.local/share/command-os/iris/opencl31-hsw-27-full-v3)
set -euo pipefail
K=${1:?kit dir}; P=$HOME/.local/share/command-os/iris/opencl31-hsw-27-full-v3/pack64.zst
T=$(mktemp -d $HOME/claude-intel-gl/tmp.XXXXXX); trap 'rm -rf $T' EXIT
zstd -dc $P | tar -x -C $T
need() { for f in "$@"; do readelf -d $f 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'; done | sort -u; }
for round in 1 2 3; do
  for n in $(need $K/lib/*.so*); do
    [ -e $K/lib/$n ] && continue
    [ -e /usr/lib/$n ] && continue
    f=$(find $T -name $n | head -1); [ -n "$f" ] || { echo "MISSING $n"; continue; }
    cp -L $f $K/lib/$n; echo "from-codex-pack $n $(sha256sum < $K/lib/$n | cut -c1-16)"; done; done
