#!/bin/bash
# M5 guest: series-g1 = series-next + gap batch 1 (shared elk-vec4-integer-functions2, crocus 0018: LATC,
# INTEL_shader_integer_functions2, GREMEDY_string_marker) as GL kit gl64-series-g1-stage, then the probes
# (glprobe latc, intfn2_cs, intfn2_vs).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-g1 bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -8
rm -rf $W/gl64-series-g1-stage; mv $W/gl64-stage $W/gl64-series-g1-stage
echo "GLKIT g1 done $(git -C $W/mesa log --oneline -1)"
bash $L/build-probes.sh 2>&1 | grep -E "error|warning|probe" | head -10
