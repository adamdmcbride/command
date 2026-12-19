#!/bin/bash
# From this Mac: syncs vp9gpu to the M5 work dir, compiles the shaders on the
# M5 host (LunarG SDK glslang + spirv-val) and builds the patched libvpx and
# vp9gpu in the Lima aarch64 guest (-j4, only with >= 4 GB guest memory free).
#   scripts/build-m5.sh
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
W=Developer/command-build/command-os/work/claude-vkvideo/vp9gpu
ssh m5 "mkdir -p ~/$W/src ~/$W/dl"
rsync -a --delete --exclude build "$here/" "m5:$W/src/vp9gpu/"
ssh m5 "cd ~/$W && bash src/vp9gpu/scripts/build-shaders.sh src/vp9gpu/shaders spv"
ssh m5 "cd ~/Developer/command-build/command-os && builder/guest bash -c '
set -e
a=\$(free -g | awk \"/^Mem:/{print \\\$7}\")
[ \"\${a:-0}\" -ge 4 ] || { echo \"guest memory available \${a}G < 4G, not building\"; exit 3; }
G=/mnt/command-os/work/claude-vkvideo/vp9gpu
cd \$G
mkdir -p up logs
[ -d up/libvpx/.git ] || cp -a dl/libvpx up/libvpx
bash src/vp9gpu/fetch.sh \$G/up
if [ ! -d vkh/Vulkan-Headers-1.4.363 ]; then
  mkdir -p vkh && echo \"cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68  dl/Vulkan-Headers-1.4.363.tar.gz\" | sha256sum -c --quiet
  tar xzf dl/Vulkan-Headers-1.4.363.tar.gz -C vkh
fi
stamp=\$(cat src/vp9gpu/patches/*.patch | sha256sum | cut -c1-16)
if [ ! -f vpx-build/libvpx.a ] || [ \"\$(cat vpx-build/.stamp 2>/dev/null)\" != \"\$stamp\" ]; then
  rm -rf vpx-build && mkdir vpx-build && cd vpx-build
  ../up/libvpx/configure --enable-vp9-highbitdepth --disable-vp8 --disable-vp9-encoder \
    --disable-examples --disable-tools --disable-docs --disable-unit-tests \
    --enable-static --disable-shared > ../logs/vpx-configure.log 2>&1
  nice make -j4 > ../logs/vpx-make.log 2>&1 || { tail -40 ../logs/vpx-make.log; exit 1; }
  echo \$stamp > .stamp
  cd ..
fi
cmake -S src/vp9gpu -B build -G Ninja -DVP9GPU_LIBVPX_SRC=\$G/up/libvpx -DVP9GPU_LIBVPX_BUILD=\$G/vpx-build \
  -DVULKAN_HEADERS=\$G/vkh/Vulkan-Headers-1.4.363/include > logs/build.log 2>&1 || { tail -30 logs/build.log; exit 1; }
timeout -k 10 1200 nice ninja -C build -j4 -k 0 >> logs/build.log 2>&1 || { grep -E \"error\" -A3 logs/build.log | head -120; exit 1; }
ls -l build/vp9gpu
'"
echo "VERDICT build ok"
