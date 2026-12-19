#!/bin/bash
# Pi: tools/lost exactly once, alone under the lock, after the Pi session's kwin A/Bs ("restored" line);
# then report KDE state. Never retried.
set -u
# kwin aborts on any GPU reset and KDE needs restoring by hand: run only when the coordinator has
# arranged a slot with the Pi session standing by (go-file ~/claude-vk14/GO-RESET), never automatically
[ -e ~/claude-vk14/GO-RESET ] || { echo "LOST held: no ~/claude-vk14/GO-RESET (coordinated reset slot)"; exit 0; }
# start only when the Pi session has written "restored" AND the desktop is back (plasmashell running)
until grep -q "^restored" ~/claude-pi/logs/es-kwin.out 2>/dev/null && pgrep -x plasmashell >/dev/null; do sleep 30; done
# my queue rule: wait for my v118 chain (which ends with the FFV1 repro) to finish
while pgrep -f "claude-vk14/v118|ffv1-repro.sh" >/dev/null; do sleep 30; done
# re-check the desktop right before the lock
pgrep -x plasmashell >/dev/null || { echo "LOST not run: plasmashell not running"; exit 0; }
echo "LOST start $(date +%T) resets_before=$(dmesg | grep -c 'Resetting GPU')"
cd ~/claude-vk14/v113 && sha256sum -c --quiet --ignore-missing SHA256SUMS >/dev/null 2>&1 || echo "LOST kit checksum mismatch"
H=$(mktemp -d)
flock ~/claude-gpu.lock command-fan-max -- timeout -k 5 120 env -u LD_PRELOAD HOME=$H VKT_GPU=1 MESA_SHADER_CACHE_DISABLE=true \
  ./lost ./libvulkan_broadcom.so ./spv > lost.gpu.out 2>&1; echo "LOST rc=$?"
rm -rf $H
cat lost.gpu.out | tail -6
echo "LOST end $(date +%T) resets_after=$(dmesg | grep -c 'Resetting GPU')"; dmesg -T | grep "Resetting GPU" | tail -2
sleep 10
echo "KDE kwin_wayland=$(pgrep -x kwin_wayland | tr '\n' ' ') plasmashell=$(pgrep -x plasmashell | tr '\n' ' ') kde02=$(test -e /run/command-kde/kde02 && echo exists || echo MISSING)"
