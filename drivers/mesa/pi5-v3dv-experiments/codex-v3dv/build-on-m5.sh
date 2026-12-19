#!/bin/bash
# Compile two user-local aarch64 drivers using Claude's Pi cross toolchain.
set -euo pipefail
kit="$HOME/Developer/command-build/pi-driver"
lane="$kit/codex-v3dv"
lab="$HOME/Developer/command-build"
export PATH="$kit/bison/bin:$kit/venv12/bin:$kit/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin"
baseline=b6c80a4c5fa06e0d2a5948c89899abecbc136e48
cd "$lane"
"$lab/build-lock.sh" take codexv3dv-build
trap '"$lab/build-lock.sh" release codexv3dv-build' EXIT
"$lab/gpu-turn.sh" quiet codexv3dv-build
if [[ ! -d src ]]; then
    git clone --quiet --shared --no-checkout "$kit/mesa" src
    git -C src checkout --quiet --detach "$baseline"
fi
for fix in 027a31ca1897149e4a999e5fd5f2dc0b61bfc1b7 becd7d175819317c499b75eaa742529b4fb7a092 8730de6555de059360256d824f28e15d6ca1713b; do
    git -C src merge-base --is-ancestor "$fix" "$baseline"
done
for variant in baseline multidraw; do
    if [[ -f "$variant.sha256" ]]; then shasum -a 256 -c "$variant.sha256"; continue; fi
    if [[ "$variant" == baseline ]]; then
        git -C src diff --exit-code
    elif git -C src apply --check "$lane/46894.patch"; then
        git -C src apply "$lane/46894.patch"
    else
        git -C src apply --reverse --check "$lane/46894.patch"
    fi
    if [[ ! -f build/build.ninja ]]; then
        meson setup build src --cross-file "$kit/cross.ini" --buildtype=release -Db_ndebug=true \
          -Dgallium-drivers= -Dvulkan-drivers=broadcom -Dplatforms=x11 -Dglx=disabled -Degl=disabled \
          -Dgles1=disabled -Dgles2=disabled -Dopengl=false -Dllvm=disabled -Dvideo-codecs= -Dbuild-tests=false
    fi
    nice -n 12 ninja -j8 -C build src/broadcom/vulkan/libvulkan_broadcom.so
    cp build/src/broadcom/vulkan/libvulkan_broadcom.so "$variant.so"
    xcrun llvm-objdump -h "$variant.so" | grep 'build-id'
    shasum -a 256 "$variant.so" > "$variant.sha256"
done
echo DRIVER_BUILD_PASS
