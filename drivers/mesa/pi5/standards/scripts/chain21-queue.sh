#!/bin/bash
# Pi: waits (without holding the GPU lock) for chain20 to finish and the KDE desktop to be up, then runs
# chain21.sh under the lock. Queue rule: at most 2 of this lane's jobs on the lock, so chain21 starts its
# flock only after chain20 has written CHAIN20_DONE.
P=$HOME/claude-standards; cd $P
until grep -q CHAIN20_DONE runs/n1219/chain20.txt 2>/dev/null; do sleep 20; done
until [ -S /run/command-kde/kde02 ] && pgrep -x plasmashell > /dev/null; do sleep 30; done
flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 ./chain21.sh > runs/n1219/chain21.txt 2>&1
grep -q CHAIN21_DONE runs/n1219/chain21.txt || echo "CHAIN21_DONE (stopped by the time limit, rc=$?)" >> runs/n1219/chain21.txt
