#!/bin/bash
# Pi, one GPU job: AdaptiveCpp device list and the SYCL smoke test on rusticl/V3D (cl-env.sh).
K=$HOME/claude-khronos; . $K/sycl/cl-env.sh; echo "CL_KIT $CL_KIT"
$K/inst/acpp/bin/acpp-info -l 2>&1 | head -20
ACPP_DEBUG_LEVEL=${ACPP_DEBUG_LEVEL:-1} timeout 300 $K/sycl/vadd; echo "vadd rc=$?"
