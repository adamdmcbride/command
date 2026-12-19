#!/bin/bash
# Same-code check for compiler changes meant to leave the output alone: compile every probe
# shader (default tests, then each fp64time case) under the M5 no-device shim with
# V3D_DEBUG=qpu,shaderdb, and print one sha256 per group of the QPU disassembly and
# shader-db statistics. Equal hashes for two kits = identical compiled code.
#   codehash.sh RUN      (Lima guest; runs under in-sdk.sh). Output: $R/RUN/codehash/
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run}
kit=$R/$run/kit log=$R/$run/codehash; mkdir -p "$log"
h=$(mktemp -d "/tmp/codehash.XXXXXX"); trap 'rm -rf "$h"' EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
one() { # name args...
  local name=$1; shift
  ( ulimit -v $((10000 * 1024)); ulimit -c 0
    env HOME=$h MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
    LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
    PROBE_NOGPU=1 MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 \
    V3D_DEBUG=qpu,shaderdb "$@" ) > "$log/$name.out" 2> "$log/$name.err"
  local rc=$?
  # Keep what the compiler produced; drop timing and shim noise.
  grep -v "Export failed\|^TIME\|first_draw_ms\|link_ms" "$log/$name.err" > "$log/$name.code"
  echo "HASH $name rc=$rc $(sha256sum < "$log/$name.code" | cut -c1-16) lines=$(wc -l < "$log/$name.code") $(grep -h 'SHADER-DB.*_BIN' "$log/$name.code" | sed 's/.*shader: //' | sort | sha256sum | cut -c1-8)"
}
one probe timeout 600 "$kit/probe"
for f in determinant_dmat4 inverse_dmat3 inverse_dmat4 inversesqrt_dvec4 refract_dvec4 sqrt_dvec3 sqrt_dvec4 mix_dvec4; do
  FP64ONLY=$f one "fp64-$f" timeout 900 "$kit/probe" fp64time
done
