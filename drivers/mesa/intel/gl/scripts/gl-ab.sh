#!/bin/bash
# M5 guest: GL kits for the with/without comparison of the Vulkan lane's shared ELK patches.
#   A = patches/series-novk (this lane's patches only), B = patches/series (all).
# Same build dir (gl64, incremental); stages land in gl64-A-stage and gl64-B-stage.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
for v in A B; do
  S=series; [ $v = A ] && S=series-novk
  SERIES=$S bash $L/apply-series.sh | grep -c applied
  bash $L/build-gl.sh | tail -3
  rm -rf $W/gl64-$v-stage; mv $W/gl64-stage $W/gl64-$v-stage
  echo "GLKIT $v done $(git -C $W/mesa log --oneline -1)"
done
