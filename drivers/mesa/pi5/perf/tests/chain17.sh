#!/bin/bash
# Pi chain 17: render-target cost only (rtcost, 1080p and 4K) on prefix-next; the same block as at the end of chain11.
P=$HOME/claude-perf; mkdir -p $P/chain11
for nk in sys=/opt/command-os/mesa-command/lib; do n=${nk%%=*}; k=${nk#*=}; t=$(mktemp -d)
  printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $k > $t/egl.json
  echo "== rtcost $n temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
  HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$k GBM_BACKENDS_PATH=$k/gbm \
    timeout 300 $P/tests/rtcost 120 2>&1 | tee $P/chain11/rtcost-$n.txt
  echo "== rtcost $n 3840x2160"; HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$k GBM_BACKENDS_PATH=$k/gbm RT_W=3840 RT_H=2160 \
    timeout 300 $P/tests/rtcost 60 2>&1 | tee $P/chain11/rtcost4k-$n.txt
  rm -rf $t; done
