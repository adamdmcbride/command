#!/bin/bash
# M5 guest: cross-build Khronos OpenCL-CTS (Apache-2.0, src/OpenCL-CTS; SPIRV-Headers MIT-style Khronos licence) for x86_64 against
# OpenCL-Headers and the Mac's own ocl-icd libOpenCL.so.1 (link stub in linklibs/).
# Output: work/claude-intel-gl/cts-bin (test_* binaries + test_conformance/*.csv lists).
set -euo pipefail
export PATH=/mnt/command-os/work/claude-intel-gl/spirv-tools/bin:$PATH
W=/mnt/command-os/work/claude-intel-gl; S=$W/src; B=$W/cts64; O=$W/cts-bin; JOBS=${JOBS:-6}
SYS=/var/tmp/intel74/mbp/hardware/hasvk/m27/glsys64
T=$W/cts-toolchain.cmake
cat > $T <<TC
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER x86_64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
TC
[ "${FRESH:-0}" = 1 ] && rm -rf $B; [ -e $B/build.ninja ] || cmake -G Ninja -S $S/OpenCL-CTS -B $B -DCMAKE_TOOLCHAIN_FILE=$T \
  -DCMAKE_BUILD_TYPE=Release -DCL_INCLUDE_DIR=$S/OpenCL-Headers -DCL_LIB_DIR=$W/linklibs -DSPIRV_INCLUDE_DIR=$S/SPIRV-Headers \
  -DOPENCL_LIBRARIES=OpenCL -DD3D10_IS_SUPPORTED=OFF -DD3D11_IS_SUPPORTED=OFF \
  -DGL_IS_SUPPORTED=OFF -DVULKAN_IS_SUPPORTED=OFF -DUSE_CL_EXPERIMENTAL=OFF \
  -DCMAKE_CXX_FLAGS="-march=haswell -mtune=haswell -Wno-error" -DCMAKE_C_FLAGS="-march=haswell -Wno-error" \
  > $B.setup.log 2>&1 || { tail -40 $B.setup.log; exit 1; }
rc=0; ninja -C $B -j$JOBS -k 0 > $B.build.log 2>&1 || rc=$?; echo "NINJA rc=$rc"
grep -c "FAILED:" $B.build.log || :
rm -rf $O; mkdir -p $O
find $B -type f -name 'test_*' -perm -u+x -exec cp {} $O/ \;
cp $S/OpenCL-CTS/test_conformance/*.csv $O/ 2>/dev/null || :
cp $S/OpenCL-CTS/test_conformance/run_conformance.py $O/ 2>/dev/null || :
for d in includeTestDirectory secondIncludeTestDirectory; do rm -rf $O/$d; cp -r $B/test_conformance/compiler/$d $O/; done
for t in spirv_new compiler; do rm -rf $O/spirv_bin_$t; cp -r $B/test_conformance/$t/spirv_bin $O/spirv_bin_$t; done
ls $O | wc -l; du -sh $O
