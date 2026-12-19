#!/bin/bash
# M5 host: build barsim, barplanet, commandnet, commandrtc for Linux x86_64 (the Intel MacBook) from the
# Pi's 2026-12-09 Command source copy, under the shared build lock. One verdict line: EXT_OK / EXT_FAIL.
H=$HOME/Developer/command-build/command-os/work/claude-intel-perf; G=/mnt/command-os/work/claude-intel-perf
L=$HOME/Developer/command-build/build-lock.sh
$L take claude-intelperf-ext || { echo "EXT_FAIL lock"; exit 1; }
trap '$L release claude-intelperf-ext' EXIT
$HOME/Developer/command-build/command-os/builder/guest bash -c "
  avail=\$(awk '/MemAvailable/{print int(\$2/1048576)}' /proc/meminfo); [ \$avail -ge 4 ] || { echo EXT_FAIL memory \$avail; exit 1; }
  cd $G/cmdsrc && BUILD_JOBS=6 nice bash scripts/platforms/build-one.sh . $G/ext-x86 --skip=sim \
    -DCMAKE_TOOLCHAIN_FILE=$G/x86_64-gcc-cross.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBARSIM_LTO=OFF
  ls -l $G/ext-x86/bin/*.so 2>&1" > $H/ext-x86.log 2>&1
n=$(ls $H/ext-x86/bin/*linux.x86_64.so 2>/dev/null | wc -l | tr -d ' ')
[ "$n" -ge 4 ] && echo "EXT_OK $n libs" || { echo "EXT_FAIL $n libs: $(grep -E 'FAILED|error' $H/ext-x86.log | head -3 | tr '\n' ' ' | cut -c1-300)"; }
