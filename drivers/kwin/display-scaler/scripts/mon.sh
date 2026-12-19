#!/bin/bash
# mon.sh PREFIX: Hyprland direct-scanout state x5 and the panel fitter registers, during a probe run.
H="python3 ~/command-hardware-test/cq95/hctl.py"
for i in 1 2 3 4 5; do $H j/monitors | tr -d '\n' | grep -oE '"(directScanout|solitary)[A-Za-z]*": (\[[^]]*\]|[^,]*)' | tr '\n' ' '; echo; sleep 0.3; done >> $1.mon
sudo -n ~/command-hardware-test/cq95/upscale/pfit-reg > $1.pfit 2>&1
sudo -n cat /sys/kernel/debug/dri/0/framebuffer > $1.fbs 2>&1
sudo -n cat /sys/kernel/debug/dri/0/i915_display_info > $1.disp 2>&1
