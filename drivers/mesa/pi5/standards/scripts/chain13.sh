#!/bin/bash
# Pi (caller holds the GPU lock): EXT_shader_clock on kit-f12 (system driver as the "not exposed" reference),
# then kit-va7 (write fences off by default): vafence, vagetimg 1080p/4K NV12 bit-exact, kwin 4K NV12 playback.
P=$HOME/claude-standards; O=$P/va-out
echo "=== clock system driver"; timeout 60 env HOME=$P/home $P/bin/clock 2>&1 | tail -6
echo "=== clock kit-f12"; BOXT=120 $P/one-probe.sh $P/kit-f12 clock 2>&1 | tail -8
K=$P/kit-va7; V="HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K"
echo "=== vafence kit-va7 (fences off: expect the same stub as kit-va5)"
env $V timeout 120 $P/bin/vafence $O/test-1920x1080-main-60-120.mkv 30 2>/dev/null | grep "^SUMMARY\|^RESULT"
echo "=== vafence kit-va7 V4L2R_WRITE_FENCE=1"
env $V V4L2R_WRITE_FENCE=1 timeout 120 $P/bin/vafence $O/test-1920x1080-main-60-120.mkv 30 2>/dev/null | grep "^SUMMARY\|^RESULT"
for c in test-1920x1080-main-60-120.mkv test-3840x2160-main-60-120.mkv; do echo "--- vagetimg kit-va7 $c CMA_FREE_KB $(awk '/CmaFree/{print $2}' /proc/meminfo)"
  env $V timeout 240 $P/bin/vagetimg $O/$c 60 2>/dev/null | grep "^GETIMAGE\|^RESULT"; done
echo "=== vaplane2 kit-va7 4K NV12 through kwin"
timeout 60 env WAYLAND_DISPLAY=/run/command-kde/kde02 $V $P/bin/vaplane2 $O/test-3840x2160-main-60-120.mkv 420 2>&1 | grep "^GPU\|^RESULT"
echo CHAIN13_DONE
