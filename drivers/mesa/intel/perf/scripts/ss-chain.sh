#!/bin/bash
# Crocus surface-state cache (kit-ss) vs its parent (kit-base): CTS first, then CPU draw cost and GPU scenes.
cd ~/claude-intel-perf; K=$HOME/claude-intel-perf/kits; R=$HOME/claude-intel-perf/runs/ss; mkdir -p $R
for d in base ss; do for l in es32 gl46p00 gl46p01 gl46p02; do
  grep -q "^RC" $R/cts-$d-$l/cts-$l.out 2>/dev/null && continue
  rm -rf $R/cts-$d-$l; CTS_LIST=$HOME/claude-intel-perf/cts/$l.txt bash scripts/bench.sh $R/cts-$d-$l $K/kit-$d cts > $R/cts-$d-$l.log 2>&1
done; done
for l in es32 gl46p00 gl46p01 gl46p02; do python3 -I scripts/qpa-compare.py $R/cts-base-$l/cts-$l.qpa $R/cts-ss-$l/cts-$l.qpa > $R/cts-$l.cmp 2>&1; done
bash scripts/campaign.sh $R/cpu 3 cpu base=$K/kit-base ss=$K/kit-ss > $R/cpu.verdict 2>&1
bash scripts/campaign.sh $R/gl 3 gl base=$K/kit-base ss=$K/kit-ss > $R/gl.verdict 2>&1
echo "SS_DONE $(for l in es32 gl46p00 gl46p01 gl46p02; do sed -n 3p $R/cts-$l.cmp; done | tr "\n" " ") | $(cat $R/cpu.verdict $R/gl.verdict | tr "\n" " ")"
