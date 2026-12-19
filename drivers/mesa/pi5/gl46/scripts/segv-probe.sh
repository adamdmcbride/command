#!/bin/bash
# segv-probe.sh RUN TEST...: run probe tests under the no-device shim with a SIGSEGV/SIGABRT
# backtrace (segv.c) and symbolize the frames with addr2line. Lima guest; under in-sdk.sh.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run}; shift
kit=$R/$run/kit
h=$(mktemp -d "/tmp/segvprobe.XXXXXX"); trap "rm -rf $h" EXIT
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$kit/libEGL_mesa.so.0\"}}" > "$h/vendor.json"
gcc -O1 -shared -fPIC "$R/segv.c" -ldl -o "$h/segv.so" || exit 2
dl=$orig/deps/usr/lib/aarch64-linux-gnu
env HOME=$h MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=$h/vendor.json \
  LD_PRELOAD=$h/segv.so:$orig/work/libv3d_noop_drm_shim.so LD_LIBRARY_PATH=$h/loader:$kit:$dl \
  PROBE_NOGPU=1 MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 \
  timeout 300 "$kit/probe" "$@" > "$h/out" 2> "$h/err"; echo "rc=$?"
tail -3 "$h/out"
grep "^BT" "$h/err" | while read -r _ f off; do
  echo "$(basename $f) $off $(addr2line -f -C -e "$f" "$off" 2>/dev/null | tr "\n" " ")"; done | head -25
