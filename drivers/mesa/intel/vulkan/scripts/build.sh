#!/bin/bash
# guest: build HasVK in claude-intel-vk; arg1 = build dir name
set -e
W=/mnt/command-os/work/claude-intel-vk; cd $W
C=/var/tmp/intel74/mbp/hardware/hasvk/hsw27; H=/var/tmp/intel74/mbp/hardware/hasvk/host/usr
export PYTHONPATH=$H/lib/python3/dist-packages PATH=$H/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:$PATH LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu
B=${1:-b64}
avail=$(awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo)
echo "mem avail ${avail}G"
if [ ! -f $B/build.ninja ]; then
meson setup $B mesa --cross-file=$W/cross64.ini -Doptimization=3 -Dbuildtype=release -Dplatforms=wayland,x11 '-Dgallium-drivers=[]' -Dvulkan-drivers=intel_hasvk -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dmesa-clc=system -Dspirv-tools=disabled -Dintel-rt=disabled -Dbuild-tests=false '-Dvideo-codecs=[]' -Dcpp_std=c++17 -Dwrap_mode=nofallback > $B.setup.log 2>&1 || { tail -30 $B.setup.log; exit 1; }
fi
nice -n 10 ninja -j4 -C $B src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so > $B.build.log 2>&1 || { grep -E "error:|FAILED:" -A3 $B.build.log | grep -v "^x86_64-linux-gnu-g" | head -40; exit 1; }
tail -1 $B.build.log; sha256sum $B/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so
