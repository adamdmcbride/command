#!/bin/bash
# Pi (caller holds the GPU lock; queue only after the coordinator says CMA is back): gated CMA 600-frame check and
# kit-va5 10-bit CPU detile (cma600.sh), kit-va7 kwin 4K NV12 playback, then dEQP-EGL logs for the groups that were
# NotSupported/Fail/QualityWarning in pass 1, on kit-f12 and on the system driver.
P=$HOME/claude-standards; O=$P/va-out; cd $P
./cma600.sh
K=$P/kit-va7; echo "=== vaplane2 kit-va7 4K NV12 through kwin"
timeout 60 env WAYLAND_DISPLAY=/run/command-kde/kde02 HOME=$P/home LIBVA_DRIVERS_PATH=$K/dri LIBVA_DRIVER_NAME=v4l2_request LD_LIBRARY_PATH=$K \
  $P/bin/vaplane2 $O/test-3840x2160-main-60-120.mkv 420 2>&1 | grep "^GPU\|^RESULT\|rror" | head -4
G='\.(fence_sync|reusable_sync|robustness|image|memory|create_context_ext|get_proc_address\.core|negative_api|query_context|surfaceless_context|wide_color|hdr_metadata|mutable_render_buffer|multithread)\.'
[ -e runs/egl-kit-f12/pass1.txt ] || mv runs/egl-kit-f12/results.txt runs/egl-kit-f12/pass1.txt
for k in kit-f12 system; do echo "=== dEQP-EGL $k"; ONLY="$G" KIT=$k BUDGET=300 ./egl-run.sh | tail -8; done
echo CHAIN14_DONE
