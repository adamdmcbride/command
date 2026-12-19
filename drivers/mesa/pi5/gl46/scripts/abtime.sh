#!/bin/bash
# abtime.sh CASE RUN_A RUN_B N: alternate fp64time CASE compiles under the no-device shim
# (no debug output), A B A B ..., N rounds; one TIME line per run. Lima guest; in-sdk.sh.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 case=$1 a=$2 b=$3 n=${4:-3}
h=$(mktemp -d "/tmp/abtime.XXXXXX"); trap "rm -rf $h" EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
dl=$orig/deps/usr/lib/aarch64-linux-gnu
for i in $(seq $n); do for r in $a $b; do
  kit=$R/$r/kit
  echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
  t=$( ( ulimit -v $((10000 * 1024)); env HOME=$h MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
    LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
    PROBE_NOGPU=1 FP64ONLY=$case MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 \
    timeout 900 "$R/g65/kit/probe" fp64time 2>/dev/null) | grep "^TIME")
  echo "$i $r $t"
done; done
