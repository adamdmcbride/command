#!/bin/bash
# command-mbp: run-tests.sh VDIR TEST...  compiles shaders, runs each test on the Iris under gpurun.sh
set -u
cd ~/claude-intel-vk; . bin/env.sh
v=$1; shift
mkdir -p spv; for s in tools/shaders/*; do o=spv/$(basename $s).spv; [ -f $o -a $o -nt $s ] || glslangValidator -V --target-env vulkan1.3 -o $o $s >/dev/null || { echo "SPV_FAIL $s"; glslangValidator -V --target-env vulkan1.3 -o $o $s | head; }; done
for t in "$@"; do
  VKT_GPU=1 bin/gpurun.sh ${LOCKWAIT:-600} 300 $v/$t.log tools/bin/$t $v/libvulkan_intel_hasvk.so spv 2>> $v/$t.log
  echo "$t: $(grep -E '^END|VKERR|GPURUN rc' $v/$t.log | tr '\n' ' ')"
  grep -m5 FAIL $v/$t.log
done
