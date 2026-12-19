#!/bin/bash
# This Mac: copies an M5 kit (work/claude-opencl/kits/NAME.tar.zst) to the Pi as ~/claude-opencl/kits/NAME. Copies only.
set -euo pipefail
n=$1
ssh m5 "cat ~/Developer/command-build/command-os/work/claude-opencl/kits/$n.tar.zst" |
  ssh pi5-command "cd ~/claude-opencl/kits && rm -rf $n && zstd -dc | tar xf - && cd $n && sha256sum -c --quiet SHA256SUMS && echo STAGED \$PWD \$(sha256sum libRusticlOpenCL.so.1 | cut -c1-16)"
