#!/bin/bash
# Pi 5: the FP32/FP16 upscale timings with a private test driver, its 2x16 pairs on and off.
#   flock ~/claude-gpu.lock command-fan-max -- pi-ab.sh DIR ICD_JSON TAG
set -euo pipefail
D=$1; ICD=$2; T=$3
TAG=$T-pairs ITERS=${ITERS:-10} "$D/pi-run.sh" "$D" "$ICD"
TAG=$T-nopairs ITERS=${ITERS:-10} V3D_HALF_PAIRS=0 PICS=$D/pictures/battle.bmp "$D/pi-run.sh" "$D" "$ICD"
