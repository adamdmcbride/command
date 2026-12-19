#!/bin/bash
# pi-show.sh KIT CMDFILE OUT [SECS_TO_KEEP=20]: owner rule R-0684. Runs pi-probes.sh (GPU lock,
# fan max, per-line timeouts, stop at reset) inside a konsole on the live KDE screen, so the probe
# output is visible. Uses the environment of the running plasmashell; refuses if KDE is not up.
set -u
H=$HOME/claude-hw
ps_pid=$(pgrep -u "$(id -u)" -x plasmashell | head -1)
[ -n "$ps_pid" ] || { echo "SHOW no plasmashell: not run"; exit 3; }
W=$(tr "\0" "\n" < /proc/$ps_pid/environ | sed -n "s/^WAYLAND_DISPLAY=//p")
X=$(tr "\0" "\n" < /proc/$ps_pid/environ | sed -n "s/^XDG_RUNTIME_DIR=//p")
keep=${4:-20}
env WAYLAND_DISPLAY="$W" XDG_RUNTIME_DIR="$X" QT_QPA_PLATFORM=wayland konsole --separate --nofork \
  -p tabtitle="claude-hw $(basename "$2")" -e bash -c "
  echo \"hw lane probes: $(basename "$2") with $(basename "$1") (waits for the GPU lock)\"
  PROBE_TIMEOUT=\${PROBE_TIMEOUT:-10} $H/pi-probes.sh \"$1\" \"$2\" \"$3\"
  for f in \"$3\"/[0-9]*.txt; do cat \"\$f\"; done | cut -c1-160
  sleep $keep"
cat "$3/verdict" 2>/dev/null
