#!/bin/bash
# Baseline chain: GL (stock, CF, own base), Vulkan (CF, own base), on-screen and 60 Hz paced (CF, base),
# then the FS SIMD32 policy check on CF. One verdict line.
cd ~/claude-intel-perf; K=$HOME/claude-intel-perf/kits/kit-base; R=$HOME/claude-intel-perf/runs
rm -rf $R/base-gl $R/base-vk $R/base-on $R/base-paced $R/simd32
bash scripts/campaign.sh $R/base-gl 3 gl cf=cf base=$K stock=stock > $R/base-gl.verdict 2>&1
bash scripts/campaign.sh $R/base-vk 3 vk cf=cf base=$K > $R/base-vk.verdict 2>&1
bash scripts/campaign.sh $R/base-on 2 on cf=cf base=$K > $R/base-on.verdict 2>&1
bash scripts/campaign.sh $R/base-paced 2 paced cf=cf base=$K > $R/base-paced.verdict 2>&1
bash scripts/campaign.sh $R/simd32 3 gl cf=cf no32=cf@INTEL_SIMD_DEBUG=fs8,fs16,cs8,cs16,cs32 > $R/simd32.verdict 2>&1
echo "BASELINE $(cat $R/base-gl.verdict $R/base-vk.verdict $R/base-on.verdict $R/base-paced.verdict $R/simd32.verdict | tr '\n' ' ')"
