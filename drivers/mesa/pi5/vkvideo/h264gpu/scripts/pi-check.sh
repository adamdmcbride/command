#!/bin/bash
# Pi (run through pi-locked-show.sh): decodes streams with h264gpu on V3D and
# compares every frame's per-plane MD5 with the FFmpeg software reference.
#   pi-check.sh RUN_DIR [--first] [--opts "h264gpu options"] [--clip-timeout S] name...
# Names come from $D/clips (x264, ref in $D/ref) or $D/conf (ITU, ref next to
# it). Stops at the first crash, timeout or GPU reset. --first decodes only
# one picture of the first stream with one picture in flight (bring-up).
source "$(dirname "$0")/pi-env.sh"
run=$1; shift
mkdir -p "$run" "$D/home"
first=0 opts="" per_clip=300
while [ $# -gt 0 ]; do
  case "$1" in
    --first) first=1 ;;
    --opts) opts=$2; shift ;;
    --clip-timeout) per_clip=$2; shift ;;
    *) break ;;
  esac
  shift
done
exec > >(tee -a "$run/log") 2>&1
echo "h264gpu check $(date +%FT%T) resets=$(resets) temp=$(temp_c)C fan=$(fan)"
r0=$(resets)
status=0
for name in "$@"; do
  bs=$D/clips/$name.264 ref=$D/ref/$name.md5
  [ -f "$bs" ] || { bs=$D/conf/$name.bs; ref=$D/conf/$name.md5; }
  extra=""
  [ "$first" = 1 ] && extra="--frames 1 --frames-in-flight 1"
  echo "== $name $extra $opts"
  t0=$(date +%s.%N)
  kit "$per_clip" "$D/build/h264gpu" --spv "$D/spv" --md5 --timing $extra $opts "$bs" > "$run/$name.out" 2> "$run/$name.err"
  rc=$?
  t1=$(date +%s.%N)
  grep -E "^(RESULT|CPU|GPU|STAGES)" "$run/$name.out"
  tail -3 "$run/$name.err"
  grep ^frame "$run/$name.out" > "$run/$name.md5"
  n=$(wc -l < "$run/$name.md5")
  if [ "$first" = 1 ]; then ref_cut=$(head -n "$n" "$ref"); else ref_cut=$(cat "$ref"); fi
  if [ "$n" -gt 0 ] && [ "$(cat "$run/$name.md5")" = "$ref_cut" ]; then
    echo "BITEXACT $name frames=$n rc=$rc"
  else
    bad=$(diff <(echo "$ref_cut") "$run/$name.md5" | grep -m1 '^[<>]')
    echo "MISMATCH $name frames=$n/$(echo "$ref_cut" | grep -c .) rc=$rc first-diff: $bad"
    status=1
  fi
  echo "   wall $(echo "$t1 - $t0" | bc) s, temp $(temp_c)C"
  if [ "$(resets)" -gt "$r0" ]; then echo "!!! GPU reset; stopping"; status=3; break; fi
  if [ "$rc" -ge 124 ]; then echo "!!! rc=$rc (timeout/crash); stopping"; status=2; break; fi
  [ "$first" = 1 ] && break
done
exit $status
