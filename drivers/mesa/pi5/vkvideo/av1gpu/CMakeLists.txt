# av1gpu: AOMedia av1-xbox-one with its D3D12 host layer ported to Vulkan.
#   cmake -S av1gpu -B build -G Ninja -DAV1GPU_UPSTREAM=<dir from fetch.sh>/libav1 \
#         -DVULKAN_HEADERS=<Vulkan-Headers>/include
# The Vulkan loader is opened at run time (dlopen libvulkan.so.1), so no loader
# development files are needed to build.
cmake_minimum_required(VERSION 3.16)
project(av1gpu C CXX)

set(AV1GPU_UPSTREAM "" CACHE PATH "patched libav1 directory (fetch.sh output)")
set(VULKAN_HEADERS "" CACHE PATH "Vulkan-Headers include directory")
if(NOT EXISTS "${AV1GPU_UPSTREAM}/dx/av1_core.cpp")
  message(FATAL_ERROR "AV1GPU_UPSTREAM must point at the patched libav1 (run fetch.sh)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# Upstream libaom code; keep asserts on unless AV1GPU_NDEBUG.
option(AV1GPU_NDEBUG "build with NDEBUG" OFF)
set(CMAKE_C_FLAGS_RELEASE "-O2 -g")
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -g")
add_link_options(-rdynamic)
if(AV1GPU_NDEBUG)
  add_compile_definitions(NDEBUG)
endif()

set(U ${AV1GPU_UPSTREAM})
set(LIBAV1_C
  aom/src/aom_codec.c aom/src/aom_decoder.c aom/src/aom_image.c aom/src/aom_integer.c
  aom_dsp/aom_convolve.c aom_dsp/aom_dsp_rtcd.c aom_dsp/avg.c aom_dsp/binary_codes_reader.c
  aom_dsp/bitreader_buffer.c aom_dsp/blend_a64_hmask.c aom_dsp/blend_a64_mask.c aom_dsp/blend_a64_vmask.c
  aom_dsp/daalaboolreader.c aom_dsp/entcode.c aom_dsp/entdec.c aom_dsp/fft.c aom_dsp/fwd_txfm.c
  aom_dsp/grain_synthesis.c aom_dsp/intrapred.c aom_dsp/loopfilter.c aom_dsp/subtract.c aom_mem/aom_mem.c
  aom_scale/aom_scale_rtcd.c aom_scale/generic/aom_scale.c aom_scale/generic/gen_scalers.c
  aom_scale/generic/yv12config.c aom_scale/generic/yv12extend.c aom_util/aom_thread.c aom_util/debug_util.c
  av1/av1_dx_iface.c av1/common/alloccommon.c av1/common/av1_inv_txfm1d.c av1/common/av1_inv_txfm2d.c
  av1/common/av1_loopfilter.c av1/common/av1_rtcd.c av1/common/av1_txfm.c av1/common/blockd.c
  av1/common/cdef.c av1/common/cdef_block.c av1/common/cfl.c av1/common/convolve.c av1/common/debugmodes.c
  av1/common/entropy.c av1/common/entropymode.c av1/common/entropymv.c av1/common/frame_buffers.c
  av1/common/idct.c av1/common/mvref_common.c av1/common/obu_util.c av1/common/odintrin.c
  av1/common/pred_common.c av1/common/quant_common.c av1/common/reconinter.c av1/common/reconintra.c
  av1/common/resize.c av1/common/restoration.c av1/common/scale.c av1/common/scan.c av1/common/seg_common.c
  av1/common/thread_common.c av1/common/tile_common.c av1/common/timing.c av1/common/txb_common.c
  av1/common/warped_motion.c av1/decoder/accounting.c av1/decoder/decodeframe.c av1/decoder/decodemv.c
  av1/decoder/decoder.c av1/decoder/decodetxb.c av1/decoder/detokenize.c av1/decoder/obu.c)
set(LIBAV1_CXX
  dx/av1_core.cpp dx/av1_memory.cpp dx/av1_compute.cpp dx/av1_thread.cpp dx/prediction.cpp
  dx/loopfilters.cpp dx/transform.cpp dx/vp9dx_linear_allocator.cpp)
list(TRANSFORM LIBAV1_C PREPEND ${U}/)
list(TRANSFORM LIBAV1_CXX PREPEND ${U}/)

add_library(av1gpu_core STATIC ${LIBAV1_C} ${LIBAV1_CXX} src/av1vk/av1vk.cpp)
target_include_directories(av1gpu_core PUBLIC ${U} ${U}/build ${CMAKE_CURRENT_SOURCE_DIR}/src ${VULKAN_HEADERS})
target_compile_definitions(av1gpu_core PUBLIC VK_NO_PROTOTYPES)
# libaom C sources predate -Werror friendliness; keep them quiet.
set_source_files_properties(${LIBAV1_C} PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(${LIBAV1_CXX} PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations;-Wno-narrowing")
find_package(Threads REQUIRED)
target_link_libraries(av1gpu_core PUBLIC Threads::Threads m)

add_executable(av1gpu src/app/av1gpu_main.cpp src/app/ivf.cpp src/app/md5.cpp src/app/vk_setup.cpp)
target_compile_options(av1gpu PRIVATE -Wall -Wextra)
target_link_libraries(av1gpu PRIVATE av1gpu_core ${CMAKE_DL_LIBS})

# Checks that the host struct layouts the shaders read match (see layout_check.cpp).
add_executable(av1gpu_layout_check src/app/layout_check.cpp)
target_link_libraries(av1gpu_layout_check PRIVATE av1gpu_core)

# Shader unit test for the inverse transforms against libaom's C transforms.
add_executable(av1gpu_idct_test src/app/idct_test.cpp src/app/vk_setup.cpp)
target_link_libraries(av1gpu_idct_test PRIVATE av1gpu_core ${CMAKE_DL_LIBS})
