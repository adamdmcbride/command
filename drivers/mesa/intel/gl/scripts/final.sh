#!/bin/bash
# M5 guest: the FINAL_SERIES candidate (patches/series-final) as one GL kit (GLES 1.1 on) and one
# release CL kit (rusticl on crocus): gl64-series-final-stage and clkit-final.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-final bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -5
rm -rf $W/gl64-series-final-stage; mv $W/gl64-stage $W/gl64-series-final-stage
echo "GLKIT final done $(git -C $W/mesa log --oneline -1)"
B=cl64f bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|^-" | head -8
B=cl64f KIT=clkit-final bash $L/kit-cl.sh | tail -1; echo "CLKIT final done $(git -C $W/mesa log --oneline -1)"
