#!/bin/bash
# Runs inside the M5 Lima guest: makes the synthetic VP9 test clips with the
# reference libvpx vpxenc (ref-build). Sources come from make-source.py.
#   make-clips.sh [small|large|all]
set -euo pipefail
G=/mnt/command-os/work/claude-vkvideo/vp9gpu
E=$G/ref-build/vpxenc
S=$G/src/vp9gpu/scripts/make-source.py
cd $G/clips
set_=${1:-all}
src() {  # name w h frames bd [cs]
  [ -f "$1.y4m" ] || nice python3 "$S" "$2" "$3" "$4" "$5" "$1.y4m.tmp" "${6:-420}" && mv -f "$1.y4m.tmp" "$1.y4m" 2>/dev/null || true
}
enc() {  # out src args...
  local o=$1 s=$2
  shift 2
  [ -f "$o" ] && return 0
  nice "$E" --codec=vp9 --ivf -q -o "$o.tmp" "$@" "$s" </dev/null >/dev/null 2>&1
  mv "$o.tmp" "$o"
  echo "made $o ($(stat -c %s "$o") bytes)"
}
Q="--end-usage=q --cq-level=32 --auto-alt-ref=1 --lag-in-frames=8"
if [ "$set_" != large ]; then
  src src64 64 64 10 8
  src src176 176 144 20 8
  src src176_10 176 144 20 10
  src src176_12 176 144 12 12
  src src176_444 176 144 10 8 444
  src src176_444_10 176 144 8 10 444
  src src854 854 480 10 8
  src src854_10 854 480 8 10
  enc c64.ivf src64.y4m --limit=10 --cpu-used=2 $Q
  enc c176.ivf src176.y4m --limit=20 --cpu-used=1 --kf-max-dist=10 $Q
  enc c176_tm.ivf src176.y4m --limit=20 --cpu-used=0 --end-usage=q --cq-level=10 --auto-alt-ref=1 --lag-in-frames=16 --arnr-maxframes=7
  enc c176_lossless.ivf src176.y4m --limit=12 --cpu-used=2 --lossless=1
  enc c176_10.ivf src176_10.y4m --limit=20 --cpu-used=1 --profile=2 --bit-depth=10 --input-bit-depth=10 $Q
  enc c176_12.ivf src176_12.y4m --limit=12 --cpu-used=2 --profile=2 --bit-depth=12 --input-bit-depth=12 $Q
  enc c176_10_lossless.ivf src176_10.y4m --limit=8 --cpu-used=2 --profile=2 --bit-depth=10 --input-bit-depth=10 --lossless=1
  enc c176_444.ivf src176_444.y4m --limit=10 --cpu-used=2 --profile=1 $Q
  enc c176_444_10.ivf src176_444_10.y4m --limit=8 --cpu-used=2 --profile=3 --bit-depth=10 --input-bit-depth=10 $Q
  enc c480.ivf src854.y4m --limit=10 --cpu-used=2 --tile-columns=1 $Q
  enc c480_rt.ivf src854.y4m --limit=10 --cpu-used=8 --rt --lag-in-frames=0 --end-usage=cbr --target-bitrate=300 --tile-columns=1 --error-resilient=1
  enc c480_10.ivf src854_10.y4m --limit=8 --cpu-used=2 --profile=2 --bit-depth=10 --input-bit-depth=10 --tile-columns=1 $Q
fi
if [ "$set_" != small ]; then
  src src1080 1920 1080 8 8
  src src1080_10 1920 1080 5 10
  src src2160 3840 2160 4 8
  src src2160_10 3840 2160 3 10
  enc c1080.ivf src1080.y4m --limit=8 --cpu-used=4 --tile-columns=2 --tile-rows=1 $Q
  enc c1080_10.ivf src1080_10.y4m --limit=5 --cpu-used=4 --profile=2 --bit-depth=10 --input-bit-depth=10 --tile-columns=2 $Q
  enc c2160.ivf src2160.y4m --limit=4 --cpu-used=5 --tile-columns=4 --tile-rows=2 $Q
  enc c2160_10.ivf src2160_10.y4m --limit=3 --cpu-used=5 --profile=2 --bit-depth=10 --input-bit-depth=10 --tile-columns=4 $Q
fi
echo "VERDICT clips ok ($set_)"
