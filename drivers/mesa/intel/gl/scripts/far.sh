#!/bin/bash
# M5 guest: series-far (FINAL_SERIES + shared elk-gfx7-far-loop-pads, extended to SIMD32 and vec4) as a GL kit
# (gl64-series-far-stage) and a release CL kit (clkit-far), then the probes (glprobe farloop/farloop_vs,
# clprobe farloop).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-far bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -5
rm -rf $W/gl64-series-far-stage; mv $W/gl64-stage $W/gl64-series-far-stage
echo "GLKIT far done $(git -C $W/mesa log --oneline -1)"
B=cl64f bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|^-" | head -8
B=cl64f KIT=clkit-far bash $L/kit-cl.sh | tail -1; echo "CLKIT far done"
bash $L/build-probes.sh 2>&1 | grep -E "error|warning|probe" | head -10
