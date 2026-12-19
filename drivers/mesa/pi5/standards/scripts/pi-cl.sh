#!/bin/bash
# Pi: runs OpenCL-CTS test binaries against the private rusticl kit (nothing installed).
#   pi-cl.sh KITDIR OUT [csv-or-list] [per-test timeout s]
# The list has Mesa CI's format "Name,path/to/test args". Lines starting with # are skipped.
# Fan at full while running; throwaway HOME; one line per test in OUT/results.tsv.
set -u
kit=$(cd "$1" && pwd); out=$2; list=${3:-$HOME/claude-standards/opencl_conformance_tests_mesa.csv}; tmo=${4:-900}
cts=$HOME/claude-standards/clcts/test_conformance
mkdir -p "$out" "$out/icd" "$out/home"; out=$(cd "$out" && pwd)
echo "$kit/libRusticlOpenCL.so.1" > "$out/icd/rusticl.icd"
zone=/sys/class/thermal/thermal_zone0
# Fan: the caller wraps this script in command-fan-max (owner rule: auto fan, max while testing).
export OCL_ICD_VENDORS=$out/icd LD_LIBRARY_PATH=$kit HOME=$out/home XDG_CACHE_HOME=$out/home/cache ${PI_CL_ENV:-}
clinfo > "$out/clinfo.txt" 2>&1; clinfo --raw > "$out/clinfo-raw.txt" 2>&1
: > "$out/results.tsv"
tr -d '\r' < "$list" | grep -v '^\s*#' | grep -v '^\s*$' | grep -v '^CL_DEVICE_TYPE_CPU' | while IFS=, read -r name cmd; do
  [ -n "${ONLY:-}" ] && ! echo "$name" | grep -qE "$ONLY" && continue
  bin=${cmd%% *}; args=${cmd#"$bin"}; [ "$args" = "$cmd" ] && args=
  log="$out/$(echo "$name" | tr ' /()' '____').log"
  t0=$(date +%s)
  ( cd "$cts/$(dirname "$bin")" && timeout "$tmo" "./$(basename "$bin")" $args ) > "$log" 2>&1; rc=$?
  t=$(( $(date +%s) - t0 )); temp=$(( $(cat $zone/temp) / 1000 ))
  summ=$(grep -aE "^(PASSED|FAILED) |FAILED [0-9]+ of|PASSED [0-9]+ of|Not supported|not supported" "$log" | tail -1 | cut -c1-120)
  printf '%s\t%s\t%ss\t%sC\t%s\n' "$name" "$rc" "$t" "$temp" "$summ" | tee -a "$out/results.tsv"
done
