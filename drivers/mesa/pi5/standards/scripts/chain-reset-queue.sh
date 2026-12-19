#!/bin/bash
# Pi: the standards lane's turn in the coordinated GPU-reset slot (third, after claude-vk14). Started as a transient
# user unit: systemd-run --user --unit=claude-standards-reset --collect ~/claude-standards/chain-reset-queue.sh
# Waits (outside the lock) for ~/claude-vk14/RESET-SLOT-DONE and plasmashell, runs chain-reset.sh under the GPU
# lock, waits for KDE to come back, then deletes GO-RESET and writes RESET-SLOT-DONE for the next lane.
P=$HOME/claude-standards; cd $P; O=$P/runs/n1219/chain-reset.txt; mkdir -p $P/runs/n1219
until [ -f $HOME/claude-vk14/RESET-SLOT-DONE ] && pgrep -x plasmashell > /dev/null; do sleep 15; done
echo "slot start $(date +%T)" > $O
flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 ./chain-reset.sh >> $O 2>&1
echo "run rc=$? end $(date +%T)" >> $O
for i in $(seq 18); do pgrep -x plasmashell > /dev/null && [ -S /run/command-kde/kde02 ] && break; sleep 5; done
echo "KDE after wait: plasmashell $(pgrep -x plasmashell > /dev/null && echo up || echo DOWN), kde02 $([ -S /run/command-kde/kde02 ] && echo present || echo GONE), $(date +%T)" >> $O
rm -f $P/GO-RESET; date +%FT%T > $P/RESET-SLOT-DONE
echo "GO-RESET removed, RESET-SLOT-DONE written" >> $O
