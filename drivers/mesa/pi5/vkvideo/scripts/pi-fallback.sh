#!/bin/bash
# Pi, one locked run: what players show when the decoder runs out of memory. V3DV_VIDEO_BUF_LIMIT=N
# makes decoder buffer N+1 fail as CREATE_BUFS with ENOMEM would.
#  - PRECHECK=1 (default driver behaviour): DPB image creation fails when the decoder cannot hold a
#    level 5.1 DPB, so FFmpeg falls back to its software decoder (clean, frames still bit-exact)
#    and GStreamer's vulkanh265dec stops with an error.
#  - PRECHECK=0 (V3DV_VIDEO_PRECHECK=0): the shortage is met mid-stream; the undecodable picture
#    fails its submission (device lost), so the player stops instead of showing wrong frames.
# Every frame a player outputs is compared with the software decode at the same pts (FFmpeg) or
# position (GStreamer): wrong= must be 0 everywhere. Plus the CTS i_p_b_13 cases per limit.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-fallback.sh KIT
set -u
REALHOME=$HOME; D=$HOME/claude-vkvideo; KIT=$1; K=$D/$KIT
C=$D/clips; O=$D/out/fallback; mkdir -p "$O" "$D/home"
export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
export GST_REGISTRY=$HOME/gst-registry-$KIT.bin
unset VK_ADD_DRIVER_FILES VK_INSTANCE_LAYERS
mem() { echo "MEM $1 $(grep -E '^(CmaFree|MemAvailable):' /proc/meminfo | tr -s ' ' | tr '\n' ' ')"; }
temp() { echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"; }
mem before; temp
CLIPS="m10-2160p60 m8-1080-ltr"
for pre in 1 0; do
 export V3DV_VIDEO_PRECHECK=$pre
 for lim in 0 6 5 4 3; do
  export V3DV_VIDEO_BUF_LIMIT=$lim
  for n in $CLIPS; do
    pf=nv12; gpf=NV12; case $n in m10*) pf=p010le; gpf=P010_10LE;; esac
    t=$O/$n.pre$pre.lim$lim
    timeout -k 10 120 ffmpeg -y -nostdin -hide_banner -loglevel warning -init_hw_device vulkan=vk:0 \
      -hwaccel vulkan -hwaccel_device vk -i "$C/$n.hevc" -pix_fmt $pf -f framemd5 "$t.ff.md5" 2> "$t.ff.err"
    rc=$?
    python3 -I - "$C/$n.sw.md5" "$t.ff.md5" "$t.ff.err" "$n" "$pre" "$lim" "$rc" <<'PY'
import sys
ref, got, err, n, pre, lim, rc = sys.argv[1:8]
def load(p):
    d = {}
    try:
        for l in open(p):
            if l.startswith('#'): continue
            f = [x.strip() for x in l.split(',')]
            d[int(f[2])] = f[-1]
    except FileNotFoundError: pass
    return d
w, g = load(ref), load(got)
wrong = sum(1 for k, v in g.items() if w.get(k) != v)
e = open(err, errors='replace').read()
fb = 'yes' if ('Failed setup for format vulkan' in e or 'hwaccel initialisation returned error' in e) else 'no'
lost = 'yes' if ('DEVICE_LOST' in e or 'device lost' in e.lower() or 'cannot be decoded' in e) else 'no'
print(f"FB_FFMPEG {n} precheck={pre} limit={lim} rc={rc} frames_sw={len(w)} frames_out={len(g)} wrong={wrong} "
      f"missing={len(w) - len(set(g) & set(w))} fallback={fb} stopped={lost} bitexact={'yes' if wrong == 0 and len(g) == len(w) else 'no'}")
PY
    grep -v '^$' "$t.ff.err" | sed -E 's/0x[0-9a-f]+/0x/g' | sort | uniq -c | sort -rn | head -3
    read -r w h <<<"$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$C/$n.hevc" | tr ',' ' ')"
    rm -f "$t.gst.yuv"
    timeout -k 10 90 gst-launch-1.0 -q filesrc location="$C/$n.hevc" ! h265parse ! vulkanh265dec ! vulkandownload ! \
      videoconvert ! "video/x-raw,format=$gpf,width=$w,height=$h" ! filesink location="$t.gst.yuv" > "$t.gst.err" 2>&1
    rc=$?
    python3 -I - "$t.gst.yuv" "$C/$n.sw.md5" "$w" "$h" "$gpf" "$n" "$pre" "$lim" "$rc" "$t.gst.err" <<'PY'
import hashlib, os, sys
path, ref, w, h, pf, n, pre, lim, rc, err = sys.argv[1:11]
w, h = int(w), int(h)
size = w * h * 3 // 2 * (2 if pf.startswith('P010') else 1)
want = [l.strip().split(',')[-1].strip() for l in open(ref) if not l.startswith('#')]
got = []
if os.path.exists(path):
    with open(path, 'rb') as f:
        while True:
            b = f.read(size)
            if len(b) < size: break
            got.append(hashlib.md5(b).hexdigest())
wrong = sum(1 for a, b in zip(want, got) if a != b)
e = open(err, errors='replace').read()
stopped = 'yes' if ('ERROR' in e or 'cannot be decoded' in e or 'DEVICE_LOST' in e) else 'no'
print(f"FB_GST {n} precheck={pre} limit={lim} rc={rc} frames_sw={len(want)} frames_out={len(got)} wrong={wrong} "
      f"missing={len(want) - len(got)} stopped={stopped} bitexact={'yes' if wrong == 0 and len(got) == len(want) else 'no'}")
PY
    rm -f "$t.gst.yuv"
    grep -v '^$' "$t.gst.err" | sed -E 's/0x[0-9a-f]+/0x/g' | sort | uniq -c | sort -rn | head -3
  done
  # CTS i_p_b_13 (8 cases) for the informative settings only; pi-cts.sh needs the real HOME.
  case "$pre-$lim" in 1-0|1-4|0-4|0-3)
    rm -rf $D/cts-fb$pre-$lim-$KIT
    echo "CTS_FB precheck=$pre limit=$lim"
    HOME=$REALHOME timeout -k 10 240 $D/pi-cts.sh $KIT fb$pre-$lim-$KIT 'dEQP-VK\.video\.decode\.h265\.i_p_b_13' 200 | grep -E "Pass|Fail|Crash|NotSupported|ResourceError|QualityWarning|Timeout" | head -6;;
  esac
 done
done
unset V3DV_VIDEO_BUF_LIMIT V3DV_VIDEO_PRECHECK
mem after; temp
echo "DONE $(date +%T)"
