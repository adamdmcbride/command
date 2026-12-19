#!/bin/bash
# Pi: imgw on several drivers in one lock hold.   imgw-ab.sh OUT "filters" NAME=PREFIX|KIT ...
set -u
here=$(dirname "$(readlink -f "$0")"); out=$1; f=$2; shift 2; mkdir -p "$out"
for nv in "$@"; do n=${nv%%=*}; "$here/pi-imgw.sh" "${nv#*=}" "$out/$n" $f > /dev/null 2>&1
  grep IMGW "$out/$n/imgw.txt" | grep -v DONE | sed "s/^/$n /"; done | tee "$out/ab.txt"
