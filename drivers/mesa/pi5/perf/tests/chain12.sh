#!/bin/bash
# Pi chain 12: game A/B, old system build (/usr/lib, deckard git4e819fca) vs prefix-next, alternating, same harness.
S=$HOME/claude-perf/scripts; O=${RUN:-$HOME/claude-perf/ab-old}
for r in ${AB_ORDER:-usr1:/usr sys1:/opt/command-os/mesa-command usr2:/usr}; do [ -e $O/STOP ] && { echo "STOP present: chain stopped"; break; }; $S/pi-game.sh ${r#*:} $O ${r%%:*}; [ $? = 9 ] && break; grep -h "^G \|NATIVE_BATTLE_BENCH \|mesa_maps\|^start" $O/${r%%:*}/summary.txt | cut -c1-200; done
