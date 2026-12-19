#!/bin/bash
# Baseline, clock-first order: 60 Hz paced GL+VK (CF, base), Vulkan, on-screen, GL round 3, SIMD32 policy.
cd ~/claude-intel-perf; K=$HOME/claude-intel-perf/kits/kit-base; R=$HOME/claude-intel-perf/runs
[ -f $R/base-paced.verdict ] || bash scripts/campaign.sh $R/base-paced 2 paced cf=cf base=$K > $R/base-paced.verdict 2>&1
[ -f $R/base-vk.verdict ] && grep -q DONE $R/base-vk.verdict || { rm -rf $R/base-vk; bash scripts/campaign.sh $R/base-vk 3 vk cf=cf base=$K > $R/base-vk.verdict 2>&1; }
[ -f $R/base-on.verdict ] || bash scripts/campaign.sh $R/base-on 2 on cf=cf base=$K > $R/base-on.verdict 2>&1
if [ ! -d $R/base-gl/r3-cf ]; then rm -rf $R/base-gl3; bash scripts/campaign.sh $R/base-gl3 1 gl cf=cf base=$K > $R/base-gl3.verdict 2>&1
  for d in cf base; do mv $R/base-gl3/r1-$d $R/base-gl/r3-$d; mv $R/base-gl3/r1-$d.log $R/base-gl/r3-$d.log; done
  python3 -I scripts/summarize.py $R/base-gl > $R/base-gl/summary.txt 2>&1; fi
[ -f $R/simd32.verdict ] || bash scripts/campaign.sh $R/simd32 3 gl cf=cf no32=cf@INTEL_SIMD_DEBUG=fs8,fs16,cs8,cs16,cs32 > $R/simd32.verdict 2>&1
echo "BASELINE $(cat $R/base-paced.verdict $R/base-vk.verdict $R/base-on.verdict $R/base-gl3.verdict $R/simd32.verdict | tr "\n" " ")"
