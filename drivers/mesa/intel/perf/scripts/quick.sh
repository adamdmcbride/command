#!/bin/bash
# quick.sh <driver> <cmd...> : one short GPU command under the shared lock + cooling request, with the 95/98 C guard.
S=$(cd "$(dirname "$0")" && pwd); . "$S/drv-env.sh"; D=$1; shift
pkg=; for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && pkg=$z/temp; done
exec 9<"$HOME/command-hardware-test/iris16/run.lock"; flock -w 1800 9 || { echo QUICK_FAIL lock; exit 44; }
exec 8</run/command-cooling.request; flock -s -w 60 8
drv_env "$D" || exit 2
setsid "$@" & p=$!
while kill -0 $p 2>/dev/null; do t=$(cat $pkg); [ $t -ge 98000 ] && { kill -KILL -- -$p; echo ABORT $t; }; sleep 0.5; done
wait $p; echo "QUICK_RC $?"
