#!/bin/bash
# M5 guest: builds SPIRV-Headers, SPIRV-Tools (+tests), glslang (+tests), SPIRV-Cross (+tests) for aarch64.
# ARCH=aarch64 (Pi, native) or ARCH=x86_64 (Command OS MacBook, cross with scripts/x86_64.cmake).
# Installs to $K/inst/$ARCH/spirv (rpath $ORIGIN/../lib) and tars build trees + install as $K/spirv-kit-$ARCH.tar.zst.
set -euo pipefail
# KITONLY=1 skips the builds and only repacks the kit.
K=/mnt/command-os/work/claude-khronos; S=$K/src; ARCH=${ARCH:-aarch64}; B=$K/build/$ARCH; I=$K/inst/$ARCH/spirv; J=${JOBS:-6}
TC=; [ $ARCH = x86_64 ] && TC=-DCMAKE_TOOLCHAIN_FILE=$K/x86_64.cmake
mkdir -p $B $I $K/logs
ln -sfn $S/SPIRV-Headers $S/SPIRV-Tools/external/spirv-headers
ln -sfn $S/googletest-115 $S/SPIRV-Tools/external/googletest  # gtest main ICEs GCC 14
for d in effcee re2; do ln -sfn $S/$d $S/SPIRV-Tools/external/$d; done; ln -sfn $S/abseil-cpp $S/SPIRV-Tools/external/abseil_cpp
ln -sfn $S/googletest-115 $S/glslang/External/googletest
ln -sfn $S/SPIRV-Tools $S/glslang/External/spirv-tools
if [ "${KITONLY:-0}" = 0 ]; then
cmake -S $S/SPIRV-Tools -B $B/spirv-tools -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I "-DCMAKE_INSTALL_RPATH=\$ORIGIN/../lib" -DSPIRV_SKIP_TESTS=OFF -DSPIRV_BUILD_FUZZER=OFF -DSPIRV_WERROR=OFF >$K/logs/$ARCH-spvt-cmake.log 2>&1
nice -n15 ninja -C $B/spirv-tools -j$J >$K/logs/$ARCH-spvt-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $K/logs/$ARCH-spvt-ninja.log; exit 1; }
ninja -C $B/spirv-tools install >/dev/null
cmake -S $S/glslang -B $B/glslang -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I "-DCMAKE_INSTALL_RPATH=\$ORIGIN/../lib" -DALLOW_EXTERNAL_SPIRV_TOOLS=OFF -DENABLE_OPT=ON -DGLSLANG_TESTS=ON -DBUILD_SHARED_LIBS=OFF >$K/logs/$ARCH-glslang-cmake.log 2>&1
nice -n15 ninja -C $B/glslang -j$J >$K/logs/$ARCH-glslang-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $K/logs/$ARCH-glslang-ninja.log; exit 1; }
ninja -C $B/glslang install >/dev/null
cmake -S $S/SPIRV-Cross -B $B/spirv-cross -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I "-DCMAKE_INSTALL_RPATH=\$ORIGIN/../lib" -DSPIRV_CROSS_ENABLE_TESTS=ON -DSPIRV_CROSS_SHARED=ON >$K/logs/$ARCH-spvc-cmake.log 2>&1
nice -n15 ninja -C $B/spirv-cross -j$J >$K/logs/$ARCH-spvc-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $K/logs/$ARCH-spvc-ninja.log; exit 1; }
ninja -C $B/spirv-cross install >/dev/null
fi
cd $K && tar -cf - --exclude='*.o' --exclude='*.a' --exclude=CMakeFiles --exclude=.git --exclude='src/SPIRV-Tools/external' --exclude='src/glslang/External' \
  inst/$ARCH/spirv build/$ARCH src/SPIRV-Tools src/glslang src/SPIRV-Cross src/SPIRV-Headers/include | zstd -q -T4 -f -o $K/spirv-kit-$ARCH.tar.zst
ls -la $K/spirv-kit-$ARCH.tar.zst; echo VERDICT build-spirv ok
