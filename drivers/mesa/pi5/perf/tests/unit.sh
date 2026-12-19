#!/bin/bash
# Start one chain as a systemd user unit (survives desktop/session changes):  tests/unit.sh chainN
# The run shows on the Pi screen (tests/show.sh, R-0684); game chains also open the game window itself.
# Results go to ~/claude-perf/runs/<chain>-<MMDD-HHMM>/ (RUN), log in RUN/log. The unit takes the GPU lock only around the chain.
set -eu
c=$1; C=$HOME/claude-perf; R=$C/runs/$c-$(date +%m%d-%H%M); mkdir -p "$R"
systemd-run --user --unit="claude-perf-$c-$(date +%H%M%S)" --collect --same-dir --setenv=RUN="$R" \
  /bin/bash -c "flock $HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 $C/tests/$c.sh > $R/log 2>&1"
u=$(systemctl --user list-units "claude-perf-$c-*" --no-legend | awk '{print $1}' | tail -1)
pid=$(systemctl --user show -p MainPID --value "$u"); touch "$R/log"
"$C/tests/show.sh" "$R/log" "$pid" "$c" >/dev/null 2>&1 || true   # R-0684: visible on the Pi screen
echo "$R"
