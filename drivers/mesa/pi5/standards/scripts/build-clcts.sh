#!/bin/bash
# M5 guest: builds Khronos OpenCL-CTS (the revision Mesa CI pins in .gitlab-ci/container/build-opencl-cts.sh)
# for aarch64 against the OpenCL headers in the Mesa tree and the ICD loader from the private sysroot.
# GL/GLES/Vulkan interop tests are off. Output: $R/opencl-cts/test_conformance (+ tarball for the Pi).
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-standards; S=$R/src/mesa-main
REV=43111c0c7c7ffcdbacc5775a6baff8016bada9e2
export R S W REV
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cstd-XXXX); mount -t tmpfs -o size=64m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$R/cldeps/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
export HOME=$R/home
C=$R/OpenCL-CTS
if [ ! -d $C/.git ]; then git init -q $C; git -C $C remote add origin https://github.com/KhronosGroup/OpenCL-CTS.git; fi
if [ "$(git -C $C rev-parse HEAD 2>/dev/null)" != "$REV" ]; then git -C $C fetch -q --depth 1 origin $REV; git -C $C checkout -q FETCH_HEAD; fi
git -C $C rev-parse HEAD
cmake -S $C -B $R/clcts-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCL_INCLUDE_DIR=$S/include \
  -DCL_LIB_DIR=/usr/lib/aarch64-linux-gnu -DOPENCL_LIBRARIES=OpenCL -DGL_IS_SUPPORTED=OFF -DGLES_IS_SUPPORTED=OFF \
  -DVULKAN_IS_SUPPORTED=OFF -DSPIRV_INCLUDE_DIR=/usr -DSPIRV_TOOLS_DIR=/usr/bin -DCMAKE_C_FLAGS=-w -DCMAKE_CXX_FLAGS=-w >$R/clcts-cmake.log 2>&1 || { tail -20 $R/clcts-cmake.log; exit 1; }
nice -n15 ninja -C $R/clcts-build -j${JOBS:-6} > $R/clcts-ninja.log 2>&1 || { grep -E "FAILED|error" $R/clcts-ninja.log | head -20; exit 1; }
cd $R/clcts-build && find test_conformance -type f \( -perm -u+x -o -name '*.cl' -o -name '*.spv*' -o -name '*.csv' -o -name '*.txt' \) ! -path '*CMakeFiles*' | tar -cf - -T - | zstd -q -T4 -o $R/opencl-cts-$REV.tar.zst -f
cp $S/.gitlab-ci/opencl_conformance_tests_mesa.csv $R/
ls -la $R/opencl-cts-$REV.tar.zst
IN
