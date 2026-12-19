#!/bin/bash
# Build the Vulkan-1.4 V3DV driver (Vulkan only) from a patched Valve Mesa tree.
# usage: build.sh <src> <build> <destdir> <jobs>   (run on the arm64 Debian 13 builder)
set -euo pipefail
src=$(realpath "$1"); build=$(realpath -m "$2"); stage=$(realpath -m "$3"); jobs=$4
export MESA_GIT_SHA1_OVERRIDE=4e819fcaa252b5de6d726d714fe49602a6001f6a-vk14
[[ -d $build ]] || meson setup "$build" "$src" --buildtype=release --prefix=/opt/command-os/mesa-vk14 --libdir=lib \
    -Db_ndebug=true -Dgallium-drivers= -Dvulkan-drivers=broadcom -Dplatforms=x11,wayland \
    -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled -Dopengl=false -Dglx=disabled \
    -Dglvnd=disabled -Dllvm=disabled -Dvideo-codecs= -Dtools= -Dbuild-tests=false
ninja -C "$build" -j "$jobs"
rm -rf "$stage"; DESTDIR="$stage" ninja -C "$build" install
