#!/bin/bash
# R-0687 bundle copy of the standards lane's make-cl-kit.sh (R=claude-perf/bundle). M5 guest: packs the private OpenCL kit for the Pi: libRusticlOpenCL plus every shared library it
# needs that the Pi (pi-sonames.txt, from `ldconfig -p` on the Pi) does not have. Output: $R/kit-cl.tar.zst
set -euo pipefail
W=/mnt/command-os/work; R=$W/claude-perf/bundle; CLD=$W/claude-standards/cldeps; B=${B:?}; K=${KIT:-kit-cl}; OUTK=${OUTK:?}
export R B W K CLD OUTK
unshare -Urm --propagation private bash -se <<'IN'
set -euo pipefail
mkdir -p ${TMPDIR:-/tmp}; sh=$(mktemp -d ${TMPDIR:-/tmp}/cstd-XXXX); mount -t tmpfs -o size=600m tmpfs $sh; mkdir $sh/{up,work,usr}
mount -t overlay overlay -o "lowerdir=$CLD/root/usr:$W/gl27-1216.6Rx9HcBx/sdk/usr:/usr,upperdir=$sh/up,workdir=$sh/work" $sh/usr
mount --bind $sh/usr /usr
k=$sh/$K; mkdir $k
cp $B/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 $k/libRusticlOpenCL.so.1
export LD_LIBRARY_PATH=/usr/lib/llvm-19/lib:/usr/lib/aarch64-linux-gnu
ldd $k/libRusticlOpenCL.so.1 | awk '/=>/{print $1, $3}' | while read -r so path; do
  grep -qxF "$so" $W/claude-standards/pi-sonames.txt && continue
  cp -L "$path" "$k/$so"; echo "bundled $so"
done
(cd $k; sha256sum * > SHA256SUMS)
tar -C $sh -cf - $K | zstd -q -T4 -f -o $OUTK
ls -la $OUTK; cat $k/SHA256SUMS
IN
