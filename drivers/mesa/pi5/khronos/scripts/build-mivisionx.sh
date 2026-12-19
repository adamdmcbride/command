#!/bin/bash
# M5 Lima guest (aarch64 Debian): AMD MIVisionX amd_openvx (MIT; OpenVX 1.3 with an OpenCL GPU backend), built with
# BACKEND=OPENCL so its kernels run on V3D through rusticl at run time, plus the Khronos OpenVX CTS against it.
# aarch64 port (openvx/mivisionx-aarch64.patch): x86 SSE4.2/AVX2/FMA intrinsics through SIMDe, portable pext/pdep.
# Links the Pi's ICD loader (sysroot-pi/lib/libOpenCL.so.1, ocl-icd 2.3.4) and the Khronos OpenCL headers.
# ARCH=x86_64: cross build for the Command OS MacBook (Haswell, native SSE/AVX2), linking its ocl-icd.
# Output: $K/inst/mivisionx[-x86_64], $K/build/mivisionx[-x86_64]-cts/bin/vx_test_conformance.  Usage: [ARCH=x86_64] build-mivisionx.sh [impl|cts]
set -euo pipefail
K=/mnt/command-os/work/claude-khronos; S=$K/src/MIVisionX; J=${J:-6}
if [ "${ARCH:-aarch64}" = x86_64 ]; then X=-x86_64; SR=$K/sysroot-mac
  TC=$K/build/x86_64-toolchain.cmake; mkdir -p $K/build
  printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR x86_64)\nset(CMAKE_C_COMPILER x86_64-linux-gnu-gcc)\nset(CMAKE_CXX_COMPILER x86_64-linux-gnu-g++)\n' > $TC
  XC="-DCMAKE_TOOLCHAIN_FILE=$TC"
else X=; SR=$K/sysroot-pi; XC=; fi
B=$K/build/mivisionx$X; I=$K/inst/mivisionx$X; CB=$K/build/mivisionx$X-cts
want() { [ -z "${1:-}" ] || [ "$1" = "$2" ]; }
CL="-DOpenCL_INCLUDE_DIRS=$K/src/OpenCL-Headers -DOpenCL_LIBRARIES=$SR/lib/libOpenCL.so.1"
if want "${1:-}" impl; then
  git -C $S apply --check $K/openvx/mivisionx-aarch64.patch 2>/dev/null && git -C $S apply $K/openvx/mivisionx-aarch64.patch
  # Portable HalfScaleGaussian GPU kernels (misaligned global loads, 5x5 local-memory race): openvx/mivisionx-hsg-portable.patch.
  # Opt-in (MIVX_HSG=1) until it fixes the HSG cases: on crocus it changed nothing (16 HSG + 8 pyramid still fail).
  [ -n "${MIVX_HSG:-}" ] && git -C $S apply --check $K/openvx/mivisionx-hsg-portable.patch 2>/dev/null && git -C $S apply $K/openvx/mivisionx-hsg-portable.patch
  cmake -S $S/amd_openvx -B $B -G Ninja $XC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I -DCMAKE_INSTALL_INCLUDEDIR=include -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_BINDIR=bin -DCMAKE_INSTALL_DATADIR=share -DBACKEND=OPENCL -DMIVISIONX_ROOT_DIR=$S \
    -DGPU_SUPPORT=ON -DSIMDE_INCLUDE_DIR=$K/src/simde -DCMAKE_CXX_FLAGS=-DCL_TARGET_OPENCL_VERSION=200 $CL \
    > $K/logs/mivisionx$X-cmake.log 2>&1 || { tail -30 $K/logs/mivisionx$X-cmake.log; exit 1; }
  grep -E "OpenCL|Backend" $K/logs/mivisionx$X-cmake.log | head
  ninja -C $B -j$J install > $K/logs/mivisionx$X-ninja.log 2>&1 || { grep -m1 -A25 FAILED $K/logs/mivisionx$X-ninja.log; exit 1; }
  ls $I/lib; echo VERDICT build-mivisionx ok
fi
if want "${1:-}" cts; then
  cmake -S $K/src/OpenVX-sample-impl/cts -B $CB -G Ninja $XC -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DOPENVX_INCLUDES=$I/include/mivisionx \
    "-DOPENVX_LIBRARIES=$I/lib/libopenvx.so;$I/lib/libvxu.so;$SR/lib/libOpenCL.so.1;pthread;dl;m;rt" -DOPENVX_CONFORMANCE_VISION=ON \
    > $K/logs/mivisionx$X-cts-cmake.log 2>&1 || { tail -30 $K/logs/mivisionx$X-cts-cmake.log; exit 1; }
  ninja -C $CB -j$J > $K/logs/mivisionx$X-cts-ninja.log 2>&1 || { grep -m1 -A25 FAILED $K/logs/mivisionx$X-cts-ninja.log; exit 1; }
  echo VERDICT build-mivisionx-cts ok
fi
