#!/bin/bash
# Runs in the M5 guest: decodes every clip (t/clips) and conformance stream
# (t/conf) with h264gpu on lavapipe, one at a time, and compares each frame's
# per-plane MD5 with the reference. Writes t/results.tsv and prints totals.
#   run-suite.sh G [clips|conf|all]
set -uo pipefail
G=${1:?usage: run-suite.sh G [clips|conf|all]}
which=${2:-all}
L=/mnt/command-os/work/claude-vkvideo/av1gpu/lvp
export LD_LIBRARY_PATH=$L/root/usr/lib/aarch64-linux-gnu VK_DRIVER_FILES=$L/lvp.json VK_ICD_FILENAMES=$L/lvp.json
export HOME=$G/home LP_NUM_THREADS=4
mkdir -p "$HOME" "$G/t/out"
out=$G/t/results-$which.tsv
printf 'set\tname\tformat\tresult\tframes\tref_frames\tfirst_bad\tnote\n' > "$out"
run() {  # set name bitstream ref fmt
  local set=$1 name=$2 bs=$3 ref=$4 fmt=$5
  timeout -k 10 1200 "$G/build/h264gpu" --spv "$G/spv" --md5 "$bs" > "$G/t/out/$name.out" 2> "$G/t/out/$name.err"
  local rc=$?
  grep ^frame "$G/t/out/$name.out" > "$G/t/out/$name.md5"
  local n nr bad note res
  n=$(wc -l < "$G/t/out/$name.md5"); nr=$(wc -l < "$ref")
  bad=$(diff <(cut -d' ' -f3- "$ref") <(cut -d' ' -f3- "$G/t/out/$name.md5") | sed -n '1s/^\([0-9]*\).*/\1/p')
  note=$(grep -m1 -E 'UNSUPPORTED|error|Error' "$G/t/out/$name.err" | tr '\t' ' ' | cut -c1-120)
  if [ "$rc" -eq 3 ]; then res=UNSUPPORTED
  elif [ "$n" -gt 0 ] && [ "$n" -eq "$nr" ] && [ -z "$bad" ]; then res=BITEXACT
  elif [ "$rc" -ne 0 ]; then res="FAIL(rc=$rc)"
  else res=MISMATCH; fi
  [ -n "$bad" ] && bad=$((bad - 1))
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$set" "$name" "$fmt" "$res" "$n" "$nr" "${bad:--}" "$note" >> "$out"
}
if [ "$which" != conf ]; then
  for f in "$G"/t/clips/*.264; do n=$(basename "$f" .264); run x264 "$n" "$f" "$G/t/ref/$n.md5" yuv420p; done
fi
if [ "$which" != clips ]; then
  for b in "$G"/t/conf/*.bs; do n=$(basename "$b" .bs); run itu "$n" "$b" "$G/t/conf/$n.md5" "$(cat "$G/t/conf/$n.fmt" 2>/dev/null)"; done
fi
# ITU streams bit-exact here: the set pi-stage.sh copies and pi-bringup.sh runs
[ "$which" != clips ] && awk -F'\t' '$1 == "itu" && $4 == "BITEXACT" {print $2}' "$out" > "$G/t/conf/pass.txt"
echo "VERDICT suite $which: $(cut -f4 "$out" | tail -n +2 | sort | uniq -c | tr '\n' ' ')"
