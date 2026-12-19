#!/bin/bash
# M5 guest: CL kit of patches/series-cl13 with the Pi OpenCL lane's regenerated rusticl-spirv64-on-32bit.patch
# (sha256 18d1f90c...) as clkit13b (debugoptimized, asserts on).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-cl13 bash $L/apply-series.sh | tail -1
B=cl64d BUILDTYPE=debugoptimized NDEBUG=false bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|sha|^-" | head -8
B=cl64d KIT=clkit13b bash $L/kit-cl.sh | tail -1; echo "CLKIT13b done $(git -C $W/mesa log --oneline -1)"
