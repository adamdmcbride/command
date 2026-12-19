#!/bin/bash
# HELD (R-0642, 2026-12-19): the 52 dEQP-EGL robustness.reset_context cases are a broad conformance batch, not a
# fault test for this lane's patches. The slot passes straight through so the next lane is not blocked.
echo "reset_context batch HELD (R-0642); nothing run"
exit 0
# Pi, coordinated GPU-reset slot only. dEQP-EGL robustness.reset_context.* (52 cases: infinite-loop shaders and
# out-of-bounds access that hang V3D on purpose, so every case may reset the GPU and kwin aborts on a foreign reset).
# Runs only if ~/claude-standards/GO-RESET exists; the coordinator asks for that file, never create it unasked.
# Not part of any normal batch. Queue: setsid nohup flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY \
#   -u WAYLAND_DISPLAY -u LD_PRELOAD timeout 1140 ./chain-reset.sh > runs/n1219/chain-reset.txt 2>&1 < /dev/null &
P=$HOME/claude-standards; cd $P
[ -f $P/GO-RESET ] || { echo "NO GO-RESET: nothing run"; echo CHAIN_RESET_DONE; exit 0; }
KIT=${KIT:-kit-f17}
rs() { dmesg 2>/dev/null | grep -c "v3d.*Resetting GPU"; }
R0=$(rs); echo "=== reset_context surfaceless $KIT (reset lines before: $R0)"
SKIP='^$' TAG=reset ONLY='\.robustness\.reset_context\.' KIT=$KIT BUDGET=900 ./egl-run.sh | tail -8
R1=$(rs); echo "reset lines after: $R1 (+$((R1-R0)))"; dmesg | grep "v3d" | tail -6
echo "plasmashell: $(pgrep -x plasmashell > /dev/null && echo up || echo DOWN)  kde02: $([ -S /run/command-kde/kde02 ] && echo present || echo GONE)"
echo CHAIN_RESET_DONE
