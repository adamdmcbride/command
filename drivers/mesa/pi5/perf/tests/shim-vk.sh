#!/bin/bash
# M5 guest: run a Vulkan program on a kit's V3DV under the no-device shim (compiles shaders; no GPU).
#   shim-vk.sh KITDIR CMD [ARGS...]     (set V3D_DEBUG etc. in the environment)
set -u
orig=/mnt/command-os/work/gl27-1216.6Rx9HcBx; kit=$(cd "$1" && pwd); shift
h=$(mktemp -d /tmp/shimvk.XXXXXX); trap 'rm -rf "$h"' EXIT
echo "{\"file_format_version\":\"1.0.1\",\"ICD\":{\"api_version\":\"1.3.370\",\"library_arch\":\"64\",\"library_path\":\"$kit/libvulkan_broadcom.so\"}}" > "$h/icd.json"
mkdir "$h/loader"; ln -s "$orig/work/libexpat.so.1.11.2" "$h/loader/libexpat.so.1"
S=/mnt/command-os/work/claude-perf/bench/sysroot/usr/lib/aarch64-linux-gnu
env HOME=$h MESA_SHADER_CACHE_DISABLE=true VK_DRIVER_FILES=$h/icd.json LD_PRELOAD=$orig/work/libv3d_noop_drm_shim.so \
  LD_LIBRARY_PATH=$h/loader:$kit:$orig/deps/usr/lib/aarch64-linux-gnu:$S timeout -k 5 120 "$@"
