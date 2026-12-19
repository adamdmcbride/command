#!/bin/bash
# Pi: VA-API HEVC decode through the private v4l2-request driver (kit-va/), checked against
# ffmpeg's software decoder frame by frame. Nothing installed; throwaway HOME.
#   pi-va.sh [WxH] [frames] [main|main10] [fps]
# Also times decode alone (frames stay VA surfaces, -f null) and reports CPU use of that run.
set -u
K=$HOME/claude-standards/kit-va; O=$HOME/claude-standards/va-out; mkdir -p $O $HOME/claude-standards/home
size=${1:-1280x720}; n=${2:-60}; prof=${3:-main}; fps=${4:-30}
export HOME=$HOME/claude-standards/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K
pix=yuv420p; [ $prof = main10 ] && pix=yuv420p10le
src=$O/test-$size-$prof-$fps-$n.mkv
[ -e $src ] || ffmpeg -y -nostdin -hide_banner -loglevel error -f lavfi -i testsrc2=size=$size:rate=$fps -frames:v $n -pix_fmt $pix -c:v libx265 -preset ultrafast -x265-params log-level=error $src
ffmpeg -y -nostdin -hide_banner -loglevel error -i $src -f framemd5 -pix_fmt $pix $O/sw.md5
t0=$(date +%s.%N)
ffmpeg -y -nostdin -hide_banner -loglevel warning -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi -i $src \
  -vf "hwdownload,format=$([ $prof = main10 ] && echo p010le || echo nv12),format=$pix" -f framemd5 -pix_fmt $pix $O/hw.md5 2> $O/hw.err
rc=$?; t1=$(date +%s.%N)
sw=$(grep -vc '^#' $O/sw.md5); hw=$(grep -vc '^#' $O/hw.md5 2>/dev/null)
same=$(diff <(grep -v '^#' $O/sw.md5 | awk -F, '{print $NF}') <(grep -v '^#' $O/hw.md5 2>/dev/null | awk -F, '{print $NF}') >/dev/null && echo yes || echo no)
echo "VA_HEVC $prof $size rc=$rc frames_sw=$sw frames_hw=$hw bitexact=$same seconds=$(echo "$t1 - $t0" | bc)"
tail -5 $O/hw.err
# Decode speed alone: no download, no conversion. user+sys CPU seconds over wall seconds = cores busy.
ffmpeg -nostdin -hide_banner -loglevel info -benchmark -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 \
  -hwaccel_output_format vaapi -i $src -f null - > $O/speed.err 2>&1
b=$(grep -o 'utime=[0-9.]*s stime=[0-9.]*s rtime=[0-9.]*s' $O/speed.err | tail -1 | tr -d 's' | tr '=' ' ')
usr=$(echo $b | awk '{print $2}'); sys=$(echo $b | awk '{print $4}'); wall=$(echo $b | awk '{print $6}')
echo "VA_SPEED $prof $size@$fps frames=$n wall=${wall}s fps=$(echo "scale=1; $n / $wall" | bc) cpu_cores=$(echo "scale=2; ($usr + $sys) / $wall" | bc) realtime=$(echo "$n / $wall >= $fps" | bc)"
