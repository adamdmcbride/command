#!/bin/bash
# Pi, CPU only (nice 19): builds the patched FFmpeg libavcodec (h264 decoder
# only), the shaders (system glslangValidator/spirv-val) and h264gpu.
# Opens no GPU device.
set -euo pipefail
D=$HOME/claude-vkvideo/h264gpu
cd "$D"
echo "d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f  dl/ffmpeg-7.1.6.tar.xz" | sha256sum -c --quiet
echo "cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68  dl/Vulkan-Headers-1.4.363.tar.gz" | sha256sum -c --quiet
[ -d vkh/Vulkan-Headers-1.4.363 ] || { mkdir -p vkh && tar xzf dl/Vulkan-Headers-1.4.363.tar.gz -C vkh; }
if [ ! -f ff/patched/.done ] || [ src/patches/0001-h264gpu-hooks.patch -nt ff/patched/.done ]; then
  rm -rf ff/patched && mkdir -p ff && tar xJf dl/ffmpeg-7.1.6.tar.xz -C ff && mv ff/ffmpeg-7.1.6 ff/patched
  (cd ff/patched && git apply -p1 "$D/src/patches/0001-h264gpu-hooks.patch")
  (cd ff/patched && nice -n 19 ./configure --prefix="$D/ff/inst" --disable-everything --disable-programs --disable-doc \
     --disable-avdevice --disable-avformat --disable-swscale --disable-swresample --disable-avfilter \
     --disable-network --disable-autodetect --enable-decoder=h264 --enable-parser=h264 > ../configure.log 2>&1 &&
   nice -n 19 make -j2 > ../make.log 2>&1 && make install >> ../make.log 2>&1 && touch .done)
fi
nice -n 19 bash src/scripts/build-shaders.sh "$D/spv"
nice -n 19 cmake -S src -B build -DFFMPEG_PREFIX="$D/ff/inst" -DFFMPEG_SRC="$D/ff/patched" \
  -DVULKAN_HEADERS="$D/vkh/Vulkan-Headers-1.4.363/include" > build.log 2>&1
nice -n 19 make -C build -j2 >> build.log 2>&1 || { grep -E "error" -A3 build.log | head -40; exit 1; }
ls -l build/h264gpu
echo "VERDICT pi build ok (not run on the GPU)"
