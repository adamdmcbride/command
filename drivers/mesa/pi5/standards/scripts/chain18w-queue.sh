#!/bin/bash
# Pi: waits (without holding the GPU lock) until the KDE desktop is up, then runs chain18w.sh under the lock.
P=$HOME/claude-standards; cd $P
# Queue rule (at most 2 of this lane's jobs on the lock): wait for an earlier job named in AFTER to finish first.
[ -n "${AFTER:-}" ] && until grep -q _DONE "$AFTER" 2>/dev/null; do sleep 20; done
until [ -S /run/command-kde/kde02 ] && pgrep -x plasmashell > /dev/null; do sleep 30; done
flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout 900 ./chain18w.sh > runs/n1219/chain18w.txt 2>&1
