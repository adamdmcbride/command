#!/bin/bash
# vidmatrix.sh VDIR "exp list" clip... : hardware decode to raw NV12 per HASVK_VIDEO_EXP value.
cd ~/claude-intel-vk; . bin/env.sh
V=$1; exps=$2; shift 2
export VK_DRIVER_FILES=$PWD/$V/icd.json
C=$PWD/vidclips
for x in $exps; do for f in "$@"; do
  b=${f%.264}
  HASVK_VIDEO_EXP=$x timeout 60 ffmpeg -hide_banner -nostdin -y -init_hw_device vulkan=vk:0 -filter_hw_device vk \
     -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $C/$f \
     -vf hwdownload,format=nv12 -f rawvideo $V/mx-$x-$b.nv12 > $V/mx-$x-$b.log 2>&1
  echo "VIDMX exp=$x $b rc=$?"
done; done
