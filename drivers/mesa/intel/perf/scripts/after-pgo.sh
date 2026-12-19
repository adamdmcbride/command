#!/bin/bash
# One job at a time on run.lock (coordinator order), after the PGO A/B: game campaign, then memo, baseline and
# optg comparisons. R-0684: everything shows on the MacBook's screen, uncapped, vsync off (bench.sh SHOW=1):
# glmark2/vkmark run on screen with immediate present (new scene names s*), so they get fresh campaigns rather than
# mixing with the earlier offscreen passes (kept as recorded). The 60 Hz paced runs are dropped (vsync on).
cd ~/claude-intel-perf; R=$HOME/claude-intel-perf/runs; K=$HOME/claude-intel-perf/kits; export XDG_RUNTIME_DIR=/run/user/1000
while systemctl --user is-active -q claude-intel-perf-pgo; do sleep 60; done
bash scripts/game-campaign.sh > runs/game.log 2>&1; sleep 60
export COOL_MC=68000 LOCK_MAX_MC=74000
done_() { grep -q CAMPAIGN_DONE "$1" 2>/dev/null; }
done_ $R/memo/sgl.verdict || bash scripts/campaign.sh $R/memo/sgl 3 gl base=$K/kit-base memo=$K/kit-memo > $R/memo/sgl.verdict 2>&1
done_ $R/base-sgl.verdict || bash scripts/campaign.sh $R/base-sgl 3 gl cf=cf base=$K/kit-base > $R/base-sgl.verdict 2>&1
done_ $R/base-svk.verdict || bash scripts/campaign.sh $R/base-svk 3 vk cf=cf base=$K/kit-base > $R/base-svk.verdict 2>&1
done_ $R/simd32-s.verdict || bash scripts/campaign.sh $R/simd32-s 3 gl cf=cf no32=cf@INTEL_SIMD_DEBUG=fs8,fs16,cs8,cs16,cs32 > $R/simd32-s.verdict 2>&1
done_ $R/optg-sgl.verdict || bash scripts/campaign.sh $R/optg-sgl 3 gl cf=cf optg=optg > $R/optg-sgl.verdict 2>&1
done_ $R/optg-svk.verdict || bash scripts/campaign.sh $R/optg-svk 3 vk cf=cf optg=optg > $R/optg-svk.verdict 2>&1
python3 -I tools/perf-costs.py runs runs/costs > runs/costs.log 2>&1
echo AFTER_PGO_DONE > runs/after-pgo.done
