#!/bin/bash
# Pi: Vulkan SC CTS (deqp-vksc 1.0.4.0) on the Vulkan SC Emulation ICD over V3DV (the private Pi5-next driver).
# Usage: run-vksc.sh <group> [chunk]   group = a mustpass file name without .txt (e.g. compute, api, pipeline/x).
# The case list is split into chunks of $CHUNK cases; each chunk is one locked GPU run (< 20 min, timeout 1100 s),
# results in ~/claude-khronos/logs/vksc-<KIT>/<group>/<NNN>.qpa; summary counts in <group>/summary.txt.
set -u
K=$HOME/claude-khronos; V=$K/vksc; G=$1; CHUNK=${CHUNK:-2000}
M=$V/src/vksc-cts/external/vulkancts/mustpass/main/vksc-default; D=$V/build/aarch64/vksc-cts/external/vulkancts
O=$K/logs/vksc-${KIT:-next}/$G; mkdir -p $O $O/pipe; split -d -a 3 -l $CHUNK $M/$G.txt $O/list.
cat > $O/env.sh <<EOS
export VKSC_EMU_VK_DRIVER_FILES=\$VK_DRIVER_FILES VK_DRIVER_FILES=$V/inst/aarch64/vksc/share/vulkansc/icd.d/vksconvk.json
unset VK_ICD_FILENAMES
export LD_LIBRARY_PATH=$V/inst/aarch64/vksc/lib:\$LD_LIBRARY_PATH VKSC_EMULATION_DISPLAYS=0
EOS
for l in $O/list.*; do n=${l##*.}; [ -n "${2:-}" ] && [ "$2" != "$n" ] && continue
  grep -q '#endTestsCasesTime' $O/$n.qpa 2>/dev/null && continue
  GPU_TIMEOUT=1100 $K/env/gpu.sh bash -c "source $O/env.sh; cd $D/modules/vulkan && ./deqp-vksc \
    --deqp-archive-dir=$V/src/vksc-cts/external/vulkancts/data --deqp-caselist-file=$l --deqp-log-filename=$O/$n.qpa \
    --deqp-log-images=disable --deqp-log-shader-sources=disable --deqp-pipeline-compiler=$V/inst/aarch64/vksc/bin/pcconvk \
    --deqp-pipeline-dir=$O/pipe --deqp-subprocess-test-count=200" > $O/$n.out 2>&1
  echo "$n rc=$? $(grep -oE '<TestCaseResult[^>]*StatusCode="[A-Za-z]+"' $O/$n.qpa 2>/dev/null | grep -oE 'StatusCode="[A-Za-z]+"' | sort | uniq -c | tr -s ' \n' ' ')"
done | tee -a $O/summary.txt
