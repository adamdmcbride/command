#!/bin/bash
# Pi: FFmpeg's Vulkan FFV1 decoder (compute shaders) on this lane's kit, smallest clip first,
# stopping at the first GPU reset (one hang per run). Holds ~/claude-gpu.lock once, under 19 min.
#   ffv1-repro.sh RUN        clips in ~/claude-vk14/ffv1 (made by the Pi's CPU ffmpeg)
# SPIR-V of every pipeline FFmpeg creates goes to ~/claude-vk14/ffv1/spv-RUN (MESA_SPIRV_DUMP_PATH).
set -u
# Can reset the GPU, and kwin aborts on any GPU reset: run only in a slot coordinated with the Pi session
[ -e ~/claude-vk14/GO-RESET ] && [ "${RESET_SLOT:-0}" = 1 ] || { echo "FFV1 held: runs only inside the coordinated reset slot"; exit 0; }
K=${1:?RUN}; D=$HOME/claude-vk14/ffv1; ICD=$HOME/claude-vk14/$K/icd.json
mkdir -p $D/spv-$K
flock ~/claude-gpu.lock command-fan-max -- timeout -k 10 1100 env -u LD_PRELOAD -u DISPLAY -u WAYLAND_DISPLAY \
  K=$K D=$D ICD=$ICD bash -c '
resets() { dmesg | grep -c "Resetting GPU"; }
for c in ffv1-128x72 ffv1-640x360 big; do
  if [ $c = big ]; then in=$HOME/claude-vkvideo/bbb/ffv1-1080.mkv; frames="-frames:v 1"; else in=$D/$c.mkv; frames=""; fi
  r0=$(resets); t0=$(date +%s.%N); H=$(mktemp -d)
  env HOME=$H VK_DRIVER_FILES=$ICD MESA_SHADER_CACHE_DISABLE=true MESA_SPIRV_DUMP_PATH=$D/spv-$K timeout -k 5 90 \
    ffmpeg -hide_banner -loglevel error -init_hw_device vulkan=vk:0 -hwaccel vulkan -hwaccel_device vk -threads 1 \
      -i $in $frames -f framemd5 $D/$c.$K.md5 2> $D/$c.$K.err
  rc=$?; t1=$(date +%s.%N); r1=$(resets); rm -rf $H
  same=na; [ -f $D/$c.sw.md5 ] && { cmp -s <(grep -v "^#" $D/$c.sw.md5) <(grep -v "^#" $D/$c.$K.md5) && same=yes || same=no; }
  echo "FFV1 $c rc=$rc secs=$(echo "$t1 - $t0" | bc) resets=$((r1 - r0)) md5_same=$same $(tail -n 2 $D/$c.$K.err | tr "\n" " " | cut -c1-200)"
  [ $((r1 - r0)) -gt 0 ] && { echo "FFV1 stop: GPU reset"; dmesg -T | grep -A1 "Resetting GPU" | tail -n 2; break; }
done'
echo "FFV1 spv modules: $(ls $D/spv-$K | wc -l)"
