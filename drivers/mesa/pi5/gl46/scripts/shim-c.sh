#!/bin/bash
# shim-c.sh RUN FILE.c ARGS...: build FILE.c against a kit and run it under the no-device shim; stderr to $R/shim-c.err
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run} src=$2; shift 2
kit=$R/$run/kit
h=$(mktemp -d "/tmp/shimc.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
gcc -O1 -Wall -I"$R/mesa-main/include" "$src" -L"$kit" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -lm -o "$h/t" || exit 1
env HOME=$h XDG_CACHE_HOME=$h/cache __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
  LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
  MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 V3D_DEBUG=${V3DDBG:-} \
  timeout 300 "$h/t" "$@" 2> "$R/shim-c.err"; echo "SHIMC rc=$?"
