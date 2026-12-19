# h264gpu: H.264 decoding with CPU entropy decoding (patched FFmpeg libavcodec)
# and Vulkan compute reconstruction (h264vk).
#   cmake -S h264gpu -B build -G Ninja -DFFMPEG_PREFIX=<install dir> \
#         -DFFMPEG_SRC=<patched source dir> -DVULKAN_HEADERS=<Vulkan-Headers>/include
# The Vulkan loader is opened at run time (dlopen libvulkan.so.1).
cmake_minimum_required(VERSION 3.16)
project(h264gpu CXX)

set(FFMPEG_PREFIX "" CACHE PATH "install prefix of the patched libavcodec/libavutil")
set(FFMPEG_SRC "" CACHE PATH "patched FFmpeg source tree (for libavcodec/h264gpu_hook.h)")
set(VULKAN_HEADERS "" CACHE PATH "Vulkan-Headers include directory")
if(NOT EXISTS "${FFMPEG_SRC}/libavcodec/h264gpu_hook.h")
  message(FATAL_ERROR "FFMPEG_SRC must point at the patched FFmpeg tree (scripts/build-deps.sh)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -g")

add_library(h264vk STATIC src/h264vk/h264vk.cpp src/h264vk/recon.cpp)
target_include_directories(h264vk PUBLIC src ${VULKAN_HEADERS} ${FFMPEG_PREFIX}/include)
# h264gpu_hook.h is not installed by FFmpeg; take it from the patched tree.
target_include_directories(h264vk PRIVATE ${FFMPEG_SRC})
target_compile_definitions(h264vk PUBLIC VK_NO_PROTOTYPES)
target_compile_options(h264vk PRIVATE -Wall -Wextra)

find_package(Threads REQUIRED)
add_executable(h264gpu src/app/h264gpu_main.cpp src/app/md5.cpp src/app/vk_setup.cpp)
target_include_directories(h264gpu PRIVATE src/app ${FFMPEG_SRC})
target_compile_options(h264gpu PRIVATE -Wall -Wextra)
target_link_libraries(h264gpu PRIVATE h264vk ${FFMPEG_PREFIX}/lib/libavcodec.a ${FFMPEG_PREFIX}/lib/libavutil.a
                      Threads::Threads m ${CMAKE_DL_LIBS})
