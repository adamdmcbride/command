#!/bin/bash
# M5 guest: builds rusticl (+ the v3d Gallium driver it links) from the OpenCL lane's tree
# work/claude-opencl/src/mesa-cl (branch cl-lane) in work/claude-opencl/$B, with the private
# LLVM 19/Rust sysroot (claude-standards/cldeps, read-only) overlaid on /usr in a private mount
# namespace. Nothing outside work/claude-opencl changes.   STEP=setup|build|all  B=build dir name
# MESON_EXTRA=extra setup options (e.g. -Degl=enabled -Dgbm=enabled), TARGETS=ninja targets
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-opencl; S=${S:-$R/src/mesa-cl}; B=$R/${B:-build}
D=$W/claude-standards/cldeps
export MESON_EXTRA="${MESON_EXTRA:-}" NDEBUG=${NDEBUG:-true} R S B W D STEP=${STEP:-all} JOBS=${JOBS:-6} TARGETS="${TARGETS:-src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0}"
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cocl-XXXX); mount -t tmpfs -o size=64m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$D/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
export PATH=/usr/lib/llvm-19/bin:/usr/bin:/bin LIBCLANG_PATH=/usr/lib/llvm-19/lib HOME=$R/home CCACHE_DISABLE=1
mkdir -p $HOME
cd $S
if [ "$STEP" != build ] && [ ! -e $B/build.ninja ]; then
  meson setup $B -Dbuildtype=release -Db_ndebug=${NDEBUG:-true} -Dbuild-tests=false -Dgallium-drivers=v3d -Dvulkan-drivers= \
    -Dgallium-rusticl=true -Dgallium-rusticl-enable-drivers=v3d -Dllvm=enabled -Dshared-llvm=enabled -Dstatic-libclc=all -Dmesa-clc=auto -Dmesa-clc-bundle-headers=enabled \
    -Dplatforms= -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true \
    -Dperfetto=false -Dvideo-codecs= -Dgallium-va=disabled -Dtools= -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dlmsensors=disabled -Dzstd=enabled -Dprefix=/opt/command-os/rusticl -Dlibdir=lib $MESON_EXTRA 2>&1 | tail -15
fi
if [ "$STEP" != setup ]; then
  rc=0; nice -n15 ninja -C $B -j$JOBS $TARGETS > $B/ninja.log 2>&1 || rc=$?
  { grep -E 'FAILED|error(\[E[0-9]+\])?:' $B/ninja.log | head -30 || :; }; echo "NINJA rc=$rc"
  [ $rc = 0 ] || { grep -A12 -E 'error(\[E[0-9]+\])?:' $B/ninja.log | head -80; exit 1; }
  sha256sum $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0
fi
IN
