#!/bin/bash
# Pi 5: time the f32 and half SGSR fragment chains with one driver (ICD json, or "system"),
#   flock ~/claude-gpu.lock command-fan-max -- [SPEC=x.spec] run-pi.sh DIR ICD TAG
set -uo pipefail
D=$1; ICD=$2; T=$3; cd "$D"; mkdir -p "res-$T"; cd "res-$T"
z=/sys/class/thermal/thermal_zone0
fan(){ for c in $z/cdev*; do [ -f $c/type ] && [ "$(cat $c/type)" = pwm-fan ] && echo "fan=$(cat $c/cur_state)/$(cat $c/max_state) temp_mC=$(cat $z/temp)"; done; }
echo "FAN_BEFORE $(fan)"
H=$(mktemp -d); E="HOME=$H MESA_SHADER_CACHE_DISABLE=true"
[ "$ICD" = system ] || E="$E VK_DRIVER_FILES=$ICD"
ln -sf ../in720.rgba in720.rgba; for f in ../out/*.spv; do ln -sf "$f" .; done
env $E timeout 600 ../upchain ../half/${SPEC:-half.spec} > upchain.log 2>&1; echo "upchain rc=$?"
echo "FAN_AFTER $(fan)"; rm -rf "$H"
grep -E "^(CHAIN|PASS|device)" upchain.log
