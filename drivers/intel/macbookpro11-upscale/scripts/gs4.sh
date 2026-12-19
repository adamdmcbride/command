#!/bin/bash
# guarded gamescope probe: kill at 84 C, checked every 0.5 s; short windows
set -uo pipefail
cd ~/command-hardware-test/cq95; O=upscale
log(){ echo "$(date +%T) $*" | tee -a $O/gs4.log; }
exec 9<../iris16/run.lock; flock -w 3600 9 || exit 44
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 200); do [ "$(cat $pkg/temp)" -le 55000 ] && break; sleep 2; done; }
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
G=/opt/command-os/graphics
export LD_LIBRARY_PATH=$G/lib VK_DRIVER_FILES=$G/share/vulkan/icd.d/intel_hasvk_icd.json VK_ICD_FILENAMES=$G/share/vulkan/icd.d/intel_hasvk_icd.json
r=/sys/class/drm/card0/power/rc6_residency_ms
probe(){ # name cmd...
  local name=$1; shift; cool
  setsid "$@" >$O/gs4-$name.log 2>&1 & local p=$!
  local peak=0 a b t0 t1 i
  for i in $(seq 1 8); do t=$(cat $pkg/temp); [ $t -gt $peak ] && peak=$t; [ $t -ge 84000 ] && break; sleep .5; done
  a=$(cat $r); t0=$(date +%s%N)
  for i in $(seq 1 16); do t=$(cat $pkg/temp); [ $t -gt $peak ] && peak=$t; [ $t -ge 84000 ] && break; sleep .5; done
  b=$(cat $r); t1=$(date +%s%N)
  kill -TERM -- -$p 2>/dev/null; sleep 1; kill -KILL -- -$p 2>/dev/null; wait $p 2>/dev/null
  log "$name busy_pct=$(awk -v a=$a -v b=$b -v e=$(( (t1-t0)/1000000 )) 'BEGIN{printf "%.1f",100*(1-(b-a)/e)}') peak_mc=$peak"
}
probe vkcube-fifo vkcube --present_mode 2 --width 640 --height 360
probe gs-noscale ./$O/gamescope-nocap --backend wayland -w 640 -h 360 -W 640 -H 360 -r 30 -F nearest -- vkcube --present_mode 2 --width 640 --height 360
for f in nearest linear fsr nis sgsr; do
  probe gs-$f ./$O/gamescope-nocap --backend wayland -w 640 -h 360 -W 2560 -H 1600 -r 30 -F $f -- vkcube --present_mode 2 --width 640 --height 360
done
log GS4_DONE
