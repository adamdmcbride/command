#!/bin/bash
# Compile-check the perf lane's v3d backport series on r26 (rc6 292ac9b693fa + command-r26.patch, r26.config).
# Runs in the M5 Lima guest, in /tmp (tmpfs, case-sensitive). GCC (the guest has no clang-19): a compile check,
# not the r26 toolchain. Each patch is applied and drivers/gpu/drm/v3d/ rebuilt with W=1, so every step builds.
set -euo pipefail
K=/mnt/command-os/work/claude-perf/kernel; T=/tmp/claude-perf-kcheck
rm -rf "$T"; mkdir -p "$T"; cd "$T"
tar xf "$K/rc6.tar"
git apply -p1 "$K/inputs/command-r26.patch"
mkdir out; cp "$K/inputs/r26.config" out/.config
m(){ make -s ARCH=arm64 O=out -j6 "$@"; }
m olddefconfig
grep -E "^CONFIG_DRM_V3D=" out/.config
m prepare
w(){ make ARCH=arm64 O=out -j6 W=1 V=1 drivers/gpu/drm/v3d/ > "$1" 2>&1 || { grep -E "\.[ch]:[0-9]+:[0-9]+: " "$1"; return 1; }; echo "cc_runs=$(grep -c -- "-c -o drivers/gpu/drm/v3d/" "$1") warnings=$(grep -c "warning:" "$1")"; cat "$1" | grep -E "warning|error" || true; grep -q " error" "$1" && return 1 || return 0; }
echo "== base"; w base.log
for p in "$K"/series/*.patch; do n=$(basename "$p"); git apply -p1 "$p"; echo "== $n"; w "${n%.patch}.log"; done
ls -l out/drivers/gpu/drm/v3d/built-in.a; md5sum out/drivers/gpu/drm/v3d/*.o | md5sum
nm out/drivers/gpu/drm/v3d/v3d_drv.o | grep -E "set_priority|tfu_ccol" || true; strings out/drivers/gpu/drm/v3d/v3d_sched.o | grep -c CCOL || true
mkdir -p "$K/kcheck-logs"; cp *.log "$K/kcheck-logs/"; ls out/drivers/gpu/drm/v3d/*.o | wc -l
echo KCHECK_OK
cd /; rm -rf "$T"
