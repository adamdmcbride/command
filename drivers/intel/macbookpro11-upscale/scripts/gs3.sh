#!/bin/bash
# gamescope filters through an uncapped copy (cap_sys_nice makes the loader ignore our ICD), stock HasVK 26.3.2
set -uo pipefail
cd ~/command-hardware-test/cq95
O=upscale; log(){ echo "$(date +%T) $*" | tee -a $O/gs3.log; }
exec 9<../iris16/run.lock; flock -w 5400 9 || exit 44
cp /usr/bin/gamescope $O/gamescope-nocap
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 56000 ] && break; sleep 2; done; }
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
G=/opt/command-os/graphics
export LD_LIBRARY_PATH=$G/lib VK_DRIVER_FILES=$G/share/vulkan/icd.d/intel_hasvk_icd.json VK_ICD_FILENAMES=$G/share/vulkan/icd.d/intel_hasvk_icd.json
run(){ # name W H filter
  cool
  ( timeout -k 3 26 $O/gamescope-nocap --backend wayland -w 640 -h 360 -W $2 -H $3 -r 60 -F $4 -- vkcube --width 640 --height 360 >$O/gs3-$1.log 2>&1 ) & gp=$!
  sleep 8
  if kill -0 $gp 2>/dev/null; then
    r=$(bash busy.sh 12); t=$(cat $pkg/temp); log "$1 ($2x$3 -F $4): $r"
  else log "$1 exited early: $(grep -iE 'error|fail' $O/gs3-$1.log | head -3 | tr '\n' ' ' | cut -c1-250)"; fi
  # guard: stop if the package passes 82 C
  while kill -0 $gp 2>/dev/null; do [ "$(cat $pkg/temp)" -ge 82000 ] && { kill $gp; log "$1 stopped at $(cat $pkg/temp)"; }; sleep 1; done
  wait $gp 2>/dev/null
}
run noscale 640 360 nearest
for f in nearest linear fsr nis sgsr pixel; do run $f 2560 1600 $f; done
run noscale2 640 360 nearest
run nearest2 2560 1600 nearest
log GS3_DONE
