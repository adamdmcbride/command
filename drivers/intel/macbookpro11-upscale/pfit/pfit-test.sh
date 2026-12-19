#!/bin/bash
# R-0659: hardware panel fitter filter test at 1920x1080 (eDP native 2560x1600)
set -uo pipefail
cd ~/command-hardware-test/cq95
exec 9<../iris16/run.lock; flock -w 600 9 || exit 44
export XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1
H="python3 hctl.py"; L=upscale/pfit-test.log; log(){ echo "$(date +%T) $*" | tee -a $L; }
restore(){ systemctl --user stop claude-pfit-view 2>/dev/null; $H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null; sleep 2; log "restored $(sudo -n upscale/pfit-reg show | head -1)"; }
trap restore EXIT
sleep 15
$H eval 'hl.monitor({ output = "eDP-1", mode = "1920x1080@60", position = "0x0", scale = 1 })' >/dev/null; sleep 3
log "mode $($H j/monitors | tr -d '\n' | grep -oE '"(width|height|scale)": [^,]*' | head -3 | tr '\n' ' ')"
systemd-run --user --collect --unit=claude-pfit-view -E WAYLAND_DISPLAY=wayland-1 -E XDG_RUNTIME_DIR=/run/user/1000 gwenview -f $PWD/upscale/pfit-test-1080.png >/dev/null 2>&1; sleep 5
log "$(sudo -n upscale/pfit-reg show | grep -v 'ctl=00000000')"
for f in 1 2 1 3 1 2; do
  log "$(sudo -n upscale/pfit-reg filter $f | tail -1)"
  [ $f = 2 ] && [ "$(grep -c 'filter=2' $L)" -ge 2 ] && sleep 15 || sleep 10
done
log "$(sudo -n upscale/pfit-reg show | grep -v 'ctl=00000000')"
log PFIT_DONE
