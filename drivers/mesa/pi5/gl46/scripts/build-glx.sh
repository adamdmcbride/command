#!/bin/bash
# build-glx.sh RUN FILE OUT: build-c.sh for a GLX client (libGL + libX11 + pthread).
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run} src=$2 out=$3
dl=$orig/deps/usr/lib/aarch64-linux-gnu
g++ -O1 -Wall -I"$R/mesa-main/include" -I"$R" "$src" -L"$R/$run/kit" -L"$dl" -Wl,-rpath-link,"$dl" -lGL "$dl/libX11.so.6" -lpthread -o "$out" && echo "BUILT $out"
