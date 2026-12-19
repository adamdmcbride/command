#!/bin/bash
# Pi (caller holds the GPU lock, under 19 min): GL_EXT_YUV_target (yuvtarget.patch) before/after.
#   kit-f14 = stack + perf 0003 + yuvtarget; kit-f15 = stack + perf 0003 (the "before").
# 1. probes/yuvt.cpp on both: per-texel render/sample/clear/partial/flush checks, a second context sampling
#    after a flush and after an EGL fence, then 1080p and 4K timings (yuv target vs two-pass R8 + half RG8).
# 2. The import path the patch changes (NV12 dma-bufs now import as native NV12): vaegl on 4K NV12 SAND128
#    (plane byte checks, whole-image external sampling, GL-only re-import loop) and 4K P030.
# 3. p030gl2 (perf 0003's check) at 1, 2 and 4 draws per frame, HINT=2020.
# kwin playback is not compared here (held until the Pi session's kwin A/Bs finish).
P=$HOME/claude-standards; cd $P; VK=$P/kit-va7
VA="LIBVA_DRIVERS_PATH=$VK/dri LIBVA_DRIVER_NAME=v4l2_request"
F8=$P/va-out/test-3840x2160-main-60-120.mkv; F10=$P/va-out/test-3840x2160-main10-60-120.mkv
withkit() {  # withkit KIT cmd...: the kit's EGL plus the VA driver, throwaway HOME
  local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-c17-XXXX)
  timeout ${BOXT:-120} env HOME=$t MESA_SHADER_CACHE_DISABLE=true $VA LD_LIBRARY_PATH=$VK:$k \
    __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json "$@" 2>&1 | grep -v "^libva\|^\[hevc\|^FIT BT"; rm -rf $t
}
echo "START $(date -u +%T) fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)"
for k in kit-f14 kit-f15; do echo "=== yuvt $k"; BOXT=240 withkit $k $P/bin/yuvt; done
for k in kit-f15 kit-f14; do
  echo "=== vaegl $k 4K NV12"; BOXT=200 withkit $k $P/bin/vaegl $F8 3 100 200 | grep "^CHECK\|^EXTERNAL\|^RESULT\|^TIMING\|^EXPORT 3840"
  echo "=== vaegl $k 4K P030"; BOXT=200 withkit $k $P/bin/vaegl $F10 0 100 200 | grep "^EXTERNAL\|^RESULT\|^TIMING\|^EXPORT 3840"
done
for k in kit-f15 kit-f14; do for d in 1 2 4; do
  echo "=== p030gl2 $k HINT=2020 DRAWS=$d"; HINT=2020 DRAWS=$d withkit $k env HINT=2020 DRAWS=$d $P/bin/p030gl2 $F10 30 40 | tail -4
done; done
echo "END $(date -u +%T) $(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
echo CHAIN17_DONE
