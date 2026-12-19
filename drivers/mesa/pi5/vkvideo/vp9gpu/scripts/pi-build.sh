#!/bin/bash
# On the Pi, CPU only (nothing opens the GPU): builds the patched libvpx and
# vp9gpu at nice 19 from the files pi-stage.sh copied.
#   pi-build.sh
set -euo pipefail
D=$HOME/claude-vkvideo/vp9gpu
cd "$D"
mkdir -p up logs
[ -d up/libvpx/.git ] || cp -a dl/libvpx up/libvpx
bash src/vp9gpu/fetch.sh "$D/up"
stamp=$(cat src/vp9gpu/patches/*.patch | sha256sum | cut -c1-16)
if [ ! -f vpx-build/libvpx.a ] || [ "$(cat vpx-build/.stamp 2>/dev/null)" != "$stamp" ]; then
  rm -rf vpx-build && mkdir vpx-build && cd vpx-build
  nice -n 19 ../up/libvpx/configure --enable-vp9-highbitdepth --disable-vp8 --disable-vp9-encoder \
    --disable-examples --disable-tools --disable-docs --disable-unit-tests \
    --enable-static --disable-shared > ../logs/vpx-configure.log 2>&1
  nice -n 19 make -j2 > ../logs/vpx-make.log 2>&1 || { tail -30 ../logs/vpx-make.log; exit 1; }
  echo "$stamp" > .stamp
  cd ..
fi
VKH=${VULKAN_HEADERS:-/usr/include}
nice -n 19 cmake -S src/vp9gpu -B build -G Ninja -DVP9GPU_LIBVPX_SRC="$D/up/libvpx" \
  -DVP9GPU_LIBVPX_BUILD="$D/vpx-build" -DVULKAN_HEADERS="$VKH" > logs/build.log 2>&1 || { tail -20 logs/build.log; exit 1; }
nice -n 19 ninja -C build -j2 >> logs/build.log 2>&1 || { grep -A3 error logs/build.log | head -60; exit 1; }
ls -l build/vp9gpu
echo "VERDICT pi build ok (CPU only, GPU not opened)"
