#!/bin/bash
# Pi, one locked run: third round for the GPU-codec feasibility study, plus the video
# regression check of the vk14-stacked kit.
#  1. vkbench with the representative codec kernel (8-tap 2D MC, 16x16 blocks).
#  2. CPU software decode of the Big Buck Bunny clips (pi-codecbench2.sh notes), best of 3:
#     FFmpeg's own H.264 and VP9 decoders, dav1d (through FFmpeg and the CLI), 4 and 1 threads.
#  3. Video on KIT2 (vk14-stacked): dEQP-VK.video.decode.h265.*, ffmpeg and GStreamer on the
#     8/10-bit 4K60 clips, each against the software decode.
# FFV1 through FFmpeg's Vulkan compute decoder is NOT run again: on kit-v25s it hung the GPU
# (kernel "Resetting GPU for hang", r12); see STATUS.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-codecbench3.sh KIT KIT2
set -u
REAL=$HOME; D=$HOME/claude-vkvideo; K=$D/$1; KIT2=$2; B=$D/bbb; mkdir -p $D/home
export HOME=$D/home
temp() { echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"; }
echo "LOCKED $(date +%T) $(temp)"

# 1
( cd $D/tools/vkbench && ./build.sh > /dev/null &&
  VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K timeout -k 10 120 ./vkbench . 2>&1 | head -14 )

# 2: best (lowest wall) of 3 runs.
best() { # label cmd... : prints fps and cores of the fastest of 3 runs of 120 frames
  local l=$1; shift; local bw=999 bc=0
  for i in 1 2 3; do
    { TIMEFORMAT="%R %U %S"; time timeout -k 10 200 "$@" > /dev/null 2>&1 ; } 2> $B/$l.time
    read -r w u sy < $B/$l.time
    if [ "$(echo "$w < $bw" | bc)" = 1 ]; then bw=$w; bc=$(echo "scale=2; ($u + $sy) / $w" | bc); fi
  done
  echo "BEST $l wall=${bw}s fps=$(echo "scale=1; 120 / $bw" | bc) cpu_cores=$bc"
}
for c in h264 h264hi vp9 vp9hi av1 av1hi av1m10; do for r in 1080 2160; do
  f=$(ls $B/$c-$r.* 2>/dev/null | head -1); [ -n "$f" ] || continue
  dec=(); case $c in av1*) dec=(-c:v libdav1d);; esac
  for t in 4 1; do
    best ff$t-$c-$r ffmpeg -nostdin -hide_banner -loglevel error -threads $t "${dec[@]}" -i $f -f null -
  done
  case $c in av1*) for t in 4 1; do best dav1d$t-$c-$r dav1d -q --threads $t -i $f --muxer null -o /dev/null; done;; esac
done; done
echo "$(temp)"

# 3
HOME=$REAL timeout -k 10 560 $D/pi-cts.sh $KIT2 h265-$KIT2 'dEQP-VK\.video\.decode\.h265\.' 480 | tail -6
HOME=$REAL $D/pi-ffmpeg.sh $KIT2 m8-2160p60 m10-2160p60 m8-1080p30 2>&1 | grep -E "^VK_"
HOME=$REAL $D/pi-gst.sh $KIT2 m8-2160p60 m10-2160p60 m8-1080-sl 2>&1 | grep -E "^(frames_|GST_)"
echo "DONE $(date +%T) $(temp) $(grep -i cmafree /proc/meminfo | tr -s ' ')"
