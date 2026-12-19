#!/bin/bash
# Rebuild the lane's test programs against a finished build (in the M5 Lima guest), without a
# Mesa rebuild:  tests-build.sh RUN [PROGRAM...]   (default: shaderops probe16k stageprobe)
# Sources are $R/<program>.c; binaries go to $R/RUN/out and $R/RUN/kit.
set -eu
test -n "${IN_SDK:-}" || exec env IN_SDK=1 "$(dirname "$0")/in-sdk.sh" "$0" "$@"
cd /mnt/command-os/work
orig=$PWD/gl27-1216.6Rx9HcBx R=$PWD/claude-gl46 run=${1:?run}; shift
inc=$orig/deps/usr/include dl=$orig/deps/usr/lib/aarch64-linux-gnu
test $# -gt 0 || set -- shaderops probe16k stageprobe
for p in "$@"; do
  gcc -O1 -Wall -Werror -I"$inc" "$R/$p.c" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -lm -o "$R/$run/out/$p"
  test ! -d "$R/$run/kit" || cp "$R/$run/out/$p" "$R/$run/kit/$p"
  echo "built $p"
done
