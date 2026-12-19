#!/bin/bash
# Pi, coordinated reset slot (vk14 lane goes second): tools/lost once, then the FFV1 repro once,
# each capped at one GPU reset, with KDE (plasmashell) checks between. Run as a systemd --user unit.
set -u
L=~/claude-vk14/reset-slot.log; exec >>"$L" 2>&1
log() { echo "$(date +%T) $*"; }
resets() { dmesg | grep -c "Resetting GPU"; }
kde() { echo "kwin_wayland=$(pgrep -x kwin_wayland | tr '\n' ' ')plasmashell=$(pgrep -x plasmashell | tr '\n' ' ')kde02=$(test -e /run/command-kde/kde02 && echo exists || echo MISSING)"; }
wait_kde() { for i in $(seq ${1:-60}); do pgrep -x plasmashell >/dev/null && return 0; sleep 2; done; return 1; }
log "slot waiting: GO-RESET, ~/claude-opencl/RESET-SLOT-DONE, plasmashell"
until [ -e ~/claude-vk14/GO-RESET ] && [ -e ~/claude-opencl/RESET-SLOT-DONE ] && pgrep -x plasmashell >/dev/null; do sleep 10; done
log "slot start resets=$(resets) $(kde)"

# 1. tools/lost (kit v113: has 0050), alone under the lock
r0=$(resets); H=$(mktemp -d)
( cd ~/claude-vk14/v113 && flock ~/claude-gpu.lock command-fan-max -- timeout -k 5 120 env -u LD_PRELOAD HOME=$H VKT_GPU=1 \
    MESA_SHADER_CACHE_DISABLE=true ./lost ./libvulkan_broadcom.so ./spv > lost.gpu.out 2>&1; echo "LOST rc=$?" )
rm -rf $H; tail -n 4 ~/claude-vk14/v113/lost.gpu.out
log "LOST resets=$(( $(resets) - r0 ))"; sleep 5
if wait_kde 60; then sleep 5; log "after LOST KDE back: $(kde)"; else log "after LOST KDE NOT BACK: $(kde); FFV1 skipped"; rm -f ~/claude-vk14/GO-RESET; touch ~/claude-vk14/RESET-SLOT-DONE; log "slot end"; exit 0; fi

# 2. FFV1 repro (kit v118: has the exportable-semaphore fallback), stops at the first reset
r0=$(resets)
RESET_SLOT=1 bash ~/claude-vk14/ffv1/ffv1-repro.sh v118
log "FFV1 resets=$(( $(resets) - r0 ))"; sleep 5
if wait_kde 60; then sleep 5; log "after FFV1 KDE back: $(kde)"; else log "after FFV1 KDE NOT BACK: $(kde)"; fi
rm -f ~/claude-vk14/GO-RESET; touch ~/claude-vk14/RESET-SLOT-DONE
log "slot end resets=$(resets)"
