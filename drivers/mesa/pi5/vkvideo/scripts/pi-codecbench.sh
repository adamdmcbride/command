#!/bin/bash
# Pi: numbers for the "other codecs on the GPU" feasibility study, in one locked run.
#  1. vkbench: measured V3D compute throughput (fp32 FMA, int32 mul+add, SSBO copy,
#     bilinear texture fetch, dispatch cost) through the private kit.
#  2. CPU software decode speed (4 Cortex-A76 cores): H.264 (ffmpeg), VP9 (ffmpeg),
#     AV1 (dav1d through ffmpeg, and the dav1d CLI), 1080p and 4K, 8-bit.
#  3. FFmpeg's Vulkan compute codecs on V3DV: FFV1 decode (-hwaccel vulkan) and
#     ffv1_vulkan encode, ProRes decode (-hwaccel vulkan, if this FFmpeg has it); each
#     decode checked against the software decoder (framemd5).
# Clips are made once (outside the lock is not allowed: encoding loads the CPU) from the
# H.265 test clips, 60 frames each. Nothing installed; throwaway HOME.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1100 pi-codecbench.sh KIT
set -u
D=$HOME/claude-vkvideo; K=$D/$1; C=$D/clips; B=$D/codecbench; mkdir -p $B $D/home
REALHOME=$HOME
export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
temp() { echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"; }
echo "LOCKED $(date +%T) $(temp)"

# 1. GPU throughput
( cd $D/tools/vkbench && timeout -k 10 120 ./vkbench . 2>&1 | head -12 )
temp

# Clips: 60 frames, 1080p and 2160p, 8-bit 4:2:0 (10-bit 4:2:2 for ProRes).
mk() { # name source codec-args...
  local n=$1 s=$2; shift 2
  [ -s $B/$n ] || timeout -k 10 200 ffmpeg -nostdin -hide_banner -loglevel error -y -i $C/$s -frames:v 60 "$@" $B/$n
}
for r in 1080 2160; do
  s=m8-${r}p30.hevc
  mk h264-$r.mkv  $s -c:v libx264 -preset veryfast -crf 23
  mk vp9-$r.webm  $s -c:v libvpx-vp9 -deadline realtime -cpu-used 8 -row-mt 1 -b:v 0 -crf 32
  mk av1-$r.mkv   $s -c:v libsvtav1 -preset 10 -crf 35
  mk ffv1-$r.mkv  $s -c:v ffv1 -level 3 -slices 16 -slicecrc 0
  mk prores-$r.mov $s -c:v prores_ks -profile:v 2 -pix_fmt yuv422p10le
done
ls -la $B | awk 'NR>1{print "CLIP", $NF, $5}'
temp

# 2. CPU software decode (all cores), frames/s and CPU cores used.
speed() { # label args...
  local l=$1; shift
  local e=$B/$l.err
  timeout -k 10 200 ffmpeg -nostdin -hide_banner -benchmark "$@" -f null - > $e 2>&1
  local b=$(grep -o 'utime=[0-9.]*s stime=[0-9.]*s rtime=[0-9.]*s' $e | tail -1 | tr -d 's' | tr '=' ' ')
  local u=$(echo $b | awk '{print $2}') sy=$(echo $b | awk '{print $4}') w=$(echo $b | awk '{print $6}')
  local fr=$(grep -o 'frame= *[0-9]*' $e | tail -1 | tr -dc 0-9)
  if [ -n "$w" ] && [ -n "$fr" ]; then
    echo "SPEED $l frames=$fr wall=${w}s fps=$(echo "scale=1; $fr / $w" | bc) cpu_cores=$(echo "scale=2; ($u + $sy) / $w" | bc)"
  else echo "SPEED $l failed: $(grep -v '^$' $e | tail -2 | tr '\n' ' ' | cut -c1-200)"; fi
}
for r in 1080 2160; do
  speed sw-h264-$r -i $B/h264-$r.mkv
  speed sw-vp9-$r -i $B/vp9-$r.webm
  speed sw-av1-dav1d-$r -c:v libdav1d -i $B/av1-$r.mkv
  speed sw-ffv1-$r -i $B/ffv1-$r.mkv
  speed sw-prores-$r -i $B/prores-$r.mov
  { TIMEFORMAT="%R %U %S"; time timeout -k 10 200 dav1d -q -i $B/av1-$r.mkv --muxer null > /dev/null 2>&1 ; } 2> $B/dav1d-$r.time
  read -r w u sy < $B/dav1d-$r.time
  echo "SPEED dav1d-cli-$r frames=60 wall=${w}s fps=$(echo "scale=1; 60 / $w" | bc) cpu_cores=$(echo "scale=2; ($u + $sy) / $w" | bc)"
done
temp

# 3. FFmpeg Vulkan compute codecs on V3DV.
vk() { # label input
  local l=$1 i=$2
  timeout -k 10 200 ffmpeg -nostdin -hide_banner -loglevel warning -init_hw_device vulkan=vk:0 -filter_hw_device vk \
    -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $i -vf hwdownload,format=$3 \
    -f framemd5 $B/$l.vk.md5 > $B/$l.vk.err 2>&1
  timeout -k 10 200 ffmpeg -nostdin -hide_banner -loglevel error -i $i -pix_fmt $3 -f framemd5 $B/$l.sw.md5 2>/dev/null
  local d=$(diff <(grep -v '^#' $B/$l.sw.md5 | awk -F, '{print $NF}') <(grep -v '^#' $B/$l.vk.md5 | awk -F, '{print $NF}') | grep -c '^>')
  echo "VKCOMPUTE $l frames=$(grep -vc '^#' $B/$l.vk.md5) differing=$d $(grep -v '^$' $B/$l.vk.err | sort | uniq -c | sort -rn | head -2 | tr '\n' ' ' | cut -c1-200)"
  speed vk-$l -init_hw_device vulkan=vk:0 -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $i
}
for r in 1080 2160; do
  vk ffv1-$r $B/ffv1-$r.mkv yuv420p
  vk prores-$r $B/prores-$r.mov yuv422p10le
  speed vkenc-ffv1-$r -init_hw_device vulkan=vk:0 -filter_hw_device vk -i $C/m8-${r}p30.hevc -frames:v 60 \
    -vf format=yuv420p,hwupload -c:v ffv1_vulkan -level 3 -slices 16
done
# 4. Explicit scaling lists through the players (ITU SLIST_A/B, 832x480, 65 frames): GStreamer
#    1.28.1 converts the lists to raster order before handing them over, while the CTS (which
#    passes) gives them in coded order; this shows which order each player really sends.
HOME=$REALHOME $D/pi-gst.sh $1 itu-slist-a itu-slist-b 2>&1 | grep -E "^(frames_|GST_)"
HOME=$REALHOME $D/pi-ffmpeg.sh $1 itu-slist-a itu-slist-b 2>&1 | grep -E "bitexact|differ|FF" | head -6
# 5. Where the CPU time goes (one thread, user space, perf cpu-clock): entropy decode vs
#    reconstruction (MC, inverse transform, loop filters), to size what a GPU could take.
for t in "h264-1080 -threads 1 -i $B/h264-1080.mkv" "vp9-1080 -threads 1 -i $B/vp9-1080.webm" \
         "av1-1080 -threads 1 -c:v libdav1d -i $B/av1-1080.mkv" "h264-2160 -threads 1 -i $B/h264-2160.mkv"; do
  set -- $t; l=$1; shift
  timeout -k 10 120 perf record -q -e cpu-clock -F 2000 -o $B/$l.perf -- ffmpeg -nostdin -hide_banner -loglevel error "$@" -f null - 2>/dev/null
  echo "PERF $l"; perf report -q -i $B/$l.perf --stdio --sort sym --percent-limit 0.7 2>/dev/null | head -30 | cut -c1-110
done
speed sw1-h264-1080 -threads 1 -i $B/h264-1080.mkv
speed sw1-vp9-1080 -threads 1 -i $B/vp9-1080.webm
speed sw1-av1-1080 -threads 1 -c:v libdav1d -i $B/av1-1080.mkv
for f in none deblock cdef restoration; do
  { TIMEFORMAT="%R %U %S"; time timeout -k 10 100 dav1d -q --threads 4 --inloopfilters $f -i $B/av1-2160.mkv --muxer null > /dev/null 2>&1 ; } 2> $B/dav1d-f.time
  read -r w u sy < $B/dav1d-f.time; echo "DAV1D_FILTERS 2160 $f wall=${w}s cpu=$(echo "$u + $sy" | bc)s"
done
echo "DONE $(date +%T) $(temp) $(grep -i cmafree /proc/meminfo | tr -s ' ')"
