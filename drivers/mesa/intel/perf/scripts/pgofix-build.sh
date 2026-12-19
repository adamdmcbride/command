#!/bin/bash
# Build HasVK with CF's profile through pgo-cc, in claude-intel-perf/pgofix (a copy of Codex's CF tree).
set -u
W=/mnt/command-os/work/claude-intel-perf; F=$W/pgofix
P=/var/tmp/intel74/mbp/hardware/hasvk/hsw27/iris21-profile   # read-only source of the copy
H=/var/tmp/intel74/mbp/hardware/hasvk
free -g | sed -n 2p
if [ ! -f $F/hswopt64/.copied ]; then
  rm -rf $F/hswopt64            # my own symlink tree from the single-file tests
  cp -a $P/iris55cf/hswopt64 $F/hswopt64 && cp -a $P/iris55cf/instance.patch $F/ && touch $F/hswopt64/.copied
  [ -d $F/mesa ] || cp -a $P/iris55cf/mesa $F/mesa
fi
chmod +x $W/pgo-cc
cd $F/hswopt64
sed -E "s#^( command = )(x86_64-linux-gnu-g(cc|\+\+) \\\$ARGS -fprofile-use)#\1$W/pgo-cc \2#" instance.ninja > pf.ninja
grep -c "pgo-cc" pf.ninja
C=$H/hsw27; export PYTHONPATH=$H/host/usr/lib/python3/dist-packages PATH=$H/host/usr/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:/usr/bin:/bin LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu
rm -f src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so; ninja -f pf.ninja -j ${JOBS:-5} src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so > $F/pf-build.log 2>&1; rc=$?
tail -3 $F/pf-build.log; echo "NINJA_RC $rc"
for s in isl_gfx75_buffer_fill_state_s anv_descriptor_set_write_buffer vk_dynamic_graphics_state_copy; do
  echo "pgofix $(bash $W/symsz.sh src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so $s)"
  echo "cf     $(bash $W/symsz.sh $P/iris55cf/hswopt64/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so $s)"
  echo "nopgo  $(bash $W/symsz.sh $W/vk-cfnopgo/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so $s)"
done
