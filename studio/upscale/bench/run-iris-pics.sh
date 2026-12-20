#!/bin/bash
# R-0670 pictures on the Iris: runs pictures-still.spec and pictures-moved.spec (each chain dumps its output).
set -uo pipefail
cd "$(dirname "$0")"
exec 9<~/command-hardware-test/iris16/run.lock; flock -w 3600 9 || { echo "PICS no run lock"; exit 44; }
exec 8</run/command-cooling.request; flock -s -w 600 8 || exit 45
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
m=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
export LD_LIBRARY_PATH="$m/lib64" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json" XDG_CACHE_HOME=$PWD/cache
rm -f pic-*.rgba; n=0
for spec in pictures-still.spec pictures-moved.spec; do
  for c in $(grep '^chain ' $spec | cut -d' ' -f2); do
    for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 60000 ] && break; sleep 2; done
    timeout 60 ./upchain-x86_64 $spec $c > pics.log 2>&1 || { echo "PICS fail $spec $c"; tail -3 pics.log; }
    n=$((n+1))
  done
done
echo "PICS_DONE chains=$n files=$(ls pic-*.rgba 2>/dev/null | wc -l)"
