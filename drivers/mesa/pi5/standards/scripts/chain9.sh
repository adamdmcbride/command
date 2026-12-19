#!/bin/bash
# chain9 (holds the GPU lock): vaplane3 TFU route on the desktop kwin: P030 4K -> P010 linear, NV12 4K -> NV12 linear.
P=$HOME/claude-standards; O=$P/runs/n1219; K=$P/kit-va; out=$O/vaplane3.txt; : > $out
g(){ awk "NR>1{s+=\$4} END{printf \"%.1f\", s/1e6}" /sys/devices/platform/axi/1002000000.gpu/gpu_stats; }
a=$(g); sleep 5; b=$(g); echo "IDLE v3d_ms_in_5s=$(echo "$b - $a" | bc)" >> $out
for f in test-3840x2160-main10-60-120.mkv test-3840x2160-main-60-120.mkv; do
  echo "=== TFU $f" >> $out
  timeout 60 env VAPLANE_TFU=1 WAYLAND_DISPLAY=/run/command-kde/kde02 HOME=$O LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
    $P/bin/vaplane3 $P/va-out/$f 420 2>&1 | grep -v "^libva-v4l2request\|^\[hevc\|^PRESENTED" >> $out; echo "rc=$?" >> $out
done
echo CHAIN9_DONE >> $out
