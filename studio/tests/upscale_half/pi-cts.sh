#!/bin/bash
# Pi 5: a dEQP-VK subset for 16-bit float arithmetic against one private V3DV (VK_DRIVER_FILES).
#   flock ~/claude-gpu.lock command-fan-max -- pi-cts.sh ICD_JSON OUT [ENV=VALUE ...]
# The list is made reproducibly from the installed suite's vk-default lists (cases.txt in OUT).
# Throwaway HOME; deqp capped at DEQP_S seconds (default 1080); LIST=file runs only those cases; run again with the same OUT to continue after a crash.
set -uo pipefail
ICD=$1; OUT=$2; shift 2
A=~/cts-combined/suite/vk-default; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
if [ ! -s "$OUT/cases.txt" ]; then
 { grep -h "^dEQP-VK.spirv_assembly.instruction.compute.float16\." $A/spirv-assembly.txt
   grep -h "^dEQP-VK.spirv_assembly.instruction.compute\.\(fconvert\|convert\).*16" $A/spirv-assembly.txt
   grep -h "^dEQP-VK.glsl.builtin.precision_fp16" $A/glsl.txt
   grep -h "^dEQP-VK.spirv_assembly.instruction.graphics.float16\." $A/spirv-assembly.txt | awk "NR%8==0"
   grep -h "^dEQP-VK.compute.pipeline.basic.float16" $A/compute.txt; } > "$OUT/cases.txt"
fi
done_list=$OUT/done.txt; touch "$done_list"
# a case that began and did not end crashed the run: it counts as done (listed in crashed.txt)
for q in "$OUT"/part-*.qpa; do [ -e "$q" ] || continue
 awk '/^#beginTestCaseResult/{c=$2} /^#endTestCaseResult/{c=""} END{if(c!="")print c}' "$q"; done > "$OUT/crashed.txt"
{ cat "$OUT"/part-*.qpa 2>/dev/null | grep -a '^#beginTestCaseResult' | awk '{print $2}'; } > "$done_list"
grep -vxF -f "$done_list" "$OUT/cases.txt" > "$OUT/left.txt" || :
n=$(ls "$OUT"/part-*.qpa 2>/dev/null | wc -l)
[ -n "${LIST:-}" ] && cp "$LIST" "$OUT/left.txt"
echo "CTS $(wc -l < "$OUT/cases.txt") cases, $(wc -l < "$OUT/left.txt") left, fan $(command-fan-max status 2>/dev/null)"
H=$(mktemp -d); trap 'rm -rf "$H"' EXIT
cd ~/cts-combined/suite
timeout ${DEQP_S:-1080} env HOME="$H" MESA_SHADER_CACHE_DISABLE=true VK_DRIVER_FILES="$ICD" LD_LIBRARY_PATH=$HOME/cts-combined/bin "$@" \
  ./deqp-vk --deqp-caselist-file="$OUT/left.txt" --deqp-log-filename="$OUT/part-$n.qpa" \
  --deqp-log-images=disable --deqp-log-shader-sources=disable --deqp-watchdog=enable --deqp-terminate-on-device-lost=enable > "$OUT/part-$n.out" 2>&1
echo "deqp rc=$? fan $(command-fan-max status 2>/dev/null)"
for q in "$OUT"/part-*.qpa; do awk '/^#beginTestCaseResult/{c=$2} /^#endTestCaseResult/{c=""} END{if(c!="")print c}' "$q"; done > "$OUT/crashed.txt"
echo "crashed: $(cat "$OUT/crashed.txt" | tr '\n' ' ')"
for q in "$OUT"/part-*.qpa; do awk '/^#beginTestCaseResult/{n=$2} /StatusCode="(Fail|Crash|InternalError)"/{print n}' "$q"; done > "$OUT/failed.txt"
echo "failed: $(cat "$OUT/failed.txt" | tr '\n' ' ')"
cat "$OUT"/part-*.qpa | grep -a '<Result StatusCode' | sed 's/.*StatusCode="\([A-Za-z]*\)".*/\1/' | sort | uniq -c | tr '\n' ' '; echo
