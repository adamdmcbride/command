#!/usr/bin/env bash
# Pi: after ab-next.sh, run the SPIR-V import test on the real V3D with the newest driver (kit-next), and check the
# speed driver still reports no SPIR-V. Surfaceless EGL, no compositor, nothing installed.
set -uo pipefail
C=$HOME/claude-combined; O=$C/ab/spirv; mkdir -p $O
until [ -e $C/ab/SPEED_DONE ]; do sleep 60; done
zone=/sys/class/thermal/thermal_zone0
sudo -n sh -c "echo user_space >$zone/policy; echo 4 >/sys/class/thermal/cooling_device0/cur_state"
cd $C/kit-spirv/spv
for rep in 1 2; do
  timeout 120 env __EGL_VENDOR_LIBRARY_FILENAMES=$C/kit-next/egl.json LD_LIBRARY_PATH=$C/kit-next MESA_SHADER_CACHE_DISABLE=true \
    $C/kit-next/spirv-gpu gpu >$O/gpu.$rep.out 2>$O/gpu.$rep.err; echo "gpu $rep rc=$?" >>$O/rc
done
timeout 120 env __EGL_VENDOR_LIBRARY_FILENAMES=$C/kit-speed/egl.json LD_LIBRARY_PATH=$C/kit-speed MESA_SHADER_CACHE_DISABLE=true \
  $C/kit-spirv/spirv-gpu gpu >$O/speed.out 2>$O/speed.err; echo "speed-driver rc=$? (expected to fail: no GL_ARB_gl_spirv)" >>$O/rc
# Separate-stage and clip-distance pipelines with pixel checks (Codex stage.cpp REFERENCE path on V3D).
for k in kit-next kit-pi5 kit-combined; do
  timeout 300 env __EGL_VENDOR_LIBRARY_FILENAMES=$C/$k/egl.json LD_LIBRARY_PATH=$C/$k MESA_SHADER_CACHE_DISABLE=true \
    $C/kit-next/stage-gpu >$O/stage-$k.out 2>$O/stage-$k.err; echo "stage $k rc=$?" >>$O/rc
done
sudo -n sh -c "echo step_wise >$zone/policy"
touch $C/ab/SPIRV_DONE
