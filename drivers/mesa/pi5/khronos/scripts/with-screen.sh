#!/bin/bash
# Owner rules R-0684/R-0685: runs on the real display. with-screen.sh [--term <title>] <cmd...>
# Command OS KDE: through /usr/local/bin/command-kde-run (the session's supported launcher). Elsewhere (MacBook
# Hyprland until its next Command.efi) the session is read from the desktop process's environment.
# Either way programs connect with an absolute WAYLAND_DISPLAY and run with a private XDG_RUNTIME_DIR.
# With --term the command has nothing to draw: its output goes to a log and a konsole window on that screen
# follows the log (closed afterwards).
set -u
PRIV=$HOME/claude-khronos/run-screen; mkdir -p -m 700 $PRIV
if [ -x /usr/local/bin/command-kde-run ]; then
  # Command OS KDE (Pi now, MacBook with the next Command.efi): the session's one supported launcher. It reads
  # /run/command-kde/session.env; we only override XDG_RUNTIME_DIR (private) and WAYLAND_DISPLAY (absolute).
  /usr/local/bin/command-kde-run --wait true || { echo "SCREEN refused: command-kde-run: KDE not running"; exit 97; }
  L=(/usr/local/bin/command-kde-run --wait env XDG_RUNTIME_DIR=$PRIV WAYLAND_DISPLAY=/run/command-kde/kde02 QT_QPA_PLATFORM=wayland)
else
  W=; R=; D=
  for comp in plasmashell Hyprland; do
    for p in $(pgrep -u "$(id -u)" -x $comp); do
      [ -r /proc/$p/environ ] || continue
      W=$(tr '\0' '\n' 2>/dev/null < /proc/$p/environ | sed -n 's/^WAYLAND_DISPLAY=//p')
      R=$(tr '\0' '\n' 2>/dev/null < /proc/$p/environ | sed -n 's/^XDG_RUNTIME_DIR=//p')
      D=$(tr '\0' '\n' 2>/dev/null < /proc/$p/environ | sed -n 's/^DBUS_SESSION_BUS_ADDRESS=//p')
      # A compositor has no WAYLAND_DISPLAY of its own (Hyprland): use the wayland-N socket it created in R.
      [ -z "$W" ] && [ -n "$R" ] && [ $comp = Hyprland ] && W=$(ls "$R" | grep -m1 -E '^wayland-[0-9]+$')
      [ -n "$W" ] && [ -n "$R" ] && break 2
    done
  done
  # plasmashell running but its environ unreadable (non-dumpable after a restart): read-only look for the KDE
  # socket in the Command OS KDE runtime dir, then the user runtime dir.
  if [ -z "$W" ] && pgrep -u "$(id -u)" -x plasmashell > /dev/null; then
    for R in /run/command-kde /run/user/$(id -u); do
      W=$(find $R -maxdepth 1 -type s \( -name 'kde[0-9]*' -o -name 'wayland-[0-9]*' \) -printf '%f\n' 2>/dev/null | sort | head -1)
      [ -n "$W" ] && break
    done
  fi
  [ -n "$W" ] && [ -n "$R" ] || { echo "SCREEN refused: no plasmashell or Hyprland session found"; exit 97; }
  case $W in /*) S=$W;; *) S=$R/$W;; esac
  [ -S "$S" ] || { echo "SCREEN refused: $S is not a socket"; exit 96; }
  # Coordinator rule (2026-12-19, after kde02 was deleted on the Pi): nothing of ours writes to or deletes from
  # the desktop's runtime dir. Clients only connect: WAYLAND_DISPLAY is the absolute socket path, and every
  # process here gets a private XDG_RUNTIME_DIR, so lock files, IPC sockets (Monado) and caches land there.
  export XDG_RUNTIME_DIR=$PRIV
  [ -n "${D:-}" ] && export DBUS_SESSION_BUS_ADDRESS=$D
  export WAYLAND_DISPLAY=$S QT_QPA_PLATFORM=wayland
  L=(env)
fi
TERM_TITLE=
if [ "${1:-}" = --term ]; then TERM_TITLE=$2; shift 2; fi
if [ -z "$TERM_TITLE" ]; then exec "${L[@]}" "$@"; fi
LOG=$HOME/claude-khronos/logs/screen-$$.log; : > $LOG
# The terminal uses the system driver (env -u the private driver vars): only the test runs on the test kit.
env -u LD_LIBRARY_PATH -u VK_ICD_FILENAMES -u VK_DRIVER_FILES -u LIBGL_DRIVERS_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES \
  -u OCL_ICD_VENDORS -u MESA_LOADER_DRIVER_OVERRIDE \
  setsid "${L[@]}" konsole --hide-menubar -p tabtitle="$TERM_TITLE" -e tail -n +1 -f $LOG > /dev/null 2>&1 & TP=$!
"${L[@]}" "$@" 2>&1 | tee -a $LOG; RC=${PIPESTATUS[0]}
sleep 5; kill -TERM -$TP 2>/dev/null; rm -f $LOG
exit $RC
