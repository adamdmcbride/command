#!/bin/bash
# Run on a disposable Debian 13 AArch64 builder with the build-native.sh dependency set.
set -euo pipefail
[[ $# -eq 4 ]] || { echo "usage: $0 source build-directory staging-directory jobs" >&2; exit 2; }
src=$(realpath "$1"); build=$(realpath -m "$2"); stage=$(realpath -m "$3"); jobs=$4
[[ $(uname -m) == aarch64 && $(cat "$src/VERSION") == 27.0.0-devel ]]
here=$(cd "$(dirname "$0")" && pwd)
patch="$here/patches/0001-select-native-drm-driver.patch"
if git -C "$src" apply --check "$patch" 2>/dev/null; then
    git -C "$src" apply "$patch"
else
    git -C "$src" apply --reverse --check "$patch"
fi
export MESA_GIT_SHA1_OVERRIDE=4e819fcaa252b5de6d726d714fe49602a6001f6a
meson setup "$build" "$src" --buildtype=release --prefix=/opt/command-os/mesa27 --libdir=lib \
    -Db_ndebug=true -Dgallium-drivers=v3d,vc4 -Dvulkan-drivers=broadcom -Dplatforms=x11,wayland \
    -Degl=enabled -Dgbm=enabled -Dgles1=disabled -Dgles2=enabled -Dglx=dri -Dglvnd=enabled \
    -Dllvm=disabled -Dvideo-codecs= -Dtools= -Dbuild-tests=false
ninja -C "$build" -j "$jobs"
DESTDIR="$stage" ninja -C "$build" install
