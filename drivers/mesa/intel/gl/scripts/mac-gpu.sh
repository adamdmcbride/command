#!/bin/bash
# Mac (command-mbp) GPU run wrapper for the Intel GL lane, per the shared convention:
#   take ~/command-hardware-test/iris16/run.lock (exclusive) and /run/command-cooling.request
#   (shared), run CMD in its own process group with a hard time limit (<= 1200 s), and guard
#   x86_pkg_temp the whole time: pause the group at 95 C (resume below 90 C), abort at 98 C.
#   mac-gpu.sh LIMIT_S LOG CMD...      (LOG gets the guard's temperature trace)
set -u
LIMIT=${1:?limit}; LOG=${2:?log}; shift 2
[ "$LIMIT" -le 1200 ] || { echo "MACGPU limit over 1200 s"; exit 2; }
exec 9<"$HOME/command-hardware-test/iris16/run.lock"
flock -w ${LOCKWAIT:-900} 9 || { echo "MACGPU lock busy after ${LOCKWAIT:-900} s"; exit 75; }
exec 8</run/command-cooling.request
flock -s -w 60 8 || { echo "MACGPU cooling request unavailable"; exit 75; }
Z=; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && Z=$z/temp; done
[ -n "$Z" ] || { echo "MACGPU no x86_pkg_temp"; exit 3; }
t0=$(( $(cat $Z) / 1000 )); echo "MACGPU start pkg=${t0}C limit=${LIMIT}s $(date +%T)"
[ $t0 -lt 92 ] || { echo "MACGPU too hot to start (${t0}C)"; exit 4; }
setsid "$@" & PG=$!
max=$t0; paused=0; start=$(date +%s); verdict=ok
while kill -0 $PG 2>/dev/null; do
  t=$(( $(cat $Z) / 1000 )); [ $t -gt $max ] && max=$t; echo "$(date +%T) $t" >> "$LOG"
  if [ $t -ge 98 ]; then kill -KILL -- -$PG; verdict=abort98; break; fi
  if [ $t -ge 95 ] && [ $paused = 0 ]; then kill -STOP -- -$PG; paused=1; echo "MACGPU pause ${t}C"; fi
  if [ $paused = 1 ] && [ $t -lt 90 ]; then kill -CONT -- -$PG; paused=0; echo "MACGPU resume ${t}C"; fi
  if [ $(( $(date +%s) - start )) -ge $LIMIT ]; then kill -TERM -- -$PG; sleep 2; kill -KILL -- -$PG 2>/dev/null; verdict=timeout; break; fi
  sleep 1
done
wait $PG 2>/dev/null; rc=$?
echo "MACGPU end rc=$rc verdict=$verdict maxpkg=${max}C secs=$(( $(date +%s) - start ))"
