#!/bin/bash
# CPU-only compile checks on the noop drm-shim (Haswell GT3 8086:0a2e); the GPU is not used.
# shim-compile.sh VDIR : probe compute shaders (cmat cmath atom64) + the slang crash list
cd ~/claude-intel-vk; . bin/env.sh; v=$1
export VK_DRIVER_FILES=$PWD/$v/icd.json INTEL_STUB_GPU_DEVICE_ID=0x0a2e MESA_SHADER_CACHE_DISABLE=1
S=$PWD/shim/libintel_noop_drm_shim.so
for s in cmat:"0:0:ssbo:1,0:1:ssbo:1,0:2:ssbo:1,0:3:ssbo:1" cmath:"0:0:ssbo:1,0:1:ssbo:1,0:2:ssbo:1,0:3:ssbo:1" atom64:"0:0:ssbo:1"; do
  n=${s%%:*}; l=${s#*:}; t0=$(date +%s.%N)
  LD_PRELOAD=$S INTEL_DEBUG=cs,perf timeout 300 nice -n 15 tools/bin/spvcs $v/libvulkan_intel_hasvk.so spv/$n.comp.spv "$l" > $v/shim-$n.log 2>&1 < /dev/null
  echo "$n rc=$? $(grep vkCreateCompute $v/shim-$n.log) $(grep -m1 -oE "SIMD[0-9]+ shader: [0-9]+ instructions. [0-9]+ loops. [0-9]+ cycles. [0-9:]+ spills:fills" $v/shim-$n.log) $(grep -m1 "hasvk:" $v/shim-$n.log | cut -c1-200) t=$(echo "$(date +%s.%N) - $t0" | bc | cut -c1-5)s"
done
mkdir -p $v/spv
while read -r f layout entry; do
  [ -z "$f" ] && continue; i=$((${i:-0}+1)); n=$i-$(basename $f .spv); t0=$(date +%s)
  LD_PRELOAD=$S timeout -k 5 300 nice -n 15 tools/bin/spvcs $v/libvulkan_intel_hasvk.so $f "$layout" $entry > $v/spv/$n.log 2>&1 < /dev/null
  rc=$?; echo "$n rc=$rc $(grep vkCreateCompute $v/spv/$n.log) $(grep -m1 "hasvk:" $v/spv/$n.log | cut -c1-160) t=$(( $(date +%s)-t0 ))s"
done < cts/lists/slang-crash.txt
