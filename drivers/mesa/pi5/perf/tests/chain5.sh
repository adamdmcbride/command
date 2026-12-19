#!/bin/bash
# Pi chain 5: why the game fails: Pi-session setup exactly, then the prefix setup without the override.
P=$HOME/claude-perf; o=$P/chain5; mkdir -p $o; S=$P/scripts
PIGAME_SYSTEM=1 $S/pi-game.sh /opt/command-os/mesa-command $o sysenv > /dev/null 2>&1
PIGAME_SYSTEM=0 $S/pi-game.sh /opt/command-os/mesa-command $o prefix > /dev/null 2>&1
for t in sysenv prefix; do echo "G $t rc=$(grep -o 'rc=[-0-9]*' $o/$t/summary.txt) fbo_fail=$(grep -c 'Could not create' $o/$t/game.log) $(grep -m1 '^OpenGL API' $o/$t/game.log | cut -c1-40) $(grep -o 'median_ms=[0-9.]* p95_ms=[0-9.]* p99_ms=[0-9.]*' $o/$t/summary.txt | head -1)"; done
