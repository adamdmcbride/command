#!/bin/bash
# Runs in the M5 guest (after fetch-tools.sh). Builds, under $G/ff and $G/x264:
#  - the patched libavcodec/libavutil (h264 decoder + parser only) that
#    h264gpu uses as its CPU entropy decoder (patches/0001-h264gpu-hooks.patch);
#  - a stock ffmpeg CLI from the same release, for reference MD5s and for
#    test-clip sources (testsrc2/mandelbrot/noise);
#  - the x264 CLI (stable branch) for test clips.
# -j4 at most and only with >= 4 GB guest memory available.
#   build-deps.sh G
set -euo pipefail
G=${1:?usage: build-deps.sh WORKDIR}
here=$(cd "$(dirname "$0")/.." && pwd)
a=$(free -g | awk '/^Mem:/{print $7}')
[ "${a:-0}" -ge 4 ] || { echo "guest memory available ${a}G < 4G, not building"; exit 3; }
mkdir -p "$G/ff"
cd "$G/ff"
grep -q "d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f  " <(sha256sum "$G/dl/ffmpeg-7.1.6.tar.xz")
if [ ! -f patched/.done ] || [ "$here/patches/0001-h264gpu-hooks.patch" -nt patched/.done ]; then
  rm -rf patched && mkdir patched && tar xf "$G/dl/ffmpeg-7.1.6.tar.xz" -C patched --strip-components=1
  (cd patched && git apply -p1 "$here/patches/0001-h264gpu-hooks.patch")
  (cd patched && ./configure --prefix="$G/ff/inst" --disable-everything --disable-programs --disable-doc \
     --disable-avdevice --disable-avformat --disable-avfilter --disable-swscale --disable-swresample \
     --disable-network --enable-decoder=h264 --enable-parser=h264 --disable-debug --extra-cflags="-g -O2" > ../patched-configure.log)
  make -C patched -j4 > patched-build.log 2>&1 || { tail -40 patched-build.log; exit 1; }
  make -C patched install > /dev/null
  touch patched/.done
fi
if [ ! -x stock/ffmpeg ]; then
  rm -rf stock && mkdir stock && tar xf "$G/dl/ffmpeg-7.1.6.tar.xz" -C stock --strip-components=1
  (cd stock && ./configure --disable-everything --disable-doc --disable-network --disable-avdevice \
     --enable-decoder=h264,rawvideo,wrapped_avframe --enable-encoder=rawvideo,wrapped_avframe \
     --enable-parser=h264 --enable-demuxer=h264,rawvideo,yuv4mpegpipe --enable-muxer=framemd5,rawvideo,yuv4mpegpipe,null \
     --enable-protocol=file,pipe --enable-indev=lavfi \
     --enable-filter=testsrc2,mandelbrot,noise,format,null,scale,trim,setpts,fps,pad,crop,hflip > ../stock-configure.log)
  make -C stock -j4 > stock-build.log 2>&1 || { tail -40 stock-build.log; exit 1; }
fi
if [ ! -x "$G/x264/x264" ]; then
  rm -rf "$G/x264" && cp -a "$G/dl/x264" "$G/x264"
  (cd "$G/x264" && ./configure --disable-lavf --disable-swscale --disable-ffms --disable-gpac --disable-lsmash \
     --disable-opencl > /dev/null && make -j4 > build.log 2>&1) || { tail -30 "$G/x264/build.log"; exit 1; }
fi
"$G/ff/stock/ffmpeg" -hide_banner -version | head -1
"$G/x264/x264" --version | head -1
ls -l "$G/ff/inst/lib"
echo "VERDICT deps ok"
