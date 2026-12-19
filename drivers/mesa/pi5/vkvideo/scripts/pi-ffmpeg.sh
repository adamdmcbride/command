#!/bin/bash
# Pi: Vulkan Video decode with ffmpeg -hwaccel vulkan through a private kit, checked frame by
# frame against ffmpeg's software decoder (clips/NAME.sw.md5 from pi-clips.sh), then timed
# without download (-f null) with CPU use. Nothing installed; throwaway HOME. Run it under
#   flock ~/claude-gpu.lock env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-ffmpeg.sh KIT CLIP...
set -u
K=$HOME/claude-vkvideo/$1; shift
C=$HOME/claude-vkvideo/clips; O=$HOME/claude-vkvideo/out; mkdir -p "$O" "$HOME/claude-vkvideo/home"
export HOME=$HOME/claude-vkvideo/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
unset VK_ADD_DRIVER_FILES VK_INSTANCE_LAYERS
echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
for n in "$@"; do
  pf=nv12; case $n in m10*) pf=p010le;; esac
  fps=$(ffprobe -v error -select_streams v:0 -show_entries stream=r_frame_rate -of csv=p=0 "$C/$n.hevc" | bc -l | cut -d. -f1)
  timeout -k 10 120 ffmpeg -y -nostdin -hide_banner -loglevel warning -init_hw_device vulkan=vk:0 -filter_hw_device vk \
    -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i "$C/$n.hevc" \
    -vf "hwdownload,format=$pf" -f framemd5 "$O/$n.vk.md5" 2> "$O/$n.vk.err"
  rc=$?
  sw=$(grep -vc '^#' "$C/$n.sw.md5"); hw=$(grep -vc '^#' "$O/$n.vk.md5" 2>/dev/null)
  diffs=$(diff <(grep -v '^#' "$C/$n.sw.md5" | awk -F, '{print $NF}') <(grep -v '^#' "$O/$n.vk.md5" 2>/dev/null | awk -F, '{print $NF}') | grep -c '^>')
  echo "VK_HEVC $n rc=$rc frames_sw=$sw frames_vk=$hw differing=$diffs bitexact=$([ "$rc" = 0 ] && [ "$sw" = "$hw" ] && [ "$diffs" = 0 ] && echo yes || echo no)"
  grep -v '^$' "$O/$n.vk.err" | sort | uniq -c | sort -rn | head -4
  timeout -k 10 120 ffmpeg -nostdin -hide_banner -loglevel info -benchmark -init_hw_device vulkan=vk:0 \
    -hwaccel vulkan -hwaccel_device vk -hwaccel_output_format vulkan -i "$C/$n.hevc" -f null - > "$O/$n.speed.err" 2>&1
  b=$(grep -o 'utime=[0-9.]*s stime=[0-9.]*s rtime=[0-9.]*s' "$O/$n.speed.err" | tail -1 | tr -d 's' | tr '=' ' ')
  usr=$(echo $b | awk '{print $2}'); sys=$(echo $b | awk '{print $4}'); wall=$(echo $b | awk '{print $6}')
  if [ -n "$wall" ]; then
    echo "VK_SPEED $n frames=$sw wall=${wall}s fps=$(echo "scale=1; $sw / $wall" | bc) cpu_cores=$(echo "scale=2; ($usr + $sys) / $wall" | bc) realtime=$(echo "$sw / $wall >= $fps" | bc)"
  else echo "VK_SPEED $n failed: $(tail -2 "$O/$n.speed.err" | tr '\n' ' ')"; fi
done
echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
