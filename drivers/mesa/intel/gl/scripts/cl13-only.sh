#!/bin/bash
# M5 guest: CL build of the already-applied tree (series-cl13) and its kit, showing the build errors.
set -uo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
B=cl64d BUILDTYPE=debugoptimized NDEBUG=false bash $L/build-cl.sh > $W/cl13.cl.log 2>&1; rc=$?
grep -E "error|FAILED" $W/cl13.cl.log | head -30; tail -3 $W/cl13.cl.log; [ $rc = 0 ] || exit $rc
B=cl64d KIT=clkit13 bash $L/kit-cl.sh | tail -2; echo "CLKIT13 done $(git -C $W/mesa log --oneline -1)"
