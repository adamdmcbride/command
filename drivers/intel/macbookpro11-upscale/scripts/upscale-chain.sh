#!/bin/bash
# Claude R-0656 upscaling tests on the Iris 5100. Holds the shared run lock for the whole chain.
set -uo pipefail
cd ~/command-hardware-test/cq95
O=upscale; mkdir -p $O
log(){ echo "$(date +%T) $*" | tee -a $O/chain.log; }
exec 9<../iris16/run.lock
log lock_wait; flock -w 5400 9 || { log lock_timeout; exit 44; }
log lock_held
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 120); do [ "$(cat $pkg/temp)" -le ${1:-58000} ] && break; sleep 2; done; log "cool pkg=$(cat $pkg/temp)"; }
busy(){ bash busy.sh $1; }
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
H="python3 hctl.py"
restore(){ $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null 2>&1; }
trap restore EXIT
# ---------- A: panel fitter via a smaller KMS mode ----------
cool
log "A native idle: $(busy 10) | $(busy 10)"
$H j/monitors > $O/mon-native.json
log "A keyword: $($H eval 'hl.monitor({ output = "eDP-1", mode = "1280x800@60", position = "0x0", scale = 1 })' | tr '\n' ' ')"
sleep 6
$H j/monitors > $O/mon-1280.json
log "A mode now: $(python3 -c 'import json;m=json.load(open("'$O'/mon-1280.json"))[0];print(m["width"],m["height"],m["refreshRate"],m["scale"])')"
cat /sys/class/drm/card0-eDP-1/modes > $O/modes-1280.txt
log "A 1280 idle: $(busy 10) | $(busy 10)"
log "A restore: $($H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' | tr '\n' ' ')"
sleep 6
$H j/monitors > $O/mon-restored.json
log "A restored: $(python3 -c 'import json;m=json.load(open("'$O'/mon-restored.json"))[0];print(m["width"],m["height"],m["refreshRate"],m["scale"])')"
# ---------- B: gamescope filter cost, 640x360 -> 2560x1600, vkcube client ----------
m=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
for f in nearest linear fsr nis sgsr pixel nearest; do
  cool 60000
  ( export LD_LIBRARY_PATH="$m/lib64" VK_ICD_FILENAMES="$m/hasvk.json" VK_DRIVER_FILES="$m/hasvk.json"
    timeout -k 3 24 gamescope --backend wayland -w 640 -h 360 -W 2560 -H 1600 -r 60 -F $f -- vkcube >$O/gs-$f.log 2>&1 ) &
  gp=$!
  sleep 7
  if kill -0 $gp 2>/dev/null; then log "B $f: $(busy 12) alive=yes"; else log "B $f: exited early"; fi
  wait $gp; log "B $f rc=$? tail: $(tail -2 $O/gs-$f.log | tr '\n' ' ' | cut -c1-200)"
done
# ---------- C: Q2RTX RCAS-only sharpen, interleaved with controls ----------
source ./q2-functions.sh
RC='+set flt_fsr_enable 2 +set flt_fsr_easu 0 +set flt_fsr_rcas 1 +set flt_fsr_sharpness 0.2'
n=0
for v in ctrl rcas rcas ctrl; do
  n=$((n+1)); id=upscale-q2-$n-$v
  ex=""; [ $v = rcas ] && ex="$RC"
  cool 58000
  log "C start $id"
  ( run_paced $id 16 masked133 timing "$ex" ); rc=$?
  log "C end $id rc=$rc"
  [ $rc = 0 ] && ( verify_run $id ) >>$O/chain.log 2>&1 && log "C verified $id"
  bash sum.sh $id | tee -a $O/chain.log
done
log CHAIN_DONE
