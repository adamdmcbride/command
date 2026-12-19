#!/bin/bash
# M5 guest: A/B for the Intel Vulkan lane's elk-vec4-tes-payload.patch on crocus.
#   A = patches/series-tex, B = patches/series-tes (A + that patch after elk-runtime-texel-offset).
# GL stages gl64-A-stage / gl64-B-stage (incremental gl64); GL only.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
for v in A B; do
  S=series-tex; [ $v = B ] && S=series-tes
  SERIES=$S bash $L/apply-series.sh | tail -1
  JOBS=4 bash $L/build-gl.sh 2>&1 | tail -2
  rm -rf $W/gl64-$v-stage; mv $W/gl64-stage $W/gl64-$v-stage
  echo "GLKIT $v done $(git -C $W/mesa log --oneline -1)"
done
