#!/bin/bash
# R-0670 0006 check: one short fullscreen Xwayland GL client, with buffer snapshots before, during
# and at intervals after it exits. Run under: flock ~/claude-gpu.lock command-fan-max -- ./xw-run.sh TAG [N]
set -u; cd "$(dirname "$0")"; T=${1:-r1}; N=${2:-1}; out=runs/$T; mkdir -p $out
export DISPLAY=:0 HOME=$PWD/home; mkdir -p $HOME; unset WAYLAND_DISPLAY
client() { if command -v glxgears >/dev/null; then glxgears -fullscreen; else vkcube --c 100000; fi; }
./pi-buffer-snap.sh before > $out/snaps.txt 2>&1
for i in $(seq 1 $N); do
  echo "## run $i $(command-fan-max status)" >> $out/snaps.txt
  timeout 8 bash -c "$(declare -f client); client" > $out/client.$i.log 2>&1 &
  c=$!; sleep 5; ./pi-buffer-snap.sh during-$i >> $out/snaps.txt 2>&1; wait $c
  sleep 2; ./pi-buffer-snap.sh after-$i-2s >> $out/snaps.txt 2>&1
done
sleep 10; ./pi-buffer-snap.sh after-12s >> $out/snaps.txt 2>&1
sleep 30; ./pi-buffer-snap.sh after-42s >> $out/snaps.txt 2>&1
echo "## end $(command-fan-max status)" >> $out/snaps.txt
