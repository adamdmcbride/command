#!/bin/bash
# Pi, one locked run: second round of numbers for the GPU-codec feasibility study.
#  1. vkbench (fixed copy test, second fp32 occupancy point).
#  2. Real content (Big Buck Bunny 4K30, Blender Foundation, CC BY 3.0; 120 frames from 95 s,
#     encoded on the Mac: AV1 8/10-bit and VP9 in IVF, H.264 in MKV, a CRF set and a "hi"
#     bitrate set): CPU software decode, 4 threads and 1 thread, fps and cores; dav1d CLI.
#  3. dav1d per-filter cost (--inloopfilters none/deblock/cdef/restoration/all).
#  4. Symbolised CPU profiles: dav1d 1.5.3 and FFmpeg 8.0.1 (h264 + vp9 decoders only), both
#     built here with -g from the official tarballs into ~/claude-vkvideo/prof (no install),
#     perf record one thread; prints the top functions.
#  5. FFmpeg's FFV1 Vulkan compute decode and encode on V3DV (KIT2, the vk14-stacked kit if
#     given), checked against the software decoder.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-codecbench2.sh KIT [KIT2]
set -u
D=$HOME/claude-vkvideo; K=$D/$1; K2=$D/${2:-kit-v25s}; B=$D/bbb; PR=$D/prof; mkdir -p $D/home
export HOME=$D/home
temp() { echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"; }
echo "LOCKED $(date +%T) $(temp)"
vkenv() { env VK_DRIVER_FILES=$1/icd.json VK_ICD_FILENAMES=$1/icd.json LD_LIBRARY_PATH=$1 "${@:2}"; }

# 1
( cd $D/tools/vkbench && ./build.sh > /dev/null && vkenv $K timeout -k 10 120 ./vkbench . 2>&1 | head -12 )

speed() { # label cmd...
  local l=$1; shift; local e=$B/$l.err
  timeout -k 10 200 "$@" -benchmark -f null - > $e 2>&1
  local b=$(grep -o 'utime=[0-9.]*s stime=[0-9.]*s rtime=[0-9.]*s' $e | tail -1 | tr -d 's' | tr '=' ' ')
  local u=$(echo $b | awk '{print $2}') sy=$(echo $b | awk '{print $4}') w=$(echo $b | awk '{print $6}')
  local fr=$(grep -o 'frame= *[0-9]*' $e | tail -1 | tr -dc 0-9)
  if [ -n "$w" ] && [ -n "$fr" ]; then
    echo "SPEED $l frames=$fr wall=${w}s fps=$(echo "scale=1; $fr / $w" | bc) cpu_cores=$(echo "scale=2; ($u + $sy) / $w" | bc)"
  else echo "SPEED $l failed: $(grep -v '^$' $e | tail -2 | tr '\n' ' ' | cut -c1-200)"; fi
}
ff() { ffmpeg -nostdin -hide_banner "$@"; }
tm() { # label cmd... (wall, cpu seconds of a whole command)
  local l=$1; shift
  { TIMEFORMAT="%R %U %S"; time timeout -k 10 200 "$@" > /dev/null 2>&1 ; } 2> $B/$l.time
  read -r w u sy < $B/$l.time; echo "TIME $l wall=${w}s cpu=$(echo "$u + $sy" | bc)s"
}

# 2
for c in h264 h264hi vp9 vp9hi av1 av1hi av1m10; do for r in 1080 2160; do
  f=$(ls $B/$c-$r.* 2>/dev/null | head -1); [ -n "$f" ] || continue
  dec=(); case $c in av1*) dec=(-c:v libdav1d);; esac
  speed sw4-$c-$r ff -threads 4 "${dec[@]}" -i $f
  speed sw1-$c-$r ff -threads 1 "${dec[@]}" -i $f
  case $c in av1*) tm dav1d4-$c-$r dav1d -q --threads 4 -i $f --muxer null -o /dev/null
                   tm dav1d1-$c-$r dav1d -q --threads 1 -i $f --muxer null -o /dev/null;; esac
done; done
echo "$(temp)"

# 3
for f in all none deblock cdef restoration; do
  tm dav1d1-filters-$f-av1hi-1080 dav1d -q --threads 1 --inloopfilters $f -i $B/av1hi-1080.ivf --muxer null -o /dev/null
done

# 4: symbolised builds (once), then profiles.
if [ ! -x $PR/dav1d/build/tools/dav1d ]; then
  ( cd $PR && rm -rf dav1d && mkdir dav1d && tar xf dav1d-1.5.3.tar.xz -C dav1d --strip-components=1 &&
    cd dav1d && meson setup build --buildtype=release -Ddebug=true -Ddefault_library=static -Denable_tests=false > ../dav1d-setup.log 2>&1 &&
    ninja -C build tools/dav1d > ../dav1d-build.log 2>&1 ) || echo "DAV1D BUILD FAIL $(tail -3 $PR/dav1d-build.log | tr '\n' ' ')"
fi
if [ ! -x $PR/ffmpeg/ffmpeg_g ]; then
  ( cd $PR && rm -rf ffmpeg && mkdir ffmpeg && tar xf ffmpeg-8.0.1.tar.xz -C ffmpeg --strip-components=1 && cd ffmpeg &&
    ./configure --disable-everything --disable-doc --disable-network --disable-autodetect --enable-decoder=h264,vp9,hevc \
      --enable-demuxer=matroska,ivf,hevc --enable-parser=h264,vp9,hevc --enable-protocol=file --enable-muxer=null \
      --enable-encoder=wrapped_avframe --enable-filter=null,format,scale --disable-stripping > ../ff-conf.log 2>&1 &&
    make -j4 ffmpeg_g > ../ff-build.log 2>&1 ) || echo "FFMPEG BUILD FAIL $(tail -3 $PR/ff-build.log | tr '\n' ' ')"
fi
echo "BUILT $(date +%T) $(temp)"
prof() { # label cmd...
  local l=$1; shift
  timeout -k 10 120 perf record -q -e cpu-clock -F 4000 -o $B/$l.perf -- "$@" > /dev/null 2>&1
  echo "PERF $l"; perf report -q -i $B/$l.perf --stdio --sort sym --percent-limit 0.5 2>/dev/null | grep -v '^$' | head -45 | cut -c1-120
}
prof prof-av1hi-1080 $PR/dav1d/build/tools/dav1d -q --threads 1 -i $B/av1hi-1080.ivf --muxer null -o /dev/null
prof prof-av1-2160 $PR/dav1d/build/tools/dav1d -q --threads 1 -i $B/av1-2160.ivf --muxer null -o /dev/null
prof prof-h264hi-1080 $PR/ffmpeg/ffmpeg_g -nostdin -threads 1 -i $B/h264hi-1080.mkv -f null -
prof prof-vp9hi-1080 $PR/ffmpeg/ffmpeg_g -nostdin -threads 1 -i $B/vp9hi-1080.ivf -f null -
prof prof-hevc-1080 $PR/ffmpeg/ffmpeg_g -nostdin -threads 1 -i $D/clips/m8-1080p30.hevc -f null -
echo "$(temp)"

# 5: FFV1 through FFmpeg's Vulkan compute decoder / encoder on V3DV.
for r in 1080 2160; do
  f=$B/ffv1-$r.mkv; [ -s $f ] || continue
  vkenv $K2 timeout -k 10 200 ffmpeg -nostdin -hide_banner -loglevel warning -init_hw_device vulkan=vk:0 -hwaccel vulkan \
    -hwaccel_device vk -hwaccel_output_format vulkan -i $f -vf hwdownload,format=yuv420p -f framemd5 $B/ffv1-$r.vk.md5 > $B/ffv1-$r.vk.err 2>&1
  ff -loglevel error -i $f -pix_fmt yuv420p -f framemd5 $B/ffv1-$r.sw.md5
  d=$(diff <(grep -v '^#' $B/ffv1-$r.sw.md5 | awk -F, '{print $NF}') <(grep -v '^#' $B/ffv1-$r.vk.md5 2>/dev/null | awk -F, '{print $NF}') | grep -c '^[<>]')
  echo "VKFFV1 dec-$r frames=$(grep -vc '^#' $B/ffv1-$r.vk.md5 2>/dev/null) differing_lines=$d $(grep -v '^$' $B/ffv1-$r.vk.err | grep -v 'cannot be exported' | sort | uniq -c | sort -rn | head -2 | tr '\n' ' ' | cut -c1-220)"
  speed vkffv1-dec-$r vkenv $K2 ffmpeg -nostdin -hide_banner -init_hw_device vulkan=vk:0 -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i $f
  speed swffv1-dec4-$r ff -threads 4 -i $f
  speed vkffv1-enc-$r vkenv $K2 ffmpeg -nostdin -hide_banner -init_hw_device vulkan=vk:0 -filter_hw_device vk -i $f \
    -vf format=yuv420p,hwupload -c:v ffv1_vulkan -level 4 -slices 24
  speed swffv1-enc4-$r ff -threads 4 -i $f -c:v ffv1 -level 3 -slices 24 -slicecrc 0
done
echo "DONE $(date +%T) $(temp) $(grep -i cmafree /proc/meminfo | tr -s ' ')"
