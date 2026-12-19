#!/bin/bash
# Pi, outside the GPU lock: every 3 minutes look for new "Resetting GPU for hang" lines in the kernel log; on a new
# one, snapshot the Pi session's v3d trace instance (the one sudo use allowed) and summarise each reset: the last
# v3d_submit_* events before v3d_reset_begin, and the lane files written around that time.
#   reset-watch.sh HOURS        (nohup; writes ~/claude-perf/traces/)
set -u
T=$HOME/claude-perf/traces; mkdir -p "$T"; end=$(( $(date +%s) + ${1:-8} * 3600 ))
last=$(journalctl -k -b --no-pager -o short-unix | grep "Resetting GPU" | tail -1 | awk '{print $1}'); last=${last:-0}
echo "watch start $(date +%T) last_reset=$last" >> "$T/watch.log"
while [ "$(date +%s)" -lt "$end" ]; do
  sleep 180
  new=$(journalctl -k -b --no-pager -o short-unix | grep "Resetting GPU" | awk -v l="$last" '$1 > l {print $1}')
  [ -z "$new" ] && continue
  ts=$(date +%Y%m%d-%H%M%S); f=$T/$ts.txt
  sudo -n cat /sys/kernel/tracing/instances/v3d-hangs/trace > "$f" 2>> "$T/watch.log"
  for r in $new; do echo "RESET $(date -d @${r%.*} +%T)" >> "$T/summary.txt"; done
  # lock holder now (file times only show when a run finished writing; the trace's submitting pids decide)
  for p in $(pgrep -x flock); do c=$(pgrep -P "$p" | head -1); [ -n "$c" ] && echo "  holder $(ps -o lstart= -p "$c") $(tr '\0' ' ' < /proc/$p/cmdline | cut -c1-220)" >> "$T/summary.txt"; done
  python3 -I "$HOME/claude-perf/scripts/reset-trace.py" "$f" > "$f.sum" 2>&1; cat "$f.sum" >> "$T/summary.txt"
  for pid in $(grep -o 'task=[^ ]*-[0-9]*' "$f.sum" | sed 's/.*-//' | sort -u); do
    echo "  pid $pid: $(tr '\0' ' ' < /proc/$pid/cmdline 2>/dev/null | cut -c1-200) cwd=$(readlink /proc/$pid/cwd 2>/dev/null)" >> "$T/summary.txt"; done
  last=$(echo "$new" | tail -1)
done
echo "watch end $(date +%T)" >> "$T/watch.log"
