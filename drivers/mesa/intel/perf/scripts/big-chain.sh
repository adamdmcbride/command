#!/bin/bash
# Crocus: base (V source) vs ss (surface-state cache) vs big (ss + 60/48 KB batches).
cd ~/claude-intel-perf; K=$HOME/claude-intel-perf/kits; R=$HOME/claude-intel-perf/runs/big; mkdir -p $R
for l in es32 gl46p00 gl46p01 gl46p02; do
  grep -q "^RC" $R/cts-big-$l/cts-$l.out 2>/dev/null && continue
  rm -rf $R/cts-big-$l; CTS_LIST=$HOME/claude-intel-perf/cts/$l.txt bash scripts/bench.sh $R/cts-big-$l $K/kit-big cts > $R/cts-big-$l.log 2>&1
  python3 -I scripts/qpa-compare.py runs/ss/cts-base-$l/cts-$l.qpa $R/cts-big-$l/cts-$l.qpa > $R/cts-$l.cmp 2>&1
done
# tc_barriers flakiness: 5 runs of the three changed cases on base and big
printf "%s\n" KHR-GLES32.core.tessellation_shader.tessellation_shader_tc_barriers.barrier_guarded_read_write_calls > $R/flaky-es.txt
printf "%s\n" KHR-GL46.tessellation_shader.tessellation_shader_tc_barriers.barrier_guarded_read_calls KHR-GL46.tessellation_shader.tessellation_shader_tc_barriers.barrier_guarded_read_write_calls > $R/flaky-gl.txt
for i in 1 2 3 4 5; do for d in base big; do for l in flaky-es flaky-gl; do
  CTS_LIST=$R/$l.txt bash scripts/bench.sh $R/flk-$d-$l-$i $K/kit-$d cts > /dev/null 2>&1
done; done; done
VKO_LAST=-1 bash scripts/campaign.sh $R/cpu 3 cpu base=$K/kit-base ss=$K/kit-ss big=$K/kit-big > $R/cpu.verdict 2>&1
bash scripts/campaign.sh $R/gl 3 gl base=$K/kit-base big=$K/kit-big > $R/gl.verdict 2>&1
bash scripts/campaign.sh $R/paced 2 paced base=$K/kit-base big=$K/kit-big > $R/paced.verdict 2>&1
echo "BIG_DONE $(for l in es32 gl46p00 gl46p01 gl46p02; do sed -n 3p $R/cts-$l.cmp; done | tr "\n" " ") | $(cat $R/cpu.verdict $R/gl.verdict $R/paced.verdict | tr "\n" " ")"
