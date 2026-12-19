#!/bin/bash
# Pi, coordinated reset slot only (run inside one flock ~/claude-gpu.lock command-fan-max job):
#   reset-slot.sh KIT OUTDIR
# Smoke (asy + Half Ops); if the smoke caused no V3D reset, the reset-case run (C11 Atomics,
# Basic async/strided copies, Workgroups). Counts "Resetting GPU" lines before/after each step,
# waits up to 60 s for plasmashell between steps, stops when a step resets twice.
# Always writes ~/claude-opencl/RESET-SLOT-DONE at the end (the next lane starts on it).
set -u
cd ~/claude-opencl
kit=$1; out=$2; mkdir -p "$out"; log=$out/slot.log
resets() { dmesg | grep -c "Resetting GPU"; }
plasma() { for i in $(seq 60); do pgrep -u "$(id -u)" -x plasmashell > /dev/null && return 0; sleep 1; done; echo "plasmashell not back after 60 s" >> $log; }
stop=0
step() {
	local name=$1; shift
	[ $stop = 1 ] && { echo "SKIP $name" >> $log; return; }
	plasma
	local b=$(resets) t=$(date +%s)
	echo "== $name start $(date -u +%T) resets=$b" >> $log
	"$@" >> $log 2>&1
	local a=$(resets)
	echo "== $name end $(( $(date +%s) - t ))s resets=$a new=$((a - b))" >> $log
	[ $((a - b)) -ge 2 ] && { stop=1; echo "STOP: $name reset twice" >> $log; }
	[ $((a - b)) -ge 1 ] && smoke_reset=1
}
smoke_reset=0
echo "START $(date -u +%T) kit=$kit" > $log
step smoke-asy ./pi-run.sh $kit $out/r 120 $HOME/claude-opencl/bin/asy
step smoke-halfops env ONLY="^(Half Ops)$" ./pi-cl.sh $kit $out/h opencl_conformance_tests_mesa.csv 300
if [ $smoke_reset = 0 ]; then
	step c11 env ONLY="^(C11 Atomics)$" ./pi-cl.sh $kit $out/a opencl_conformance_tests_mesa.csv 300
	step basic-async bash -c "cd clcts/test_conformance/basic && $HOME/claude-opencl/pi-run.sh $HOME/claude-opencl/$kit $out/b 240 ./test_basic async_copy_global_to_local async_copy_local_to_global async_strided_copy_global_to_local async_strided_copy_local_to_global 2>&1 | grep -E '^[a-z_0-9]+ (passed|FAILED)|PASSED|FAILED [0-9]'"
	step workgroups env ONLY="^(Workgroups)$" ./pi-cl.sh $kit $out/w opencl_conformance_tests_mesa.csv 300
else
	echo "SKIP reset-case run: the smoke reset the GPU" >> $log
fi
grep -h . $out/*/results.tsv >> $log 2>/dev/null
echo "END $(date -u +%T) resets=$(resets)" >> $log
date -u +%FT%TZ > ~/claude-opencl/RESET-SLOT-DONE
