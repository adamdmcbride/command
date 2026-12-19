#!/bin/bash
# Pi chain 14: CPU profile of the game on both builds (perf record, 999 Hz, whole process tree), report by DSO and symbol.
S=$HOME/claude-perf/scripts; O=${RUN:-$HOME/claude-perf/prof-old}
export PIGAME_GAMESCOPE=0   # same X11-in-KDE setup as chains 15/16, so the profile matches their numbers
for r in usr:/usr sys:/opt/command-os/mesa-command; do n=${r%%:*}; mkdir -p $O/$n; [ -e $O/STOP ] && break
  PIGAME_WRAP="command-perf-window -- perf record -F 999 -g -o $O/$n/perf.data --" $S/pi-game.sh ${r#*:} $O $n || [ $? != 9 ] || break
  perf report -i $O/$n/perf.data --no-children --sort dso -q --stdio 2>/dev/null | head -25 > $O/$n/dso.txt
  perf report -i $O/$n/perf.data --no-children --sort dso,sym -q --stdio -g none 2>/dev/null | head -80 > $O/$n/sym.txt
  echo "== $n"; grep -h "NATIVE_BATTLE_BENCH " $O/$n/summary.txt | cut -c1-160; head -12 $O/$n/dso.txt
done
