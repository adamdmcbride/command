#!/bin/bash
# One windowed route only. Never claim the former multi-renderer WORLD_PASS.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $# == 0 || ( $# == 1 && $1 == quick ) ]] || exit 64
check() {
  local want=$1 summary=$2 rc=0
  shift 2
  log=$("$@") || rc=$?
  printf '%s\n' "$log"
  [[ $rc == "$want" && $(grep -E '^[A-Z]+_(PASS|FAIL)' <<< "$log") =~ $summary ]] || exit 1
}
examples=(crowd plants ground icons fog)
check 0 '^SUMS_PASS [1-9][0-9]* passed, 0 failed$' tests/gpu.sh headless --script res://tests/sums.gd
check 0 '^PICTURES_PASS 45 passed, 0 failed$' tests/renderers.sh "${examples[@]}"
stock=$(awk '/^PASS / {print $2}' <<< "$log" | LC_ALL=C sort -u)
[[ $(wc -l <<< "$stock") -eq 45 ]]
check 1 '^PICTURES_FAIL 0 passed, 45 failed \(sabotaged\)$' tests/gpu.sh share --script res://tests/pictures.gd -- "${examples[@]}" sabotage out=res://out/sabotage
[[ $(awk '/^FAIL / {print $2}' <<< "$log" | LC_ALL=C sort -u) == "$stock" ]]
views() { awk '/^(PASS|FAIL) (missing\/|scale:)/ {print $2}' <<< "$log" | LC_ALL=C sort -u; }
check 0 '^MISSING_PASS$' tests/gpu.sh share --script res://tests/missing.gd
visible=$(views)
[[ $(wc -l <<< "$visible") -eq 12 ]]
check 1 '^MISSING_FAIL \(sabotaged\)$' tests/gpu.sh share --script res://tests/missing.gd -- sabotage
[[ $(views) == "$visible" ]]
grep -Eq '^FAIL missing/[^:]+: [1-9][0-9]+ units in view, missing \{' <<< "$log"
check 0 '^FAR_PASS 0 wrong$' tests/gpu.sh share --fixed-fps 60 --script res://tests/far.gd
grep -q '^PASS  fewer triangles far out:' <<< "$log"
grep -q '^PASS  fewer in the shadows:' <<< "$log"
if [[ $# == 0 ]]; then check 0 '^BENCH_PASS$' tests/gpu.sh take --script res://tests/bench.gd; fi
echo "WORLD_ONE_CHECKS_OK ${1:-full} (historical matrix untested)"
