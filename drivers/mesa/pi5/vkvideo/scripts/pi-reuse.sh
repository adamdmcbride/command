#!/bin/bash
# Pi, one locked run: exercises the decoder-buffer exhaustion path (evict_unreferenced_slot)
# with the V3DV_VIDEO_BUF_LIMIT test hook, which makes buffer N+1 fail as CREATE_BUFS
# with ENOMEM would. For each limit: FFmpeg and GStreamer against the software decode,
# plus the CTS i_p_b_13 cases (the 4K clip that failed under CMA exhaustion on v25s), and
# the number of reuse warnings and undecoded pictures.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-reuse.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1
mem() { echo "MEM $1 $(grep -E '^(CmaFree|MemAvailable):' /proc/meminfo | tr -s ' ' | tr '\n' ' ')"; }
mem before
for lim in 0 8 6 5 4 3; do
  export V3DV_VIDEO_BUF_LIMIT=$lim
  echo "== LIMIT $lim"
  $D/scripts/pi-ffmpeg.sh $KIT m10-2160p60 m8-1080-ltr 2>&1 | grep -E "^VK_HEVC"
  $D/pi-gst.sh $KIT m10-2160p60 m8-1080-ltr 2>&1 | grep -E "^(frames_|GST_HEVC)"
  rm -rf $D/cts-reuse$lim-$KIT
  timeout -k 10 300 $D/pi-cts.sh $KIT reuse$lim-$KIT 'dEQP-VK\.video\.decode\.h265\.i_p_b_13' 240 | grep -E "Pass|Fail|Crash|NotSupported" | head -4
  f=$(ls $D/out/m10-2160p60*.err $D/out/m8-1080-ltr*.err $D/cts-reuse$lim-$KIT/*.err 2>/dev/null)
  echo "COUNT limit=$lim reuse_warnings=$(cat $f | grep -c 'decoder memory exhausted') create_fail=$(cat $f | grep -c 'CREATE_BUFS failed') skipped_or_err=$(cat $f | grep -c -E 'decoder reported an error|failed to decode')"
done
unset V3DV_VIDEO_BUF_LIMIT
mem after
echo "DONE $(date +%T)"
