#!/bin/bash
# vidraw.sh VDIR clip... : hardware decode to raw NV12 (VDIR/raw-<clip>.nv12) for PSNR checks.
cd ~/claude-intel-vk; . bin/env.sh
V=$1; shift
export VK_DRIVER_FILES=$PWD/$V/icd.json
C=$PWD/vidclips
for f in "$@"; do
  b=${f%.264}
  timeout 120 ffmpeg -hide_banner -nostdin -y -init_hw_device vulkan=vk:0 -filter_hw_device vk \
     -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $C/$f \
     -vf hwdownload,format=nv12 -f rawvideo $V/raw-$b.nv12 > $V/raw-$b.log 2>&1
  echo "VIDRAW $b rc=$? bytes=$(stat -c %s $V/raw-$b.nv12 2>/dev/null)"
done
