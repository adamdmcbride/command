#!/bin/bash
# M3: copy a staged kit from the M5 work dir to the Mac.  ship-kit.sh STAGE_SUBDIR KITNAME
set -euo pipefail
ST=${1:?stage subdir under work/claude-intel-gl}; K=${2:?kit name}
ssh m5 "cd ~/Developer/command-build/command-os/work/claude-intel-gl/$ST/opt/command-os/intel-gl && tar -cf - ." \
 | ssh -F ~/.ssh/command_mbp.conf command-mbp "rm -rf ~/claude-intel-gl/$K && mkdir -p ~/claude-intel-gl/$K && tar -xf - -C ~/claude-intel-gl/$K && cd ~/claude-intel-gl/$K && { [ ! -e share/glvnd/egl_vendor.d/50_mesa.json ] || { sed -i 's#/opt/command-os/intel-gl/lib/libEGL_mesa.so.0#'\$HOME/claude-intel-gl/$K'/lib/libEGL_mesa.so.0#' share/glvnd/egl_vendor.d/50_mesa.json; cat share/glvnd/egl_vendor.d/50_mesa.json; }; }; du -sh ."
