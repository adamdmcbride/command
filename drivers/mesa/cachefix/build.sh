#!/bin/bash
# Build the default V3DV driver (Valve Mesa 4e819fca) + cache-blob validation fix only. Vulkan only.
# usage: build.sh <src (4e819fca tree with patches/*.patch applied)> <build> <destdir> <jobs>   (arm64 Debian 13 builder)
# Install side by side at /opt/command-os/mesa27-cachefix; never touches mesa27.
set -euo pipefail
src=$(realpath "$1"); build=$(realpath -m "$2"); stage=$(realpath -m "$3"); jobs=$4
export MESA_GIT_SHA1_OVERRIDE=4e819fcaa252b5de6d726d714fe49602a6001f6a-cachefix
[[ -d $build ]] || meson setup "$build" "$src" --buildtype=release --prefix=/opt/command-os/mesa27-cachefix --libdir=lib \
    -Db_ndebug=true -Dgallium-drivers= -Dvulkan-drivers=broadcom -Dplatforms=x11,wayland \
    -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled -Dopengl=false -Dglx=disabled \
    -Dglvnd=disabled -Dllvm=disabled -Dvideo-codecs= -Dtools= -Dbuild-tests=false
ninja -C "$build" -j "$jobs"
rm -rf "$stage"; DESTDIR="$stage" ninja -C "$build" install
