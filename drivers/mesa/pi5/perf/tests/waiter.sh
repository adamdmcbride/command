#!/bin/bash
# Queue chains one after another, at most 2 of mine waiting or running on the GPU lock; game chains only while KDE is up
# and no run has written STOP (a V3D reset during a game run).  Start:  systemd-run --user --unit=claude-perf-waiter tests/waiter.sh chainA chainB ...
C=$HOME/claude-perf
act(){ systemctl --user list-units 'claude-perf-chain*' --state=active --no-legend | wc -l; }
for j in "$@"; do
  until [ "$(act)" -lt 2 ]; do sleep 90; done
  case $j in chain14|chain15|chain16|chain16b|chain21|chain21b|chain23)
    until [ -r /run/command-kde/session.env ] && [ -S /run/command-kde/kde02 ]; do sleep 120; done   # KDE up (never its /proc)
    if ls $C/runs/*/STOP $C/runs/*/*/STOP >/dev/null 2>&1; then echo "STOP file: not queuing $j"; continue; fi;; esac
  echo "queued $j $(date +%T) $($C/tests/unit.sh $j | head -1)"; sleep 5
done
