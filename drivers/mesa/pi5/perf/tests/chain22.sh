#!/bin/bash
# Pi chain 22: final_store samples: rtcost2 1920x1080, XR24/AR30 x linear/UIF, 60 frames, 4 runs each, prefix-next.
C=$HOME/claude-perf; T=$C/tests; O=${RUN:-$C/chain22}; mkdir -p $O; t=$(mktemp -d); k=/opt/command-os/mesa-command/lib
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $k > $t/egl.json
E="HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$k GBM_BACKENDS_PATH=$k/gbm"
echo "start $(date -Is) temp=$(cat /sys/class/thermal/thermal_zone0/temp) v3d=$(vcgencmd measure_clock v3d 2>/dev/null)"
for i in 1 2 3 4; do env $E RT_REPS=1 RT_ONLY=XR24-linear,XR24-uif,AR30-linear,AR30-uif $T/rtcost2 60 2>&1 | grep -E "^RT" | sed "s/^/run$i /"; done | tee $O/final_store.txt
echo "temp=$(cat /sys/class/thermal/thermal_zone0/temp) v3d=$(vcgencmd measure_clock v3d 2>/dev/null)"
echo "end $(date -Is) temp=$(cat /sys/class/thermal/thermal_zone0/temp)"; rm -rf $t
