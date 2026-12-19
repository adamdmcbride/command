#!/bin/bash
# Pi: 4K VA-API checks: bitexact + speed (pi-va.sh), then the zero-copy EGL import (bin/vaegl).
# Every run holds ~/claude-gpu.lock (GPU and /dev/video19 are shared).
P=$HOME/claude-standards; GLK=${GLK:-$P/kit-tr5}; O=$P/runs/va4k; mkdir -p $O/home
G="flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD"
for c in "3840x2160 120 main 60" "3840x2160 60 main10 30" "3840x2160 120 main10 60" "1920x1080 120 main 60"; do
  $G timeout 600 bash $P/pi-va.sh $c 2>&1 | grep -E "^VA_" ; done | tee $O/va.txt
K=$P/kit-va
for f in test-3840x2160-main-60-120.mkv test-3840x2160-main10-60-120.mkv; do
  $G timeout 300 env HOME=$O/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K:$GLK \
    __EGL_VENDOR_LIBRARY_FILENAMES=$GLK/egl.json MESA_SHADER_CACHE_DISABLE=true $P/bin/vaegl $P/va-out/$f 3 100 2>&1 | grep -v "^libva-v4l2request" | tail -20
done | tee $O/vaegl.txt
