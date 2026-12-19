#!/bin/bash
# Runs inside the M5 Lima guest: decodes each clip with vp9gpu on lavapipe and
# compares every shown frame's MD5 with the reference (libvpx vpxdec --md5,
# or a libvpx test vector's .md5 file). One lavapipe decode at a time,
# throwaway HOME.
#   m5-check.sh CLIP... [-- extra vp9gpu args]
# A CLIP's reference is CLIP.md5 if present, else it is made with vpxdec.
set -uo pipefail
G=/mnt/command-os/work/claude-vkvideo/vp9gpu
L=/mnt/command-os/work/claude-vkvideo/av1gpu/lvp   # lavapipe build (read-only)
export LD_LIBRARY_PATH=$L/root/usr/lib/aarch64-linux-gnu VK_DRIVER_FILES=$L/lvp.json \
  VK_ICD_FILENAMES=$L/lvp.json LP_NUM_THREADS=${LP_NUM_THREADS:-4}
export HOME=$(mktemp -d /tmp/vp9gpu-home.XXXXXX)
trap 'rm -rf "$HOME"' EXIT
clips=()
extra=()
while [ $# -gt 0 ]; do
  if [ "$1" = -- ]; then shift; extra=("$@"); break; fi
  clips+=("$1"); shift
done
pass=0; fail=0
for c in "${clips[@]}"; do
  ref=$c.md5
  if [ ! -f "$ref" ]; then
    ref=$HOME/ref.md5
    d=$(mktemp -d "$HOME/ref.XXXX")
    "$G/ref-build/vpxdec" --md5 --rawvideo -o "$d/f-%wx%h-%4.raw" "$c" > "$ref" 2>/dev/null
    rm -rf "$d"
  fi
  t0=$(date +%s.%N)
  out=$(timeout -k 5 3600 "$G/build/vp9gpu" --shaders "$G/spv" --check "$ref" "${extra[@]}" "$c" 2>&1 >/dev/null)
  rc=$?
  t1=$(date +%s.%N)
  verdict=$(echo "$out" | grep -E "^(PASS|FAIL)" | tail -1)
  [ -z "$verdict" ] && verdict="ERROR rc=$rc: $(echo "$out" | grep -v '^device' | tail -2 | tr '\n' ' ')"
  printf '%-48s %s  (%.1fs)\n' "$(basename "$c")" "$verdict" "$(echo "$t1 - $t0" | bc)"
  echo "$out" | grep -E "MISMATCH|timing|per coded|gpu stages" | head -6 | sed 's/^/    /'
  case "$verdict" in PASS*) pass=$((pass+1));; *) fail=$((fail+1));; esac
done
echo "VERDICT $pass passed, $fail failed"
