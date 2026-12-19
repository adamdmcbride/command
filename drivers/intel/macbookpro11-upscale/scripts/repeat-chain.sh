#!/bin/bash
# Claude R-0656/R-0657: repeat: alternating XCB copy path and 640x360 direct scanout, 3 pairs
set -uo pipefail
cd ~/command-hardware-test/cq95
O=upscale; log(){ echo "$(date +%T) $*" | tee -a $O/repeat.log; }
exec 9<../iris16/run.lock; log lock_wait; flock -w 5400 9 || exit 44; log lock_held
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
H="python3 hctl.py"
ds0=$($H j/getoption render:direct_scanout); log "direct_scanout before: $ds0"
restore(){ $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null; $H eval 'hl.config({render={direct_scanout=0}})' >/dev/null; log "restored $($H j/monitors | tr -d '\n' | grep -oE '"(width|height|scale)": [^,]*' | head -3 | tr '\n' ' ')"; }
trap restore EXIT
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 58000 ] && break; sleep 2; done; log "cool pkg=$(cat $pkg/temp)"; }
source ./q2-functions.sh
source ./q2-wayland-functions.sh
one(){ # id kind extra
  cool; log "start $1"
  if [ $2 = xcb ]; then ( run_paced $1 16 masked133 timing "$3" ); else ( run_wayland $1 16 masked133 timing "$3" ); fi
  rc=$?; log "end $1 rc=$rc"
  [ $rc = 0 ] && ( verify_run $1 ) >>$O/repeat.log 2>&1 && log "verified $1"
  bash sum.sh $1 | tee -a $O/repeat.log
  [ -f $1/mon.log ] && log "mon: $(sort $1/mon.log | uniq -c | sort -rn | head -3 | tr '\n' '|')"
}
normal(){ $H eval 'hl.config({render={direct_scanout=0}})' >/dev/null; $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null; sleep 4; log "mode $($H j/monitors | tr -d '\n' | grep -oE '"(width|height|scale)": [^,]*' | head -3 | tr '\n' ' ')"; }
small(){ $H eval 'hl.monitor({ output = "eDP-1", mode = "640x360@60", position = "0x0", scale = 1 })' >/dev/null; sleep 4; $H eval 'hl.config({render={direct_scanout=1}})' >/dev/null; log "mode $($H j/monitors | tr -d '\n' | grep -oE '"(width|height|scale)": [^,]*' | head -3 | tr '\n' ' ') ds=$($H j/getoption render:direct_scanout | tr -d '\n')"; }
for p in 1 2 3; do
  normal; one rep$p-xcb xcb ""
  small;  one rep$p-direct wayland "+set vid_fullscreen 1"
done
log REPEAT_DONE
