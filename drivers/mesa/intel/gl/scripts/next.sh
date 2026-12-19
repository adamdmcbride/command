#!/bin/bash
# M5 guest: series-next = FINAL_SERIES + every held patch (far-loop pads, byte-header mask fix A, fp16, samplers-64,
# CL generic address space) stacked, as one GL kit (gl64-series-next-stage) and CL kit (clkit-next): checks they
# stack and build together. No probes rebuild.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-next bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -5
rm -rf $W/gl64-series-next-stage; mv $W/gl64-stage $W/gl64-series-next-stage
echo "GLKIT next done $(git -C $W/mesa log --oneline -1)"
B=cl64f bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|^-" | head -8
B=cl64f KIT=clkit-next bash $L/kit-cl.sh | tail -1; echo "CLKIT next done"
