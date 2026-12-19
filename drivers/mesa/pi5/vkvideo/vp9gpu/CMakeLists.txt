# vp9gpu: VP9 decoding with CPU entropy decoding (patched libvpx) and Vulkan
# compute reconstruction.
#   cmake -S vp9gpu -B build -G Ninja -DVP9GPU_LIBVPX_SRC=<patched libvpx> \
#         -DVP9GPU_LIBVPX_BUILD=<its configure/make dir> -DVULKAN_HEADERS=<Vulkan-Headers>/include
# The Vulkan loader is opened at run time (dlopen libvulkan.so.1).
cmake_minimum_required(VERSION 3.16)
project(vp9gpu CXX)

set(VP9GPU_LIBVPX_SRC "" CACHE PATH "patched libvpx source (fetch.sh output)")
set(VP9GPU_LIBVPX_BUILD "" CACHE PATH "libvpx build directory with libvpx.a and vpx_config.h")
set(VULKAN_HEADERS "" CACHE PATH "Vulkan-Headers include directory")
if(NOT EXISTS "${VP9GPU_LIBVPX_SRC}/vp9/decoder/vp9_gpu_hooks.h")
  message(FATAL_ERROR "VP9GPU_LIBVPX_SRC must point at the patched libvpx (run fetch.sh)")
endif()
if(NOT EXISTS "${VP9GPU_LIBVPX_BUILD}/libvpx.a")
  message(FATAL_ERROR "VP9GPU_LIBVPX_BUILD must contain libvpx.a")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -g")

set(S ${VP9GPU_LIBVPX_SRC})
set(WEBM_SRC ${S}/webmdec.cc ${S}/third_party/libwebm/mkvparser/mkvparser.cc
             ${S}/third_party/libwebm/mkvparser/mkvreader.cc)
set_source_files_properties(${WEBM_SRC} PROPERTIES COMPILE_OPTIONS "-w")
# libvpx's internal C headers, included from C++ by the capture code.
set_source_files_properties(src/vp9vk/capture.cpp src/vp9vk/decoder.cpp PROPERTIES
                            COMPILE_OPTIONS "-fpermissive;-Wno-missing-field-initializers")

add_executable(vp9gpu
  src/app/vp9gpu_main.cpp src/app/ivf.cpp src/app/md5.cpp src/app/vk_setup.cpp
  src/vp9vk/capture.cpp src/vp9vk/decoder.cpp ${WEBM_SRC})
target_include_directories(vp9gpu PRIVATE src ${S} ${VP9GPU_LIBVPX_BUILD} ${S}/third_party/libwebm
                           ${VULKAN_HEADERS})
target_compile_definitions(vp9gpu PRIVATE VK_NO_PROTOTYPES)
target_compile_options(vp9gpu PRIVATE -Wall)
find_package(Threads REQUIRED)
target_link_libraries(vp9gpu PRIVATE ${VP9GPU_LIBVPX_BUILD}/libvpx.a Threads::Threads m ${CMAKE_DL_LIBS})
