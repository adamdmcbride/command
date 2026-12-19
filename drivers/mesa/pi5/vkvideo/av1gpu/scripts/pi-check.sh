#!/bin/bash
# Pi (run through pi-locked-show.sh): decodes clips with av1gpu and compares
# every frame's MD5 with dav1d's (ref/<clip>.md5 from ref-md5.sh).
#   pi-check.sh RUN_DIR [--first] [--play CLIP] [--opts "av1gpu options"] clip.ivf...
# Stops at the first crash, timeout or GPU reset. --first decodes only 1 frame
# of the first clip, one submit per dispatch with each name logged (bring-up).
source "$(dirname "$0")/pi-env.sh"
run=$1; shift
mkdir -p "$run"
first=0 play="" opts="" per_clip=300
while [ $# -gt 0 ]; do
  case "$1" in
    --first) first=1 ;;
    --play) play=$2; shift ;;
    --opts) opts=$2; shift ;;
    --clip-timeout) per_clip=$2; shift ;;
    *) break ;;
  esac
  shift
done
exec > >(tee -a "$run/log") 2>&1
echo "av1gpu check $(date +%FT%T) resets=$(resets) temp=$(temp_c)C fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)/$(cat /sys/class/thermal/cooling_device0/max_state 2>/dev/null)"
r0=$(resets)
status=0
for clip in "$@"; do
  name=$(basename "$clip" .ivf)
  extra=""
  [ "$first" = 1 ] && extra="--frames 1 --sync-each"
  out=""
  [ "$name" = "$play" ] && out="-o $run/$name.yuv"
  echo "== $name $extra $opts"
  t0=$(date +%s.%N)
  kit "$per_clip" "$D/av1gpu" --spv "$D/spv" --md5 --timing $extra $opts $out "$clip" > "$run/$name.out" 2> "$run/$name.err"
  rc=$?
  t1=$(date +%s.%N)
  grep -E "^(RESULT|CPU|GPU|STAGES)" "$run/$name.out"
  tail -3 "$run/$name.err"
  grep ^frame "$run/$name.out" > "$run/$name.md5"
  ref="$D/ref/$name.md5"
  n=$(wc -l < "$run/$name.md5")
  [ "$first" = 1 ] && ref_cut=$(head -n "$n" "$ref") || ref_cut=$(cat "$ref")
  if [ "$n" -gt 0 ] && [ "$(cat "$run/$name.md5")" = "$ref_cut" ]; then
    echo "BITEXACT $name frames=$n rc=$rc"
  else
    bad=$(diff <(echo "$ref_cut") "$run/$name.md5" | grep -m1 '^[<>]' )
    echo "MISMATCH $name frames=$n/$(echo "$ref_cut" | grep -c .) rc=$rc first-diff: $bad"
    status=1
  fi
  echo "   wall $(echo "$t1 - $t0" | bc) s, temp $(temp_c)C"
  if [ "$(resets)" -gt "$r0" ]; then echo "!!! GPU reset; stopping"; status=3; break; fi
  if [ "$rc" -ge 124 ]; then echo "!!! rc=$rc (timeout/crash); stopping"; status=2; break; fi
  [ "$first" = 1 ] && break
done
if [ -n "$play" ] && [ -f "$run/$play.yuv" ]; then
  info=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height,pix_fmt -of csv=p=0 "$(ls "$D"/clips/"$play".ivf ~/claude-vkvideo/bbb/"$play".ivf 2>/dev/null | head -1)")
  IFS=, read -r w h fmt <<< "$info"
  echo "== playing $play.yuv (${w}x${h} $fmt) on screen"
  play_yuv "$run/$play.yuv" "$w" "$h" "$fmt" 24
  rm -f "$run/$play.yuv"
fi
echo "DONE status=$status resets=$(resets) temp=$(temp_c)C"
[ -z "${NO_SLEEP:-}" ] && sleep 8
exit $status
