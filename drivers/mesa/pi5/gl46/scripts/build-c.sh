#!/bin/bash
# build-c.sh RUN FILE.c OUT: build a GL/EGL client against a kit (for the Pi); Lima guest, in-sdk.sh.
set -u
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run} src=$2 out=$3
dl=$orig/deps/usr/lib/aarch64-linux-gnu
gcc -O1 -Wall -I"$R/mesa-main/include" "$src" -L"$R/$run/kit" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -lm -o "$out" && echo "BUILT $out"
