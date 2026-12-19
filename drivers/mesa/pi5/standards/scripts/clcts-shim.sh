#!/bin/bash
# M5 guest: runs one OpenCL-CTS binary under Codex's V3D no-device DRM shim against a rusticl build,
# to reproduce compile-time failures (results of kernels are meaningless without a GPU).
#   B=build-cl2 T=subgroups/test_subgroups ARGS="subgroup_functions_core" EXTRA_ENV="V3D_DEBUG=nir" clcts-shim.sh
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-standards; B=$R/${B:-build-cl2}
export R B W T ARGS="${ARGS:-}" EXTRA_ENV="${EXTRA_ENV:-}"
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cstd-XXXX); mount -t tmpfs -o size=64m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$R/cldeps/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
mkdir -p $sh/icd; echo $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 > $sh/icd/rusticl.icd
shim=$(ls $W/gl27-1216.6Rx9HcBx/work/libv3d_noop_drm_shim.so)
cd $R/clcts-build/test_conformance/$(dirname $T)
export OCL_ICD_VENDORS=$sh/icd HOME=$sh LD_LIBRARY_PATH=/usr/lib/llvm-19/lib $EXTRA_ENV
timeout ${SECS:-300} env LD_PRELOAD=$shim ./$(basename $T) $ARGS > $R/${OUT:-clcts-shim.out} 2>&1 || echo "test rc=$?"
IN
