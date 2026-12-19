#!/bin/bash
# run-inner.sh VDIR TEST...  (inside gpurun) each test with its own timeout, then vkdump
cd ~/claude-intel-vk; v=$1; shift
for t in "$@"; do
  case $t in
  dbg:*) t=${t#dbg:}   # shader dumps (cs, vs, fs), cache off
     INTEL_DEBUG=cs,vs,fs MESA_SHADER_CACHE_DISABLE=1 VKT_GPU=1 timeout -k 5 240 tools/bin/$t $v/libvulkan_intel_hasvk.so spv > $v/$t-dbg.log 2>&1 ;;
  cc:*) t=${t#cc:}   # compile only (VKT_COMPILE_ONLY), shader dumps
     VKT_COMPILE_ONLY=1 INTEL_DEBUG=cs,vs,fs MESA_SHADER_CACHE_DISABLE=1 VKT_GPU=1 timeout -k 5 240 tools/bin/$t $v/libvulkan_intel_hasvk.so spv > $v/$t-cc.log 2>&1 ;;
  gdb:*) t=${t#gdb:}   # under gdb -batch: backtrace on a crash, shader dumps on
     INTEL_DEBUG=cs,vs,fs MESA_SHADER_CACHE_DISABLE=1 VKT_GPU=1 timeout -k 5 300 gdb -batch -ex run -ex bt \
        --args tools/bin/$t $v/libvulkan_intel_hasvk.so spv > $v/$t-gdb.log 2>&1 ;;
  *) VKT_GPU=1 timeout -k 5 240 tools/bin/$t $v/libvulkan_intel_hasvk.so spv > $v/$t.log 2>&1
     echo "rc=$?" >> $v/$t.log ;;
  esac
done
timeout -k 5 60 tools/bin/vkdump $v/libvulkan_intel_hasvk.so > $v/vkdump.json 2> $v/vkdump.err
timeout -k 5 60 tools/bin/vkdump $v/libvulkan_intel_hasvk.so --device > $v/vkdump-device.json 2>> $v/vkdump.err
exit 0
