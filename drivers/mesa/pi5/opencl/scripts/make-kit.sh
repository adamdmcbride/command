#!/bin/bash
# M5 guest: packs a private OpenCL kit for the Pi from work/claude-opencl/$B: libRusticlOpenCL.so.1 plus
# each shared library it needs that the Pi lacks (claude-standards/pi-sonames.txt = Pi `ldconfig -p`).
# Output work/claude-opencl/kits/$KIT.tar.zst
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-opencl; B=$R/${B:-build}; K=${KIT:-kit}; D=$W/claude-standards/cldeps
export R B W K D
mkdir -p $R/kits
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
sh=$(mktemp -d /tmp/cocl-XXXX); mount -t tmpfs -o size=700m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$D/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
k=$sh/$K; mkdir $k
cp $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 $k/libRusticlOpenCL.so.1
libs=$k/libRusticlOpenCL.so.1
# EGLKIT=1: also the lane's EGL/GL stack for GL interop tests, used through the kit's EGL vendor file
if [ "${EGLKIT:-0}" = 1 ]; then
  cp $B/src/egl/libEGL_mesa.so.0.0.0 $k/libEGL_mesa.so.0
  cp $B/src/gallium/targets/dri/libgallium-*.so $k/
  cp $B/src/gbm/libgbm.so.1.0.0 $k/libgbm.so.1
  echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > $k/50_mesa.json
  libs="$libs $k/libEGL_mesa.so.0 $k/libgbm.so.1 $(ls $k/libgallium-*.so)"
fi
export LD_LIBRARY_PATH=$k:/usr/lib/llvm-19/lib:/usr/lib/aarch64-linux-gnu
for l in $libs; do ldd $l; done | sort -u | awk '/=>/{print $1, $3}' | while read -r so path; do
  grep -qxF "$so" $W/claude-standards/pi-sonames.txt && continue
  [ -e "$k/$so" ] && continue
  cp -L "$path" "$k/$so"
done
(cd $k; sha256sum * > SHA256SUMS)
tar -C $sh -cf - $K | zstd -q -T4 -f -o $R/kits/$K.tar.zst
echo "KIT $K $(sha256sum < $k/libRusticlOpenCL.so.1 | cut -c1-16) $(du -h $R/kits/$K.tar.zst | cut -f1)"
IN
