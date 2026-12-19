#!/bin/bash
# M5 guest: cross-builds KTX-Software (same commit as the Pi) for the x86_64 MacBook, with tools, tests and CTS.
# Output: $K/ktx-kit-x86_64.tar.zst (build tree without objects). Tests run on the Mac via ctest-lite.py
# after rewriting /mnt/command-os/work/claude-khronos/src -> ~/claude-khronos/src in CTestTestfile.cmake.
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; S=$K/src/KTX-Software; B=$K/build/x86_64/ktx; REV=${REV:-7078dfd}
if [ ! -d $S/.git ]; then GIT_LFS_SKIP_SMUDGE=1 git clone -q https://github.com/KhronosGroup/KTX-Software.git $S; fi
git -C $S checkout -q $REV && git -C $S submodule update -q --init --depth 1 tests/cts
cmake -S $S -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=$K/x86_64.cmake -DCMAKE_BUILD_TYPE=Release -DKTX_FEATURE_TOOLS=ON -DKTX_FEATURE_TESTS=ON \
  -DKTX_FEATURE_TOOLS_CTS=ON -DKTX_FEATURE_LOADTEST_APPS=OFF -DBASISU_SUPPORT_SSE=ON > $K/logs/x86_64-ktx-cmake.log 2>&1 || { tail -20 $K/logs/x86_64-ktx-cmake.log; exit 1; }
nice -n15 ninja -C $B -j${JOBS:-6} > $K/logs/x86_64-ktx-ninja.log 2>&1 || { grep -m20 -E "FAILED|error:" $K/logs/x86_64-ktx-ninja.log; exit 1; }
cd $K && tar -cf - --exclude='*.o' --exclude=CMakeFiles build/x86_64/ktx | zstd -q -T4 -f -o $K/ktx-kit-x86_64.tar.zst
ls -la $K/ktx-kit-x86_64.tar.zst; echo VERDICT build-ktx-x86 ok
