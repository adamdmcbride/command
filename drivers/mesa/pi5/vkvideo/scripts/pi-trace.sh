#!/bin/bash
# Pi: per-frame decode timings (V3DV_VIDEO_TRACE=1) for CLIP... through GStreamer vulkanh265dec,
# summarised per stage (mean / max ms) plus wall time and CPU. Run under the lock:
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-trace.sh KIT CLIP...
set -u
D=$HOME/claude-vkvideo; K=$D/$1; shift; C=$D/clips; O=$D/trace; mkdir -p $O $D/home
export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
export GST_REGISTRY=$HOME/gst-registry-$(basename "$K").bin
for n in "$@"; do
  TIMEFORMAT="%R %U %S"
  { time V3DV_VIDEO_TRACE=1 timeout -k 10 120 gst-launch-1.0 -q filesrc location=$C/$n.hevc ! h265parse ! vulkanh265dec ! \
      fakesink sync=false > /dev/null 2> $O/$n.trace ; } 2> $O/$n.time
  read -r wall usr sys < $O/$n.time
  fr=$(grep -c "V3DV_VIDEO_TRACE poc=" $O/$n.trace)
  echo "TRACE $n frames=$fr wall=${wall}s fps=$(echo "scale=1; $fr / $wall" | bc) cpu_cores=$(echo "scale=2; ($usr + $sys) / $wall" | bc) new_bufs=$(grep -c "(new)" $O/$n.trace)"
  awk '/V3DV_VIDEO_TRACE/{for(i=2;i<=NF;i++){split($i,a,"=");v=a[2];sub(/\(new\)/,"",v);if(a[1]!="poc"&&a[1]!="bytes"&&a[1]!="in_syncs"){s[a[1]]+=v;c[a[1]]++;if(v>m[a[1]])m[a[1]]=v}}}
       END{for(k in s)printf "  %-6s mean=%7.2f max=%8.2f n=%d\n",k,s[k]/c[k],m[k],c[k]}' $O/$n.trace | sort
done
grep -v V3DV_VIDEO_TRACE $O/*.trace | sort | uniq -c | sort -rn | head -5
echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
