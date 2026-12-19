#!/bin/bash
# gamescope filter cost on the stock Mesa 26.3.2 HasVK (WSI-capable), vkcube 640x360 -> 2560x1600, 60 Hz
set -uo pipefail
cd ~/command-hardware-test/cq95
O=upscale; log(){ echo "$(date +%T) $*" | tee -a $O/gs2.log; }
exec 9<../iris16/run.lock; flock -w 5400 9 || exit 44
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 120); do [ "$(cat $pkg/temp)" -le 58000 ] && break; sleep 2; done; }
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
G=/opt/command-os/graphics
export LD_LIBRARY_PATH=$G/lib VK_DRIVER_FILES=$G/share/vulkan/icd.d/intel_hasvk_icd.json VK_ICD_FILENAMES=$G/share/vulkan/icd.d/intel_hasvk_icd.json
vulkaninfo --summary > $O/gs2-vulkaninfo.txt 2>&1; log "vulkaninfo rc=$? $(grep -E 'deviceName|apiVersion|driverInfo' $O/gs2-vulkaninfo.txt | tr -s ' ' | tr '\n' ' ' | cut -c1-200)"
cool; log "idle $(bash busy.sh 10)"
# control: vkcube alone in a desktop window (FIFO, 60 Hz)
( timeout -k 3 22 vkcube --width 640 --height 360 >$O/gs2-vkcube.log 2>&1 ) & p=$!; sleep 6
kill -0 $p 2>/dev/null && log "vkcube alone: $(bash busy.sh 12)" || log "vkcube alone exited: $(tail -2 $O/gs2-vkcube.log|tr '\n' ' ')"; wait $p
for f in nearest linear fsr nis sgsr pixel nearest; do
  cool
  ( timeout -k 3 24 gamescope --backend wayland -w 640 -h 360 -W 2560 -H 1600 -r 60 -F $f -- vkcube --width 640 --height 360 >$O/gs2-$f.log 2>&1 ) & gp=$!
  sleep 7
  if kill -0 $gp 2>/dev/null; then log "$f: $(bash busy.sh 12)"; else log "$f exited early: $(grep -iE 'error|fail' $O/gs2-$f.log | head -3 | tr '\n' ' ' | cut -c1-250)"; fi
  wait $gp
done
log GS2_DONE
