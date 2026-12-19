#!/bin/bash
# M5 guest: GL build of patches/series-mov (series-tes + the Intel Vulkan lane's elk-hsw-64bit-mov-indirect.patch)
# into gl64-C-stage, for an A/B against gl64-B-stage (series-tes).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-mov bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | tail -2
rm -rf $W/gl64-C-stage; mv $W/gl64-stage $W/gl64-C-stage
echo "GLKIT C done $(git -C $W/mesa log --oneline -1)"
