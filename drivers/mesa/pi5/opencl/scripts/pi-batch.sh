#!/bin/bash
# Pi: runs a batch file of commands (one per line, run from ~/claude-opencl) under ONE turn of the shared
# GPU lock with the fan at max, the whole turn capped at TURN seconds (default 1140 = 19 min).
#   nohup pi-batch.sh NAME batchfile &   -> runs/NAME/{batch.log,done}
# R-0684: the run is shown on the real display. A konsole opened with the Pi session's launcher
# command-kde-run follows batch.log (including the wait for the lock) and closes itself 60 s after
# the batch ends; nothing reads KDE's /proc or writes to /run/command-kde, and konsole gets no Mesa
# test variables. The GPU commands themselves still run with DISPLAY/WAYLAND_DISPLAY unset.
set -u
name=$1; batch=$2; turn=${TURN:-1140}
out=$HOME/claude-opencl/runs/$name; mkdir -p "$out"; rm -f "$out/done"; cp "$batch" "$out/batch.txt"
echo "OpenCL lane batch $name: waiting for the GPU lock (other lanes take turns) $(date +%T)" > "$out/batch.log"
if command -v command-kde-run > /dev/null; then
  env -u LD_PRELOAD command-kde-run konsole --separate -p tabtitle="OpenCL $name" \
    -e bash -c 'tail -n +1 -f "$1" & t=$!; while [ ! -e "$2" ]; do sleep 2; done; sleep 60; kill $t' _ "$out/batch.log" "$out/done" \
    > "$out/konsole.txt" 2>&1 || true
fi
flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
  timeout -k 10 "$turn" bash -c 'cd ~/claude-opencl; echo "START $(date -u +%T) fan=$(cat /sys/class/thermal/cooling_device0/cur_state 2>/dev/null)"; while IFS= read -r line; do [ -z "$line" ] && continue; echo "== $line"; t0=$(date +%s); bash -c "$line"; echo "== rc=$? $(( $(date +%s)-t0 ))s $(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"; done < '"$out/batch.txt"'; echo "END $(date -u +%T)"' >> "$out/batch.log" 2>&1
echo "rc=$?" > "$out/done"
