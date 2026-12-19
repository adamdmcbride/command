#!/bin/bash
# Pi, one GPU job: plain OpenCL vector add (clvadd) vs the SYCL smoke (vadd) on each rusticl kit in $KITS
# (default: kit-s18, which has the OpenCL lane's 64-wide local index bug, and the newest kit).
K=$HOME/claude-khronos
for k in ${KITS:-kit-s18 $(basename $(ls -td $HOME/claude-opencl/kits/kit-*/ | head -1))}; do
  ( CL_KIT_DIR=$HOME/claude-opencl/kits/$k; . $K/sycl/cl-env.sh; echo "== CL_KIT $CL_KIT"
    timeout 120 $K/sycl/clvadd; echo "clvadd rc=$?"
    ACPP_DEBUG_LEVEL=2 timeout 300 $K/sycl/vadd 2>&1 | tail -15; echo "vadd rc=$?" )
done
