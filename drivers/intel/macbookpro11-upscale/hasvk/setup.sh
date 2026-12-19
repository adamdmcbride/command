#!/bin/bash
# Claude elk lane: own copy of Codex's native-v HasVK source, L3 patch on top, same build options.
set -u
C=/var/tmp/intel74/mbp/hardware/hasvk/hsw27; W=/mnt/command-os/work/claude-elk
mkdir -p $W; cd $W
[ -d mesa ] || cp -a $C/mesa mesa || { echo "ELK_SETUP_FAIL copy"; exit 1; }
cd mesa
if git apply -R --check /mnt/command-os/work/claude-On-N.patch 2>/dev/null; then echo "ON_N already"; else git apply /mnt/command-os/work/claude-On-N.patch && echo "ON_N applied" || { echo "ELK_SETUP_FAIL on-n"; exit 1; }; fi
if git apply -R --check /mnt/command-os/work/claude-hsw-l3-dc.patch 2>/dev/null; then echo "L3 already"; else git apply /mnt/command-os/work/claude-hsw-l3-dc.patch && echo "L3 applied" || { echo "ELK_SETUP_FAIL l3"; exit 1; }; fi
cd $W; cp $C/avx64.ini cross64.ini; export LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu:${LD_LIBRARY_PATH:-}
H=/var/tmp/intel74/mbp/hardware/hasvk/host/usr; export PYTHONPATH=$H/lib/python3/dist-packages:${PYTHONPATH:-}; export PATH=$H/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:$PATH
[ -d b64 ] || meson setup b64 mesa --cross-file cross64.ini -Doptimization=3 -Dbuildtype=release -Dplatforms=wayland,x11 '-Dgallium-drivers=[]' -Dvulkan-drivers=intel_hasvk -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dmesa-clc=system -Dspirv-tools=disabled -Dintel-rt=disabled -Dbuild-tests=false '-Dvideo-codecs=[]' -Dcpp_std=c++17 -Dwrap_mode=nofallback > setup.log 2>&1 || { echo "ELK_SETUP_FAIL meson $(tail -3 setup.log | tr '\n' ' ')"; exit 1; }
nice ninja -j8 -C b64 src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so > build.log 2>&1 || { echo "ELK_SETUP_FAIL build $(grep -m2 -E 'error' build.log | tr '\n' ' ')"; exit 1; }
ls -la b64/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so | awk '{print "ELK_SETUP_OK size="$5}'
