#!/bin/bash
# wldebug.sh MODE WORLD: 40 frames with WAYLAND_DEBUG, keep the dmabuf feedback and buffer params lines
cd "$(dirname "$0")"; exec 9<$HOME/command-hardware-test/iris16/run.lock; flock -w 3600 9 || exit 44; exec 8</run/command-cooling.request; flock -s 8
m=~/.local/share/command-os/iris/mesa27-7fb148e3-native-v
H="python3 ~/command-hardware-test/cq95/hctl.py"
$H eval 'hl.monitor({ output = "eDP-1", mode = "1920x1080@60", position = "0x0", scale = 1 })' >/dev/null; sleep 3; $H eval 'hl.config({render={direct_scanout=1}})' >/dev/null
env LD_LIBRARY_PATH=$m/lib64 VK_DRIVER_FILES=$m/hasvk.json XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-1 HOME=$PWD/home-wl WAYLAND_DEBUG=client \
  ./scanout-probe --mode $1 --world $2 --load 1 --warm 20 --frames 40 --at-mid "$PWD/mon.sh $PWD/runs/wl-$1" 2>&1 | grep -E "tranche|main_device|format_table|params.*add|create_immed|PROBE_" | sort | uniq -c | sort -rn | head -40 > runs/wl-$1.txt
$H eval 'hl.monitor({ output = "eDP-1", mode = "preferred", position = "auto", scale = "auto" })' >/dev/null; $H eval 'hl.config({render={direct_scanout=0}})' >/dev/null
