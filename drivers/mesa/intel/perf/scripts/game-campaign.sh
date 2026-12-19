#!/bin/bash
# Command's battle benchmark on the Iris 5100: the default path on HasVK and the GL path on Crocus, alternating,
# GAME_ROUNDS rounds, 1280x720, warmup 60, 150 measured frames, cool-down between runs (bench.sh cools to COOL_MC
# with the fan-max cooling request held). Summary: runs/game.verdict (one line per run, then GAME_DONE).
set -uo pipefail
cd "$HOME/claude-intel-perf"; R=runs/game; mkdir -p "$R"; V=runs/game.verdict
export BENCH_SIZE=1280x720 GAME_WARMUP=${GAME_WARMUP:-60} GAME_FRAMES=${GAME_FRAMES:-150} COOL_MC=${COOL_MC:-60000} LOCK_MAX_MC=${LOCK_MAX_MC:-63000}
for r in $(seq 1 ${GAME_ROUNDS:-3}); do
  for m in hasvk crocus; do o=$R/r$r-$m; [ -f $o.ok ] && continue
    rm -rf $o; GAME_MODES=$m bash scripts/bench.sh $PWD/$o cf game && touch $o.ok
    python3 -I scripts/gs.py $o/game-$m.out $o/game-$m.ev $o/game-$m.smp "r$r $m" >> $V
    sleep ${GAP:-60}
  done
done
echo GAME_DONE >> $V
