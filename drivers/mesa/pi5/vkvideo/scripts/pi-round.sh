#!/bin/bash
# Pi: one locked round for kit KIT: probe (caps, images, query pool), scaling-list trace on the
# scaling-list clip, ffmpeg -hwaccel vulkan (1080p, 4K), the 4K stall analysis (3 runs a clip), then dEQP-VK.video.decode.h265.
# Run under the lock (whole round stays well under 20 minutes):
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-round.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1; K=$D/$KIT
echo "LOCKED $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
( export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
  timeout -k 10 60 $K/vkvideo-probe $K/libvulkan_broadcom.so 2>&1 | grep -E "IMAGE|QUERYPOOL|PROBE|CAPS"
  export GST_REGISTRY=$HOME/gst-registry-$KIT.bin
  V3DV_VIDEO_TRACE=1 timeout -k 10 60 gst-launch-1.0 -q filesrc location=$D/clips/m8-1080-sl.hevc ! h265parse ! \
     vulkanh265dec ! fakesink sync=false 2>&1 >/dev/null | grep "scaling" | sort | uniq -c | head -4 )
timeout -k 10 240 $D/scripts/pi-ffmpeg.sh $KIT m8-1080p30 m10-1080p30 m8-2160p60 m10-2160p60 2>&1 | grep -vE "^frame=|^\s*$" | tail -25
timeout -k 10 300 $D/scripts/pi-stall.sh $KIT 3 m8-2160p30 m8-2160p60 m10-2160p30 m10-2160p60
timeout -k 10 120 $D/pi-gst.sh $KIT m8-1080-sl 2>&1 | grep -E "bitexact|GST_"
timeout -k 10 600 $D/pi-cts.sh $KIT h265-$KIT 'dEQP-VK.video.decode.h265.*' 500
timeout -k 10 330 $D/pi-cts.sh $KIT mem-$KIT 'dEQP-VK.memory.mapping.*' 300
echo "DONE $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
