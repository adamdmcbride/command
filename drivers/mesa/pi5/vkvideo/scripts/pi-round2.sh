#!/bin/bash
# Pi: one locked round of the YCbCr CTS for the formats this lane adds or uses
# (G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16 is new in v3dv with this lane;
# G8_B8R8_2PLANE_420_UNORM is the 8-bit decode output). pi-cts.sh resumes, so a
# second round with the same KIT continues where the budget stopped it.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD pi-round2.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1
echo "LOCKED $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
timeout -k 10 800 $D/pi-cts.sh $KIT ycbcr10-$KIT 'dEQP-VK\.ycbcr\..*g10x6_b10x6r10x6_2plane_420_unorm_3pack16' 680
timeout -k 10 350 $D/pi-cts.sh $KIT ycbcr8-$KIT 'dEQP-VK\.ycbcr\..*g8_b8r8_2plane_420_unorm' 230
echo "DONE $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
