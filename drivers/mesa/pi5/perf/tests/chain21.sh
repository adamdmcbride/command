#!/bin/bash
# Pi chain 21 (R-0681 probe, R-0686 Gaming Mode): the game with no forced renderer (RENDER_DRIVER=auto: Godot's own
# project settings), godot-clock3, on d17 and on the Vulkan lane's v133 (its private ICD). Records the start, the
# renderer Godot reports, the first errors and frame times if it runs. oldgl is chain21b.
C=$HOME/claude-perf; O=${RUN:-$C/chain21}; mkdir -p $O
for k in d17 v133; do [ -e $O/STOP ] && { echo "STOP present"; exit 0; }
  icd=; [ $k = v133 ] && icd=$HOME/claude-vk14/v133/icd.json
  GODOT=$HOME/claude-pi/bin/godot-clock3 RENDER_DRIVER=auto $C/tests/gm.sh clock3-$k $C/pfx-d17 $O $icd
  grep -m6 -hiE "OpenGL API|Vulkan API|Vulkan [0-9]|renderer|error|incomplete|signal" $O/clock3-$k/desktops/gaming-mode/game.log 2>/dev/null | cut -c1-300
done
