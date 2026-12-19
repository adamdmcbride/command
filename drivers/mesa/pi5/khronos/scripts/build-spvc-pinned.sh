#!/bin/bash
# M5 guest: the glslang / SPIRV-Tools / SPIRV-Headers revisions SPIRV-Cross pins for its reference tests
# (src/SPIRV-Cross/checkout_glslang_spirv_tools.sh), built without tests into $K/inst/$ARCH/spvc-pinned.
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; ARCH=${ARCH:-aarch64}; P=$K/src/spvc-pinned; B=$K/build/$ARCH/spvc-pinned; I=$K/inst/$ARCH/spvc-pinned; J=${JOBS:-6}
TC=; [ $ARCH = x86_64 ] && TC=-DCMAKE_TOOLCHAIN_FILE=$K/x86_64.cmake
eval "$(grep -E '^(GLSLANG|SPIRV_TOOLS|SPIRV_HEADERS)_REV=' $K/src/SPIRV-Cross/checkout_glslang_spirv_tools.sh)"
mkdir -p $P
get() { [ -d $P/$1/.git ] || { git init -q $P/$1; git -C $P/$1 remote add origin https://github.com/KhronosGroup/$1.git; }
        git -C $P/$1 fetch -q --depth 1 origin $2; git -C $P/$1 checkout -q FETCH_HEAD; }
get glslang $GLSLANG_REV; get SPIRV-Tools $SPIRV_TOOLS_REV; get SPIRV-Headers $SPIRV_HEADERS_REV
ln -sfn $P/SPIRV-Headers $P/SPIRV-Tools/external/spirv-headers
ln -sfn $P/SPIRV-Tools $P/glslang/External/spirv-tools   # in-tree build (cross find_package is root-path-only)
cmake -S $P/SPIRV-Tools -B $B/spirv-tools -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I "-DCMAKE_INSTALL_RPATH=\$ORIGIN/../lib" -DSPIRV_SKIP_TESTS=ON -DSPIRV_WERROR=OFF > $K/logs/$ARCH-pin-spvt.log 2>&1
nice -n15 ninja -C $B/spirv-tools -j$J install >> $K/logs/$ARCH-pin-spvt.log 2>&1
cmake -S $P/glslang -B $B/glslang -G Ninja $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I "-DCMAKE_INSTALL_RPATH=\$ORIGIN/../lib" -DALLOW_EXTERNAL_SPIRV_TOOLS=OFF -DENABLE_OPT=ON -DGLSLANG_TESTS=OFF > $K/logs/$ARCH-pin-glslang.log 2>&1
nice -n15 ninja -C $B/glslang -j$J install >> $K/logs/$ARCH-pin-glslang.log 2>&1
echo "pinned glslang $GLSLANG_REV spirv-tools $SPIRV_TOOLS_REV headers $SPIRV_HEADERS_REV"
cd $K && tar -cf - inst/$ARCH/spvc-pinned | zstd -q -T4 -f -o $K/spvc-pinned-$ARCH.tar.zst; echo VERDICT build-spvc-pinned ok
