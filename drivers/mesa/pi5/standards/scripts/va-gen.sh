#!/bin/bash
# Pi, CPU only: x265 test clips for pi-va.sh (same names it uses).
O=$HOME/claude-standards/va-out
for c in "3840x2160 120 main 60" "3840x2160 60 main10 30" "3840x2160 120 main10 60"; do set -- $c
  pix=yuv420p; [ $3 = main10 ] && pix=yuv420p10le; f=$O/test-$1-$3-$4-$2.mkv
  [ -e $f ] || nice ffmpeg -y -nostdin -hide_banner -loglevel error -f lavfi -i testsrc2=size=$1:rate=$4 -frames:v $2 -pix_fmt $pix -c:v libx265 -preset ultrafast -x265-params log-level=error $f
  echo made $f; done
