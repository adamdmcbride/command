#!/bin/bash
# MacBook: run <cmd> under the shared GPU locks (iris16 run.lock exclusive + cooling request shared) for the whole
# run, starting only when the hottest thermal zone is below COOL_START (default 60 C), aborting at 98 C.
# No core dumps (ulimit -c 1), so a crash never starts systemd-coredump. Usage: mac-gpu-cool.sh <cmd...>
hot() { cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null | sort -n | tail -1; }
exec 9<$HOME/command-hardware-test/iris16/run.lock; flock -w 3600 9 || { echo "COOL no lock"; exit 75; }
exec 8</run/command-cooling.request; flock -s -w 600 8
for i in $(seq 600); do [ $(hot) -lt ${COOL_START:-60}000 ] && break; sleep 2; done
echo "COOL start at $(( $(hot) / 1000 )) C" >&2
# RLIMIT_CORE=1: the kernel skips piped (systemd-coredump) dumps for limit 1; 0 does not stop them.
ulimit -c 1
setsid "$@" & P=$!; max=0
while kill -0 $P 2>/dev/null; do t=$(hot); [ $t -gt $max ] && max=$t
  [ $t -ge 98000 ] && { echo "COOL abort at $((t/1000)) C" >&2; kill -KILL -$P; break; }; sleep 1; done
wait $P; rc=$?; echo "COOL rc=$rc maxtemp=$((max/1000))" >&2; exit $rc
