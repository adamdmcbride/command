#!/bin/bash
# Per-frame MD5 of dav1d's output (film grain applied, as av1gpu does), in the
# "frame N <md5>" format av1gpu --md5 prints.  CPU only; no GPU lock needed.
#   ref-md5.sh AV1GPU_BINARY OUT_DIR clip.ivf...
set -euo pipefail
bin=$1 out=$2; shift 2
mkdir -p "$out"
for clip in "$@"; do
  name=$(basename "$clip" .ivf)
  info=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height,pix_fmt -of csv=p=0 "$clip")
  IFS=, read -r w h fmt <<< "$info"
  bits=8; case "$fmt" in *10*) bits=10 ;; esac
  nice -n 10 timeout -k 10 900 dav1d -q -i "$clip" --muxer yuv -o - 2>/dev/null \
    | "$bin" --md5-yuv "$w" "$h" "$bits" - > "$out/$name.md5"
  echo "$name ${w}x${h} ${bits}-bit frames=$(wc -l < "$out/$name.md5")"
done
