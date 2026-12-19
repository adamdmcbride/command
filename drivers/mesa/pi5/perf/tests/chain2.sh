#!/bin/bash
# Pi chain 2 (one lock hold): imgw shapes + fragment on sys/d0/p1/d1/d4b, then the P030 probe on sys/d4b.
here=$(dirname "$(readlink -f "$0")"); P=$HOME/claude-perf; o=$P/chain2; mkdir -p $o
echo "chain2 start $(date +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C v3d_clock=$(vcgencmd measure_clock v3d 2>/dev/null)"
"$here/imgw-ab.sh" $o/imgw "frag- img-rgba8-8x8 img-rgba8-4x4" sys=/opt/command-os/mesa-command d0=$P/d0/kit p1=$P/p1/root/opt/command-os/mesa-command d1=$P/d1/kit d4b=$P/d4b/kit > /dev/null
sed 's/ms_queue=[0-9.]* //' $o/imgw/ab.txt
"$here/pi-p030.sh" $o/p030 sys=/opt/command-os/mesa-command d4b=$P/d4b/kit
echo "chain2 end $(date +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
