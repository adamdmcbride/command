#!/bin/bash
# M5 guest: build tfustoreprobe (Pi binary in $A) and run it under softpipe (uif mode only, no GBM device).
set -u
W=/mnt/command-os/work; orig=$W/gl27-1216.6Rx9HcBx; kit=$W/claude-hw/sp1/kit-combined; A=$W/claude-hw/astc
inc=$orig/deps/usr/include dl=$orig/deps/usr/lib/aarch64-linux-gnu
t=$(mktemp -d /tmp/claude-hw-tfu.XXXX); trap 'rm -rf "$t"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra -I"$inc" -I"$inc/libdrm" -I$A $A/tfustoreprobe.cpp -L"$dl" -Wl,-rpath-link,"$dl" -Wl,-rpath-link,$orig/sdk/usr/lib/aarch64-linux-gnu -lGLESv2 -lEGL $kit/libgbm.so.1.0.0 -o $A/tfustoreprobe || exit 2
mkdir "$t/l"; for f in "$kit"/*.so*; do ln -s "$f" "$t/l/"; done
ln -sf libEGL_mesa.so.0.0.0 "$t/l/libEGL_mesa.so.0"; ln -sf libgbm.so.1.0.0 "$t/l/libgbm.so.1"
ln -s "$(ls "$orig"/work/libexpat.so.1* | head -1)" "$t/l/libexpat.so.1"
echo '{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}' > "$t/v.json"
timeout 300 env __EGL_VENDOR_LIBRARY_FILENAMES="$t/v.json" MESA_SHADER_CACHE_DISABLE=true LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=softpipe \
  LD_LIBRARY_PATH="$t/l:$dl:$orig/sdk/usr/lib/aarch64-linux-gnu" $A/tfustoreprobe "$@" 2>&1 | head -30
