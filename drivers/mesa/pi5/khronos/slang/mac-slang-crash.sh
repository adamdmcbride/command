#!/bin/bash
# MacBook: runs each listed Slang test file in-process (no test-server) under gdb, one at a time, on one Vulkan
# build (MACVK unset = installed kit, else that dir), and prints the backtrace of any SIGSEGV (top frames).
# Run under mac-gpu-cool.sh (locks, <60 C start, 98 C abort, no cores). Usage: mac-slang-crash.sh <test files...>
K=$HOME/claude-khronos; T=$K/slang/build/x86_64/slang/Release/bin/slang-test; cd $K/slang/src/slang
for f in "$@"; do
  echo "=== $f build=$( [ -n "${MACVK:-}" ] && basename $(readlink -f $MACVK) || echo ${MACKIT:-mesa27-7fb148e3-native-v})"
  timeout 300 $K/mac-drv.sh gdb -batch -ex run -ex "bt 14" --args $T -api vk -skip-api-detection -compile-test false "$f" 2>&1 \
    | grep -E "^(#[0-9]|Thread .*signal|passed test|FAILED test|failed test|ignored test|[0-9]+% of tests)" | cut -c1-220
done
