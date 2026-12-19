#!/bin/bash
# up-bench on the Iris: guarded, under the shared run lock
set -uo pipefail
cd ~/command-hardware-test/cq95/upbench
exec 9<../../iris16/run.lock; flock -w 5400 9 || exit 44
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 55000 ] && break; sleep 2; done; }
m=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
export LD_LIBRARY_PATH="$m/lib64" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json" XDG_CACHE_HOME=$PWD/cache
U="bilinear:bilinear.spv:lin nearest:bilinear.spv:near pixels:sharp.spv:lin catmull:catmull.spv:lin edge:edge.spv:lin sgsr1:sgsr1.spv:lin easu:easu.spv:near"
S="rcas:rcas.spv:near cas:cas.spv:lin bilinear:bilinear.spv:lin"
mkdir -p out
go(){ cool; echo "== $* start_mc=$(cat $pkg/temp)"; timeout 120 ./up-bench "$@"; echo "end_mc=$(cat $pkg/temp)"; }
{
go in360.rgba 640 360 1280 720 9 out/a- $U
go in360.rgba 640 360 2560 1440 9 out/b- $U
go in720.rgba 1280 720 2560 1440 9 out/c- $U
go in360.rgba 640 360 640 360 9 out/f- $S
go in720.rgba 1280 720 1280 720 9 out/d- $S
echo BENCH_DONE
} 2>&1 | tee results.txt
