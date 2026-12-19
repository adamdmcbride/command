#!/bin/bash
# gpurun.sh LOCKWAIT_S TIMEOUT_S LOG cmd...   (on command-mbp, user deck)
# The Iris GPU convention: exclusive run.lock, shared cooling request, a temperature guard on
# x86_pkg_temp for the whole run (pause the job at 95 C until 88 C, abort at 98 C), a hard timeout
# (max 1200 s). The job runs in its own process group; only that group is signalled.
set -u
wait_s=$1; to=$2; log=$3; shift 3
[ "$to" -gt 1200 ] && to=1200
exec 9<"$HOME/command-hardware-test/iris16/run.lock"
flock -w "$wait_s" 9 || { echo "GPURUN_LOCK_BUSY"; exit 75; }
exec 8</run/command-cooling.request
flock -s 8
zone=""
for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && zone=$z/temp; done
[ -n "$zone" ] || { echo "GPURUN_NO_THERMAL"; exit 76; }
t0=$(cat $zone); echo "GPURUN start temp=$((t0/1000))C" >&2
setsid timeout -k 5 "$to" "$@" > "$log" 2>&1 9<&- 8<&- &
pid=$!
max=0; paused=0; verdict=ok
while kill -0 $pid 2>/dev/null; do
  t=$(( $(cat $zone) / 1000 )); [ $t -gt $max ] && max=$t
  if [ $t -ge 98 ]; then kill -KILL -- -$pid 2>/dev/null; verdict="abort98"; break; fi
  if [ $t -ge 95 ] && [ $paused = 0 ]; then kill -STOP -- -$pid; paused=1; fi
  if [ $paused = 1 ] && [ $t -le 88 ]; then kill -CONT -- -$pid; paused=0; fi
  sleep 0.5
done
wait $pid; rc=$?
echo "GPURUN rc=$rc max=${max}C verdict=$verdict" >&2
exit $rc
