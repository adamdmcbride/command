#!/bin/bash
# M5 guest (aarch64): the Vulkan SC loader (KhronosGroup/VulkanSC-Loader, the revision VulkanSC-Emulation pins)
# and the Vulkan SC CTS (KhronosGroup/VK-GL-CTS tag vulkansc-cts-1.0.4.0: deqp-vksc, vksc-server, vksc-pipeline-compiler).
# Sources come from upstream git/release URLs listed in external/fetch_sources.py.
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; ARCH=aarch64; I=$K/inst/$ARCH/vksc; L=$K/logs
LS=$K/src/VulkanSC-Emulation/external/Release/64/Vulkan-Loader; LB=$K/build/$ARCH/vksc-loader
CS=$K/src/vksc-cts; CB=$K/build/$ARCH/vksc-cts
STEP=${STEP:-loader}   # loader | fetch | cts | kit: first step to run
if [ $STEP = loader ]; then echo "== loader"
cmake -S $LS -B $LB -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DVULKANSC=ON \
  -DCMAKE_PREFIX_PATH=$K/src/VulkanSC-Emulation/external/Release/64/Vulkan-Headers/build/install \
  -DBUILD_WSI_XCB_SUPPORT=OFF -DBUILD_WSI_XLIB_SUPPORT=OFF -DBUILD_WSI_WAYLAND_SUPPORT=OFF -DBUILD_TESTS=OFF > $L/vksc-loader.log 2>&1 || { tail -30 $L/vksc-loader.log; exit 1; }
nice -n15 ninja -C $LB -j6 install >> $L/vksc-loader.log 2>&1 || { grep -m15 -E "FAILED|error" $L/vksc-loader.log; exit 1; }
fi
if [ $STEP != cts ] && [ $STEP != kit ]; then echo "== cts sources"
( cd $CS && python3 external/fetch_sources.py > $L/vksc-cts-fetch.log 2>&1 ) || { tail -20 $L/vksc-cts-fetch.log; exit 1; }
fi
[ $STEP = kit ] || echo "== cts"
[ $STEP = kit ] || cmake -S $CS -B $CB -G Ninja -DCMAKE_BUILD_TYPE=Release -DDEQP_TARGET=vulkan_headless -DSELECTED_BUILD_TARGETS="deqp-vksc vksc-server vksc-pipeline-compiler" > $L/vksc-cts-cmake.log 2>&1 || { tail -30 $L/vksc-cts-cmake.log; exit 1; }
if [ $STEP != kit ]; then nice -n15 ninja -C $CB -j${JOBS:-6} deqp-vksc vksc-server vksc-pipeline-compiler > $L/vksc-cts-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $L/vksc-cts-ninja.log; exit 1; }
fi
# Kit: loader + emulation ICD, deqp-vksc, vksc-server, vksc-pipeline-compiler, mustpass lists, CTS data archive.
cd $K && tar --exclude='*.o' --exclude=CMakeFiles --exclude='*.a' -cf - inst/$ARCH/vksc build/$ARCH/vksc/tests \
  build/$ARCH/vksc-cts/external/vulkancts/modules/vulkan/deqp-vksc build/$ARCH/vksc-cts/external/vulkancts/vkscserver/vksc-server \
  build/$ARCH/vksc-cts/external/vulkancts/vkscpc/vksc-pipeline-compiler src/vksc-cts/external/vulkancts/mustpass \
  src/vksc-cts/external/vulkancts/data | zstd -q -T4 -f -o $K/vksc-cts-kit-$ARCH.tar.zst
ls -la $K/vksc-cts-kit-$ARCH.tar.zst; echo VERDICT build-vksc-cts ok
