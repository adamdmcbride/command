#!/bin/bash
# M5 guest: vec3race fix variants as release CL kits — A (series-hdrA: byte-scattered header M0.7 mask) and
# B (series-subB: sub-dword global loads as dword loads + shifts) — then the FINAL_SERIES GL kit
# (series-final, the first build of the full list as one GL kit).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
for v in hdrA subB; do
  SERIES=series-$v bash $L/apply-series.sh | tail -1
  B=cl64f bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|^-" | head -8
  B=cl64f KIT=clkit-$v bash $L/kit-cl.sh | tail -1; echo "CLKIT $v done $(git -C $W/mesa log --oneline -1)"
done
SERIES=series-final bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | grep -E "NINJA|FAILED|error" | head -5
rm -rf $W/gl64-series-final-stage; mv $W/gl64-stage $W/gl64-series-final-stage
echo "GLKIT final done $(git -C $W/mesa log --oneline -1)"
