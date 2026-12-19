#!/bin/bash
# Pi chain 4 (one lock hold): RCL dump of the P030 probe (2 frames, 1 and 2 draws) on d4b, then game shader
# capture and counter sets A and B on the system prefix.
here=$(dirname "$(readlink -f "$0")"); P=$HOME/claude-perf; o=$P/chain4; mkdir -p $o
echo "chain4 start $(date +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
P030ENV="V3D_DEBUG=cl_no_bin" P030ARGS="2 2" P030DRAWS="1 2" P030KEEP="." "$here/pi-p030.sh" $o/p030cl d4b=$P/d4b/kit > /dev/null 2>&1
for f in $o/p030cl/d4b-d*.txt; do echo "RCL $(basename $f) lines=$(wc -l < $f) $(grep -oiE 'LOAD_TILE_BUFFER_GENERAL|STORE_TILE_BUFFER_GENERAL|CLEAR_TILE_BUFFERS|TILE_RENDERING_MODE_CFG_COMMON' $f | sort | uniq -c | tr '\n' ' ')"; done
"$P/scripts/pi-prof.sh" /opt/command-os/mesa-command $o/prof cap A B
echo "chain4 end $(date +%T) temp=$(( $(cat /sys/class/thermal/thermal_zone0/temp)/1000 ))C"
