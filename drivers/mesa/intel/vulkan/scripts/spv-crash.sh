#!/bin/bash
# spv-crash.sh VDIR CASEFILE  (inside gpurun) compile each SPIR-V compute shader of CASEFILE
# ("file layout [entry]" per line, see tools/spvcs.c) under gdb -batch; one log per case.
cd ~/claude-intel-vk; . bin/env.sh; v=$1; cf=$2; mkdir -p $v/spv
while read -r f layout entry; do
  [ -z "$f" ] && continue; i=$((${i:-0}+1)); n=$i-$(basename $f .spv)
  MESA_SHADER_CACHE_DISABLE=1 timeout -k 5 120 gdb -batch -ex run -ex bt \
     --args tools/bin/spvcs $v/libvulkan_intel_hasvk.so $f "$layout" $entry > $v/spv/$n.log 2>&1 < /dev/null
  if grep -q "^END spvcs" $v/spv/$n.log; then echo "OK $n $(grep vkCreateCompute $v/spv/$n.log)"
  else echo "CRASH $n $(grep -m1 -E '^#[0-9]+ ' $v/spv/$n.log | cut -c1-150)"; fi
done < $cf
