#!/bin/bash
# Pi, r28 kernel only: check the v3d DRIVER_SYNCOBJ_TIMELINE patch
# (components/pi5/kernel/v3d/0001-v3d-syncobj-timeline.patch) and that v3dv takes the
# native DRM timeline path with the players still bit-exact.
#   1. timeline-check (tools/timeline-check.cpp): cap=1, generic timeline ioctls,
#      TFU jobs waiting on / signalling points through multisync, an unsubmitted point
#      failing with EINVAL and running nothing, point 0 unchanged, and a V3D timeline
#      semaphore exportable as an opaque fd from the kit's v3dv (native path only).
#   2. FFmpeg -hwaccel vulkan and GStreamer vulkanh265dec on 6 clips (720p/1080p/2160p,
#      8- and 10-bit; FFmpeg's Vulkan frames use timeline semaphores), each frame
#      against the software decode.
#   3. dEQP-VK.synchronization.timeline_semaphore.* (budget 240 s) and the h265
#      decode group (56 cases).
# Stops at the first new V3D reset in dmesg (writes timeline.STOP) and before the next step.
# Run time: about 8 minutes (step 1 under 5 s, step 2 about 3 min, step 3 about 5 min).
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 900 ~/claude-vkvideo/scripts/pi-timeline.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1; K=$D/$KIT
resets() { dmesg 2>/dev/null | grep -c "Resetting GPU for hang"; }
mem() { echo "MEM $1 $(grep -E 'MemAvailable|CmaFree' /proc/meminfo | tr -s ' ' | tr '\n' ' ') dmabufs=$(ls /sys/kernel/dmabuf/buffers 2>/dev/null | wc -l)"; }
step_ok() {
  local now; now=$(resets)
  if [ "$now" != "$R0" ]; then echo "STOP v3d resets $R0->$now after $1" | tee $D/timeline.STOP; exit 3; fi
}
R0=$(resets)
echo "LOCKED $(date +%T) kernel=$(uname -r) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C resets=$R0"
mem before
case "$(uname -r)" in *r2[0-7]) echo "NOTE kernel $(uname -r) is older than r28: T1 is expected to fail";; esac
export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
timeout -k 10 60 $D/tools/timeline-check
step_ok timeline-check
CLIPS="m8-720p30 m8-1080p60 m10-1080p60 m8-1080-ltr m8-2160p60 m10-2160p60"
timeout -k 10 300 $D/scripts/pi-ffmpeg.sh $KIT $CLIPS 2>&1 | grep -E "^(VK_HEVC|VK_SPEED|TEMP)"
step_ok ffmpeg
timeout -k 10 200 $D/pi-gst.sh $KIT $CLIPS 2>&1 | grep -E "bitexact|^GST_HEVC"
step_ok gstreamer
timeout -k 10 300 $D/pi-cts.sh $KIT tlsem-$KIT 'dEQP-VK.synchronization.timeline_semaphore.*' 240
step_ok cts-timeline
timeout -k 10 400 $D/pi-cts.sh $KIT h265tl-$KIT 'dEQP-VK.video.decode.h265.*' 330
step_ok cts-h265
mem after
echo "DONE $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C resets=$(resets)"
