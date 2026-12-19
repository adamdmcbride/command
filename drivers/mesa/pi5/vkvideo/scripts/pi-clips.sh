#!/bin/bash
# Pi: makes the HEVC test clips (software x265 only) and their software-decode framemd5
# references in ~/claude-vkvideo/clips. CPU only, low priority. Re-running skips existing clips.
#   name WxH fps frames depth extra-x265-params [profile]
set -eu
d=~/claude-vkvideo/clips; mkdir -p "$d"; cd "$d"
mk() { n=$1 s=$2 r=$3 f=$4 b=$5 x=${6:-}
  [ -s "$n.hevc" ] && [ -s "$n.sw.md5" ] && return 0
  pf=yuv420p; prof=main; [ "$b" = 10 ] && { pf=yuv420p10le; prof=main10; }
  prof=${7:-$prof}
  nice -n19 ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=$s:rate=$r,format=$pf" -frames:v "$f" \
    -c:v libx265 -preset fast -profile:v $prof -x265-params "log-level=error${x:+:$x}" -f hevc "$n.hevc"
  opf=nv12; [ "$b" = 10 ] && opf=p010le
  nice -n19 ffmpeg -hide_banner -loglevel error -y -i "$n.hevc" -pix_fmt $opf -f framemd5 "$n.sw.md5"
  echo "CLIP $n $(grep -vc '^#' "$n.sw.md5") frames"
}
mk m8-720p30   1280x720  30 60 8
mk m8-1080p30  1920x1080 30 60 8
mk m8-1080p60  1920x1080 60 120 8
mk m10-720p30  1280x720  30 60 10
mk m10-1080p30 1920x1080 30 60 10
mk m10-1080p60 1920x1080 60 120 10
# coding-tool variety at 1080p (slices, WPP, weighted prediction, long-term refs, scaling lists)
mk m8-1080-slices 1920x1080 30 30 8 "slices=4"
mk m8-1080-wpp    1920x1080 30 30 8 "wpp=1"
mk m8-1080-wp     1920x1080 30 30 8 "weightp=1:weightb=1"
mk m8-1080-ltr    1920x1080 30 30 8 "keyint=60:ref=4:bframes=8:b-pyramid=1"
mk m8-1080-sl     1920x1080 30 30 8 "scaling-list=default"
# Main Still Picture (general_profile_idc 3): one Main intra picture with the profile rewritten
# (x265's mainstillpicture profile writes RExt Main Intra instead).
msp() { local c=$1 z=$2
  [ -s "$c.hevc" ] && [ -s "$c.sw.md5" ] && return 0
  mk "$c-main" "$z" 1 1 8 "keyint=1"
  python3 -I ~/claude-vkvideo/tools/hevc-set-profile.py "$c-main.hevc" "$c.hevc" 3
  nice -n19 ffmpeg -hide_banner -loglevel error -y -i "$c.hevc" -pix_fmt nv12 -f framemd5 "$c.sw.md5"
  cmp <(grep -v '^#' "$c.sw.md5") <(grep -v '^#' "$c-main.sw.md5") && echo "CLIP $c profile 3, same picture as $c-main"
}
msp msp-1080 1920x1080
# 4K: decoded only once the Pi boots with the larger CMA area
if [ "${UHD:-0}" = 1 ]; then
mk m8-2160p30  3840x2160 30 60 8
mk m8-2160p60  3840x2160 60 120 8
mk m10-2160p30 3840x2160 30 60 10
mk m10-2160p60 3840x2160 60 120 10
msp msp-2160 3840x2160
fi
echo CLIPS_DONE
