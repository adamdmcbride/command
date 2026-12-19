#!/bin/bash
# Pi (caller holds the GPU lock): kit-f20 = kit-f17 + the hw lane's hardware tessellation (hwtess.patch, hw-tess-delta
# from claude/pi5-hw d2b8243 rebased onto this stack; the compute route stays as the fallback) + yuvplanes.patch
# (EXT_YUV_target rendered per plane: no chroma shadow or resolve without a depth buffer; the chroma pass shades one
# 4x sample per luma pixel and the store resolve box-averages them; V3D_YUV_CHROMA=centre gives the one-sample pass). Checks: dEQP-GLES31
# tessellation (the hw lane's 437 list), KHR-GLES31 tessellation (this lane's 261 list), the tess probes, yuvt2
# (per-plane model + depth fallback, timings) and eglcs surfaceless. Then the P030 allocation failure on kit-f17
# under strace (failing DRM ioctls) and gdb (backtrace). Stops on any new V3D reset.
P=$HOME/claude-standards; cd $P; O=$P/runs/n1219/c20; mkdir -p $O; K=$P/kit-f20
rs() { dmesg 2>/dev/null | grep -c "v3d.*Resetting GPU"; }
R0=$(rs); echo "START $(date +%T) fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)"
chk() { local n; n=$(rs); if [ "$n" != "$R0" ]; then echo "V3D RESET during: $1 (reset lines $R0 -> $n); stopping"; dmesg | grep "v3d.*Resetting GPU" | tail -3; echo CHAIN20_DONE; exit 3; fi; }
qpa() { cat "$1"/part-*.qpa 2>/dev/null | grep -o 'StatusCode="[A-Za-z]*"' | sort | uniq -c | tr -s ' \n' ' '; }
echo "=== dEQP-GLES31 / KHR-GLES31 tessellation lists (437 + 261): HELD, R-0642 (broad conformance waits for the end)"
echo "=== probes kit-f20"; timeout 240 bash $P/pi-probes.sh $K $O/probes 2>&1 | grep -E "^(tesscount|RESULT tessmulti|RESULT)" | head -12; chk probes
withkit() { local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-c20-XXXX)
  timeout ${BOXT:-120} env HOME=$t MESA_SHADER_CACHE_DISABLE=true LD_LIBRARY_PATH=$k __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json "$@" 2>&1; rm -rf $t; }
echo "=== yuvt2 kit-f20, box chroma (default)"; BOXT=300 withkit kit-f20 $P/bin/yuvt2 | grep -E "PASS|FAIL|RESULT|^TIME|^SIZE|^  " | head -48; chk yuvt2
echo "=== yuvt2 kit-f20, centre chroma (V3D_YUV_CHROMA=centre)"; BOXT=300 withkit kit-f20 env V3D_YUV_CHROMA=centre YUVT_CHROMA=centre $P/bin/yuvt2 | grep -E "FAIL|RESULT|^TIME|^  " | head -30; chk yuvt2-centre
echo "=== eglcs surfaceless kit-f20"; BOXT=60 withkit kit-f20 $P/bin/eglcs surfaceless | tail -2; chk eglcs
VK=$P/kit-va7; F10=$P/va-out/test-3840x2160-main10-60-120.mkv
va() { local t; t=$(mktemp -d /tmp/cstd-c20-XXXX); timeout 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true LIBVA_DRIVERS_PATH=$VK/dri LIBVA_DRIVER_NAME=v4l2_request \
  LD_LIBRARY_PATH=$VK:$P/kit-f17 __EGL_VENDOR_LIBRARY_FILENAMES=$P/kit-f17/egl.json "$@"; rm -rf $t; }
echo "=== P030 alloc failure, kit-f17: strace of failing ioctls ($(grep CmaFree /proc/meminfo | tr -s ' '))"
va strace -f -e trace=ioctl -e status=failed -o $O/p030.strace $P/bin/vaegl $F10 0 100 200 > $O/p030-s.log 2>&1; echo "rc=$? $(grep -c . $O/p030.strace) failed ioctls"
grep -v "EAGAIN\|ENOTTY\|EINVAL" $O/p030.strace | head -8; grep -o "= -1 E[A-Z]*" $O/p030.strace | sort | uniq -c
grep "RESULT\|error" $O/p030-s.log | head -3
echo "--- v3d fdinfo now"; for q in /proc/[0-9]*; do for f in $q/fdinfo/*; do grep -qs "^drm-driver:.v3d" $f && echo "$(tr '\0' ' ' < $q/cmdline | cut -c1-40) $(grep -s '^drm-total-memory' $f)"; done; done 2>/dev/null | sort | uniq -c | sort -rn | head -8
echo "=== P030 under gdb, kit-f17 (up to 3 runs until one fails)"
for i in 1 2 3; do va gdb -q -batch -ex "set pagination off" -ex run -ex "bt 24" --args $P/bin/vaegl $F10 0 100 200 > $O/p030-gdb$i.log 2>&1
  if grep -q "SIG\|Failed to allocate" $O/p030-gdb$i.log; then grep -E "Failed to allocate|signal|^#" $O/p030-gdb$i.log | head -22; break; else echo "run $i ok: $(grep RESULT $O/p030-gdb$i.log)"; fi; done
chk p030
echo "END $(date +%T) $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
echo CHAIN20_DONE
