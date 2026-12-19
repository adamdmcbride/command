#!/bin/bash
# Pi: one locked run of the vkvideo checks against kit KIT: probe on the real decoder, then
# ffmpeg -hwaccel vulkan and GStreamer vulkanh265dec on the clips, bit-exact against software.
# Start it detached; it waits for ~/claude-gpu.lock, holds the fan at max (command-fan-max), and the whole locked part is capped at 18 min.
#   nohup pi-run.sh KIT TAG CLIP... > ~/claude-vkvideo/TAG.log 2>&1 &
set -u
D=$HOME/claude-vkvideo; K=$1; tag=$2; shift 2
exec flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1080 bash -c '
  D=$1; K=$2; shift 2
  echo "LOCKED $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
  HOME=$D/home VK_DRIVER_FILES=$D/$K/icd.json VK_ICD_FILENAMES=$D/$K/icd.json LD_LIBRARY_PATH=$D/$K \
    timeout -k 10 60 $D/$K/vkvideo-probe $D/$K/libvulkan_broadcom.so; echo "probe rc=$?"
  dmesg 2>/dev/null | tail -5
  [ "${FF:-1}" = 1 ] && timeout -k 10 600 $D/pi-ffmpeg.sh $K "$@"
  [ "${GST:-1}" = 1 ] && timeout -k 10 900 $D/pi-gst.sh $K "$@"
  grep -i cmafree /proc/meminfo
  echo "DONE $(date +%T)"' _ "$D" "$K" "$@"
