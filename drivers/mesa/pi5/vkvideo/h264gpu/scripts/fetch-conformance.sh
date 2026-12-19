#!/bin/bash
# Runs in the M5 guest. Downloads the ITU-T H.264.1 conformance bitstreams
# from the official ITU server (AVCv1 and FRExt; the 4:2:2 Hi422 set is left
# out), records their sha256 in $G/dl/conf/SHA256SUMS, unpacks each into
# $G/t/conf/<name>/ and writes the reference per-frame MD5s from the stock
# FFmpeg software decoder ($G/t/conf/<name>.md5) plus the stream's pixel
# format ($G/t/conf/<name>.fmt).
#   fetch-conformance.sh G [--prep-only]   (--prep-only: unpack what is downloaded)
set -uo pipefail
G=${1:?usage: fetch-conformance.sh G [--prep-only]}
prep_only=${2:-}
BASE=https://www.itu.int/wftp3/av-arch/jvt-site/draft_conformance
FF=$G/ff/stock/ffmpeg
mkdir -p "$G/dl/conf" "$G/t/conf"
list=$G/dl/conf/list.txt
if [ "$prep_only" = --prep-only ]; then
  list=$G/dl/conf/list-prep.txt
  (cd "$G/dl/conf" && ls */*.zip) > "$list"
else
for dir in AVCv1 FRExt; do
  curl -sfL "$BASE/$dir/" | grep -oi 'HREF="[^"]*\.zip"' | sed 's#.*/##;s/"//' | sort -u | grep -v '^Hi422' |
  while read -r z; do
    f=$G/dl/conf/$dir/$z
    mkdir -p "$G/dl/conf/$dir"
    [ -s "$f" ] || curl -sfL --retry 3 -o "$f.part" "$BASE/$dir/$z" && mv -f "$f.part" "$f" 2>/dev/null
    echo "$dir/$z"
  done
done > "$G/dl/conf/list.txt"
( cd "$G/dl/conf" && sha256sum $(cat list.txt) > SHA256SUMS )
fi
n=0
while read -r rel; do
  name=$(basename "$rel" .zip)
  d=$G/t/conf/$name
  if [ ! -d "$d" ]; then
    mkdir -p "$d" && (cd "$d" && python3 -c "import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall('.')" "$G/dl/conf/$rel")
  fi
  # bitstream: the largest file with a known bitstream extension
  bs=$(find "$d" -type f \( -iname '*.264' -o -iname '*.26l' -o -iname '*.jsv' -o -iname '*.jvt' -o -iname '*.avc' -o -iname '*.h264' -o -iname '*.bit' -o -iname '*.bits' \) -printf '%s %p\n' | sort -nr | head -1 | cut -d' ' -f2-)
  [ -n "$bs" ] || { echo "NOBITSTREAM $name"; continue; }
  ln -sfn "$bs" "$G/t/conf/$name.bs"
  if [ ! -s "$G/t/conf/$name.md5" ] || [ "$G/t/conf/$name.md5" -ot "$0" ]; then
    "$FF" -v error -i "$bs" -f null - 2>/dev/null
    fmt=$("$FF" -hide_banner -i "$bs" 2>&1 | sed -n 's/.*Video: h264[^,]*, \([a-z0-9]*\).*/\1/p' | head -1)
    echo "$fmt" > "$G/t/conf/$name.fmt"
    "$FF" -v error -strict strict -i "$bs" -f yuv4mpegpipe -pix_fmt yuv420p -strict -1 - 2>/dev/null | "$G/build/h264gpu" --md5-y4m - > "$G/t/conf/$name.md5"
  fi
  n=$((n + 1))
done < "$list"
echo "conformance streams ready: $n"
