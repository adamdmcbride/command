#!/bin/bash
# In the r27 VM: copy r28 src/out into /build/claude-hw, apply the hw-lane v3d patches, rebuild.
set -euo pipefail
W=/build/claude-hw; P=/mnt/r27/claude-hw
rm -rf $W; mkdir -p $W
cp -a /build/src/r28 $W/src; cp -a /build/out-r28 $W/out
cd $W/src
for p in $P/0002-v3d-csd-hw-progress-r28.patch $P/0003-v3d-userptr-r28.patch; do patch -p1 --no-backup-if-mismatch < $p; done
export KBUILD_BUILD_USER=command KBUILD_BUILD_HOST=pi5-arm64
args=(-C $W/src O=$W/out ARCH=arm64 LLVM=-19 KCFLAGS=-mtune=cortex-a76)
cmp $W/out/.config /mnt/r27/r28.config
make -s "${args[@]}" W=1 drivers/gpu/drm/v3d/ 2>&1 | tee $W/v3d-w1.log
echo "V3D_W1_WARNINGS $(grep -c 'warning:' $W/v3d-w1.log || true)"
start=$(date +%s)
nice -n 10 make "${args[@]}" -j9 Image.gz dtbs modules > $W/full.log 2>&1 || { tail -30 $W/full.log; echo KBUILD_FAIL; exit 1; }
echo "WARN_FULL $(grep -c 'warning:' $W/full.log || true)"
cat $W/out/include/config/kernel.release
ls -l $W/out/arch/arm64/boot/Image.gz
nm $W/out/vmlinux | grep -c "v3d_userptr_ioctl\|v3d_csd_watch_sample" || true
echo "KBUILD_PASS $(( $(date +%s)-start ))s"
