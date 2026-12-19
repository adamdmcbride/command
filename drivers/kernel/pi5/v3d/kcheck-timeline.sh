#!/bin/bash
# Guest: W=1 compile check of the v3d syncobj-timeline patch on r26 (rc6 292ac9b693fa +
# command-r26.patch + r26.config), (a) on top of the perf lane's 0001-0010, (b) alone.
# GCC in the Lima guest (no clang-19 here): a compile check, not the r26 toolchain.
set -euo pipefail
P=/mnt/command-os/work/claude-perf/kernel; K=/mnt/command-os/work/claude-vkvideo/kernel; T=/tmp/claude-vkvideo-kcheck
rm -rf "$T"; mkdir -p "$T"; cd "$T"
tar xf "$P/rc6.tar"
git apply -p1 "$K/command-r26.patch"
mkdir out; cp "$K/r26.config" out/.config
m(){ make -s ARCH=arm64 O=out -j6 "$@"; }
m olddefconfig; grep -E "^CONFIG_DRM_V3D=" out/.config; m prepare
w(){ make ARCH=arm64 O=out -j6 W=1 V=1 drivers/gpu/drm/v3d/ > "$1" 2>&1; echo "cc_runs=$(grep -c -- "-c -o drivers/gpu/drm/v3d/" "$1") warnings=$(grep -c "warning:" "$1")"; grep -E "warning|error" "$1" || true; grep -q " error" "$1" && return 1 || return 0; }
echo "== base"; w base.log
git init -q . 2>/dev/null || true; git add -A drivers/gpu/drm/v3d include/uapi/drm/v3d_drm.h; git -c user.name=k -c user.email=k@k commit -qm r26
echo "== standalone timeline patch on r26"; git apply -p1 "$K/mine-standalone.diff"; w standalone.log
git checkout -q -- drivers/gpu/drm/v3d include/uapi/drm/v3d_drm.h
for p in "$K"/00*.patch; do git apply -p1 "$p"; done; echo "== perf 0001-0010"; w series.log
echo "== timeline patch on top of 0001-0010"; git apply -p1 "$K/mine-on-series.diff"; w top.log
nm out/drivers/gpu/drm/v3d/v3d_submit.o | grep -E "drm_syncobj_add_point|dma_fence_chain" || true
mkdir -p "$K/logs"; cp *.log "$K/logs/"
echo KCHECK_OK
cd /; rm -rf "$T"
