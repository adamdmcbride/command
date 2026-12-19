#!/bin/bash
# R-0670 display-scaler probe on the Iris under Hyprland. iris-run.sh TAG "KMSMODE PROBEMODE WORLD LOAD" ...
set -u; cd "$(dirname "$0")"; tag=$1; shift; R=$PWD/runs/$tag; mkdir -p $R
exec 9<$HOME/command-hardware-test/iris16/run.lock; flock -w 3600 9 || exit 44
exec 8</run/command-cooling.request; flock -s 8
m=~/.local/share/command-os/iris/mesa27-7fb148e3-native-v; export LD_LIBRARY_PATH=$m/lib64 VK_DRIVER_FILES=$m/hasvk.json VK_ICD_FILENAMES=$m/hasvk.json
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 HOME=$PWD/home-$tag; mkdir -p $HOME
H="python3 ~/command-hardware-test/cq95/hctl.py"
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
HY=$(pgrep -x Hyprland | head -1)
log(){ echo "$(date +%T) $*" | tee -a $R/log; }
C=/sys/class/drm/card0; MHZ=${MHZ:-800}; old="$(cat $C/gt_min_freq_mhz) $(cat $C/gt_max_freq_mhz) $(cat $C/gt_boost_freq_mhz)"
pin(){ echo $MHZ | sudo -n tee $C/gt_max_freq_mhz $C/gt_boost_freq_mhz >/dev/null; echo $MHZ | sudo -n tee $C/gt_min_freq_mhz >/dev/null; }
unpin(){ set -- $old; echo $1 | sudo -n tee $C/gt_min_freq_mhz >/dev/null; echo $2 | sudo -n tee $C/gt_max_freq_mhz >/dev/null; echo $3 | sudo -n tee $C/gt_boost_freq_mhz >/dev/null; }
restore(){ unpin; $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null; $H eval 'hl.config({render={direct_scanout=0}})' >/dev/null; log "restored clocks $(cat $C/gt_min_freq_mhz)/$(cat $C/gt_max_freq_mhz)"; }
trap restore EXIT; trap 'exit 70' HUP INT TERM
cool(){ for i in $(seq 1 120); do [ "$(cat $pkg/temp)" -le 58000 ] && break; sleep 2; done; }
pin; log "hyprland=$HY clock pinned $MHZ MHz (was $old) act=$(cat $C/gt_act_freq_mhz)"
for spec in "$@"; do set -- $spec; kms=$1 m=$2 wsz=$3 load=$4 ds=${5:-1}; id=$kms-$m-$wsz-l$load-ds$ds
  $H eval "hl.monitor({ output = \"eDP-1\", mode = \"$kms@60\", position = \"0x0\", scale = 1 })" >/dev/null; sleep 3
  $H eval "hl.config({render={direct_scanout=$ds}})" >/dev/null; sleep 1
  cool; log "start $id temp=$(cat $pkg/temp)"
  ./scanout-probe --mode $m --world $wsz --load $load --warm ${WARM:-90} --frames ${FRAMES:-360} \
    --at-start "echo \$(date +%s%N) \$(cat /sys/class/drm/card0/power/rc6_residency_ms) > $R/$id.r0" --at-end "echo \$(date +%s%N) \$(cat /sys/class/drm/card0/power/rc6_residency_ms) > $R/$id.r1" \
    --at-mid "$PWD/mon.sh $R/$id &" > $R/$id.out 2>&1 & p=$!
  peak=0; while kill -0 $p 2>/dev/null; do t=$(cat $pkg/temp); [ $t -gt $peak ] && peak=$t; [ $t -ge 85000 ] && { kill $p; log "GUARD stop $id at $t"; }; sleep 0.5; done; wait $p; rc=$?
  busy=$(python3 -c "a=open('$R/$id.r0').read().split(); b=open('$R/$id.r1').read().split(); w=(int(b[0])-int(a[0]))/1e6; print(round(100*(1-(int(b[1])-int(a[1]))/w),1), round(w*(1-(int(b[1])-int(a[1]))/w)/${FRAMES:-360},3))" 2>/dev/null)
  log "end $id rc=$rc peak=$peak $(grep -h PROBE_ $R/$id.out | tr "\n" " ") rc6_busy_pct_and_ms_per_frame=$busy scanout=$(sort $R/$id.mon | uniq -c | tr '\n' ' ') pfit=$(tr '\n' ' ' < $R/$id.pfit | cut -c1-120)"
done
