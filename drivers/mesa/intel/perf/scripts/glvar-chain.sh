#!/bin/bash
# glvar-chain.sh (MacBook, after conformance): Crocus GL compile options from the R-0687 bundle source.
#  1. CTS es32 + gl46p00 on kit-glb (bundle GL, -O2) and kit-glo3: identical results?
#  2. CPU overhead (drawcost, 3 rounds): glb (bundle -O2) vs glo3
#  3. PGO training on kit-glpgogen: Command battle on Crocus (gamescope default path) + glmark2, profiles to
#     runs/glvar/pgo-data (GCOV_PREFIX; strip 6 = /mnt/command-os/work/claude-intel-perf/pgo-gl/b-pgo)
cd ~/claude-intel-perf; K=$HOME/claude-intel-perf/kits; R=$HOME/claude-intel-perf/runs/glvar; mkdir -p $R
for l in es32 gl46p00; do for k in glb glo3; do
  grep -q "^RC" $R/cts-$k-$l/cts-$l.out 2>/dev/null && continue
  rm -rf $R/cts-$k-$l; CTS_LIST=$HOME/claude-intel-perf/cts/$l.txt bash scripts/bench.sh $R/cts-$k-$l $K/kit-$k cts > $R/cts-$k-$l.log 2>&1
  sleep 60; done
  python3 -I scripts/qpa-compare.py $R/cts-glb-$l/cts-$l.qpa $R/cts-glo3-$l/cts-$l.qpa > $R/cts-$l.cmp 2>&1
done
[ -f $R/cpu.verdict ] || VKO_LAST=-1 bash scripts/campaign.sh $R/cpu 3 cpu glb=$K/kit-glb glo3=$K/kit-glo3 > $R/cpu.verdict 2>&1
P=$R/pgo-data; mkdir -p $P; TR="$K/kit-glpgogen@GCOV_PREFIX=$P@GCOV_PREFIX_STRIP=6"
[ -f $R/train-game.ok ] || { GAME_MODES=crocus GAME_LAUNCH=gamescope BENCH_SIZE=1280x720 GAME_WARMUP=30 GAME_FRAMES=300 \
  bash scripts/bench.sh $R/train-game "$TR" game > $R/train-game.log 2>&1 && touch $R/train-game.ok; }
sleep 60
[ -f $R/train-gl.ok ] || { bash scripts/bench.sh $R/train-gl "$TR" gl > $R/train-gl.log 2>&1 && touch $R/train-gl.ok; }
echo "GLVAR_DONE cts: $(for l in es32 gl46p00; do sed -n 3p $R/cts-$l.cmp; done | tr '\n' ' ') | cpu: $(tail -3 $R/cpu.verdict | tr '\n' ' ') | gcda files: $(find $P -name '*.gcda' | wc -l)"
