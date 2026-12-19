#!/bin/bash
# chain22 (caller holds the GPU lock): real P030 import and SAND scanout on the live kwin 6.6.2-1.2 (patches 0001-0006,
# KWIN_USE_OVERLAYS=1). vaplane3 windows on the real display (R-0684), kit-va7:
#   direct: SAND128 dmabufs straight to kwin (P030 SAND, NV12 SAND); TFU: VAPLANE_TFU=1 linear P010/NV12 for contrast.
# kwin: P030 direct scanout needs kwin/0007-p030-sand-modifier.patch in the installed kwin (record which).
# Records presented fps, scanout tranches kwin sends, V3D busy per 5 s, and dmesg V3D resets.
# Windows go through the Pi session's supported launcher, command-kde-run --wait (it reads
# /run/command-kde/session.env); Mesa/VA variables are given only to vaplane3 inside it. Nothing written to
# /run/command-kde; KDE's /proc is not read.
P=$HOME/claude-standards; O=$P/runs/n1219; K=$P/kit-va7; out=$O/chain22.txt; : > $out
S=/run/command-kde/kde02
test -S $S && test -r /run/command-kde/session.env || { echo "SCREEN refused: no live KDE session" >> $out; echo CHAIN22_DONE >> $out; exit 0; }
rs() { dmesg 2>/dev/null | grep -c "v3d.*Resetting GPU"; }; R0=$(rs)
g(){ awk 'NR>1{s+=$4} END{printf "%.1f", s/1e6}' /sys/devices/platform/axi/1002000000.gpu/gpu_stats; }
a=$(g); sleep 5; b=$(g); echo "START $(date +%T) resets=$R0 IDLE v3d_ms_in_5s=$(echo "$b - $a" | bc) CmaFree=$(awk '/CmaFree/{print $2}' /proc/meminfo)kB" >> $out
# Device-side checks for the 2026-12-19 findings (read-only, no DRM master, no commit):
#  planefmt: NV12/P030 SAND128 in each plane's IN_FORMATS; kwin matches modifiers exactly, so without kwin/0007 a
#            SAND128_COL_HEIGHT(h) dmabuf never matches the base SAND128 the plane lists, and P030 is missing from
#            kwin's FormatInfo table altogether (so its plane map never holds it).
#  fdleak:   v3d screen fd ownership (fdfix.patch) on the Mesa kit, before/after counts plus EBADF closes under strace.
MK=$P/${MESAKIT:-kit-f48}; MB=$P/${MESABASE:-kit-f33}
echo "=== planefmt" >> $out; timeout -k 5 20 $P/bin/planefmt >> $out 2>&1; echo "rc=$?" >> $out
fdl() { local k=$1 t; t=$(mktemp -d /tmp/cstd-c22-XXXX)
  timeout -k 5 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true LD_LIBRARY_PATH=$k __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json \
    GBM_BACKENDS_PATH=$k/gbm strace -f -qq -e trace=close -o $t/st $P/bin/fdleak >> $out 2>&1; echo "rc=$? ebadf_closes=$(grep -c EBADF $t/st)" >> $out; rm -rf $t; }
echo "=== fdleak $(basename $MK) (fdfix)" >> $out; fdl $MK
echo "=== fdleak $(basename $MB) (before fdfix, for contrast)" >> $out; fdl $MB
bc() { local k=$1 t; t=$(mktemp -d /tmp/cstd-c22-XXXX)
  timeout -k 5 60 env HOME=$t MESA_SHADER_CACHE_DISABLE=true LD_LIBRARY_PATH=$k __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json $P/bin/bocache >> $out 2>&1; echo "rc=$?" >> $out; rm -rf $t; }
echo "=== bocache $(basename $MK) (stale BOs freed on release)" >> $out; bc $MK
echo "=== bocache $(basename $MB) (before, for contrast)" >> $out; bc $MB
run() { local tag=$1 clip=$2 tfu=$3
  echo "=== $tag $clip" >> $out; local t; t=$(mktemp -d /tmp/cstd-c22-XXXX); a=$(g)
  timeout -k 5 60 command-kde-run --wait env VAPLANE_TFU=$tfu HOME=$t LIBVA_DRIVERS_PATH=$K/dri \
    LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K $P/bin/vaplane3 $P/va-out/$clip 420 2>&1 \
    | grep -v "^libva-v4l2request\|^\[hevc\|^PRESENTED" | tail -25 >> $out
  echo "rc=${PIPESTATUS[0]} v3d_ms=$(echo "$(g) - $a" | bc) resets=$(rs)" >> $out; rm -rf $t
  [ "$(rs)" != "$R0" ] && { echo "V3D RESET during $tag; stopping" >> $out; echo CHAIN22_DONE >> $out; exit 3; }
}
run direct-p030 test-3840x2160-main10-60-120.mkv 0
run direct-nv12 test-3840x2160-main-60-120.mkv 0
run tfu-p010   test-3840x2160-main10-60-120.mkv 1
run tfu-nv12   test-3840x2160-main-60-120.mkv 1
test -S $S && echo "KDE after: up" >> $out || echo "KDE after: DOWN" >> $out
echo "END $(date +%T)" >> $out; echo CHAIN22_DONE >> $out
