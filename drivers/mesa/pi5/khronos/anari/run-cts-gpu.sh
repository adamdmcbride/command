#!/bin/bash
# Pi: ANARI CTS (ANARI-SDK anariCts) for the GPU devices, scored against helide ground truth made earlier with
# `anariCts generate --renderer default --ambientRadiance 1 --workdir ~/claude-khronos/anari-cts` (CPU).
# Usage: run-cts-gpu.sh <device: visgl|helide_gpu> [filter]   One locked GPU run (timeout 1100 s).
set -u
K=$HOME/claude-khronos; D=$1; F=${2:-}; O=$K/logs/anari-${KIT:-next}; W=$K/anari-cts-${KIT:-next}; mkdir -p $O; [ -d $W ] || cp -a $K/anari-cts $W   # ground truth copied per kit
GPU_TIMEOUT=1100 $K/env/gpu.sh env LD_LIBRARY_PATH=$K/inst/lib:${LD_LIBRARY_PATH:-} HELIDE_GPU_SDL3_LIBRARY=/usr/lib/libSDL3.so.0 \
  $K/build/anari/anariCts run $D --renderer default --ambientRadiance 1 --workdir $W ${F:+--filter "$F"} > $O/cts-$D${F:+-${F//\//_}}.txt 2>&1
echo "ANARICTS $D rc=$? $(tail -n 3 $O/cts-$D${F:+-${F//\//_}}.txt | tr '\n' ' ')"
