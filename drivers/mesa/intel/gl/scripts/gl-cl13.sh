#!/bin/bash
# M5 guest: (1) CL kit of patches/series-cl13 = series + the Pi OpenCL lane's rusticl-spirv64-on-32bit.patch
# (debugoptimized, asserts on) staged as clkit13; (2) GL kit of patches/series-gcm = series-tex + the
# Intel Vulkan lane's nir-gcm-pin-tex-offset.patch as gl64-G-stage; (3) the probes (byval with error checks).
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-cl13 bash $L/apply-series.sh | tail -1
B=cl64d BUILDTYPE=debugoptimized NDEBUG=false bash $L/build-cl.sh 2>&1 | tail -3
B=cl64d KIT=clkit13 bash $L/kit-cl.sh | tail -2
echo "CLKIT13 done $(git -C $W/mesa log --oneline -1)"
SERIES=series-gcm bash $L/apply-series.sh | tail -1
JOBS=4 bash $L/build-gl.sh 2>&1 | tail -2
rm -rf $W/gl64-G-stage; mv $W/gl64-stage $W/gl64-G-stage
echo "GLKIT G done $(git -C $W/mesa log --oneline -1)"
bash $L/build-probes.sh > /dev/null 2>&1 && echo "PROBES done"
