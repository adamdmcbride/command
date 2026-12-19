#!/bin/bash
set -euo pipefail
lab="$HOME/command-build"
lane="$lab/pi_driver/codex-v3dv"
gl="$lab/mesa-main2"
lib="$gl/lib/libgallium-27.0.0-devel.so"
test "$(sha256sum "$lib" | cut -d' ' -f1)" = 9059af0dbdc40c42b71d715b96da9a976ebbce7818e7d56fc9bdb844f7e5e2e8
(
    flock -x 9
    export LD_LIBRARY_PATH="$gl/lib" LIBGL_DRIVERS_PATH="$gl/lib/dri" GBM_BACKENDS_PATH="$gl/lib/gbm"
    export __EGL_VENDOR_LIBRARY_FILENAMES="$gl/share/glvnd/egl_vendor.d/50_mesa.json"
    export EGL_PLATFORM=surfaceless GALLIUM_DRIVER=v3d MESA_SHADER_CACHE_DIR="$lane/gl-cache" XDG_RUNTIME_DIR="/run/user/$(id -u)"
    sha256sum "$lib"
    timeout 30 python3 "$lab/pi_driver/kit/one_draw.py" --fetch --version 27.0
) 9>/tmp/pi1.lock
