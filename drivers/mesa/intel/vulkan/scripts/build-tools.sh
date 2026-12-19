#!/bin/bash
# guest: cross-build every test tool in tools/ for x86_64 (vkdump needs vkdump_gen.h from gen_vkdump.py)
set -e
W=/mnt/command-os/work/claude-intel-vk; cd $W/tools; mkdir -p bin
for c in *.c; do
  n=${c%.c}
  [ bin/$n -nt $c ] && [ bin/$n -nt vkt.h ] && continue
  x86_64-linux-gnu-gcc -std=gnu11 -O1 -Wall -Wno-unused-function -I$W/mesa/include -I. $c -ldl -lm -o bin/$n || { echo "TOOL_FAIL $n"; exit 1; }
done
ls bin | tr '\n' ' '; echo
