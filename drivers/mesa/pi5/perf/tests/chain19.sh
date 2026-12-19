#!/bin/bash
# Pi chain 19: raster-store study. V3D counters for linear vs UIF targets, and UIF render + compute copy to linear.
C=$HOME/claude-perf; T=$C/tests; O=${RUN:-$C/chain19}; mkdir -p $O; t=$(mktemp -d); k=/opt/command-os/mesa-command/lib
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $k > $t/egl.json
E="HOME=$t MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$k GBM_BACKENDS_PATH=$k/gbm"
env $E RT_COUNTERS=list $T/rtcost2 1 > $O/counters.txt 2>&1
C1=cycle-count,CLE-render-thread-active-cycles,TLB-memory-writes,TLB-memory-words-writes,AXI-write-trans,AXI-write-wait-cycles,core-memory-writes,L2T-memory-writes,QPU-stalls-TLB,AXI-writes-stalled-seen-watch-0,AXI-write-bytes-seen-watch-0
C2=TMU-stalled-cycles,TMU-active-cycles,QPU-active,QPU-stalls,QPU-stalls-TMU,L2T-TMU-read-miss,core-memory-reads,AXI-read-bytes-seen-watch-0,AXI-max-outstanding-writes,AXI-read-wait-cycles
for c in C1 C2; do echo "== $c"; env $E RT_REPS=1 RT_ONLY=XR24-linear,XR24-uif,AR30-linear,AR30-uif RT_COUNTERS=${!c} $T/rtcost2 60 2>&1 | grep -E "^(RT|CTR)"; done | tee $O/ctr.txt
echo "== copy"; env $E RT_REPS=1 RT_ONLY=XR24-linear RT_COPY=1 $T/rtcost2 60 2>&1 | grep -E "^(RT|COPY)" | tee $O/copy.txt
env $E RT_W=3840 RT_H=2160 RT_REPS=1 RT_ONLY=XR24-linear RT_COPY=1 $T/rtcost2 30 2>&1 | grep -E "^(RT|COPY)" | tee $O/copy4k.txt
rm -rf $t
