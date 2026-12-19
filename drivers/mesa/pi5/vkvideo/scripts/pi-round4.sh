#!/bin/bash
# Pi: one locked round for kit KIT after v29 (DPB_AND_OUTPUT_COINCIDE exposed, so FFmpeg and
# GStreamer now take their coincide paths; decoder-memory check at DPB image creation):
# probe (caps, formats incl. dpb+dst, images), FFmpeg and GStreamer on every clip including
# the Main Still Picture ones, each frame against the software decode, then
# dEQP-VK.video.decode.h265.*.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-round4.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1; K=$D/$KIT
echo "LOCKED $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
( export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
  timeout -k 10 60 $K/vkvideo-probe $K/libvulkan_broadcom.so 2>&1 | grep -E "CAPS|FORMAT|IMAGE|QUERYPOOL|PROBE" )
CLIPS="m8-720p30 m8-1080p30 m8-1080p60 m10-720p30 m10-1080p30 m10-1080p60 m8-1080-slices m8-1080-wpp m8-1080-wp m8-1080-ltr m8-1080-sl m8-2160p30 m8-2160p60 m10-2160p30 m10-2160p60 msp-1080 msp-2160"
timeout -k 10 420 $D/scripts/pi-ffmpeg.sh $KIT $CLIPS 2>&1 | grep -E "^(VK_HEVC|VK_SPEED|TEMP)"
timeout -k 10 300 $D/pi-gst.sh $KIT $CLIPS 2>&1 | grep -E "bitexact|^GST_HEVC"
timeout -k 10 400 $D/pi-cts.sh $KIT h265-$KIT 'dEQP-VK.video.decode.h265.*' 330
echo "DONE $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
