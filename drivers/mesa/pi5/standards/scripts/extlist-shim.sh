#!/bin/bash
# M5 guest: lists EGL/ES/GL extensions of a GL kit under Codex's V3D no-device shim.
#   extlist-shim.sh KITDIR OUT
set -eu
R=/mnt/command-os/work/claude-standards; o=/mnt/command-os/work/gl27-1216.6Rx9HcBx; L=$o/deps/usr/lib/aarch64-linux-gnu
K=$1; out=$2; t=$(mktemp -d /tmp/cstd-ext-XXXX); trap 'rm -rf $t' EXIT
ln -s $K/libEGL_mesa.so.0.0.0 $t/libEGL_mesa.so.0; ln -s $K/libgallium-27.0.0-devel.so $t/; ln -s $K/libgbm.so.1.0.0 $t/libgbm.so.1; ln -s $o/work/libexpat.so.1.11.2 $t/libexpat.so.1
printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $t > $t/egl.json
HOME=$t __EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$t:$L:$o/sdk/usr/lib/aarch64-linux-gnu LD_PRELOAD=$o/work/libv3d_noop_drm_shim.so MESA_SHADER_CACHE_DISABLE=true $R/probe/extlist > $out 2>&1 || :
grep VERSION $out; wc -l < $out
