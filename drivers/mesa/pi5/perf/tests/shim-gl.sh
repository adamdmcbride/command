#!/bin/bash
# M5 guest (inside in-sdk.sh): run a GL/EGL program on a kit's libgallium under the no-device shim.
#   shim-gl.sh KITDIR CMD [ARGS...]      (set V3D_DEBUG etc. in the environment)
set -u
orig=/mnt/command-os/work/gl27-1216.6Rx9HcBx; kit=$(cd "$1" && pwd); shift
h=$(mktemp -d /tmp/shimgl.XXXXXX); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
env HOME=$h XDG_CACHE_HOME=$h MESA_SHADER_CACHE_DISABLE=true EGL_PLATFORM=surfaceless __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
  LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$orig/deps/usr/lib/aarch64-linux-gnu timeout -k 5 1800 "$@"
