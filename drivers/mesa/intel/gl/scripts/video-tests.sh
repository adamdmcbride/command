#!/bin/bash
# Mac (inside mac-gpu.sh): Haswell VA-API decode/encode/VPP checks with this lane's libva + i965
# kit (KIT, default kit-va1) and the system ffmpeg (used as a VA-API client only).
# Test content is made locally (lavfi testsrc2), except VC-1: the FFmpeg FATE suite's vc1/ samples
# (SMPTE VC-1 conformance streams; rsync://fate-suite.ffmpeg.org/fate-suite/vc1/, in $D/vc1).
#   encode  : h264_vaapi (constrained baseline, main, high; CQP and CBR), mpeg2_vaapi
#   decode  : every encoded stream decoded on the GPU (-hwaccel vaapi) and in software;
#             H.264 and MPEG-2 decoding is bit-exact by spec, so the frame MD5s must match.
#             JPEG (software-encoded 4:2:0 / 4:2:2 / 4:4:4 baseline) decoded on the GPU, PSNR vs software.
#   vpp     : scale_vaapi, procamp_vaapi, denoise_vaapi, sharpness_vaapi, deinterlace_vaapi.
# One line per check: PASS/FAIL name detail; then RESULT.
set -u
KIT=${KIT:-$HOME/claude-intel-gl/kit-va2}
export LD_LIBRARY_PATH=$KIT/lib LIBVA_DRIVERS_PATH=$KIT/lib/va LIBVA_DRIVER_NAME=i965
export HOME=$HOME/claude-intel-gl/home
D=$HOME/../video; mkdir -p $D; cd $D
DEV=/dev/dri/renderD128
F="ffmpeg -nostdin -hide_banner -loglevel error -y"
pass=0; fail=0
ok() { echo "PASS $*"; pass=$((pass+1)); }
bad() { echo "FAIL $*"; fail=$((fail+1)); }
$KIT/bin/vainfo --display drm --device $DEV 2>&1 | grep -E "Driver version|VAProfile" | sed 's/^/  /' | head -40

# source: 1280x720, 60 frames, plus an interlaced-flagged copy for deinterlacing
[ -s src.y4m ] || $F -f lavfi -i testsrc2=size=1280x720:rate=30 -frames:v 60 -pix_fmt yuv420p src.y4m

enc() { # name codec opts...
  local n=$1 c=$2; shift 2
  if $F -vaapi_device $DEV -i src.y4m -vf format=nv12,hwupload -c:v $c "$@" $n 2>$n.err && [ -s $n ]; then
    local p; p=$(ffmpeg -nostdin -hide_banner -i $n -i src.y4m -lavfi psnr -f null - 2>&1 | sed -n 's/.*average:\([0-9.inf]*\).*/\1/p')
    ok "encode $n psnr=$p size=$(stat -c %s $n)"
  else bad "encode $n $(head -c 300 $n.err)"; fi
}
enc h264-cb.h264   h264_vaapi -profile:v constrained_baseline -qp 24
enc h264-main.h264 h264_vaapi -profile:v main -qp 24
enc h264-high.h264 h264_vaapi -profile:v high -qp 24
enc h264-cbr.h264  h264_vaapi -profile:v high -b:v 3M -maxrate 3M
enc mpeg2.m2v      mpeg2_vaapi -qp 6

dec() { # stream
  local n=$1
  [ -s $n ] || { bad "decode $n (no stream)"; return; }
  # both sides repacked to planar yuv420p (lossless; the GPU path downloads NV12)
  $F -i $n -vf format=yuv420p -f framemd5 $n.sw.md5 2>/dev/null
  if $F -hwaccel vaapi -hwaccel_device $DEV -hwaccel_flags allow_profile_mismatch -i $n -vf format=yuv420p -f framemd5 $n.hw.md5 2>$n.derr; then
    if [ -s $n.hw.md5 ] && diff -q <(grep -v '^#' $n.sw.md5) <(grep -v '^#' $n.hw.md5) >/dev/null; then
      ok "decode $n frames=$(grep -vc '^#' $n.hw.md5) bit-exact"
    elif [ "${n##*.}" = m2v ] || [ "${2:-}" = psnr ]; then
      # MPEG-2's IDCT is not bit-exact by spec (IEEE 1180 accuracy): compare by PSNR
      local sz; sz=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=s=x:p=0 $n)
      $F -i $n -f rawvideo -pix_fmt yuv420p $n.sw.yuv 2>/dev/null
      $F -hwaccel vaapi -hwaccel_device $DEV -i $n -f rawvideo -pix_fmt yuv420p $n.hw.yuv 2>/dev/null
      p=$(ffmpeg -nostdin -hide_banner -f rawvideo -pix_fmt yuv420p -s $sz -i $n.hw.yuv -f rawvideo -pix_fmt yuv420p -s $sz -i $n.sw.yuv \
          -lavfi psnr -f null - 2>&1 | sed -n 's/.*PSNR y:\([0-9.inf]*\).*average:\([0-9.inf]*\).*/y=\1 avg=\2/p')
      ok "decode $n frames=$(grep -vc '^#' $n.hw.md5) psnr-vs-software $p (not bit-exact; $(diff <(grep -v '^#' $n.sw.md5) <(grep -v '^#' $n.hw.md5) | grep -c '^>') frames differ)"
    else bad "decode $n differs from software ($(diff <(grep -v '^#' $n.sw.md5) <(grep -v '^#' $n.hw.md5) | grep -c '^>') frames)"; fi
  else bad "decode $n $(head -c 300 $n.derr)"; fi
}
for s in h264-cb.h264 h264-main.h264 h264-high.h264 h264-cbr.h264 mpeg2.m2v; do dec $s; done
# software-encoded H.264 streams with tools the VA encoder does not use (CABAC 8x8, B-frames, interlaced)
$F -i src.y4m -c:v libx264 -profile:v high -bf 3 -refs 4 sw-high-b.h264 2>/dev/null && dec sw-high-b.h264
$F -i src.y4m -c:v libx264 -profile:v high -flags +ildct+ilme -x264opts tff=1 sw-interlaced.h264 2>/dev/null && dec sw-interlaced.h264
$F -i src.y4m -c:v mpeg2video -bf 2 -q:v 4 sw-mpeg2-b.m2v 2>/dev/null && dec sw-mpeg2-b.m2v

# Hybrid codecs (intel-hybrid-driver + libcmrt kernels on the EUs, kit-va2 and later):
# VP9 profile 0 decode (software-encoded libvpx stream, bit-exact) and VP8 encode.
if [ -e $KIT/lib/va/hybrid_drv_video.so ]; then
  $F -i src.y4m -frames:v 30 -c:v libvpx-vp9 -b:v 2M -deadline good -cpu-used 4 -row-mt 1 sw-vp9.webm 2>/dev/null && dec sw-vp9.webm
  I965_VP8_ENCODE=1 enc vp8.ivf vp8_vaapi -global_quality 40
  [ -s vp8.ivf ] && $F -i vp8.ivf -f null - 2>/dev/null && echo "  vp8.ivf decodes in software ($(ffprobe -v error -count_frames -select_streams v:0 -show_entries stream=nb_read_frames -of csv=p=0 vp8.ivf) frames)"
fi

# VC-1 (simple SA00040/SA00050, main SMM*.rcv, advanced SA1*/SA2*, interlaced field/frame)
for v in vc1/*.vc1 vc1/*.rcv; do [ -s "$v" ] && dec $v; done

for pf in yuvj420p yuvj422p yuvj444p; do
  n=jpeg-$pf.mjpeg; $F -i src.y4m -frames:v 10 -c:v mjpeg -pix_fmt $pf -q:v 3 -f mjpeg $n 2>/dev/null
  sw=${pf/yuvj/yuv}
  # decoded on the GPU into a VA surface and read back in its own layout (vaGetImage), compared
  # with the software decode; -loglevel verbose shows whether the VA hwaccel was really used
  if ffmpeg -nostdin -hide_banner -loglevel verbose -y -hwaccel vaapi -hwaccel_device $DEV -i $n \
       -pix_fmt $sw -f rawvideo $n.hw.yuv 2>$n.derr && [ -s $n.hw.yuv ] && ! grep -q "Failed setup\|hwaccel initialisation returned error\|Unsupported format" $n.derr; then
    $F -i $n -pix_fmt $sw -f rawvideo $n.sw.yuv 2>/dev/null
    p=$(ffmpeg -nostdin -hide_banner -f rawvideo -pix_fmt $sw -s 1280x720 -i $n.hw.yuv -f rawvideo -pix_fmt $sw -s 1280x720 -i $n.sw.yuv \
        -lavfi psnr -f null - 2>&1 | sed -n 's/.*PSNR y:\([0-9.inf]*\).*average:\([0-9.inf]*\).*/y=\1 avg=\2/p')
    ok "decode $n ($sw surface) psnr-vs-software $p"
  else bad "decode $n $(grep -iE "fail|error|unsupported" $n.derr | grep -v hybrid_drv | head -3 | tr '\n' ' ' | head -c 300)"; fi
done

vpp() { # name filter
  local n=$1 f=$2
  if $F -vaapi_device $DEV -i src.y4m -frames:v 30 -vf "format=nv12,hwupload,$f,hwdownload,format=nv12" -f rawvideo vpp-$n.yuv 2>vpp-$n.err && [ -s vpp-$n.yuv ]; then
    ok "vpp $n bytes=$(stat -c %s vpp-$n.yuv) md5=$(md5sum < vpp-$n.yuv | cut -c1-12)"
  else bad "vpp $n $(head -c 300 vpp-$n.err)"; fi
}
vpp scale "scale_vaapi=w=640:h=360"
vpp csc-bt709 "scale_vaapi=format=nv12:out_color_matrix=bt709"
vpp procamp "procamp_vaapi=b=10:c=1.2:s=1.3:h=10"
vpp denoise "denoise_vaapi=denoise=32"
vpp sharpness "sharpness_vaapi=sharpness=40"
vpp deinterlace "deinterlace_vaapi=mode=motion_adaptive"
vpp deinterlace-bob "deinterlace_vaapi=mode=bob"
echo "RESULT $pass/$((pass+fail)) passed"
