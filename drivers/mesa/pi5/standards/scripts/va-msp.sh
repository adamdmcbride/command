#!/bin/bash
# Pi: HEVC Main Still Picture through VA (kit dir $1, default kit-va), checked against the software decoder.
set -u
P=$HOME/claude-standards; K=$(cd ${1:-$P/kit-va} && pwd); O=$P/va-out; mkdir -p $O
for size in 1920x1080 3840x2160; do
  src=$O/test-$size-msp.hevc
  [ -e $src ] || nice ffmpeg -y -nostdin -hide_banner -loglevel error -f lavfi -i testsrc2=size=$size -frames:v 1 -pix_fmt yuv420p \
    -c:v libx265 -profile:v mainstillpicture -x265-params log-level=error $src
  ffprobe -v error -show_entries stream=profile -of csv=p=0 $src | head -1 | sed "s/^/PROFILE $size /"
  ffmpeg -y -nostdin -hide_banner -loglevel error -i $src -f framemd5 -pix_fmt yuv420p $O/msp-sw.md5
  env HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
    ffmpeg -y -nostdin -hide_banner -loglevel verbose -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi -i $src \
    -vf "hwdownload,format=nv12,format=yuv420p" -f framemd5 -pix_fmt yuv420p $O/msp-hw.md5 2> $O/msp-hw.err; rc=$?
  same=$(diff <(grep -v "^#" $O/msp-sw.md5 | awk -F, "{print \$NF}") <(grep -v "^#" $O/msp-hw.md5 2>/dev/null | awk -F, "{print \$NF}") >/dev/null && echo yes || echo no)
  echo "VA_MSP $size rc=$rc frames_hw=$(grep -vc "^#" $O/msp-hw.md5 2>/dev/null) bitexact=$same $(grep -io "profile[^,]*\(still\|main\)[^,]*\|hwaccel[^,]*fail[^,]*\|Failed setup[^,]*\|No support for codec[^,]*" $O/msp-hw.err | sort -u | head -3 | tr "\n" ";")"
done
