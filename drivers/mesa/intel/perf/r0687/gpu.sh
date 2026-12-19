#!/bin/bash
# gpu.sh TIMEOUT_S LOG cmd... — one GPU hold on the MacBook for R-0687 conformance parts.
# Stops (exit 70) if under 3 GB would be free; yields while other lanes wait on run.lock (flock is not FIFO);
# holds run.lock and the cooling (fan-max) request; waits for <= 90 C to start; pauses at 95 C, resumes at 88 C,
# kills the part at 98 C (exit 98); timeout -k (TIMEOUT capped at 1150 s, so a hold stays under 20 min).
# Exit: the command's rc, 70 disk, 75 lock busy, 98 heat abort.
set -u; to=$1; log=$2; shift 2; [ "$to" -gt 1150 ] && to=1150
[ "$(df -k --output=avail / | tail -1)" -ge $((3*1024*1024)) ] || { echo "GPU_DISK_LOW $(df -h / | tail -1)" >> "$log"; exit 70; }
pkg=; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && pkg=$z/temp; done
L=$HOME/command-hardware-test/iris16/run.lock; li=$(stat -c %i "$L")
for y in $(seq 1 480); do grep -q -- "-> FLOCK .*:$li " /proc/locks || break; sleep 15; done
exec 9<"$L"; flock -w 14000 9 || { echo "GPU_LOCK_BUSY" >> "$log"; exit 75; }
exec 8</run/command-cooling.request; flock -s -w 60 8 || echo "WARN no cooling request" >> "$log"
for i in $(seq 1 360); do [ "$(cat $pkg)" -le 90000 ] && break; sleep 5; done
setsid timeout -k 5 "$to" "$@" >> "$log" 2>&1 9<&- 8<&- & p=$!; paused=0; verdict=
while kill -0 $p 2>/dev/null; do t=$(cat $pkg)
  if [ $t -ge 98000 ]; then kill -KILL -- -$p 2>/dev/null; verdict=abort98; echo "GPU_ABORT98 $t" >> "$log"; break; fi
  if [ $paused = 0 ] && [ $t -ge 95000 ]; then kill -STOP -- -$p; paused=1; echo "GPU_PAUSE $t" >> "$log"; fi
  if [ $paused = 1 ] && [ $t -le 88000 ]; then kill -CONT -- -$p; paused=0; echo "GPU_RESUME $t" >> "$log"; fi
  sleep 0.5; done
wait $p; rc=$?; [ "$verdict" = abort98 ] && exit 98; exit $rc
