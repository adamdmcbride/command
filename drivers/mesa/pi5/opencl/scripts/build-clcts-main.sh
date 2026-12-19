#!/bin/bash
# M5 guest: builds Khronos OpenCL-CTS main at REV (newer than the Mesa CI pin; includes test fixes such as
# acdacf6b45, bufferreadwriterect pitches) for aarch64 against the Mesa OpenCL headers and the ICD loader.
# for aarch64 against the OpenCL headers in the Mesa tree and the ICD loader from the private sysroot.
# GL/GLES/Vulkan interop tests are off. Output: $R/opencl-cts/test_conformance (+ tarball for the Pi).
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-opencl; D=$W/claude-standards; S=$R/src/mesa-cl
HREV=${HREV:-7bb4d0f409b4f8087e1a978f67f508d6fe9f2e7f}
REV=${REV:-c93fafa7659cb8b7fb38f3f9fdea4adef7875859}
export R D S W REV HREV
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cocl-cts-XXXX); mount -t tmpfs -o size=64m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$D/cldeps/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
export HOME=$R/home
C=$R/OpenCL-CTS-main
if [ ! -d $C/.git ]; then git init -q $C; git -C $C remote add origin https://github.com/KhronosGroup/OpenCL-CTS.git; fi
if [ "$(git -C $C rev-parse HEAD 2>/dev/null)" != "$REV" ]; then git -C $C fetch -q --depth 1 origin $REV; git -C $C checkout -q FETCH_HEAD; fi
git -C $C rev-parse HEAD
H=$R/OpenCL-Headers-main
if [ ! -d $H/.git ]; then git init -q $H; git -C $H remote add origin https://github.com/KhronosGroup/OpenCL-Headers.git; fi
if [ "$(git -C $H rev-parse HEAD 2>/dev/null)" != "$HREV" ]; then git -C $H fetch -q --depth 1 origin $HREV; git -C $H checkout -q FETCH_HEAD; fi
cmake -S $C -B $R/clcts-main-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCL_INCLUDE_DIR=$H \
  -DCL_LIB_DIR=/usr/lib/aarch64-linux-gnu -DOPENCL_LIBRARIES=OpenCL -DGL_IS_SUPPORTED=OFF -DGLES_IS_SUPPORTED=OFF \
  -DVULKAN_IS_SUPPORTED=OFF -DSPIRV_INCLUDE_DIR=/usr -DSPIRV_TOOLS_DIR=/usr/bin -DCMAKE_C_FLAGS=-w -DCMAKE_CXX_FLAGS=-w >$R/clcts-main-cmake.log 2>&1 || { tail -20 $R/clcts-main-cmake.log; exit 1; }
nice -n15 ninja -C $R/clcts-main-build -j${JOBS:-6} > $R/clcts-main-ninja.log 2>&1 || { grep -E "FAILED|error" $R/clcts-main-ninja.log | head -20; exit 1; }
cd $R/clcts-main-build && find test_conformance -type f \( -perm -u+x -o -name '*.cl' -o -name '*.spv*' -o -name '*.csv' -o -name '*.txt' \) ! -path '*CMakeFiles*' | tar -cf - -T - | zstd -q -T4 -o $R/opencl-cts-$REV.tar.zst -f
cp $S/.gitlab-ci/opencl_conformance_tests_mesa.csv $R/
ls -la $R/opencl-cts-$REV.tar.zst
IN
