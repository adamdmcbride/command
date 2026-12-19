#!/bin/bash
# M5 guest: rebuild only the B GL kit (all patches) into gl64-B-stage (for when gl-ab.sh B fails).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series bash $L/apply-series.sh | grep -c applied
JOBS=4 bash $L/build-gl.sh 2>&1 | tail -3
rm -rf $W/gl64-B-stage; mv $W/gl64-stage $W/gl64-B-stage
echo "GLKIT B done $(git -C $W/mesa log --oneline -1)"
