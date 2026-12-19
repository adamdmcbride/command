#!/bin/bash
# Pi: one-clip diagnostics for kit KIT: probe, ffmpeg -hwaccel vulkan verbose (is the hwaccel used,
# why does hwdownload fail), GStreamer device/queue in use, decoder open count.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-diag.sh KIT CLIP
set -u
D=$HOME/claude-vkvideo; K=$D/$1; n=$2; C=$D/clips; O=$D/diag; mkdir -p $O
export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
grep -i cmafree /proc/meminfo
timeout -k 10 60 $K/vkvideo-probe $K/libvulkan_broadcom.so 2>&1 | tail -16
timeout -k 10 120 ffmpeg -nostdin -hide_banner -loglevel debug -init_hw_device vulkan=vk:0 -filter_hw_device vk \
  -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $C/$n.hevc -frames:v 3 \
  -vf hwdownload,format=nv12 -f framemd5 - > $O/ff.out 2> $O/ff.err; echo "ffmpeg rc=$?"
grep -iE "vulkan|hwaccel|video|decode|error|fail|queue|V3D|not impl" $O/ff.err | grep -v "^\[AVIOContext" | head -60
GST_DEBUG=vulkan*:4,vulkanh265dec:5 timeout -k 10 60 gst-launch-1.0 filesrc location=$C/$n.hevc ! h265parse ! vulkanh265dec ! fakesink num-buffers=3 > $O/gst.out 2> $O/gst.err; echo "gst rc=$?"
grep -iE "device|queue|video|driver|V3D|broadcom" $O/gst.err | cut -c1-220 | head -20
grep -i cmafree /proc/meminfo
