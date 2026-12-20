#!/bin/bash
# R-0670: Godot's own upscalers (bilinear, FSR 1, FSR 2) on the Pi 5 in Forward+, 720p -> 1080p in a
# SubViewport. Under the GPU lock and the fan at maximum; stops a run at 82 C.
set -uo pipefail
cd "$(dirname "$0")"; D=$PWD; OUT=${1:-$D/cost-pi.txt}
[ "$(systemctl is-active docker)" = active ] && { echo "COST_PI docker is on"; exit 46; }
exec 9>~/claude-gpu.lock; flock -w 5400 9 || { echo "COST_PI no gpu lock"; exit 44; }
G=${GODOT:-$HOME/claude-pi/bin/godot}
command-fan-max -- bash -c '
  D=$1; OUT=$2; G=$3; z=/sys/class/thermal/thermal_zone0
  fan(){ for c in $z/cdev[0-9] $z/cdev[0-9][0-9]; do [ -f $c/type ] && [ "$(cat $c/type)" = pwm-fan ] && printf "%s/%s" "$(cat $c/cur_state)" "$(cat $c/max_state)"; done; }
  rm -rf $D/costhome; mkdir -p $D/costhome; : > $OUT
  for mode in bilinear fsr fsr2 native720 native; do
    for i in $(seq 1 120); do [ "$(cat $z/temp)" -le 55000 ] && break; sleep 2; done
    s=$(cat $z/temp); f0=$(fan)
    env HOME=$D/costhome XDG_RUNTIME_DIR=/run/command-kde DISPLAY=:0 timeout -k 5 300 $G --rendering-driver vulkan --rendering-method forward_plus \
      --path $D/costproj --resolution 640x360 --script res://upscale_cost_v1.gd -- --frames 120 --modes $mode > $D/cost.log 2>&1 &
    pid=$!
    while kill -0 $pid 2>/dev/null; do [ "$(cat $z/temp)" -ge 82000 ] && { kill $pid; pkill -P $pid; echo "HOT $mode" >> $OUT; }; sleep 0.3; done
    wait $pid; rc=$?
    t="start_mc=$s end_mc=$(cat $z/temp) fan=$f0,$(fan) rc=$rc"
    grep -E "UPSCALE_COST|Forward|Mobile|Compat|Vulkan " $D/cost.log | grep -v DONE | awk -v t="$t" "{print \$0, t}" >> $OUT
    [ $rc = 0 ] || grep -iE "error|fail" $D/cost.log | sort | uniq -c | sort -rn | head -4 >> $OUT
  done
  echo "COST_PI_DONE $(grep -c gpu_ms $OUT)" >> $OUT
' _ "$D" "$OUT" "$G"
tail -1 $OUT
