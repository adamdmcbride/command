#!/bin/bash
# Runs inside the M5 Lima guest: writes CLIP.md5 next to each synthetic clip
# with the reference decoder (libvpx vpxdec --md5, one line per shown frame;
# 16-bit little-endian samples for 10/12-bit, planes at crop size).
#   ref-md5.sh [CLIP...]   (default: clips/*.ivf)
set -euo pipefail
G=/mnt/command-os/work/claude-vkvideo/vp9gpu
[ $# -gt 0 ] || set -- $G/clips/*.ivf
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
for c in "$@"; do
  "$G/ref-build/vpxdec" --md5 --rawvideo -o "$t/f-%wx%h-%4.raw" "$c" > "$c.md5.tmp"
  rm -f "$t"/*.raw
  mv "$c.md5.tmp" "$c.md5"
  echo "$(basename "$c"): $(wc -l < "$c.md5") frames"
done
