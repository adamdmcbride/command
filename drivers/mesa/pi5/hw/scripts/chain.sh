#!/bin/bash
# chain.sh STEPFILE OUT: one GPU-lock hold for a list of steps (each step is a pi-*.sh command line,
# run with HWLOCKED=1 so it does not take the lock again). Keep the whole file under 19 minutes.
set -u
H=$HOME/claude-hw; steps=$(readlink -f "$1"); out=$2; mkdir -p "$out"; out=$(cd "$out" && pwd)
flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD HWLOCKED=1 \
  timeout 1140 bash -c 'cd $1; while IFS= read -r l; do [ -z "$l" ] && continue; echo "STEP $l $(date +%T)" >> $2/steps; eval "$l" >> $2/steps 2>&1; done < $3' _ "$H" "$out" "$steps"
echo "CHAIN $(basename $steps) done rc=$?" >> $out/steps
