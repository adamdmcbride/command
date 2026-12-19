#!/bin/bash
# Pi chain 3 (one lock hold): imgw3 new cases (shared memory without barrier, non-16 workgroups) on sys and d3,
# then the compute CTS list on d3 (sys after, in its own job).
here=$(dirname "$(readlink -f "$0")"); P=$HOME/claude-perf; o=$P/chain3; mkdir -p $o
echo "chain3 start $(date +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
IMGW_BIN=imgw3 "$here/imgw-ab.sh" $o/imgw "shm- img-rgba8-8x3 img-rgba8-5x5 img-rgba8-12x12 img-rgba16f-8x3 img-rgba16f-5x5 img-rgba16f-12x12 img-rgba8-8x8" sys=/opt/command-os/mesa-command d3=$P/d3/kit > /dev/null
sed 's/ms_queue=[0-9.]* //' $o/imgw/ab.txt
"$here/pi-cts-vk.sh" $P/lists/compute.txt $o/cts d3=$P/d3/kit
echo "chain3 end $(date +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
