#!/bin/bash
# M5 guest: release CL kit of series-final (clkit-final), the no-pads side of the far-loop asm A/B.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; L=$W/lane/scripts
SERIES=series-final bash $L/apply-series.sh | tail -1
B=cl64f bash $L/build-cl.sh 2>&1 | grep -E "NINJA|FAILED|error|^-" | head -8
B=cl64f KIT=clkit-final bash $L/kit-cl.sh | tail -1; echo "CLKIT final done"
