#!/bin/bash
# R-0670 upchain timings on the Pi 5 (Command OS r26, system V3DV), under the GPU lock and fan at maximum.
set -uo pipefail
cd "$(dirname "$0")"
OUT=${1:-results-pi.txt}; shift || true
[ "$(systemctl is-active docker)" = active ] && { echo "UPT_PI docker is on"; exit 46; }
exec 9>~/claude-gpu.lock; flock -w 5400 9 || { echo "UPT_PI no gpu lock"; exit 44; }
chains=${*:-$(grep '^chain ' chains.spec | cut -d' ' -f2)}
# (the Pi's clock falls in a pause, so no rest: 300 ms of the chain first, then the timed ones)
sed -e 's/^rest .*/rest 0/' -e 's/^warm_ms .*/warm_ms 300/' chains.spec > pi.spec
command-fan-max -- bash -c '
  OUT=$1; shift
  z=/sys/class/thermal/thermal_zone0
  fan(){ for c in $z/cdev[0-9] $z/cdev[0-9][0-9]; do [ -f $c/type ] && [ "$(cat $c/type)" = pwm-fan ] && printf "%s/%s" "$(cat $c/cur_state)" "$(cat $c/max_state)"; done; }
  cool(){ for i in $(seq 1 120); do [ "$(cat $z/temp)" -le 55000 ] && break; sleep 2; done; }
  : > $OUT; hot=0
  for c in "$@"; do
    cool; s=$(cat $z/temp); f0=$(fan)
    ./upchain pi.spec $c > run.log 2>&1 &
    pid=$!
    while kill -0 $pid 2>/dev/null; do
      [ "$(cat $z/temp)" -ge 82000 ] && { kill $pid; hot=$((hot+1)); echo "HOT $c killed at $(cat $z/temp)" >> $OUT; }
      sleep 0.2
    done
    wait $pid; rc=$?
    tail_="start_mc=$s end_mc=$(cat $z/temp) fan=$f0,$(fan) rc=$rc"
    grep -E "^(CHAIN|PASS)" run.log | awk -v t="$tail_" "{print \$0, t}" >> $OUT
    [ $rc = 0 ] || tail -5 run.log >> $OUT
  done
  grep -m1 "^device" run.log >> $OUT
  echo "UPT_PI_DONE chains=$(grep -c "^CHAIN" $OUT) hot=$hot" >> $OUT
' _ "$OUT" $chains
tail -1 $OUT
