#!/bin/bash
# M5 guest: cross-build rusticl (OpenCL) on Gallium crocus for x86_64 Haswell, from this lane's
# Mesa copy, with Codex's capsule toolchain (LLVM/Clang 19.1.7 amd64 sysroot, rustc 1.85.1 +
# x86_64 std, bindgen) relocated to work/claude-intel-gl/capsule.   B=cl64 STEP=setup|build|all
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; M=$W/mesa; C=$W/capsule; B=$W/${B:-cl64}; STEP=${STEP:-all}; JOBS=${JOBS:-6}
H=/var/tmp/intel74/mbp/hardware/hasvk
export PATH=$C/native/usr/bin:$H/host/usr/bin:$H/hsw27/tool27/src/compiler/clc:$H/hsw27/tool27/src/compiler/spirv:/usr/bin:/bin
export LD_LIBRARY_PATH=$C/native/usr/lib/aarch64-linux-gnu:$C/native/usr/lib:/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu
# bindgen runs on the arm64 builder: Debian arm64 libclang 19 from the hasvk clchost tree (read only)
CH=$H/clchost/usr/lib/llvm-19/lib; export LIBCLANG_PATH=$CH
export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:$CH:$H/clchost/usr/lib/aarch64-linux-gnu
# parse as the x86_64 target against the amd64 sysroot so struct layouts match the Mac
export BINDGEN_EXTRA_CLANG_ARGS="--target=x86_64-linux-gnu --sysroot=$C/sys64 -isystem $C/sys64/usr/lib/llvm-19/lib/clang/19/include"
export PYTHONPATH=$H/host/usr/lib/python3/dist-packages HOME=$W/home CARGO_HOME=$W/home/.cargo
mkdir -p $HOME
X=$W/cross-cl64.ini
sed -e "s#/dev/shm/iris66.DsC2I7ut#$C#g" $C/cross64.ini > $X
sed -i -e "s#^c_args=\['#c_args=['-march=haswell','-mtune=haswell','#" -e "s#^cpp_args=\['#cpp_args=['-march=haswell','-mtune=haswell','#" $X
# rust crates the build needs offline: take Codex's verified packagecache
mkdir -p $M/subprojects/packagecache; cp -n $C/mesa/subprojects/packagecache/* $M/subprojects/packagecache/ 2>/dev/null || :
rustc --version; bindgen --version 2>&1 | head -1
if [ "$STEP" != build ] && [ ! -e $B/build.ninja ]; then
  meson setup $B $M --cross-file $X --buildtype=${BUILDTYPE:-release} -Doptimization=2 -Db_ndebug=${NDEBUG:-true} --wrap-mode=nodownload \
    -Dplatforms= -Dgallium-drivers=crocus -Dvulkan-drivers=[] -Dopengl=false -Dgles1=disabled -Dgles2=disabled \
    -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=enabled -Dshared-llvm=enabled -Dgallium-rusticl=true \
    -Dgallium-rusticl-enable-drivers=crocus -Dmesa-clc=system -Dmesa-clc-bundle-headers=enabled -Dstatic-libclc=all \
    -Dintel-rt=disabled -Dbuild-tests=false -Dvideo-codecs=[] -Dgallium-va=disabled -Dtools=[] -Dvalgrind=disabled \
    -Dlibunwind=disabled -Dlmsensors=disabled -Dperfetto=false -Dcpp_std=c++17 -Dlibdir=lib \
    -Dprefix=/opt/command-os/intel-gl > $B.setup.log 2>&1 || { tail -40 $B.setup.log; exit 1; }
  grep -E "rusticl|LLVM|libclc|clang" $B.setup.log | head
fi
if [ "$STEP" != setup ]; then
  rc=0; nice -n15 ninja -C $B -j$JOBS -k ${KEEP:-1} ${TARGETS:-src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0} > $B.ninja.log 2>&1 || rc=$?
  echo "NINJA rc=$rc"; [ $rc = 0 ] || { grep -E 'FAILED|error' $B.ninja.log | head -30; exit 1; }
  [ -n "${TARGETS:-}" ] && exit 0
  L=$B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0; ls -la $L; sha256sum $L
fi
