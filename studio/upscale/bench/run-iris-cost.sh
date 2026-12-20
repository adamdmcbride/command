#!/bin/bash
# R-0670: Godot's own upscalers (bilinear, FSR 1, FSR 2) on the Iris, 720p -> 1080p in a SubViewport.
set -uo pipefail
cd "$(dirname "$0")"; D=$PWD
OUT=${1:-$D/cost-iris.txt}
exec 9<~/command-hardware-test/iris16/run.lock; flock -w 3600 9 || { echo "COST_IRIS no run lock"; exit 44; }
exec 8</run/command-cooling.request; flock -s -w 600 8 || exit 45
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 55000 ] && break; sleep 2; done
m=${HASVK:-$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v}
rm -rf $D/costhome; mkdir -p $D/costhome
: > $OUT
for mode in native bilinear fsr fsr2 native720; do
  for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 55000 ] && break; sleep 2; done
  s=$(cat $pkg/temp)
  env -i PATH=/usr/bin:/bin HOME=$D/costhome XDG_RUNTIME_DIR=/run/user/$(id -u) WAYLAND_DISPLAY=wayland-1 LD_LIBRARY_PATH=$m/lib64 VK_DRIVER_FILES=$m/hasvk.json VK_ICD_FILENAMES=$m/hasvk.json \
    nice -n 12 timeout -k 5 600 $D/studio --display-driver wayland --rendering-driver vulkan --rendering-method forward_plus --path $D/costproj --resolution 640x360 \
    --script res://upscale_cost_v1.gd -- --frames 120 --modes $mode ${PLAIN:+--plain} > $D/cost.log 2>&1 &
  pid=$!
  # (paused at 80 C until 68 C: the GPU's time per frame is measured by its own clock, so a pause does
  # not change it; stopped at 85 C)
  pauses=0
  while kill -0 $pid 2>/dev/null; do
    t=$(cat $pkg/temp)
    [ $t -ge 85000 ] && { kill $pid; pkill -P $pid; echo "HOT $mode" >> $OUT; }
    if [ $t -ge 80000 ]; then
      pkill -STOP -P $pid; pauses=$((pauses+1))
      for i in $(seq 1 300); do [ "$(cat $pkg/temp)" -le 68000 ] && break; sleep 0.5; done
      pkill -CONT -P $pid
    fi
    sleep 0.2
  done
  echo "$mode pauses=$pauses" >> $OUT
  wait $pid; rc=$?
  cat $D/costhome/.local/share/godot/app_userdata/*/upscale_cost.txt 2>/dev/null | grep -v DONE | sed "s/^/file: /" >> $OUT; rm -f $D/costhome/.local/share/godot/app_userdata/*/upscale_cost.txt
  grep -E "UPSCALE_COST" $D/cost.log | grep -v DONE | sed "s/\$/ start_mc=$s end_mc=$(cat $pkg/temp) rc=$rc/" >> $OUT
  [ $rc = 0 ] || grep -iE "error|fail" $D/cost.log | head -5 >> $OUT
done
echo "COST_IRIS_DONE $(grep -c gpu_ms $OUT)" | tee -a $OUT
