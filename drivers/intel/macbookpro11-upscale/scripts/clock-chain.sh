#!/bin/bash
# Claude elk lane: Q2RTX 1280x720 direct scanout, default GPU clock floor (200 MHz) vs a 900 MHz floor, alternating, 2 rounds
set -uo pipefail
cd ~/command-hardware-test/cq95
O=upscale; log(){ echo "$(date +%T) $*" | tee -a $O/clock.log; }
exec 9<../iris16/run.lock; log lock_wait; flock -w 5400 9 || exit 44; log lock_held
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
H="python3 hctl.py"
ds0=$($H j/getoption render:direct_scanout); log "direct_scanout before: $ds0"
restore(){ $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null; $H eval 'hl.config({render={direct_scanout=0}})' >/dev/null; log "restored $($H j/monitors | tr -d '\n' | grep -oE '"(width|height|scale)": [^,]*' | head -3 | tr '\n' ' ')"; }
c=/sys/class/drm/card0
clk(){ echo $1 | sudo -n tee $c/gt_min_freq_mhz >/dev/null; log "clock floor $(cat $c/gt_min_freq_mhz)-$(cat $c/gt_max_freq_mhz)"; }
trap 'clk 200; restore' EXIT
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 58000 ] && break; sleep 2; done; log "cool pkg=$(cat $pkg/temp)"; }
source ./q2-functions.sh
source ./q2-wayland-functions.sh
one(){ # id kind extra
  cool; log "start $1"
  if [ $2 = xcb ]; then ( run_paced $1 16 masked133 timing "$3" ); else ( run_wayland $1 16 masked133 timing "$3" ); fi
  rc=$?; log "end $1 rc=$rc"
  [ $rc = 0 ] && ( verify_run $1 ) >>$O/clock.log 2>&1 && log "verified $1"
  bash sum.sh $1 | tee -a $O/clock.log
  [ -f $1/mon.log ] && log "mon: $(sort $1/mon.log | uniq -c | sort -rn | head -3 | tr '\n' '|')"
}
mode(){ $H eval 'hl.config({render={direct_scanout=0}})' >/dev/null
  if [ "$1" = native ]; then $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null
  else $H eval "hl.monitor({ output = \"eDP-1\", mode = \"$1@60\", position = \"0x0\", scale = 1 })" >/dev/null; sleep 3; $H eval 'hl.config({render={direct_scanout=1}})' >/dev/null; fi
  sleep 4; log "mode $($H j/monitors | tr -d '\n' | grep -oE '"(width|height|scale)": [^,]*' | head -3 | tr '\n' ' ') ds=$($H j/getoption render:direct_scanout | tr -d '\n')"; }
mode 1280x720
for p in 1 2; do
  clk 200; one k$p-floor200 wayland "+set vid_fullscreen 1 +set vid_geometry 1280x720 +set viewsize 25"
  clk 900; one k$p-floor900 wayland "+set vid_fullscreen 1 +set vid_geometry 1280x720 +set viewsize 25"
done
clk 200
log CLOCK_DONE
