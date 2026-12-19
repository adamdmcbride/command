#!/bin/bash
# Pi (caller holds the GPU lock, under 19 min): kit-f17 = f14 + the split-plane sampler cap, the glClear fix for
# YUV formats, glInvalidateFramebuffer skipping the chroma reload, and eglcs-fix2 (sRGB pbuffer configs, no silent
# linear fallback). kit-f15 = the same stack without yuvtarget ("before"). Surfaceless/GBM only; the kwin runs
# are in chain18w.sh, which waits for the desktop.
P=$HOME/claude-standards; cd $P; VK=$P/kit-va7; W=/run/command-kde/kde02
VA="LIBVA_DRIVERS_PATH=$VK/dri LIBVA_DRIVER_NAME=v4l2_request"
F8=$P/va-out/test-3840x2160-main-60-120.mkv; F10=$P/va-out/test-3840x2160-main10-60-120.mkv
withkit() {  # withkit KIT cmd...: the kit's EGL plus the VA driver, throwaway HOME
  local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-c18-XXXX)
  timeout ${BOXT:-120} env HOME=$t MESA_SHADER_CACHE_DISABLE=true $VA LD_LIBRARY_PATH=$VK:$k \
    __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json ${XENV:-} "$@" 2>&1 | grep -v "^libva\|^\[hevc\|^FIT BT"; rm -rf $t
}
echo "START $(date -u +%T) fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)"
rs() { dmesg 2>/dev/null | grep -c "v3d.*Resetting GPU"; }
R0=$(rs)
chk() { local n; n=$(rs); if [ "$n" != "$R0" ]; then echo "V3D RESET during: $1 (reset lines $R0 -> $n); stopping"; dmesg | grep "v3d.*Resetting GPU" | tail -3; echo "CHAIN18_DONE"; exit 3; fi; }
echo "=== yuvt kit-f17"; BOXT=300 withkit kit-f17 $P/bin/yuvt
for k in kit-f15 kit-f17; do
  echo "=== vaegl $k 4K NV12"; BOXT=200 withkit $k $P/bin/vaegl $F8 3 100 200 | grep "^CHECK\|^EXTERNAL\|^RESULT\|^TIMING"
  echo "=== vaegl $k 4K P030"; BOXT=200 withkit $k $P/bin/vaegl $F10 0 100 200 | tail -8
done
for k in kit-f15 kit-f17; do for d in 1 4; do
  echo "=== p030gl2 $k HINT=2020 DRAWS=$d"; withkit $k env HINT=2020 DRAWS=$d $P/bin/p030gl2 $F10 30 40 | grep -v "^WORST\|^CENTRE"
done; done
chk "previous step" CHAIN18_DONE
echo "=== eglcs surfaceless kit-f17"; BOXT=60 withkit kit-f17 $P/bin/eglcs surfaceless | tail -13
G='\.(wide_color|hdr_metadata)\.'
chk "previous step" CHAIN18_DONE
echo "=== dEQP-EGL surfaceless kit-f17"; TAG=cs ONLY="$G" KIT=kit-f17 BUDGET=200 ./egl-run.sh | tail -5
echo "END $(date -u +%T) $(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
chk "last step" CHAIN18_DONE
echo CHAIN18_DONE
