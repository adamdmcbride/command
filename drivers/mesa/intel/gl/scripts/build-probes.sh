#!/bin/bash
# M5 guest: cross-compile this lane's probes for x86_64 into work/claude-intel-gl/probes-bin.
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; P=$W/lane/probes; O=$W/probes-bin; S=/var/tmp/intel74/mbp/hardware/hasvk/m27/glsys64
mkdir -p $O
I="-isystem $S/usr/include/x86_64-linux-gnu -isystem $S/usr/include -isystem $S/usr/include/libdrm"
# CL headers from Mesa include/; libOpenCL.so.1 link stub = the Mac's own ocl-icd 2.3.4 (/usr/lib), copied to linklibs/
I="$I -I$W/mesa/include -I$W/va-prefix/include"
L="-L$W/linklibs -L$W/va-prefix/lib -L$S/usr/lib/x86_64-linux-gnu -Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu"
x86_64-linux-gnu-gcc -std=gnu11 -O2 -Wall -Wextra -static $I $P/i915caps.c -o $O/i915caps
# the Pi OpenCL lane's ByVal probe (claude/pi5-opencl 5a5a690), synced read-only to lane/pi-opencl
[ ! -e $W/lane/pi-opencl/probes/byval/byval.c ] || x86_64-linux-gnu-gcc -std=gnu11 -O2 $I $W/lane/pi-opencl/probes/byval/byval.c -o $O/byval $L -lOpenCL
# the Pi OpenCL lane's build-only SPIR-V tester (spvtry.cpp: build + kernel compile + work-group size query)
[ ! -e $W/lane/pi-opencl/probes/byval/spvtry.cpp ] || x86_64-linux-gnu-g++ -std=c++17 -O2 $I $W/lane/pi-opencl/probes/byval/spvtry.cpp -o $O/spvtry $L -lOpenCL
for f in $P/*.cpp; do n=$(basename $f .cpp); l=$(sed -n 's#^// LIBS: ##p' $f)
  x86_64-linux-gnu-g++ -std=c++20 -O2 -Wall -Wextra $I $f -o $O/$n $L $l; done 2>&1 | grep -v '^$' || :
ls -la $O; (cd $O && sha256sum *) > $O/SHA256SUMS
