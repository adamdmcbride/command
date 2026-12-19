#!/bin/bash
# Pi/MacBook: the whole Khronos WebGL CTS for one version, part by part (parts.py), each part one GPU job:
# private headless Weston + official Firefox (run-webgl.sh) on the driver KIT selects. Finished parts are kept.
# Pi parts run under env/guard.sh (V3D reset check, plasmashell check, STOP file).
# Usage: run-cts.sh <1.0.4|2.0.1> [part-name regex]   Results: logs/webgl/<KIT>-<ver>-<part>.txt; summary on stdout.
set -u
K=$HOME/claude-khronos; V=$1; ONLY=${2:-.}; KN=${KIT:-next}; [ -n "${MAC:-}" ] && KN=mac
P=$K/webgl/parts-$V.txt; python3 -I $K/webgl/parts.py $K/src/WebGL/sdk/tests $V > $P
while read -r name n inc; do
  echo "$name" | grep -qE "$ONLY" || continue
  r=$K/logs/webgl/$KN-$V-$name.txt
  [ -s $r ] && { echo "SKIP $name (done)"; continue; }
  [ -e $K/logs/SUSPECT-webgl-$KN-$V-$name ] && { echo "SKIP $name (suspected V3D reset)"; continue; }
  [ -z "${MAC:-}" ] && [ -e $K/queue/STOP ] && { echo "STOP: $(cat $K/queue/STOP)"; break; }
  T=$(( 60 + n * 12 )); [ $T -gt 1000 ] && T=1000
  if [ -n "${MAC:-}" ]; then
    $K/mac-run.sh --gpu webgl-$V-$name $K/mac-drv.sh $K/with-screen.sh $K/webgl/run-webgl.sh $KN-$V-$name $V "$inc" $T > /dev/null
  else
    GPU_TIMEOUT=$((T + 60)) $K/env/gpu.sh $K/env/guard.sh webgl-$KN-$V-$name $K/env/with-screen.sh $K/webgl/run-webgl.sh $KN-$V-$name $V "$inc" $T > /dev/null
  fi
  if [ -s $r ]; then echo "PART $name $(python3 -I $K/webgl/summary.py $r | head -1 | cut -d' ' -f2-)"; else echo "PART $name pages=$n NO RESULT (timeout ${T}s)"; fi
done < $P
