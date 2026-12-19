#!/bin/bash
# M5 guest: GL kit of patches/series-gcm = series-tex + the Intel Vulkan lane's nir-gcm-pin-tex-offset.patch
# as gl64-G-stage, for an A/B against gl64-B-stage (series-tex) / kit-glTB.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-gcm bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | tail -2
rm -rf $W/gl64-G-stage; mv $W/gl64-stage $W/gl64-G-stage
echo "GLKIT G done $(git -C $W/mesa log --oneline -1)"
