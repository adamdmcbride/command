#!/bin/bash
# CPU-only compile runs: the noop drm-shim fakes a Haswell GT3 (8086:0a2e); the real GPU is not opened.
# usage: shimrun.sh VDIR LOG cmd...
cd ~/claude-intel-vk; . bin/env.sh
V=$1; L=$2; shift 2
export VK_DRIVER_FILES=$PWD/$V/icd.json LD_PRELOAD=$PWD/shim/libintel_noop_drm_shim.so INTEL_STUB_GPU_DEVICE_ID=0x0a2e
timeout 600 nice -n 15 "$@" > $L 2>&1; echo "SHIMRUN rc=$?" >> $L
