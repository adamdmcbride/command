#!/bin/bash
# Rebuild tests/probe.c against a kit and run some probe tests under the M5 no-device
# shim (GL 4.5 override, as checks.sh G1 does), without rebuilding Mesa.
#   shim-probe.sh RUN TEST...     (Lima guest; runs under in-sdk.sh). Prints the CHECK lines.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run}; shift
kit=$R/$run/kit
h=$(mktemp -d "/tmp/shimprobe.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
gcc -O1 -Wall -Werror -I"$R/mesa-main/include" "$R/probe.c" -L"$kit" -L"$dl" -Wl,-rpath-link,"$dl" \
  -lGL -lEGL -lm -o "$h/probe" || { echo "SHIMPROBE FAIL: probe does not build"; exit 1; }
env HOME=$h XDG_CACHE_HOME=$h/cache __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
  LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
  PROBE_NOGPU=1 MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 \
  timeout 300 "$h/probe" "$@" 2>"$h/err"; rc=$?
grep -v "^CONTEXT" "$h/err" | head -5
echo "SHIMPROBE rc=$rc"
