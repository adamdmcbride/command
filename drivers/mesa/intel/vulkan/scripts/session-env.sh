#!/bin/bash
# source session-env.sh : sets WAYLAND_DISPLAY/XDG_RUNTIME_DIR (and DISPLAY if the session has one)
# from the live desktop compositor's own environment (R-0684/R-0685: KDE plasmashell/kwin, or
# Hyprland's Xwayland/shell children). Sets SESSION_OK=1 when a live Wayland socket is found.
SESSION_OK=0
for c in plasmashell kwin_wayland Xwayland quickshell waybar; do
  for p in $(pgrep -u "$(id -u)" -x "$c"); do
    e=$(tr '\0' '\n' < /proc/$p/environ 2>/dev/null)
    w=$(sed -n 's/^WAYLAND_DISPLAY=//p' <<< "$e" | head -1)
    r=$(sed -n 's/^XDG_RUNTIME_DIR=//p' <<< "$e" | head -1); r=${r:-/run/user/$(id -u)}
    d=$(sed -n 's/^DISPLAY=//p' <<< "$e" | head -1)
    if [ -n "$w" ] && [ -S "$r/$w" ]; then
      export WAYLAND_DISPLAY=$w XDG_RUNTIME_DIR=$r; [ -n "$d" ] && export DISPLAY=$d
      SESSION_OK=1; break 2
    fi
  done
done
