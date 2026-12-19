#!/bin/bash
# R-0687 bundle copy of the standards lane's build-cl.sh (R=claude-perf/bundle; LLVM/Rust sysroot read from the
# standards lane's cldeps, unchanged). Runs in the M5 Lima guest. Builds rusticl (OpenCL) for the Gallium v3d driver from the patched
# Mesa tree in $S, in its own build dir, with the private LLVM/Rust sysroot from fetch-cl-deps.sh
# overlaid on /usr inside a private mount namespace. GL/Vulkan builds are not touched.
#   B=build dir name (default build-cl)   STEP=setup|build|all
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-perf/bundle; CLD=$W/claude-standards/cldeps; S=${S:?}; B=${B:?}
export R S B W CLD STEP=${STEP:-all} JOBS=${JOBS:-6}
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
mkdir -p /tmp/cstd-shadow-$$ && mount -t tmpfs -o size=64m tmpfs /tmp/cstd-shadow-$$
sh=/tmp/cstd-shadow-$$; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$CLD/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
export PATH=/usr/lib/llvm-19/bin:/usr/bin:/bin LIBCLANG_PATH=/usr/lib/llvm-19/lib HOME=$R/home CCACHE_DISABLE=1 TMPDIR=${TMPDIR:-$R/tmp} XDG_CACHE_HOME=${XDG_CACHE_HOME:-$R/cache} CARGO_HOME=$R/home/.cargo
mkdir -p $HOME $TMPDIR $XDG_CACHE_HOME
rustc --version; bindgen --version; llvm-config --version
cd $S
if [ "$STEP" != build ] && [ ! -e $B/build.ninja ]; then
  meson setup $B -Dbuildtype=release -Db_ndebug=true -Dbuild-tests=false -Dgallium-drivers=v3d -Dvulkan-drivers= \
    -Dgallium-rusticl=true -Dgallium-rusticl-enable-drivers=v3d -Dllvm=enabled -Dshared-llvm=enabled -Dstatic-libclc=all -Dmesa-clc=auto -Dmesa-clc-bundle-headers=enabled \
    -Dplatforms= -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true \
    -Dperfetto=false -Dvideo-codecs= -Dgallium-va=disabled -Dtools= -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dlmsensors=disabled -Dzstd=enabled -Dprefix=/opt/command-os/rusticl -Dlibdir=lib 2>&1 | tail -40
fi
if [ "$STEP" = reconf ]; then meson configure $B -Dopengl=true -Dgles2=enabled -Dgallium-rusticl-enable-drivers=v3d -Dmesa-clc-bundle-headers=enabled 2>&1 | tail -3; fi
if [ "$STEP" != setup ]; then
  nice -n15 ninja -C $B -j$JOBS src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 > $B/ninja.log 2>&1; rc=$?
  { grep -E 'FAILED|error:|warning: unused' $B/ninja.log | head -40 || :; }; echo "NINJA rc=$rc"; [ $rc = 0 ] || tail -30 $B/ninja.log
  ls -la $B/src/gallium/targets/rusticl/libRusticlOpenCL.so* && sha256sum $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0
fi
IN
