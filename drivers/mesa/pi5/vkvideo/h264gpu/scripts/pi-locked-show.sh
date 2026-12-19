#!/bin/bash
# Pi: one GPU run under the shared lock, fan at max, shown on the real display.
#   pi-locked-show.sh SECONDS SCRIPT [args...]
# R-0684: tests on the Pi are shown on screen. If the KDE session is up
# (plasmashell running), SCRIPT runs inside a Konsole window on kde02 so its
# output is visible; otherwise it runs headless. SCRIPT itself sets the private
# driver kit (see pi-env.sh) only for the processes that need it, so Konsole
# keeps the system libraries. GPU-reset counts are logged before and after;
# an increase writes STOP, which every later run checks.
set -u
secs=$1; shift
D=$HOME/claude-vkvideo/h264gpu
log=$D/resets.log
[ -e "$D/STOP" ] && { echo "STOP file present (earlier GPU reset); not running"; exit 99; }
# Reset counts are taken inside the lock, right around this run, so a reset
# during another lane's turn (while this job waits in the queue) is not
# counted against it. The queue wait is logged separately.
q=$(date +%FT%T)
inner='b=$(dmesg | grep -c "Resetting GPU for hang"); echo "$(date +%FT%T) queued='"$q"' before=$b temp=$(cat /sys/class/thermal/thermal_zone0/temp) cmd=$*" >> "$LOG";
"$@"; rc=$?;
a=$(dmesg | grep -c "Resetting GPU for hang"); echo "$(date +%FT%T) after=$a rc=$rc temp=$(cat /sys/class/thermal/thermal_zone0/temp)" >> "$LOG";
echo "GPURESETS before=$b after=$a rc=$rc"; [ "$a" -gt "$b" ] && { echo "!!! GPU RESET DURING RUN"; touch "$STOPF"; }; exit $rc'
if pgrep -u "$(id -u)" -x plasmashell > /dev/null; then
  flock "$HOME/claude-gpu.lock" command-fan-max -- env -u LD_PRELOAD -u LD_LIBRARY_PATH LOG="$log" STOPF="$D/STOP" \
    WAYLAND_DISPLAY=kde02 XDG_RUNTIME_DIR=/run/command-kde DISPLAY=:0 QT_QPA_PLATFORM=wayland \
    bash -c "$inner" inner timeout -k 10 "$secs" konsole --separate -p tabtitle=h264gpu -e bash "$@"
else
  flock "$HOME/claude-gpu.lock" command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD LOG="$log" STOPF="$D/STOP" \
    bash -c "$inner" inner timeout -k 10 "$secs" bash "$@"
fi
