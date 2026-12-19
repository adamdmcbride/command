#!/bin/bash
# M5 guest: A/B for the Intel Vulkan lane's elk-runtime-texel-offset.patch on crocus.
#   A = patches/series, B = patches/series-tex (A + that patch after elk-fs-scratch-write-simd32).
# GL stages gl64-A-stage / gl64-B-stage (incremental gl64); then the CL build of B (cl64d).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
for v in A B; do
  S=series; [ $v = B ] && S=series-tex
  SERIES=$S bash $L/apply-series.sh | tail -1
  JOBS=4 bash $L/build-gl.sh 2>&1 | tail -2
  rm -rf $W/gl64-$v-stage; mv $W/gl64-stage $W/gl64-$v-stage
  echo "GLKIT $v done $(git -C $W/mesa log --oneline -1)"
done
B=cl64d BUILDTYPE=debugoptimized NDEBUG=false bash $L/build-cl.sh 2>&1 | tail -2
bash $L/build-probes.sh
echo "CLB done"
