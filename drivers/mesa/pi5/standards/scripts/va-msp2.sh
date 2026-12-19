#!/bin/bash
# Pi (caller holds the GPU lock): HEVC Main Still Picture through VA-API (decoder kit $1), bit-exact vs software.
P=$HOME/claude-standards; O=$P/va-out; K=$P/${1:-kit-va}
for s in 1920x1080 3840x2160; do f=$O/test-$s-msp.hevc
  sw=$(ffmpeg -nostdin -hide_banner -loglevel error -i $f -f framemd5 -pix_fmt nv12 - | grep -v "^#" | awk -F, "{print \$NF}")
  hw=$(env HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K ffmpeg -nostdin -hide_banner -loglevel warning \
       -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi -i $f -vf "hwdownload,format=nv12" -f framemd5 - 2>$O/msp.err | grep -v "^#" | awk -F, "{print \$NF}")
  echo "VA_MSP $s kit=${1:-kit-va} profile=$(ffprobe -v error -show_entries stream=profile -of csv=p=0 $f) hw=$hw sw=$sw bitexact=$([ -n "$hw" ] && [ "$hw" = "$sw" ] && echo yes || echo no) $(tr "\n" ";" < $O/msp.err | cut -c1-200)"
done
