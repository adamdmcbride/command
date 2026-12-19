#!/bin/bash
# Pi, for the bundle/run owner (R-0687): the full OpenCL-CTS run on one rusticl kit, in parts.
#   cts-full.sh KITDIR OUTDIR safe|reset
# safe  : every CSV part except the hang-risk ones, each part its own GPU-lock turn (<= 19 min,
#         per-test timeout 1110 s), plus conversions split in two halves.
# reset : the hang-risk parts (supergroup barrier kernels can reset the V3D, which kills kwin):
#         run only in a reset slot, alone, one part per turn, stopping at the first reset.
# Uses ~/claude-opencl/{pi-cl.sh,opencl_conformance_tests_mesa.csv} and CTS main (clcts-main).
# Every turn: flock ~/claude-gpu.lock command-fan-max -- ... timeout -k 10.
set -u
kit=$1; out=$2; mode=$3
cd ~/claude-opencl
csv=opencl_conformance_tests_mesa.csv
RISK='^(Half Ops|C11 Atomics|Basic|Workgroups)$'
turn() {  # name, then the command
  local n=$1; shift
  flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
    timeout -k 10 1140 "$@"
  echo "PART $n rc=$?" | tee -a "$out/parts.txt"
}
mkdir -p "$out"
names=$(tr -d '\r' < $csv | grep -v '^\s*#' | grep -v '^\s*$' | grep -v '^CL_DEVICE_TYPE_CPU' | cut -d, -f1)
if [ "$mode" = safe ]; then
  echo "$names" | grep -vE "$RISK" | while IFS= read -r n; do
    ONLY="^$(printf '%s' "$n" | sed 's/[][().*^$+?{}|\\]/\\&/g')\$" CTS=$HOME/claude-opencl/clcts-main \
      turn "$n" ./pi-cl.sh "$kit" "$out" $csv 1110
  done
  # conversions is commented out of the CSV (Mesa CI): run it here, wimpy, in two halves by destination type
  for half in "uchar_* char_* ushort_* short_*" "uint_* int_* float_* double_* ulong_* long_*"; do
    turn "Conversions $half" bash -c "set -f; cd clcts-main/test_conformance/conversions && OCL_ICD_VENDORS=$out/icd LD_LIBRARY_PATH=$kit HOME=$out/home ./test_conversions -w $half gpu > '$out/conversions_$(echo $half | tr -d " *").log' 2>&1"
  done
elif [ "$mode" = reset ]; then
  r0=$(dmesg | grep -c 'Resetting GPU')
  echo "$names" | grep -E "$RISK" | while IFS= read -r n; do
    ONLY="^$n\$" CTS=$HOME/claude-opencl/clcts-main turn "$n" ./pi-cl.sh "$kit" "$out" $csv 1110
    r1=$(dmesg | grep -c 'Resetting GPU')
    [ "$r1" -gt "$r0" ] && { echo "STOP: $n reset the GPU ($r0 -> $r1)" | tee -a "$out/parts.txt"; break; }
  done
fi
