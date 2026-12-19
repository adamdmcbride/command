#!/bin/bash
# R-0684: show a run on the Pi's real screen. Opens a Konsole window in the live KDE session that follows LOG
# until PID exits, then stays 120 s. Started outside the GPU lock; does nothing (exit 0) if KDE is not up.
#   show.sh LOG PID TITLE
# Uses the Pi session's command-kde-run (settings from /run/command-kde/session.env). Nothing here reads KDE's
# /proc or writes to /run/command-kde. konsole gets no Mesa test variables (it would fail to load Qt's wayland plugin).
log=$1; pid=$2; title=${3:-claude-perf}
[ -r /run/command-kde/session.env ] && [ -S /run/command-kde/kde02 ] || { echo "show: KDE is not running, no window"; exit 0; }
env -u LD_LIBRARY_PATH -u LIBGL_DRIVERS_PATH -u GBM_BACKENDS_PATH -u __EGL_VENDOR_LIBRARY_FILENAMES -u VK_DRIVER_FILES \
  -u VK_ICD_FILENAMES -u V3D_DEBUG -u MESA_LOADER_DRIVER_OVERRIDE -u LD_PRELOAD \
  /usr/local/bin/command-kde-run konsole --separate -p tabtitle="$title" \
  -e bash -c "tail -n +1 -f '$log' --pid=$pid; echo; echo '[$title finished]'; sleep 120"
