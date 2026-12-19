#!/bin/bash
# Pi: find where 4K GStreamer decode time goes. Runs each CLIP REPS times through
# vulkanh265dec with V3DV_VIDEO_TRACE (per-frame stage times and absolute timestamps; run 1
# at level 2, which also times the TFU copy but waits for it, so it serialises decode and
# copy; later runs at level 1, which leaves them overlapped), then reports per run: fps, CPU, stage means, and the frame-to-frame gaps
# that no traced stage explains. Run under the lock:
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-stall.sh KIT REPS CLIP...
set -u
D=$HOME/claude-vkvideo; K=$D/$1; R=$2; shift 2; C=$D/clips; O=$D/stall; mkdir -p $O $D/home
export HOME=$D/home VK_DRIVER_FILES=$K/icd.json VK_ICD_FILENAMES=$K/icd.json LD_LIBRARY_PATH=$K
export GST_REGISTRY=$HOME/gst-registry-$(basename "$K").bin
for n in "$@"; do
 for r in $(seq 1 $R); do
  TIMEFORMAT="%R %U %S"
  lv=1; [ "$r" = 1 ] && lv=2
  { time V3DV_VIDEO_TRACE=$lv timeout -k 10 120 gst-launch-1.0 -q filesrc location=$C/$n.hevc ! h265parse ! vulkanh265dec ! \
      fakesink sync=false > /dev/null 2> $O/$n.$r.trace ; } 2> $O/$n.$r.time
  read -r wall usr sys < $O/$n.$r.time
  awk -v name="$n" -v run="$r" -v lv="$lv" -v wall="$wall" -v usr="$usr" -v sys="$sys" '
    /V3DV_VIDEO_TRACE at=.* poc=/ { for(i=2;i<=NF;i++){split($i,a,"=");v=a[2];sub(/\(new\)/,"",v);f[a[1]]=v}
        n++; if (n>1) { gap=f["at"]-last_end; gaps+=gap; if(gap>maxgap)maxgap=gap; if(gap>50)big++ }
        dec+=f["pick"]+f["queue"]+f["out"]+f["cap"]+f["req"]; cap+=f["cap"]
        last_end=f["at"]+f["pick"]+f["queue"]+f["out"]+f["cap"]+f["req"]; if(n==1)first=f["at"] }
    /V3DV_VIDEO_TRACE at=.* tfu=/ { split($3,a,"="); tfu+=a[2]; nt++; if(a[2]>maxtfu)maxtfu=a[2]; split($2,b,"="); last_end=b[2]+a[2] }
    /V3DV_VIDEO_TRACE at=.* in_syncs=/ { split($4,a,"="); w+=a[2] }
    END { span=last_end-first; printf "STALL %s run=%d trace=%d frames=%d wall=%ss fps=%.1f cpu=%.2f span_ms=%.0f decode_ms=%.2f cap_ms=%.2f tfu_ms=%.2f(max %.1f) insync_ms=%.2f gap_ms=%.2f(max %.1f, >50ms: %d)\n",
          name, run, lv, n, wall, n/wall, (usr+sys)/wall, span, dec/n, cap/n, (nt?tfu/nt:0), maxtfu, w/n, (n>1?gaps/(n-1):0), maxgap, big }' $O/$n.$r.trace
 done
done
grep -hv V3DV_VIDEO_TRACE $O/*.trace | sort | uniq -c | sort -rn | head -5
echo "TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
