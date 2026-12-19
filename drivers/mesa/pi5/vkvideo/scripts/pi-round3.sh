#!/bin/bash
# Pi: synchronization CTS as a regression check for this lane's queue, semaphore and
# queue-family changes, in one locked run. The full dEQP-VK.synchronization* set is
# 146k cases; this runs a fixed sample (built once, sorted, deterministic):
#   all of synchronization.timeline_semaphore.*, basic.*timeline*, smoke.*,
#   implicit.timeline_semaphore.*; every 5th signal_order.*; every 8th op.single_queue.*
#   and op.multi_queue.* (the decode queue family is a second family);
#   every 40th cross_instance.dedicated.* (external fd/sync-fd sharing);
#   synchronization2: smoke.*, basic.*, every 4th timeline_semaphore.*.
# pi-cts.sh resumes, so a second run with the same KIT continues the sample.
# Fails are re-run against the installed Command OS r26 driver (kit-sys: icd.json only,
# pointing at /opt/command-os/graphics/current) to tell a regression of this lane's
# changes from a failure the driver already had.
#   flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD \
#     timeout -k 10 1140 pi-round3.sh KIT
set -u
D=$HOME/claude-vkvideo; KIT=$1; src=$HOME/cts-combined/suite
O=$D/cts-sync-$KIT; mkdir -p $O
echo "LOCKED $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
if [ ! -s $O/cases.txt ]; then
  all=$(mktemp)
  cat $src/vk-default/*.txt $src/vk-default/*/*.txt 2>/dev/null | grep -E '^dEQP-VK\.synchronization2?\.' | sort -u > $all
  every() { grep -E "$1" $all | awk -v n=$2 'n == 1 || NR % n == 1'; }
  { every '^dEQP-VK\.synchronization\.timeline_semaphore\.' 1
    every '^dEQP-VK\.synchronization\.basic\..*timeline' 1
    every '^dEQP-VK\.synchronization2?\.smoke\.' 1
    every '^dEQP-VK\.synchronization\.implicit\.timeline_semaphore\.' 1
    every '^dEQP-VK\.synchronization\.signal_order\.' 5
    every '^dEQP-VK\.synchronization\.op\.single_queue\.' 8
    every '^dEQP-VK\.synchronization\.op\.multi_queue\.' 8
    every '^dEQP-VK\.synchronization\.cross_instance\.dedicated\.' 40
    every '^dEQP-VK\.synchronization2\.basic\.' 1
    every '^dEQP-VK\.synchronization2\.timeline_semaphore\.' 4
  } | sort -u > $O/cases.txt
  rm -f $all
fi
timeout -k 10 900 $D/pi-cts.sh $KIT sync-$KIT 'unused' 780
bad=$(grep -E ' (Fail|Crash|InternalError|Timeout)$' $O/results.txt | cut -d' ' -f1)
if [ -n "$bad" ]; then
  R=$D/cts-syncnovideo-$KIT; mkdir -p $R; echo "$bad" | sort -u > $R/cases.txt
  mkdir -p $D/kit-sys
  cp /usr/share/vulkan/icd.d/command-os-broadcom.aarch64.json $D/kit-sys/icd.json
  timeout -k 10 200 $D/pi-cts.sh kit-sys syncnovideo-$KIT 'unused' 120
fi
echo "DONE $(date +%T) TEMP $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))C"
