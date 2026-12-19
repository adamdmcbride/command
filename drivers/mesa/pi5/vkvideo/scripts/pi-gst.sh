#!/bin/bash
# Pi: Vulkan Video decode with GStreamer vulkanh265dec through a private kit. Each decoded frame
# is hashed and compared with ffmpeg's software decode (clips/NAME.sw.md5), then decode alone is
# timed (frames stay in Vulkan memory, fakesink) with CPU use. Throwaway HOME, nothing installed.
#   flock ~/claude-gpu.lock env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-gst.sh KIT CLIP...
set -u
K=$HOME/claude-vkvideo/$1; shift
C=$HOME/claude-vkvideo/clips; O=$HOME/claude-vkvideo/out; mkdir -p "$O" "$HOME/claude-vkvideo/home"
export HOME=$HOME/claude-vkvideo/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
export GST_REGISTRY=$HOME/gst-registry-$(basename "$K").bin
unset VK_ADD_DRIVER_FILES VK_INSTANCE_LAYERS
gst-inspect-1.0 vulkanh265dec > "$O/gst-inspect.txt" 2>&1 && echo "GST vulkanh265dec present" || { echo "GST vulkanh265dec missing: $(tail -2 "$O/gst-inspect.txt" | tr '\n' ' ')"; exit 1; }
for n in "$@"; do
  pf=NV12; case $n in m10*) pf=P010_10LE;; esac
  read -r w h fps <<<"$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height,r_frame_rate -of csv=p=0 "$C/$n.hevc" | tr ',' ' ' | awk '{split($3,a,"/"); print $1, $2, int(a[1]/a[2])}')"
  rm -f "$O/$n.gst.yuv"
  timeout -k 10 120 gst-launch-1.0 -q filesrc location="$C/$n.hevc" ! h265parse ! vulkanh265dec ! vulkandownload ! \
    videoconvert ! "video/x-raw,format=$pf,width=$w,height=$h" ! filesink location="$O/$n.gst.yuv" > "$O/$n.gst.err" 2>&1
  rc=$?
  python3 -I - "$O/$n.gst.yuv" "$C/$n.sw.md5" "$w" "$h" "$pf" <<'PY'
import hashlib, os, sys
path, ref, w, h, pf = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
size = w * h * 3 // 2 * (2 if pf.startswith('P010') else 1)
want = [l.strip().split(',')[-1].strip() for l in open(ref) if not l.startswith('#')]
got = []
if os.path.exists(path):
    with open(path, 'rb') as f:
        while True:
            b = f.read(size)
            if len(b) < size: break
            got.append(hashlib.md5(b).hexdigest())
bad = sum(1 for a, b in zip(want, got) if a != b) + abs(len(want) - len(got))
first = next((i for i, (a, b) in enumerate(zip(want, got)) if a != b), None)
print(f"frames_sw={len(want)} frames_gst={len(got)} differing={bad} first_bad={first} bitexact={'yes' if bad == 0 and got else 'no'}")
PY
  rm -f "$O/$n.gst.yuv"
  echo "GST_HEVC $n rc=$rc"; grep -iv '^$' "$O/$n.gst.err" | head -4
  TIMEFORMAT="%R %U %S"
  { time timeout -k 10 120 gst-launch-1.0 -q filesrc location="$C/$n.hevc" ! h265parse ! \
    vulkanh265dec ! fakesink sync=false > "$O/$n.gst.speed.err" 2>&1 ; } 2> "$O/$n.gst.time"
  read -r wall usr sys < "$O/$n.gst.time"
  frames=$(grep -vc '^#' "$C/$n.sw.md5")
  echo "GST_SPEED $n frames=$frames wall=${wall}s fps=$(echo "scale=1; $frames / $wall" | bc) cpu_cores=$(echo "scale=2; ($usr + $sys) / $wall" | bc) realtime=$(echo "$frames / $wall >= $fps" | bc) (wall includes start-up)"
done
