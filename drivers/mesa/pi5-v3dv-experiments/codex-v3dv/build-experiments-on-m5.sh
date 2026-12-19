#!/bin/bash
set -euo pipefail
lab="$HOME/Developer/command-build"
kit="$lab/pi-driver"
cd "$kit/codex-v3dv"
export PATH="$kit/bison/bin:$kit/venv12/bin:$kit/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin"
"$lab/build-lock.sh" take codexv3dv-build
trap '"$lab/build-lock.sh" release codexv3dv-build' EXIT
"$lab/gpu-turn.sh" quiet codexv3dv-build
for name in 46894 recorded-handles descriptor-stages signal-once; do
    if git -C src apply --reverse --check "$PWD/$name.patch" 2>/dev/null; then
        git -C src apply --reverse "$PWD/$name.patch"
    fi
done
git -C src diff --exit-code
for name in recorded-handles descriptor-stages signal-once; do
    git -C src apply "$PWD/$name.patch"
    nice -n 12 ninja -j8 -C build src/broadcom/vulkan/libvulkan_broadcom.so
    cp build/src/broadcom/vulkan/libvulkan_broadcom.so "$name.so"
    shasum -a 256 "$name.so" > "$name.sha256"
    git -C src apply --reverse "$PWD/$name.patch"
done
echo DRIVER_EXPERIMENTS_BUILD_PASS
