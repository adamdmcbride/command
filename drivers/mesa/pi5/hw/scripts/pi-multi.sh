#!/bin/bash
# pi-multi.sh API KIT SPEC OUT: several CTS runs under one GPU lock.
# SPEC lines: name|ENV=a ENV2=b|list|box-seconds   (whole file must stay under 20 min)
# Per run: pass/fail counts, seconds, GPU resets inside that run. Stops after MAXRESETS (default 6) resets in all.
set -u
# Under chain.sh (HWLOCKED=1) the lock is already held.
if [ -n "${HWLOCKED:-}" ]; then LK=""; else LK="flock $HOME/claude-gpu.lock command-fan-max --"; fi
H=$HOME/claude-hw; api=$1; kit=$(cd "$2" && pwd); spec=$(readlink -f "$3"); out=$4
mkdir -p "$out"; out=$(cd "$out" && pwd)
$LK env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
  XDG_CACHE_HOME=$H/home/cache bash -c '
  api=$1 kit=$2 spec=$3 out=$4 H=$5 total=0
  while IFS="|" read -r name envs list box; do
    [ -z "$name" ] && continue; d=$out/$name; mkdir -p $d
    b0=$(dmesg | grep -c "v3d.*Resetting GPU"); t0=$(date +%s)
    env $envs DEQP_WATCHDOG=${DEQP_WATCHDOG:-enable} timeout $box bash $H/cts/run-list.sh $api $kit $H/$list $d/r > $d/log 2>&1; rc=$?
    r=$(( $(dmesg | grep -c "v3d.*Resetting GPU") - b0 )); total=$((total+r))
    echo "RUN $name env=[$envs] rc=$rc secs=$(( $(date +%s)-t0 )) $(cat $d/r/part-*.qpa 2>/dev/null | grep -o "StatusCode=\"[A-Za-z]*\"" | sort | uniq -c | tr -s " \n" " ") gpu_resets=$r" | tee $d/verdict >> $out/verdicts
    if [ $total -ge ${MAXRESETS:-6} ]; then echo "STOPPED total_resets=$total" >> $out/verdicts; break; fi
  done < $spec' _ "$api" "$kit" "$spec" "$out" "$H"
echo "MULTI $(basename $spec) done" >> $out/verdicts
