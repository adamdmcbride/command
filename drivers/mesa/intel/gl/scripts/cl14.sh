#!/bin/bash
# M5 guest: CL kit of patches/series-cl14 (series-cl13 + shared-nir nir-32bit-generic-address-format
# + 0016 rusticl/crocus generic address space) as clkit14 (debugoptimized, asserts on), then probes.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-cl14 bash $L/apply-series.sh | grep -E "APPLY_FAIL|applied" | tail -3
B=cl64d BUILDTYPE=debugoptimized NDEBUG=false bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|sha|^-" | head -12
B=cl64d KIT=clkit14 bash $L/kit-cl.sh | tail -1; echo "CLKIT14 done $(git -C $W/mesa log --oneline -1)"
bash $L/build-probes.sh 2>&1 | tail -3
