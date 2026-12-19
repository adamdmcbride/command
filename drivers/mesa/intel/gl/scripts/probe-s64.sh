#!/bin/bash
# M5 guest: compile glprobe (with samplers64) alone into work/claude-intel-gl/s64-probes, same flags
# as build-probes.sh, so the shared probes-bin is not touched.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; P=$W/lane/probes; O=$W/s64-probes; S=/var/tmp/intel74/mbp/hardware/hasvk/m27/glsys64
mkdir -p $O
I="-isystem $S/usr/include/x86_64-linux-gnu -isystem $S/usr/include -isystem $S/usr/include/libdrm -I$W/mesa/include"
L="-L$W/linklibs -L$S/usr/lib/x86_64-linux-gnu -Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu"
l=$(sed -n 's#^// LIBS: ##p' $P/glprobe.cpp)
x86_64-linux-gnu-g++ -std=c++20 -O2 -Wall -Wextra $I $P/glprobe.cpp -o $O/glprobe $L $l
ls -la $O/glprobe; sha256sum $O/glprobe
