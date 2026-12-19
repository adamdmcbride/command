#!/bin/bash
# up-bench into 1920x1080 output (R-0660), one pass per invocation, cooled between
set -uo pipefail
cd ~/command-hardware-test/cq95/upbench
exec 9<../../iris16/run.lock; flock -w 7200 9 || exit 44
pkg=$(for s in /sys/class/thermal/thermal_zone*; do [ "$(cat $s/type)" = x86_pkg_temp ] && echo $s; done)
cool(){ for i in $(seq 1 150); do [ "$(cat $pkg/temp)" -le 55000 ] && break; sleep 2; done; }
m=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
export LD_LIBRARY_PATH="$m/lib64" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json" XDG_CACHE_HOME=$PWD/cache
U="bilinear:bilinear.spv:lin catmull:catmull.spv:lin edge:edge.spv:lin sgsr1:sgsr1.spv:lin easu:easu.spv:near"
mkdir -p out
go(){ for spec in ${@:8}; do cool; s=$(cat $pkg/temp); r=$(timeout 60 ./up-bench "${@:1:7}" $spec 2>&1 | grep median); echo "$1 ${4}x${5} $r start_mc=$s end_mc=$(cat $pkg/temp)"; done; }
{
go in720.rgba 1280 720 1920 1080 9 out/h- $U
go in540.rgba 960 540 1920 1080 9 out/g- $U
go in360.rgba 640 360 1920 1080 9 out/e- $U
go in1080.rgba 1920 1080 1920 1080 9 out/s- rcas:rcas.spv:near cas:cas.spv:lin bilinear:bilinear.spv:lin
echo BENCH1080_DONE
} 2>&1 | tee results1080.txt
