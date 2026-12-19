#!/usr/bin/env bash
# Tally a run-fractions.sh result tree: one row per fraction plus a total.
#
#   summarize-fractions.sh ROOT/runs
#
# Columns: fraction, enumerated cases, finished, Pass, NotSupported, Fail,
# QualityWarning + CompatibilityWarning, other statuses, Crash (runner-recorded),
# missing (enumerated minus finished minus crashed), state (DONE or running).
# Writes failures.tsv (fraction, status, case) for every non-Pass, non-NotSupported
# result and every crash. Missing > 0 on a DONE fraction means incomplete coverage.
set -euo pipefail
runs=$(cd "$1" && pwd)
: >"$runs/failures.tsv"
printf 'fraction\tcases\tfinished\tpass\tnotsupported\tfail\twarning\tother\tcrash\tmissing\tstate\n'
tot=(0 0 0 0 0 0 0 0 0)
for d in "$runs"/f[0-9][0-9]; do
  [ -s "$d/cases.txt" ] || continue
  f=${d##*/}
  cases=$(wc -l <"$d/cases.txt")
  # Pair each case name with its status from every part, in order.
  pairs=$(find "$d" -maxdepth 1 -name 'part-*.qpa' | sort -t- -k2 -n | xargs -r cat |
    awk '/^#beginTestCaseResult /{n=$2} /<Result StatusCode="/{if(n!=""){match($0,/StatusCode="[A-Za-z]*"/);s=substr($0,RSTART+12,RLENGTH-13);print s"\t"n;n=""}}')
  count(){ printf '%s\n' "$pairs" | awk -F'\t' -v s="$1" '$1==s{c++}END{print c+0}'; }
  finished=$(printf '%s\n' "$pairs" | grep -c . || true)
  pass=$(count Pass); ns=$(count NotSupported); fail=$(count Fail)
  warn=$(( $(count QualityWarning) + $(count CompatibilityWarning) ))
  other=$((finished - pass - ns - fail - warn))
  crash=0; [ -f "$d/crashes.txt" ] && crash=$(wc -l <"$d/crashes.txt")
  missing=$((cases - finished - crash))
  state=running; [ -e "$d/DONE" ] && state=DONE
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$f" "$cases" "$finished" "$pass" "$ns" "$fail" "$warn" "$other" "$crash" "$missing" "$state"
  printf '%s\n' "$pairs" | awk -F'\t' -v f="$f" '$1!="Pass"&&$1!="NotSupported"&&$1!=""{print f"\t"$1"\t"$2}' >>"$runs/failures.tsv"
  [ -f "$d/crashes.txt" ] && awk -F'\t' -v f="$f" '{print f"\tCrash(exit "$2")\t"$3}' "$d/crashes.txt" >>"$runs/failures.tsv"
  v=("$cases" "$finished" "$pass" "$ns" "$fail" "$warn" "$other" "$crash" "$missing")
  for i in "${!v[@]}"; do tot[i]=$((tot[i] + v[i])); done
done
printf 'total\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t\n' "${tot[@]}"
