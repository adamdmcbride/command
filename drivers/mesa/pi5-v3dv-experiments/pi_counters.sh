#!/bin/bash
# pi_counters.sh NAME COMMAND...   (on the Pi)
# Runs COMMAND and reads the V3D counters every 5 s meanwhile, into a new ~/command-build/counters/NAME-TIME/ folder.
# No root, no change to the system.
D=$(cd "$(dirname "$0")" && pwd); O=$HOME/command-build/counters/$1-$(date +%H%M%S); N=$1; shift
mkdir -p "$O" || exit 1
"$@" > "$O/run.log" 2>&1 & J=$!
i=0; while kill -0 $J 2>/dev/null; do i=$((i+1)); python3 "$D/v3dperf.py" 5 --out "$O/s$(printf %03d $i)" >/dev/null 2>"$O/err.log" || sleep 2; done
wait $J; echo "COUNTERS_DONE $N rc=$? samples=$i $O"
grep -h V3D_SUMMARY "$O"/s[0-9]* | tail -3
