#!/bin/bash
# M5 guest: Vulkan SC Emulation ICD + Mock PCC (KhronosGroup/VulkanSC-Emulation) with tests, for aarch64 or x86_64.
# Dependencies come from their upstream git repos through the project's own UPDATE_DEPS (scripts/known_good.json).
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; S=$K/src/VulkanSC-Emulation; ARCH=${ARCH:-aarch64}; B=$K/build/$ARCH/vksc; I=$K/inst/$ARCH/vksc
TC=; [ $ARCH = x86_64 ] && TC=-DCMAKE_TOOLCHAIN_FILE=$K/x86_64.cmake
export PYTHONPATH=$K/src/pyparsing${PYTHONPATH:+:$PYTHONPATH}   # pyparsing 3.2.3 from source
cmake -S $S -B $B -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DUPDATE_DEPS=ON -DBUILD_TESTS=ON \
  -DBUILD_WSI_XCB_SUPPORT=OFF -DBUILD_WSI_XLIB_SUPPORT=OFF -DBUILD_WSI_WAYLAND_SUPPORT=OFF "-DCMAKE_INSTALL_RPATH=\$ORIGIN/../lib" > $K/logs/$ARCH-vksc-cmake.log 2>&1 || { tail -30 $K/logs/$ARCH-vksc-cmake.log; exit 1; }
nice -n15 ninja -C $B -j${JOBS:-6} install > $K/logs/$ARCH-vksc-ninja.log 2>&1 || { grep -m20 -E "FAILED|error" $K/logs/$ARCH-vksc-ninja.log; exit 1; }
cd $K && tar -cf - --exclude='*.o' --exclude=CMakeFiles inst/$ARCH/vksc build/$ARCH/vksc | zstd -q -T4 -f -o $K/vksc-kit-$ARCH.tar.zst
ls -la $K/vksc-kit-$ARCH.tar.zst; echo VERDICT build-vksc ok
