#!/bin/bash
# Pi, coordinated reset slot 2 (inside one flock ~/claude-gpu.lock command-fan-max job):
#   reset-slot2.sh KIT OUTDIR      packing proof for kit-s33 (perf 0005 + supergroup packing on)
# Probes first (sgd3 at 9/19/39, asy at 9..256, asy2); if they cause no V3D reset: Half Ops,
# then (each only if nothing reset so far) C11 Atomics, Basic async/strided copies, Workgroups. Counts "Resetting GPU" per step, waits up
# to 60 s for plasmashell between steps, stops at the first reset. Writes
# ~/claude-opencl/RESET-SLOT2-DONE at the end.
set -u
cd ~/claude-opencl
kit=$1; out=$2; mkdir -p "$out"; log=$out/slot.log
resets() { dmesg | grep -c "Resetting GPU"; }
plasma() { for i in $(seq 60); do pgrep -u "$(id -u)" -x plasmashell > /dev/null && return 0; sleep 1; done; echo "plasmashell not back after 60 s" >> $log; }
stop=0; first_reset=0
step() {
	local name=$1; shift
	[ $stop = 1 ] && { echo "SKIP $name" >> $log; return; }
	plasma
	local b=$(resets) t=$(date +%s)
	echo "== $name start $(date -u +%T) resets=$b" >> $log
	"$@" >> $log 2>&1
	local a=$(resets)
	echo "== $name end $(( $(date +%s) - t ))s resets=$a new=$((a - b))" >> $log
	[ $((a - b)) -ge 1 ] && { stop=1; echo "STOP: $name reset the GPU" >> $log; }
	[ $((a - b)) -ge 1 ] && first_reset=1
}
probes() {
	for l in 9 19 39; do
		printf "sgd3 l=$l: "
		./pi-run.sh $kit $out/r 60 $HOME/claude-opencl/bin/clk -o -cl-std=CL3.0 -g $((l * 1111)) -l $l -w 4 $HOME/claude-opencl/probes/sgd3.cl 2>&1 | grep "arg 0:"
	done
	./pi-run.sh $kit $out/r 120 $HOME/claude-opencl/bin/asy 2>&1 | grep -E "^(async|barrier) local|ASY"
	./pi-run.sh $kit $out/r 200 $HOME/claude-opencl/bin/asy2 2>&1 | grep -E "^(ba|bs|b1) "
}
echo "START $(date -u +%T) kit=$kit" > $log
step probes probes
if [ $first_reset = 0 ]; then
	step halfops env ONLY="^(Half Ops)$" ./pi-cl.sh $kit $out/h opencl_conformance_tests_mesa.csv 260
	step c11 env ONLY="^(C11 Atomics)$" ./pi-cl.sh $kit $out/a opencl_conformance_tests_mesa.csv 240
	step basic-async bash -c "cd clcts/test_conformance/basic && $HOME/claude-opencl/pi-run.sh $HOME/claude-opencl/$kit $out/b 200 ./test_basic async_copy_global_to_local async_copy_local_to_global async_strided_copy_global_to_local async_strided_copy_local_to_global 2>&1 | grep -E '^[a-z_0-9]+ (passed|FAILED)|PASSED|FAILED [0-9]'"
	step workgroups env ONLY="^(Workgroups)$" ./pi-cl.sh $kit $out/w opencl_conformance_tests_mesa.csv 240
else
	echo "SKIP CTS steps: the probes reset the GPU" >> $log
fi
grep -h . $out/*/results.tsv >> $log 2>/dev/null
echo "END $(date -u +%T) resets=$(resets)" >> $log
date -u +%FT%TZ > ~/claude-opencl/RESET-SLOT2-DONE
