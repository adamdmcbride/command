#!/bin/bash
# M5 guest: runs a command against this lane's rusticl build under Codex's V3D no-device DRM shim
# (no GPU: proves enumeration/compile/recording only, never values). Private deps sysroot overlay.
#   shim.sh cmd args...    env: B (build dir), EXTRA_ENV, TMO (default 120)
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-opencl; B=$R/${B:-build}; D=$W/claude-standards/cldeps
export R B W D TMO=${TMO:-120} CMD="$*"
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cocl-XXXX); mount -t tmpfs -o size=256m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$D/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
mkdir -p $sh/icd; echo $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 > $sh/icd/rusticl.icd
shim=$(ls $W/gl27-1216.6Rx9HcBx/work/libv3d_noop_drm_shim.so)
export OCL_ICD_VENDORS=$sh/icd HOME=$sh XDG_CACHE_HOME=$sh/cache LD_LIBRARY_PATH=/usr/lib/llvm-19/lib MESA_SHADER_CACHE_DISABLE=true ${EXTRA_ENV:-}
cd ${CWD:-$R}
timeout $TMO env LD_PRELOAD=$shim $CMD 2>&1
IN
