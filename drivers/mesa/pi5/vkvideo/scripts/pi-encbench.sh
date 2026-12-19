#!/bin/bash
# Pi, one locked run (CPU only, locked so other lanes' timings are not disturbed): software
# encode speed for the encode half of the feasibility study. Input: 60 raw frames of the Big
# Buck Bunny clip (decoded once to bbb/raw-R.yuv). Encoders: x264 (H.264), x265 (H.265),
# SVT-AV1 (AV1) at real-time presets, all 4 cores, best of 2.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-encbench.sh
set -u
D=$HOME/claude-vkvideo; B=$D/bbb; export HOME=$D/home; mkdir -p $HOME
temp() { echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"; }
echo "LOCKED $(date +%T) $(temp)"
for r in 1080 2160; do
  s=1920x1080; [ $r = 2160 ] && s=3840x2160
  [ -s $B/raw-$r.yuv ] || ffmpeg -nostdin -hide_banner -loglevel error -i $B/h264hi-$r.mkv -frames:v 60 -pix_fmt yuv420p -f rawvideo $B/raw-$r.yuv
  enc() { # label args...
    local l=$1; shift; local bw=999 bc=0
    for i in 1 2; do
      { TIMEFORMAT="%R %U %S"; time timeout -k 10 300 ffmpeg -nostdin -hide_banner -loglevel error -f rawvideo -pix_fmt yuv420p \
          -s $s -r 30 -i $B/raw-$r.yuv "$@" -y $B/enc.out > /dev/null 2>&1 ; } 2> $B/enc.time
      read -r w u sy < $B/enc.time
      if [ "$(echo "$w < $bw" | bc)" = 1 ]; then bw=$w; bc=$(echo "scale=2; ($u + $sy) / $w" | bc); fi
    done
    echo "ENC $l-$r fps=$(echo "scale=1; 60 / $bw" | bc) cpu_cores=$bc kbps=$(( $(stat -c %s $B/enc.out) * 8 * 30 / 60 / 1000 ))"
  }
  enc x264-ultrafast -c:v libx264 -preset ultrafast -crf 23 -f h264
  enc x264-veryfast -c:v libx264 -preset veryfast -crf 23 -f h264
  enc x265-ultrafast -c:v libx265 -preset ultrafast -crf 26 -x265-params log-level=error -f hevc
  enc svtav1-p12 -c:v libsvtav1 -preset 12 -crf 35 -f ivf
  enc svtav1-p10 -c:v libsvtav1 -preset 10 -crf 35 -f ivf
  echo "$(temp)"
done
rm -f $B/enc.out
echo "DONE $(date +%T) $(temp)"
