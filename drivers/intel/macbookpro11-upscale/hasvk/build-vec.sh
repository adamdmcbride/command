#!/bin/bash
set -u
C=/var/tmp/intel74/mbp/hardware/hasvk/hsw27; W=/mnt/command-os/work/claude-elk
H=/var/tmp/intel74/mbp/hardware/hasvk/host/usr
export PYTHONPATH=$H/lib/python3/dist-packages PATH=$H/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:$PATH LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu
cd $W
[ -d mesa-vec ] || cp -a mesa mesa-vec
grep -q anv_command_merge_global_loads mesa-vec/src/intel/vulkan_hasvk/anv_command_nir.cpp || python3 /mnt/command-os/work/claude-elk-vec.py $W/mesa-vec || { echo VEC_FAIL patch; exit 1; }
[ -d bvec ] || meson setup bvec mesa-vec --cross-file cross64.ini -Doptimization=3 -Dbuildtype=release -Dplatforms=wayland,x11 '-Dgallium-drivers=[]' -Dvulkan-drivers=intel_hasvk -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dmesa-clc=system -Dspirv-tools=disabled -Dintel-rt=disabled -Dbuild-tests=false '-Dvideo-codecs=[]' -Dcpp_std=c++17 -Dwrap_mode=nofallback > vsetup.log 2>&1 || { echo "VEC_FAIL meson $(tail -3 vsetup.log)"; exit 1; }
nice ninja -j8 -C bvec src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so > vbuild.log 2>&1 || { echo "VEC_FAIL build $(grep -m3 -E 'error' vbuild.log | tr '\n' ' ')"; exit 1; }
(cd mesa-vec && git diff --stat 2>/dev/null | tail -2)
diff -u mesa/src/intel/vulkan_hasvk/anv_command_nir.cpp mesa-vec/src/intel/vulkan_hasvk/anv_command_nir.cpp > vec.patch; diff -u mesa/src/intel/vulkan_hasvk/anv_nir_apply_pipeline_layout.c mesa-vec/src/intel/vulkan_hasvk/anv_nir_apply_pipeline_layout.c >> vec.patch
echo "VEC_OK $(stat -c %s bvec/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so)"
