#!/bin/bash
# Run one of a finished build's test programs under the no-device DRM shim in the Lima guest
# (compile, link and draw on the CPU side, no pixels):
#   shim-run.sh RUN PROGRAM [ARGS...]     e.g. shim-run.sh g29 stageprobe isopt.te
# Extra environment for the program: SHIM_ENV="V3D_PATCH_DEBUG=1 ...". Output on stdout.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run} prog=${2:?program}; shift 2
kit=$R/$run/kit
h=$(mktemp -d "/tmp/shimhome.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
exe=$R/$run/out/$prog; test -x "$exe" || exe=$kit/$prog
( ulimit -v $((6000 * 1024)); ulimit -c 0
  env HOME=$h MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
  LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl PROBE_NOGPU=1 \
  ${SHIM_ENV:-} timeout 300 "$exe" "$@" ) 2>&1
echo "rc=$?"
