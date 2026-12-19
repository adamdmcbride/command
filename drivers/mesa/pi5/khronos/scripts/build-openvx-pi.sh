#!/bin/bash
# M5 Lima guest (aarch64 Debian; K=/mnt/command-os/work/claude-khronos) or Pi native at nice 15.
# Khronos OpenVX sample implementation (Apache-2.0) with every feature set its CI builds (vision, enhanced vision,
# NN, NNEF import, IX, U1, user data object, pipelining, streaming), plus the Khronos OpenVX CTS (the sample impl's
# pinned cts submodule) built against it, same options as upstream .github/workflows/ci.yml.
# This is the CPU reference used to validate the CTS harness; the GPU implementation is MIVisionX (build-mivisionx.sh).
# Not built here, with reasons:
# - OPENVX_USE_OPENCL_INTEROP together with PIPELINING: the Khronos headers give VX_KERNEL_USE_OPENCL
#   (vx_khr_opencl_interop.h) and VX_KERNEL_PIPEUP_OUTPUT_DEPTH (vx_khr_pipelining.h) the same value
#   (KERNEL attribute base + 0x4) -> vx_kernel.c "duplicate case value". Interop alone also fails to compile
#   (vx_lut.c: invalid use of undefined struct _vx_lut).
# - EXPERIMENTAL_USE_OPENCL: Build.py forces 32-bit for it, and with BUILD_X64 vx_khr_opencl.h's CL include
#   is not wired into the framework target (CL/cl.h not found). Unmaintained upstream.
# openvx/openvx-aarch64.patch: CMake_linux_tools.cmake adds -m64 for BUILD_X64, which aarch64 gcc rejects.
# Usage: build-openvx-pi.sh [impl|cts]. Prefix $K/inst/openvx.
set -euo pipefail
K=${K:-$HOME/claude-khronos}; S=$K/src/OpenVX-sample-impl; B=$K/build/openvx; I=$K/inst/openvx; J=${J:-1}
want() { [ -z "${1:-}" ] || [ "$1" = "$2" ]; }
FEAT="-DOPENVX_CONFORMANCE_VISION=ON -DOPENVX_USE_ENHANCED_VISION=ON -DOPENVX_CONFORMANCE_NEURAL_NETWORKS=ON
 -DOPENVX_CONFORMANCE_NNEF_IMPORT=ON -DOPENVX_USE_NN=ON -DOPENVX_USE_IX=ON -DOPENVX_USE_U1=ON
 -DOPENVX_USE_USER_DATA_OBJECT=ON -DOPENVX_USE_PIPELINING=ON -DOPENVX_USE_STREAMING=ON"
if want "${1:-}" impl; then
  git -C $S apply --check $K/openvx/openvx-aarch64.patch 2>/dev/null && git -C $S apply $K/openvx/openvx-aarch64.patch
  cmake -S $S -B $B/impl -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I \
    -DCMAKE_INSTALL_BINDIR=bin -DCMAKE_INSTALL_LIBDIR=bin -DBUILD_X64=ON "-DCMAKE_CXX_FLAGS=-include cstdint" \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 $FEAT > $K/logs/openvx-cmake.log 2>&1 || { tail -20 $K/logs/openvx-cmake.log; exit 1; }
  nice -n 15 ninja -C $B/impl -j$J install > $K/logs/openvx-ninja.log 2>&1 || { grep -m1 -A15 FAILED $K/logs/openvx-ninja.log; exit 1; }
  ls $I/bin; echo VERDICT build-openvx ok
fi
if want "${1:-}" cts; then
  cmake -S $S/cts -B $B/cts -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DOPENVX_INCLUDES=$I/include \
    "-DOPENVX_LIBRARIES=$I/bin/libopenvx.so;$I/bin/libvxu.so;$I/bin/libnnef-lib.a;pthread;dl;m;rt;stdc++" \
    "-DCMAKE_C_FLAGS=-I$S/kernels/NNEF-Tools/parser/cpp/include" $FEAT > $K/logs/openvx-cts-cmake.log 2>&1 || { tail -20 $K/logs/openvx-cts-cmake.log; exit 1; }
  nice -n 15 ninja -C $B/cts -j$J > $K/logs/openvx-cts-ninja.log 2>&1 || { grep -m1 -A15 FAILED $K/logs/openvx-cts-ninja.log; exit 1; }
  ls $B/cts/bin; echo VERDICT build-openvx-cts ok
fi
