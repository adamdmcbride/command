#!/bin/bash
# Crocus stack: base (V source), ss (surface-state cache), big (+60/48 KB batches), memo (+shader lookup memo).
cd ~/claude-intel-perf; K=$HOME/claude-intel-perf/kits; R=$HOME/claude-intel-perf/runs/memo; mkdir -p $R
for l in es32 gl46p00 gl46p01 gl46p02; do
  grep -q "^RC" $R/cts-memo-$l/cts-$l.out 2>/dev/null && continue
  rm -rf $R/cts-memo-$l; CTS_LIST=$HOME/claude-intel-perf/cts/$l.txt bash scripts/bench.sh $R/cts-memo-$l $K/kit-memo cts > $R/cts-memo-$l.log 2>&1
  python3 -I scripts/qpa-compare.py runs/ss/cts-base-$l/cts-$l.qpa $R/cts-memo-$l/cts-$l.qpa > $R/cts-$l.cmp 2>&1
done
[ -f $R/cpu.verdict ] || VKO_LAST=-1 bash scripts/campaign.sh $R/cpu 3 cpu base=$K/kit-base ss=$K/kit-ss big=$K/kit-big memo=$K/kit-memo > $R/cpu.verdict 2>&1
[ -f $R/gl.verdict ] || bash scripts/campaign.sh $R/gl 3 gl base=$K/kit-base memo=$K/kit-memo > $R/gl.verdict 2>&1
[ -f $R/paced.verdict ] || bash scripts/campaign.sh $R/paced 2 paced base=$K/kit-base memo=$K/kit-memo > $R/paced.verdict 2>&1
echo "MEMO_DONE $(for l in es32 gl46p00 gl46p01 gl46p02; do sed -n 3p $R/cts-$l.cmp; done | tr "\n" " ") | $(cat $R/cpu.verdict $R/gl.verdict $R/paced.verdict | tr "\n" " ")"
