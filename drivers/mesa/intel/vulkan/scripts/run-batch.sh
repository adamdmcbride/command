#!/bin/bash
# command-mbp: run-batch.sh VDIR TEST...  compiles shaders, then runs all tests (and a vkdump)
# under ONE gpurun lock hold (run.lock + cooling request + temperature guard), max 20 min.
set -u
cd ~/claude-intel-vk; . bin/env.sh
v=$1; shift
mkdir -p spv; for s in tools/shaders/*; do o=spv/$(basename $s).spv; [ -f $o -a $o -nt $s ] || glslangValidator -V --target-env vulkan1.3 -o $o $s >/dev/null || { echo "SPV_FAIL $s"; glslangValidator -V --target-env vulkan1.3 -o $o $s | head; }; done
bin/gpurun.sh ${LOCKWAIT:-3300} 1100 $v/batch.log bash bin/run-inner.sh $v "$@" 2>> $v/batch.log
for t in "$@"; do
  case $t in dbg:*) continue;; esac
  echo "$t: $(grep -E '^END|VKERR' $v/$t.log | tr '\n' ' ')"
  grep -m5 FAIL $v/$t.log
done
grep GPURUN $v/batch.log
