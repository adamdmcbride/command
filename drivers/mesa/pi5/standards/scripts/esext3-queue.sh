#!/bin/bash
# R-0684: shows the run in a konsole window in the live KDE session (kde02).
cd $HOME/claude-standards
# The live session's environment comes from plasmashell (XDG_RUNTIME_DIR=/run/command-kde on this Pi, its own bus).
ps_pid=$(pgrep -x -u $(id -u) plasmashell | head -1)
[ -n "$ps_pid" ] && [ -S /run/command-kde/kde02 ] || { echo "no live KDE session; not started" > runs/n1219/esext3.txt; exit 1; }
eval "$(tr '\0' '\n' < /proc/$ps_pid/environ | grep -E '^(XDG_RUNTIME_DIR|WAYLAND_DISPLAY|DBUS_SESSION_BUS_ADDRESS)=' | sed 's/^/export /; s/=\(.*\)$/=\x27\1\x27/')"
export QT_QPA_PLATFORM=wayland
exec konsole --hold -p tabtitle="claude-standards esext3" -e bash -c 'cd $HOME/claude-standards; echo "waiting for the GPU lock"; flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD XDG_RUNTIME_DIR=/run/user/$(id -u) timeout -k 10 600 ./esext3-run.sh 2>&1 | tee runs/n1219/esext3.txt; grep -q ESEXT3_DONE runs/n1219/esext3.txt || echo "ESEXT3_DONE (stopped, rc=$?)" | tee -a runs/n1219/esext3.txt'
