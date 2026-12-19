#!/bin/bash
# MacBook (inside mac-gpu-cool.sh): clinfo on the private rusticl iris copy, then one MIVisionX CTS test on the
# GPU target with MIVisionX's OpenCL device info and log on stderr.
K=$HOME/claude-khronos; . $K/mac-cl-env.sh
export LD_LIBRARY_PATH=$K/inst/mivisionx-x86_64/lib:$K/openvx/build/mivisionx-x86_64-cts/lib:$LD_LIBRARY_PATH
clinfo -l; clinfo | grep -iE "Device Version|OpenCL C version|SVM|Max work group" | head
AGO_DEFAULT_TARGET=GPU AGO_LOG_STDERR=1 AGO_OPENCL_DEVICE_INFO=1 VX_TEST_DATA_PATH=$K/openvx/test_data/ \
  timeout 120 $K/openvx/build/mivisionx-x86_64-cts/bin/vx_test_conformance "--filter=Target.vxSetNodeTarget/0*:SmokeTest.vxSetParameterByIndex" 2>&1 | grep -v "^$" | head -40
