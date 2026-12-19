#!/bin/bash
# M5 guest: apply the full series (patches/series) and build both the GL kit stage (gl64-B-stage)
# and the debug OpenCL build (cl64d), one lock hold.  GL=0 skips the GL build.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series bash $L/apply-series.sh | grep -c applied
if [ "${GL:-1}" = 1 ]; then
  JOBS=${JOBS:-5} bash $L/build-gl.sh > $W/full-gl.log 2>&1 || { tail -20 $W/full-gl.log; exit 1; }
  tail -2 $W/full-gl.log
  rm -rf $W/gl64-B-stage; mv $W/gl64-stage $W/gl64-B-stage
fi
B=cl64d JOBS=${JOBS:-5} bash $L/build-cl.sh > $W/full-cl.log 2>&1 || { tail -20 $W/full-cl.log; exit 1; }
tail -2 $W/full-cl.log
echo "FULL done $(git -C $W/mesa log --oneline -1)"
