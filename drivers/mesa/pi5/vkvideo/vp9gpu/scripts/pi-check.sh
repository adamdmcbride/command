#!/bin/bash
# Pi (run through pi-locked-show.sh): decodes clips with vp9gpu on V3D and
# compares every shown frame's MD5 with CLIP.md5 (vpxdec reference or the
# libvpx test vector's .md5). Stops at the first crash, timeout or GPU reset.
#   pi-check.sh RUN_DIR [--clip-timeout S] [--opts "vp9gpu options"] CLIP...
source "$(dirname "$0")/pi-env.sh"
run=$1; shift
mkdir -p "$run"
per_clip=300 opts=""
while [ $# -gt 0 ]; do
  case "$1" in
    --clip-timeout) per_clip=$2; shift ;;
    --opts) opts=$2; shift ;;
    *) break ;;
  esac
  shift
done
exec > >(tee -a "$run/log") 2>&1
echo "vp9gpu check $(date +%FT%T) resets=$(resets) temp=$(temp_c)C fan=$(fan)"
r0=$(resets)
status=0
for clip in "$@"; do
  name=$(basename "$clip")
  echo "== $name $opts"
  t0=$(date +%s.%N)
  kit "$per_clip" "$D/build/vp9gpu" --shaders "$D/spv" --check "$clip.md5" --timing $opts "$clip" \
    > "$run/$name.out" 2> "$run/$name.err"
  rc=$?
  t1=$(date +%s.%N)
  grep -E "^(PASS|FAIL|MISMATCH|timing|  per|  gpu|decode error|init|vulkan)" "$run/$name.err" | head -8
  echo "   rc=$rc wall $(echo "$t1 - $t0" | bc) s, temp $(temp_c)C fan $(fan)"
  grep -q "^PASS" "$run/$name.err" || status=1
  if [ "$(resets)" -gt "$r0" ]; then echo "!!! GPU reset; stopping"; status=3; break; fi
  if [ "$rc" -ge 124 ]; then echo "!!! rc=$rc (timeout/crash); stopping"; status=2; break; fi
done
echo "DONE status=$status"
exit $status
