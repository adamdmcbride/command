#!/bin/bash
# Pi (caller holds the GPU lock): kwin playback halved after the KDE restart (chain14: 28.7 fps, 15.85 ms render per
# frame vs 59.6 fps / 8.28 ms before). Isolate it: the same clip on kit-va7, on kit-va (sand128 only, no TFU patch)
# and at 1080p; plus the output mode kwin drives now.
P=$HOME/claude-standards; O=$P/va-out
# The active mode is the one kscreen marks "*" (the sysfs modes list starts with the EDID preferred mode, not the
# active one).
env WAYLAND_DISPLAY=/run/command-kde/kde02 XDG_RUNTIME_DIR=/run/command-kde timeout 10 kscreen-doctor -o 2>&1 | \
  sed "s/\x1b\[[0-9;]*m//g" | awk '/^Output:/{o=$3} /Modes:/{for(i=1;i<=NF;i++) if($i ~ /\*/) print "OUTPUT " o " active=" $i}'
for r in "kit-va7 test-3840x2160-main-60-120.mkv" "kit-va test-3840x2160-main-60-120.mkv" "kit-va7 test-1920x1080-main-60-120.mkv"; do set -- $r; K=$P/$1
  echo "=== vaplane2 $1 $2"
  timeout 60 env WAYLAND_DISPLAY=/run/command-kde/kde02 HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
    $P/bin/vaplane2 $O/$2 420 2>&1 | grep "^GPU\|^RESULT\|rror" | head -4; done
echo CHAIN15_DONE
