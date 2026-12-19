#!/bin/bash
# Pi chain 23 (R-0686): the same game on the same kit in Gaming Mode (full-screen Gamescope session, command-gaming@play)
# and in KDE, through the Pi session's harness ~/claude-pi/desktops/run-desktops.sh (used unchanged, its defaults:
# godot-clock3, GLES, system graphics, battle 60, 1920x1080). It switches to Gaming Mode and back to KDE itself.
# The unit already holds ~/claude-gpu.lock, so the harness gets a private GPU_LOCK (its own flock would wait on ours).
O=${RUN:-$HOME/claude-perf/chain23}; mkdir -p $O
echo "start $(date -Is) temp=$(cat /sys/class/thermal/thermal_zone0/temp) $(grep -E '^Cma(Total|Free)' /proc/meminfo | tr -s ' \n' '  ')"
GPU_LOCK=$HOME/claude-perf/desktops-inner.lock SETUPS="gaming-mode kde" OUT=$O/desktops $HOME/claude-pi/desktops/run-desktops.sh
echo "rc=$? end $(date -Is) temp=$(cat /sys/class/thermal/thermal_zone0/temp)"
