#!/bin/bash
# Pi: runs the CTS cases whose names match REGEX (grep -E, over every list in
# ~/cts-combined/suite/vk-default) against a private kit, inside the private suite copy
# ~/claude-vkvideo/suite: links to ~/cts-combined/suite plus vulkan/video/hevc holding the
# five Khronos samples from ~/claude-vkvideo/cts-clips (sha256 in cts-clips.sha256).
# Data only; nothing in cts-combined changes. Resumes after a crash (that case is Crash).
# Stops starting new batches after BUDGET seconds (default 1000), so the locked run stays
# under 20 minutes; a rerun with the same NAME continues where it stopped.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     pi-cts.sh KIT NAME REGEX [BUDGET]
set -u
D=$HOME/claude-vkvideo; K=$D/$1; name=$2; re=$3; budget=${4:-1000}
src=$HOME/cts-combined/suite; S=$D/suite
if [ ! -d "$S/vulkan/video/hevc" ]; then
  rm -rf "$S"; mkdir -p "$S/vulkan/video/hevc"
  for e in "$src"/*; do [ "$(basename "$e")" = vulkan ] || ln -s "$e" "$S/"; done
  for e in "$src"/vulkan/*; do [ "$(basename "$e")" = video ] || ln -s "$e" "$S/vulkan/"; done
  for e in "$src"/vulkan/video/*; do ln -s "$e" "$S/vulkan/video/"; done
  cp "$D"/cts-clips/* "$S/vulkan/video/hevc/"
fi
(cd "$S/vulkan/video/hevc" && sha256sum -c --quiet "$D/cts-clips.sha256") || { echo "CLIP CHECKSUM FAIL"; exit 1; }
O=$D/cts-$name; mkdir -p "$O" "$D/home"
[ -s "$O/cases.txt" ] || cat "$src"/vk-default/*.txt "$src"/vk-default/*/*.txt 2>/dev/null | grep -E "^($re)" | sort -u > "$O/cases.txt"
touch "$O/results.txt"
echo "CASES $(wc -l < "$O/cases.txt") DONE_BEFORE $(wc -l < "$O/results.txt") TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
t0=$(date +%s); part=$(ls "$O"/part-*.out 2>/dev/null | wc -l)
cd "$S"
while :; do
  cut -d' ' -f1 "$O/results.txt" | sort > "$O/done.sorted"
  comm -23 "$O/cases.txt" "$O/done.sorted" | head -500 > "$O/todo.txt"
  [ -s "$O/todo.txt" ] || { echo "ALL_DONE"; break; }
  [ $(( $(date +%s) - t0 )) -lt "$budget" ] || { echo "BUDGET_STOP"; break; }
  part=$((part + 1)); out=$O/part-$part
  HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K \
    timeout -k 10 $(( budget + 120 - ($(date +%s) - t0) )) ./deqp-vk --deqp-archive-dir="$S" --deqp-caselist-file="$O/todo.txt" \
    --deqp-log-filename="$out.qpa" --deqp-log-images=disable --deqp-log-shader-sources=disable \
    > "$out.out" 2> "$out.err"; rc=$?
  awk '/^Test case /{c=$3; gsub(/[\x27.]+$/,"",c); gsub(/^\x27/,"",c)} /^  (Pass|Fail|NotSupported|QualityWarning|CompatibilityWarning|InternalError|ResourceError|Timeout)/{if(c!=""){print c, $1; c=""}} END{if(c!="") print c, "Crash"}' "$out.out" >> "$O/results.txt"
  [ $rc = 0 ] || echo "part $part rc=$rc"
  # A case that left no result line at all (deqp died before printing) is recorded as Crash.
  if [ $rc != 0 ] && ! grep -q "Crash$" <(tail -1 "$O/results.txt"); then
    cut -d' ' -f1 "$O/results.txt" | sort > "$O/done.sorted"
    first=$(comm -23 "$O/todo.txt" <(sort "$O/done.sorted") | head -1); [ -n "$first" ] && echo "$first Crash" >> "$O/results.txt"
  fi
done
cut -d' ' -f2 "$O/results.txt" | sort | uniq -c
grep -E " (Fail|Crash|InternalError|Timeout)$" "$O/results.txt" | head -30
echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
