#!/bin/bash
# M5 guest: compile a probe and run it against a kit under the no-device DRM shim (no GPU: nothing
# executes; shaders compile, so V3D_DEBUG=nir,vir,qpu dumps work). Light job, no build lock.
#   shimrun.sh KITDIR PROBE.cpp OUT -- args...   (env passes through)
set -u
W=/mnt/command-os/work; orig=$W/gl27-1216.6Rx9HcBx; kit=$1 src=$2 out=$3; shift 4
inc=$orig/deps/usr/include dl=$orig/deps/usr/lib/aarch64-linux-gnu
t=$(mktemp -d /tmp/claude-hw-shim.XXXX); trap 'rm -rf "$t"' EXIT
g++ -std=c++17 -O1 -I"$inc" "$src" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -o "$t/probe" || exit 2
mkdir "$t/l"; for f in "$kit"/*.so*; do ln -s "$f" "$t/l/"; done
ln -sf libEGL_mesa.so.0.0.0 "$t/l/libEGL_mesa.so.0"; ln -sf libgbm.so.1.0.0 "$t/l/libgbm.so.1"
ln -s "$(readlink -f "$orig/work/libexpat.so.1.11.2" 2>/dev/null || ls "$orig"/work/libexpat.so.1* | head -1)" "$t/l/libexpat.so.1"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > "$t/v.json"
timeout 60 env __EGL_VENDOR_LIBRARY_FILENAMES="$t/v.json" MESA_SHADER_CACHE_DISABLE=true \
  LD_PRELOAD="$orig/work/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$t/l:$dl:$orig/sdk/usr/lib/aarch64-linux-gnu" "$t/probe" "$@" > "$out" 2>&1
echo "SHIMRUN rc=$? lines=$(wc -l < "$out")"
