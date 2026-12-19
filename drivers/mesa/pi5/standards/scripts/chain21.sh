#!/bin/bash
# Pi (caller holds the GPU lock): kit-f29 = kit-f20 + oomclean.patch (a failed GPU allocation drops the job with
# an error instead of writing through a NULL map) + esreg.patch (EXT_shader_texture_lod,
# 2026-12-19: switched from kit-f26 to kit-f29 (= f26 without yuvplanes.patch, which failed the box readback in chain20).
# EXT_shader_non_constant_global_initializers, EXT_multiview_timer_query, OES_fragment_precision_high,
# OES_stencil1/4, INTEL_blackhole_render, MESA_texture_const_bandwidth) + oomfault.patch (V3D_FAIL_BO fault
# injection, EGL_IMG_context_priority at the one level V3D has).
# Checks: esreg; esreg under V3D_FAIL_BO for every BO kind the fixes cover (no run may die on a signal); the
# P030 4K decode with and without injected resource failures; extlist2 on every EGL platform (Wayland and X11
# through a private kwin --virtual, never the desktop); dEQP/KHR cases around the touched code; f32probe (TMU
# behaviour for RGBA32F with LINEAR filters); eglcs.
# Stops on any new V3D reset.
P=$HOME/claude-standards; cd $P; O=$P/runs/n1219/c21; mkdir -p $O; K=$P/kit-f29
rs() { dmesg 2>/dev/null | grep -c "v3d.*Resetting GPU"; }
R0=$(rs); echo "START $(date +%T) fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)"
chk() { local n; n=$(rs); if [ "$n" != "$R0" ]; then echo "V3D RESET during: $1 (reset lines $R0 -> $n); stopping"; dmesg | grep "v3d.*Resetting GPU" | tail -3; echo CHAIN21_DONE; exit 3; fi; }
withkit() { local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-c21-XXXX)
  timeout ${BOXT:-120} env HOME=$t MESA_SHADER_CACHE_DISABLE=true LD_LIBRARY_PATH=$k __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json "$@" 2>&1; local rc=$?; rm -rf $t; return $rc; }
sig() { [ "$1" -ge 128 ] && [ "$1" != 124 ] && echo "SIGNAL$(( $1 - 128 ))" || echo "clean"; }

echo "=== esreg kit-f29"; BOXT=120 withkit kit-f29 $P/bin/esreg > $O/esreg.txt; echo "rc=$?"; cat $O/esreg.txt; chk esreg
echo "=== esreg kit-f20 (before the patches, for contrast)"; BOXT=120 withkit kit-f20 $P/bin/esreg | tail -1; chk esreg-f20

echo "=== V3D_FAIL_BO sweep on esreg, kit-f29"
for spec in CL:1 CL:3 CL:8 tile_alloc:1 tile_alloc:4 TSDA:1 TSDA:4 query:1 resource:2 resource:12 resource:40; do
  BOXT=120 withkit kit-f29 env V3D_FAIL_BO=$spec $P/bin/esreg > $O/fault-$spec.txt; rc=$?
  echo "FAULT $spec rc=$rc $(sig $rc) injected=$(grep -c 'V3D_FAIL_BO: failing' $O/fault-$spec.txt) dropped=$(grep -c 'dropped' $O/fault-$spec.txt) $(tail -1 $O/fault-$spec.txt | grep ESREG)"
  chk fault-$spec
done

VK=$P/kit-va7; F10=$P/va-out/test-3840x2160-main10-60-120.mkv
va() { local k=$P/$1; shift; local t; t=$(mktemp -d /tmp/cstd-c21-XXXX); timeout 120 env HOME=$t MESA_SHADER_CACHE_DISABLE=true LIBVA_DRIVERS_PATH=$VK/dri LIBVA_DRIVER_NAME=v4l2_request \
  LD_LIBRARY_PATH=$VK:$k __EGL_VENDOR_LIBRARY_FILENAMES=$k/egl.json "$@" 2>&1; local rc=$?; rm -rf $t; return $rc; }
echo "=== P030 4K decode -> EGL, kit-f29 ($(grep CmaFree /proc/meminfo | tr -s ' '))"
for i in 1 2 3; do va kit-f29 $P/bin/vaegl $F10 0 100 200 > $O/p030-$i.txt; rc=$?
  echo "run $i rc=$rc $(sig $rc) $(grep -E 'RESULT' $O/p030-$i.txt | head -1) $(grep -m1 'Failed to allocate' $O/p030-$i.txt)"; done; chk p030
echo "=== P030 with injected resource failures, kit-f29"
for n in 2 5 10 20 40; do va kit-f29 env V3D_FAIL_BO=resource:$n $P/bin/vaegl $F10 0 100 200 > $O/p030-fault$n.txt; rc=$?
  echo "resource:$n rc=$rc $(sig $rc) $(grep -E 'RESULT|DIE|error|Error' $O/p030-fault$n.txt | head -2 | tr '\n' ' ')"; done; chk p030-fault

echo "=== extlist2 kit-f29: client, devices, surfaceless, GBM"
BOXT=60 withkit kit-f29 env -u WAYLAND_DISPLAY -u DISPLAY $P/bin/extlist2 > $O/extlist-plain.txt; echo "rc=$? $(grep -c . $O/extlist-plain.txt) lines"; grep -E "VERSION|NODE" $O/extlist-plain.txt
echo "=== extlist2 kit-f29: Wayland and X11 under a private kwin --virtual"
cat > $O/ext-session.sh <<EOS
#!/bin/sh
Xwayland :94 -noreset -nolisten tcp > $O/ext-xwayland.log 2>&1 &
xw=\$!
for i in \$(seq 100); do [ -S /tmp/.X11-unix/X94 ] && break; sleep 0.1; done
t=\$(mktemp -d /tmp/cstd-c21-XXXX)
env DISPLAY=:94 HOME=\$t MESA_SHADER_CACHE_DISABLE=true LD_LIBRARY_PATH=$K __EGL_VENDOR_LIBRARY_FILENAMES=$K/egl.json $P/bin/extlist2 > $O/extlist-wl.txt 2>&1
rc=\$?; rm -rf \$t; kill \$xw 2>/dev/null; exit \$rc
EOS
chmod 700 $O/ext-session.sh
gfx=/opt/command-os/graphics/current; gfx_real=$(readlink -f "$gfx"); vkbin=$HOME/cts-combined/bin
# The same private kwin as cts/run-list.sh: system graphics stack, its libgallium bound from cts-combined.
krt=$(mktemp -d /tmp/cstd-c21-rt-XXXX); chmod 700 $krt   # own XDG_RUNTIME_DIR: nothing of ours touches /run/command-kde
timeout 90 env -u DISPLAY -u WAYLAND_DISPLAY XDG_RUNTIME_DIR=$krt __EGL_VENDOR_LIBRARY_FILENAMES="$gfx/share/glvnd/egl_vendor.d/50_mesa.json" \
  LIBGL_DRIVERS_PATH="$gfx/lib/dri" GBM_BACKENDS_PATH="$gfx/lib/gbm" LD_LIBRARY_PATH="$vkbin:$gfx/lib" \
  bwrap --dev-bind / / --ro-bind "$vkbin/libgallium-27.0.0-devel.so" "$gfx_real/lib/libgallium-27.0.0-devel.so" \
  --die-with-parent -- dbus-run-session kwin_wayland --virtual --width 1280 --height 720 --socket claude-ext \
  --exit-with-session $O/ext-session.sh > $O/ext-kwin.log 2>&1
krc=$?; rm -rf $krt; echo "rc=$krc $(grep -c . $O/extlist-wl.txt) lines"; grep -E "VERSION" $O/extlist-wl.txt; chk extlist

echo "=== dEQP/KHR around the touched code, kit-f29"
CL=$O/caselist; mkdir -p $CL; G=$HOME/claude-combined/glcts
# R-0642: targeted only. The esreg change that dEQP covers directly is STENCIL_INDEX1/4 renderbuffer completeness
# (OES_stencil1/4); the rest of esreg is checked by the esreg probe. The earlier broad patterns are held.
for pat in 'dEQP-GLES2.functional.fbo.completeness.renderable.renderbuffer.stencil.*' 'dEQP-GLES3.functional.fbo.completeness.renderable.renderbuffer.stencil.*'; do
  d=$CL/$(echo "$pat" | tr -c 'A-Za-z0-9\n' _); mkdir -p $d
  ( cd $d && BOXT=60 withkit kit-f29 $G/glcts --deqp-archive-dir=$G --deqp-gl-context-type=egl --deqp-runmode=txt-caselist --deqp-case="$pat" > $d/out.log )
done
cat $CL/*/*-cases.txt 2>/dev/null | sed -n 's/^TEST: //p' | sort -u | head -60 > $O/touched.txt
echo "cases: $(wc -l < $O/touched.txt)"
s=$(date +%s); timeout 330 bash $P/cts/run-list.sh gl $K $O/touched.txt $O/touched > $O/touched.log 2>&1; rc=$?
[ $rc = 124 ] && for p in $(pgrep -f "$O/touched/part-"); do kill $p 2>/dev/null; done
echo "rc=$rc secs=$(( $(date +%s) - s )) $(cat $O/touched/part-*.qpa 2>/dev/null | grep -o 'StatusCode="[A-Za-z]*"' | sort | uniq -c | tr -s ' \n' ' ')"
cat $O/touched/crashes.txt 2>/dev/null | head -5
cat $O/touched/part-*.qpa 2>/dev/null | awk '/^#beginTestCaseResult/{c=$2} /StatusCode="Fail"/{print "FAIL " c}' | head -15; chk touched

echo "=== f32probe kit-f29: what the TMU returns for RGBA32F with LINEAR (design input for OES_texture_float_linear)"
BOXT=60 withkit kit-f29 $P/bin/f32probe; chk f32probe
echo "=== eglcs surfaceless kit-f29"; BOXT=60 withkit kit-f29 $P/bin/eglcs surfaceless | tail -2; chk eglcs
for r in 1 2 3; do echo "=== yuvt2 kit-f29 timing run $r (graph samples: video_out yuv_target / two_pass)"
  BOXT=240 withkit kit-f29 $P/bin/yuvt2 | grep -E "^TIME|RESULT"; chk yuvt2-run$r; done
echo "END $(date +%T) $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
echo CHAIN21_DONE
