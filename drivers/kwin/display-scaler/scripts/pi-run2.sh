#!/bin/bash
# R-0670 display-scaler probe on the Pi 5 under the live KWin session. Short locked run.
# pi-run.sh TAG "MODE WORLD LOAD" ...
set -u; cd "$(dirname "$0")"; tag=$1; shift; R=runs/$tag; mkdir -p $R
export XDG_RUNTIME_DIR=/run/command-kde WAYLAND_DISPLAY=kde02 HOME=$PWD/home-$tag; mkdir -p $HOME
K=$(pgrep -x kwin_wayland | while read p; do grep -q -- --drm /proc/$p/cmdline && echo $p; done | head -1)
fan(){ command-fan-max status; }
log(){ echo "$(date +%T) $*" | tee -a $R/log; }
log "kwin=$K $(fan)"
[ "$tag" = r5 ] && set -- "$@" "split 1280x720 3" "shader 1280x720 3"
for spec in "$@"; do set -- $spec; m=$1 wsz=$2 load=$3; id=$m-$wsz-l$load; t=$(cat /sys/class/thermal/thermal_zone0/temp)
  log "start $id temp=$t $(fan)"
  ./kwin-trace.sh on
  timeout 90 ./scanout-probe --mode $m --world $wsz --load $load --warm ${WARM:-90} --frames ${FRAMES:-360} \
    --at-start "sudo -n python3 $PWD/gpu_ns.py $K > $R/$id.k0" --at-end "sudo -n python3 $PWD/gpu_ns.py $K > $R/$id.k1" \
    --at-mid "sudo -n cat /sys/kernel/debug/dri/2/state > $R/$id.state; $(echo 'command-fan-max status') >> $R/$id.fan" > $R/$id.out 2>&1; rc=$?
  ./kwin-trace.sh dump $R/$id.trace; ./kwin-trace.sh off; log "trace $id: $(tr -s " " < $R/$id.trace | tr "\n" ";")"
  k=$(( ($(cat $R/$id.k1 2>/dev/null || echo 0) - $(cat $R/$id.k0 2>/dev/null || echo 0)) ))
  frames=${FRAMES:-360}
  log "end $id rc=$rc $(grep -h PROBE_ $R/$id.out | tr "\n" " ") kwin_gpu_ms=$(python3 -c "print(round($k/1e6/$frames,3))")"
  python3 - $R/$id.state <<'PY' | tee -a $R/log
import sys,re
s=open(sys.argv[1]).read() if __import__('os').path.exists(sys.argv[1]) else ''
for b in re.split(r'(?=^plane\[)', s, flags=re.M):
    if 'crtc=crtc' not in b: continue
    g=lambda k: (re.search(k+r'=([^\n]*)', b) or [None,'?'])[1]
    print('  plane', b.split(']')[0][6:], 'fmt', g('format').split()[0], 'fb', g(r'\tsize'), 'src', g('src-pos'), 'dst', g('crtc-pos'), 'by', g('allocated by'))
PY
  sleep 2
done
log "fan after $(fan)"
