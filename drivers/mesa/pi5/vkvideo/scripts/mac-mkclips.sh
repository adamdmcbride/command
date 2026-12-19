#!/bin/bash
# Mac: makes the Big Buck Bunny feasibility clips (run in the folder holding bbb_sunflower_2160p_30fps_normal.mp4; output in out/).
S=bbb_sunflower_2160p_30fps_normal.mp4
enc() { n=$1; shift; nice ffmpeg -nostdin -hide_banner -loglevel error -y -ss 95 -i $S -an "$@" out/$n || echo "FAIL $n"; }
for r in 2160 1080; do
  sc=(); [ $r = 1080 ] && sc=(-vf scale=1920:1080:flags=lanczos)
  enc h264-$r.mkv -frames:v 120 "${sc[@]}" -c:v libx264 -preset medium -crf 21 &
  enc vp9-$r.ivf -frames:v 120 "${sc[@]}" -c:v libvpx-vp9 -b:v 0 -crf 31 -cpu-used 4 -row-mt 1 -tile-columns 2 -threads 8 &
  enc av1-$r.ivf -frames:v 120 "${sc[@]}" -c:v libsvtav1 -preset 8 -crf 30 &
  enc av1m10-$r.ivf -frames:v 120 "${sc[@]}" -pix_fmt yuv420p10le -c:v libsvtav1 -preset 8 -crf 30 &
  [ $r = 1080 ] && enc ffv1-$r.mkv -frames:v 30 "${sc[@]}" -c:v ffv1 -level 3 -slices 24 -slicecrc 0 &
  [ $r = 1080 ] && enc prores-$r.mov -frames:v 30 "${sc[@]}" -c:v prores_ks -profile:v 2 -pix_fmt yuv422p10le &
  wait
done
# High-bitrate set:
enc() { n=$1; shift; nice ffmpeg -nostdin -hide_banner -loglevel error -y -ss 95 -i $S -an -frames:v 120 "$@" out/$n 2>/dev/null || echo "FAIL $n"; }
for r in 2160 1080; do
  sc=(); hb=20M; hh=40M; [ $r = 1080 ] && { sc=(-vf scale=1920:1080:flags=lanczos); hb=8M; hh=12M; }
  enc h264hi-$r.mkv "${sc[@]}" -c:v libx264 -preset medium -b:v $hh -maxrate $hh -bufsize $hh &
  enc vp9hi-$r.ivf "${sc[@]}" -c:v libvpx-vp9 -b:v $hb -cpu-used 4 -row-mt 1 -tile-columns 2 -threads 8 &
  enc av1hi-$r.ivf "${sc[@]}" -c:v libsvtav1 -preset 8 -b:v $hb -svtav1-params rc=1 &
  wait
done
