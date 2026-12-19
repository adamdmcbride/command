#!/bin/bash
# M5 guest: builds Slang (slangc, slang-test, render-test with the Vulkan backend) for aarch64 from source.
# No prebuilt downloads: slang-llvm, DXC, Dawn/WebGPU, NVAPI, OptiX, CUDA are off; FetchContent is disconnected.
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; S=$K/src/slang; ARCH=${ARCH:-aarch64}; B=$K/build/$ARCH/slang; J=${JOBS:-6}
TC=; [ $ARCH = x86_64 ] && TC="-DCMAKE_TOOLCHAIN_FILE=$K/x86_64.cmake -DSLANG_GENERATORS_PATH=$K/build/aarch64/slang/generators/Release/bin"  # cross: host (aarch64) generators
mkdir -p $K/logs
cmake -S $S -B $B -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
  -DSLANG_SLANG_LLVM_FLAVOR=DISABLE -DSLANG_ENABLE_DXIL=OFF -DSLANG_ENABLE_NVAPI=OFF -DSLANG_ENABLE_CUDA=OFF -DSLANG_ENABLE_OPTIX=OFF \
  -DSLANG_RHI_ENABLE_WGPU=OFF -DSLANG_RHI_ENABLE_CUDA=OFF -DSLANG_RHI_ENABLE_OPTIX=OFF -DSLANG_RHI_FETCH_DXC=OFF \
  -DSLANG_ENABLE_TESTS=ON -DSLANG_ENABLE_EXAMPLES=OFF -DSLANG_ENABLE_SLANGD=ON -DSLANG_ENABLE_REPLAYER=OFF \
  -DSLANG_ENABLE_PCH=OFF > $K/logs/$ARCH-slang-cmake.log 2>&1 || { tail -30 $K/logs/$ARCH-slang-cmake.log; exit 1; }
nice -n15 ninja -C $B -j$J > $K/logs/$ARCH-slang-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $K/logs/$ARCH-slang-ninja.log; exit 1; }
cd $K && tar -cf - --exclude='*.o' --exclude='*.a' --exclude=CMakeFiles --exclude=.git build/$ARCH/slang/Release src/slang/tests src/slang/prelude src/slang/include src/slang/tools/slang-test src/slang/tests | zstd -q -T4 -f -o $K/slang-kit-$ARCH.tar.zst
ls -la $K/slang-kit-$ARCH.tar.zst; echo VERDICT build-slang ok
