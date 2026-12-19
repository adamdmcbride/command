#!/bin/bash
# Pi, first V3D runs of vp9gpu. WRITTEN AND STAGED, NOT RUN: start it only
# when the coordinator says the GPU is free:
#   bash ~/claude-vkvideo/vp9gpu/src/vp9gpu/scripts/pi-locked-show.sh 3600 \
#        ~/claude-vkvideo/vp9gpu/src/vp9gpu/scripts/pi-bringup.sh ~/claude-vkvideo/vp9gpu/runs/$(date +%m%d-%H%M)
# Steps (stops at the first failure, timeout or GPU reset):
#   1. one frame of the 64x64 clip (smallest dispatches),
#   2. the small synthetic clips (8/10/12-bit, lossless, 4:4:4, tiles, 480p),
#   3. all official libvpx VP9 test vectors (60 s each),
#   4. timing runs: 1080p and 2160p, 8- and 10-bit (--timing).
source "$(dirname "$0")/pi-env.sh"
S=$(dirname "$0")
run=${1:?usage: pi-bringup.sh RUN_DIR}
mkdir -p "$run"
exec > >(tee -a "$run/log") 2>&1
r0=$(resets)
echo "vp9gpu bring-up $(date +%FT%T) resets=$r0 temp=$(temp_c)C fan=$(fan)"
stop() { echo "DONE status=$1 resets=$(resets) temp=$(temp_c)C"; sleep 8; exit "$1"; }
echo "== 1 frame of c64"
kit 60 "$D/build/vp9gpu" --shaders "$D/spv" --frames 1 --md5 "$D/clips/c64.ivf" > "$run/first.out" 2> "$run/first.err"
rc=$?
cat "$run/first.err" | tail -4
echo "got  $(head -1 "$run/first.out" | cut -d' ' -f1)"
echo "want $(head -1 "$D/clips/c64.ivf.md5" | cut -d' ' -f1)"
[ "$(resets)" -gt "$r0" ] && { echo "!!! GPU reset"; stop 3; }
[ $rc -ne 0 ] && stop 1
bash "$S/pi-check.sh" "$run/small" --clip-timeout 120 \
  "$D"/clips/{c64,c176,c176_tm,c176_lossless,c176_10,c176_12,c176_10_lossless,c176_444,c176_444_10,c480,c480_rt,c480_10}.ivf || stop $?
bash "$S/pi-check.sh" "$run/vectors" --clip-timeout 60 $(ls "$D"/vectors/*.webm "$D"/vectors/*.ivf | sort) || stop $?
bash "$S/pi-check.sh" "$run/timing" --clip-timeout 600 "$D"/clips/{c1080,c1080_10,c2160,c2160_10}.ivf || stop $?
stop 0
