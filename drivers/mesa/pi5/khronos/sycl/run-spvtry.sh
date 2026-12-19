#!/bin/bash
# Pi GPU job: build-only probe of the AdaptiveCpp SPIR-V variants, then the SYCL smoke, on the OpenCL lane's
# GPU-tested kit (default kit-s26) and the newest kit. Mesa vtn log on.
K=$HOME/claude-khronos
for k in ${KITS:-kit-s26 $(basename $(ls -td $HOME/claude-opencl/kits/kit-*/ | head -1))}; do
 ( export CL_KIT_DIR=$HOME/claude-opencl/kits/$k; . $K/sycl/cl-env.sh; echo "== CL_KIT $CL_KIT"
   MESA_SPIRV_LOG_LEVEL=info timeout 120 $K/sycl/spvtry-bin $K/sycl/spvtry/*.spv 2>&1 | grep -v "libclc" | head -40
   timeout 200 $K/sycl/vadd 2>&1 | grep -E "PASS|FAIL|spirv_to_nir" | sort | uniq -c | head )
done
