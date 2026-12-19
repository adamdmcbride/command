#!/bin/bash
# Pi (caller holds the GPU lock): vaGetImage SAND detile, TFU (kit-va3) vs CPU (V4L2R_SAND_CPU=1), bit-exact
# against the software decoder, and the wall time of decode+GetImage for the whole clip.
P=$HOME/claude-standards; O=$P/va-out; K=$P/kit-va3
CLIPS=${CLIPS:-"3840x2160 main 60 120;3840x2160 main10 60 120;1920x1080 main 60 120"}; IFS=";" read -ra CL <<< "$CLIPS"
for c in "${CL[@]}"; do set -- $c; echo "CMA_FREE_KB $(awk '/CmaFree/{print $2}' /proc/meminfo)"
  src=$O/test-$1-$2-$3-$4.mkv; pix=yuv420p; dl=nv12; [ $2 = main10 ] && { pix=yuv420p10le; dl=p010le; }
  [ -e $O/sw-$1-$2.md5 ] || ffmpeg -y -nostdin -hide_banner -loglevel error -i $src -f framemd5 -pix_fmt $pix $O/sw-$1-$2.md5
  for mode in tfu cpu; do
    E=; [ $mode = cpu ] && E=V4L2R_SAND_CPU=1
    t0=$(date +%s.%N)
    env $E HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
      ffmpeg -y -nostdin -hide_banner -loglevel warning -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi -i $src \
      -vf "hwdownload,format=$dl" -f framemd5 $O/hw-$mode.md5 2> $O/hw-$mode.err; rc=$?
    t1=$(date +%s.%N)
    # md5 of the downloaded nv12/p010 frames vs the software decode converted to the same layout
    [ -e $O/swdl-$1-$2.md5 ] || ffmpeg -y -nostdin -hide_banner -loglevel error -i $src -vf format=$dl -f framemd5 $O/swdl-$1-$2.md5
    same=$(diff <(grep -v "^#" $O/swdl-$1-$2.md5 | awk -F, "{print \$NF}") <(grep -v "^#" $O/hw-$mode.md5 | awk -F, "{print \$NF}") >/dev/null && echo yes || echo no)
    echo "VA_GETIMAGE $mode $1 $2 rc=$rc frames=$(grep -vc "^#" $O/hw-$mode.md5) bitexact=$same seconds=$(echo "$t1 - $t0" | bc) fps=$(echo "scale=1; $4 / ($t1 - $t0)" | bc)"
    tail -2 $O/hw-$mode.err
  done
done
