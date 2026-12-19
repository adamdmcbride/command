#!/bin/bash
# Runs in the M5 guest. Makes the x264 test clips (testsrc2 / mandelbrot +
# noise from the stock ffmpeg build) into $G/t/clips and their reference
# per-frame MD5s (stock FFmpeg software decoder) into $G/t/ref.
#   make-clips.sh G [name...]
set -euo pipefail
G=${1:?usage: make-clips.sh G [name...]}
shift
FF=$G/ff/stock/ffmpeg
X=$G/x264/x264
mkdir -p "$G/t/clips" "$G/t/ref" "$G/t/src"
src() {  # name W H frames
  local f=$G/t/src/$1.y4m
  [ -s "$f" ] && return
  "$FF" -v error -filter_complex "testsrc2=size=$2x$3:rate=30,noise=alls=12:allf=t,format=yuv420p[o]" -map "[o]" -frames:v "$4" -pix_fmt yuv420p -f yuv4mpegpipe "$f"
}
srcm() {  # moving mandelbrot: more texture and motion
  local f=$G/t/src/$1.y4m
  [ -s "$f" ] && return
  "$FF" -v error -filter_complex "mandelbrot=size=$2x$3:rate=30:end_pts=50,noise=alls=6:allf=t,format=yuv420p[o]" -map "[o]" -frames:v "$4" -pix_fmt yuv420p -f yuv4mpegpipe "$f"
}
clip() {  # name source x264-args...
  local name=$1 s=$2; shift 2
  [ -s "$G/t/clips/$name.264" ] || nice -n 10 "$X" --quiet --threads 4 "$@" -o "$G/t/clips/$name.264" "$G/t/src/$s.y4m" 2>/dev/null
  local wh
  wh=$(head -c 200 "$G/t/src/$s.y4m" | sed -n '1s/.* W\([0-9]*\) H\([0-9]*\) .*/\1 \2/p')
  "$FF" -v error -strict strict -i "$G/t/clips/$name.264" -f rawvideo -pix_fmt yuv420p - | "$G/build/h264gpu" --md5-yuv $wh - > "$G/t/ref/$name.md5"
  echo "$name $wh frames=$(wc -l < "$G/t/ref/$name.md5")"
}
want() { [ $# -eq 0 ] || return 0; }
src s144 176 144 30
srcm m144 176 144 30
src s480 854 480 30
srcm m1080 1920 1080 30
srcm m2160 3840 2160 10
clip i144_nodb      s144 --profile baseline --keyint 1 --no-deblock --frames 4
clip i144           s144 --profile baseline --keyint 1 --frames 4
clip bl144          s144 --profile baseline --frames 30
clip bl144_ci       m144 --profile baseline --constrained-intra --frames 30
clip bl144_sl4      s144 --profile baseline --slices 4 --frames 30
clip main144        m144 --profile main --bframes 3 --b-pyramid normal --weightp 2 --frames 30
clip main144_nodb   m144 --profile main --bframes 3 --no-deblock --frames 30
clip main144_tdir   m144 --profile main --bframes 3 --direct temporal --frames 30
clip high144        m144 --profile high --bframes 3 --b-pyramid normal --weightp 2 --8x8dct --frames 30
clip high144_cavlc  m144 --profile high --no-cabac --bframes 2 --8x8dct --frames 30
clip high144_no8x8  m144 --profile high --no-8x8dct --bframes 2 --frames 30
clip high144_sl3    m144 --profile high --slices 3 --bframes 3 --frames 30
clip high144_ref4   m144 --profile high --ref 4 --bframes 3 --b-pyramid strict --weightp 1 --frames 30
clip main480        s480 --profile main --bframes 3 --frames 30
clip high480_db     s480 --profile high --deblock -2:2 --bframes 2 --frames 30
clip high1080       m1080 --profile high --preset medium --frames 30
clip high1080_sl8   m1080 --profile high --slices 8 --frames 30
clip high2160       m2160 --profile high --preset fast --frames 10
