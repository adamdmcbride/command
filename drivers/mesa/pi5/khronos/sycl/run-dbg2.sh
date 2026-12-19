#!/bin/bash
# Pi, one GPU job: SYCL vadd on the newest rusticl kit with the failing SPIR-V dumped (Mesa
# MESA_SPIRV_FAIL_DUMP_PATH) and AdaptiveCpp's final IR dumped, for an offline spirv-val/spirv-dis look.
K=$HOME/claude-khronos; D=$K/logs/sycl-dump; rm -rf $D; mkdir -p $D; cd $D
. $K/sycl/cl-env.sh; echo "CL_KIT $CL_KIT"
MESA_SPIRV_FAIL_DUMP_PATH=$D MESA_SPIRV_LOG_LEVEL=warning ACPP_S2_DUMP_IR_FINAL=1 ACPP_DEBUG_LEVEL=2 \
  timeout 300 $K/sycl/vadd > $D/vadd.log 2>&1; echo "vadd rc=$?"
grep -vE "^ +[0-9]+\. from|AdaptiveCpp Info" $D/vadd.log | head -40; ls -la $D | head -30
