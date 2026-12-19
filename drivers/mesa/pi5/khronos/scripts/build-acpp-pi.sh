#!/bin/bash
# Pi native, nice 15: AdaptiveCpp (SYCL 2020, BSD-2) with its generic single-pass compiler (SSCP) and the
# OpenCL backend, so SYCL kernels become SPIR-V that the OpenCL lane's rusticl kit runs on V3D. Built against
# the official LLVM 21.1.8 ARM64 release's headers/CMake (same version as the Pi's clang 21.1.8), compiled and
# run with the Pi's own clang, whose libLLVM.so/libclang-cpp.so the release lacks (linked into the private tree;
# the clang plugin must share one LLVM with the clang that loads it). Then SYCL-CTS (Apache-2.0) for it.
# Usage: build-acpp-pi.sh [acpp|cts]   Prefix: ~/claude-khronos/inst/acpp
set -euo pipefail
K=$HOME/claude-khronos; L=$K/tools/LLVM-21.1.8-Linux-ARM64; S=$K/src; B=$K/build; I=$K/inst/acpp
want() { [ -z "${1:-}" ] || [ "$1" = "$2" ]; }
STEP=${1:-}
ln -sf /usr/lib/libLLVM.so.21.1 $L/lib/libLLVM.so; ln -sf /usr/lib/libclang-cpp.so.21.1 $L/lib/libclang-cpp.so.21.1
# The release's static LLVM libs are LTO bitcode: make CMake consumers (llvm-spirv) link the shared libLLVM.
grep -q '^set(LLVM_LINK_LLVM_DYLIB ON)' $L/lib/cmake/llvm/LLVMConfig.cmake || sed -i 's|^set(LLVM_DYLIB_COMPONENTS all)$|set(LLVM_DYLIB_COMPONENTS all)\nset(LLVM_LINK_LLVM_DYLIB ON)|' $L/lib/cmake/llvm/LLVMConfig.cmake
# The release's CMake wants zstd::libzstd_static; the Pi only has the shared zstd: alias it (private copy only).
grep -q KHR-ZSTD $L/lib/cmake/llvm/LLVMConfig.cmake || sed -i 's|^  find_package(zstd)$|  find_package(zstd)\n  if(NOT TARGET zstd::libzstd_static AND TARGET zstd::libzstd_shared) # KHR-ZSTD\n    add_library(zstd::libzstd_static INTERFACE IMPORTED)\n    set_target_properties(zstd::libzstd_static PROPERTIES INTERFACE_LINK_LIBRARIES zstd::libzstd_shared)\n  endif()|' $L/lib/cmake/llvm/LLVMConfig.cmake
if want "$STEP" acpp; then
  mkdir -p $I/include $I/lib && cp -R $S/OpenCL-Headers/CL $I/include/
  # OpenMP (host CPU backend): the release has no libomp; build LLVM 21.1.8's openmp/ runtime from its source.
  if [ ! -f $L/lib/libomp.so ]; then
    [ -d $S/llvm-21 ] || { git clone -q --depth 1 --filter=blob:none --sparse -b llvmorg-21.1.8 https://github.com/llvm/llvm-project.git $S/llvm-21
      git -C $S/llvm-21 sparse-checkout set openmp cmake llvm/cmake llvm/utils/llvm-lit runtimes third-party; }
    cmake -S $S/llvm-21/openmp -B $B/omp21 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=/usr/bin/clang \
      -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCMAKE_INSTALL_PREFIX=$L -DLIBOMP_INSTALL_ALIASES=OFF \
      -DOPENMP_ENABLE_LIBOMPTARGET=OFF -DOPENMP_STANDALONE_BUILD=ON -DOPENMP_ENABLE_OMPT_TOOLS=OFF -DLIBOMP_OMPD_SUPPORT=OFF
    nice -n 15 ninja -C $B/omp21 install | tail -n 1
  fi
  cp $L/include/omp.h $I/include/; cp -P $L/lib/libomp.so* $I/lib/
  # SYCL-CTS harness patch (off unless ACPP_CTS_PATCH=1): vec<std::byte> and the SYCL 2020 integer/relational
  # builtins AdaptiveCpp leaves as TODO (sycl/acpp-cts.patch + sycl/acpp-cts/cts_extra_builtins.hpp).
  if [ -n "${ACPP_CTS_PATCH:-}" ]; then
    # The patch carries every changed and new file (builtins, std::byte vec, SYCL 2020 specialization constants:
    # spec_constants.hpp, glue spec_constants_config.hpp, handler/runtime/JIT hooks).
    git -C $S/AdaptiveCpp apply --check $K/sycl/acpp-cts.patch 2>/dev/null && git -C $S/AdaptiveCpp apply $K/sycl/acpp-cts.patch
  fi
  # The host JIT runs the official LLVM release's ld.lld, which needs libxml2.so.2 (the Pi has only .so.16):
  # a private copy from the OpenCL lane's kit, used through LD_LIBRARY_PATH=$K/inst/compat at run time.
  if [ ! -e $K/inst/compat/libxml2.so.2 ]; then
    mkdir -p $K/inst/compat && cp $HOME/claude-opencl/kits/kit-s26/libxml2.so.2 $K/inst/compat/
  fi
  cmake -S $S/AdaptiveCpp -B $B/acpp -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$I \
    -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DLLVM_DIR=$L/lib/cmake/llvm \
    -DCLANG_EXECUTABLE_PATH=/usr/bin/clang++ -DWITH_OPENCL_BACKEND=ON -DWITH_LEVEL_ZERO_BACKEND=OFF \
    -DWITH_CUDA_BACKEND=OFF -DWITH_ROCM_BACKEND=OFF -DWITH_SSCP_COMPILER=ON -DWITH_ACCELERATED_CPU=ON \
    -DOpenCL_INCLUDE_DIR=$I/include -DOpenCL_LIBRARY=/usr/lib/libOpenCL.so.1 \
    -DOpenMP_C_FLAGS="-fopenmp -isystem $I/include" -DOpenMP_CXX_FLAGS="-fopenmp -isystem $I/include" \
    -DOpenMP_C_LIB_NAMES=omp -DOpenMP_CXX_LIB_NAMES=omp -DOpenMP_omp_LIBRARY=$I/lib/libomp.so \
    -DCMAKE_INSTALL_RPATH=$I/lib 2>&1 | tail -n 25
  nice -n 15 ninja -C $B/acpp -j4 install | tail -n 3
  $I/bin/acpp-info -l 2>&1 | head -20 || true
  echo VERDICT build-acpp ok
fi
if want "$STEP" cts; then
  cmake -S $S/SYCL-CTS -B $B/sycl-cts -G Ninja -DCMAKE_BUILD_TYPE=Release -DSYCL_IMPLEMENTATION=AdaptiveCpp \
    -DAdaptiveCpp_DIR=$I/lib/cmake/AdaptiveCpp -DACPP_TARGETS=generic -DCMAKE_CXX_COMPILER=$I/bin/acpp \
    -DSYCL_CTS_ENABLE_OPENCL_INTEROP_TESTS=OFF -DSYCL_CTS_ENABLE_DOUBLE_TESTS=ON -DSYCL_CTS_ENABLE_HALF_TESTS=ON \
    -DOpenCL_INCLUDE_DIR=$I/include -DOpenCL_LIBRARY=/usr/lib/libOpenCL.so.1 -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ${CTS_CMAKE:-} 2>&1 | tail -n 15
  nice -n 15 ninja -C $B/sycl-cts -j${CTS_J:-3} -k 0 ${CTS_TARGETS:-} > $K/logs/sycl-cts-ninja.log 2>&1 || true  # no pipe: head would SIGPIPE ninja
  grep -c "^FAILED" $K/logs/sycl-cts-ninja.log || true
  ls $B/sycl-cts/bin | wc -l; echo VERDICT build-sycl-cts done
fi
