#!/bin/bash
# Pi: one locked round of the whole dEQP-VK.video.* group (capabilities, profiles, formats,
# synchronization, every codec; what the decoder lacks reports NotSupported) and
# dEQP-VK.memory.mapping.* (the cached memory types now allocated from C++).
# pi-cts.sh resumes, so a second round with the same KIT continues where the budget stopped.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-round5.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1
echo "LOCKED $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C $(grep -i cmafree /proc/meminfo | tr -s ' ')"
timeout -k 10 860 $D/pi-cts.sh $KIT video-$KIT 'dEQP-VK\.video\.' 720
timeout -k 10 280 $D/pi-cts.sh $KIT mem-$KIT 'dEQP-VK\.memory\.mapping\.' 220
echo "DONE $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
