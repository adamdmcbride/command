#!/bin/bash
# Alternating A/B(/C) campaign: rounds x drivers, rotated order each round, cooled before each pass.
# usage: campaign.sh <outroot> <rounds> <suite> <name=driver>...   e.g. campaign.sh ~/claude-intel-perf/runs/base 3 all cf=cf stock=stock
# Ends with one verdict line: CAMPAIGN_DONE <outroot> | CAMPAIGN_FAIL <why>
set -uo pipefail
ROOT=$1; R=$2; SUITE=$3; shift 3; S=$(cd "$(dirname "$0")" && pwd)
names=(); drvs=(); for a in "$@"; do names+=("${a%%=*}"); drvs+=("${a#*=}"); done
pkg=; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && pkg=$z/temp; done
mkdir -p "$ROOT"; n=${#names[@]}
for r in $(seq 1 "$R"); do
  for k in $(seq 0 $((n-1))); do j=$(( (k + r - 1) % n ))
    o="$ROOT/r$r-${names[$j]}"
    [ -f "$o.ok" ] && continue   # resume: this pass already finished
    ok=0; for t in 1 2 3; do rm -rf "$o"; bash "$S/bench.sh" "$o" "${drvs[$j]}" "$SUITE" > "$o.log" 2>&1 && { ok=1; touch "$o.ok"; sleep ${PASS_GAP:-60}; break; }; sleep 60; done
    [ $ok = 1 ] || { echo "CAMPAIGN_FAIL r$r ${names[$j]} $(tail -1 "$o.log")"; exit 1; }
  done
done
python3 -I "$S/summarize.py" "$ROOT" > "$ROOT/summary.txt" 2>&1 || { echo "CAMPAIGN_FAIL summarize"; exit 1; }
echo "CAMPAIGN_DONE $ROOT"
