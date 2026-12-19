#!/bin/bash
# MacBook (Command OS Intel): mac-run.sh [--gpu] <name> <cmd...>
# Runs <cmd> as the user unit claude-khronos-<name> (systemd-run --user) with a heat guard on
# x86_pkg_temp the whole run: pause (SIGSTOP) at 95 C, resume below 90 C, abort at 98 C.
# --gpu: also takes the Iris run lock (~/command-hardware-test/iris16/run.lock) and a shared hold on
# /run/command-cooling.request, and uses the drivers from /opt/command-os/graphics/env.sh.
# Output: ~/claude-khronos/logs/mac-<name>.out, verdict line "MACRUN <name> rc=N maxtemp=T".
set -u
GPU=0; [ "${1:-}" = --gpu ] && { GPU=1; shift; }
N=$1; shift; U=claude-khronos-$N; L=$HOME/claude-khronos/logs; mkdir -p $L
export XDG_RUNTIME_DIR=/run/user/$(id -u)
Z=$(for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && echo $z/temp; done | head -1)
if [ $GPU = 1 ]; then
  exec 9<$HOME/command-hardware-test/iris16/run.lock; flock -w ${LOCKWAIT:-3600} 9 || { echo "MACRUN $N lock-timeout"; exit 3; }
  exec 8</run/command-cooling.request; flock -s 8
  ENVS=$(sed -n 's/^\([A-Za-z_][A-Za-z0-9_]*=.*\)$/--setenv=\1/p' /opt/command-os/graphics/env.sh)
else ENVS=; fi
rm -f $L/mac-$N.rc
systemd-run --user --unit=$U --collect --quiet --property=Nice=15 $ENVS --setenv=HOME=$HOME --working-directory=$PWD \
  -p StandardOutput=file:$L/mac-$N.out -p StandardError=file:$L/mac-$N.err \
  /bin/bash -c '"$@"; echo $? > '"$L/mac-$N.rc" bash "$@" || { echo "MACRUN $N start-failed"; exit 4; }
max=0; paused=0
while systemctl --user is-active -q $U 2>/dev/null; do
  t=$(( $(cat $Z) / 1000 )); [ $t -gt $max ] && max=$t
  if [ $t -ge 98 ]; then systemctl --user stop $U; echo "MACRUN $N aborted-heat t=$t"; exit 5; fi
  if [ $t -ge 95 ] && [ $paused = 0 ]; then systemctl --user kill -s STOP $U; paused=1; fi
  if [ $t -lt 90 ] && [ $paused = 1 ]; then systemctl --user kill -s CONT $U; paused=0; fi
  sleep 2
done
rc=$(cat $L/mac-$N.rc 2>/dev/null || echo ?)
echo "MACRUN $N rc=$rc maxtemp=$max"
