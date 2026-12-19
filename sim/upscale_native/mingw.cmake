# Windows from a Mac or Linux with llvm-mingw (github.com/mstorsjo/llvm-mingw, free):
#   cmake -S sim/upscale_native -B <build> -G Ninja -DCMAKE_TOOLCHAIN_FILE=sim/upscale_native/mingw.cmake \
#     -DLLVM_MINGW=<its folder> -DMINGW_ARCH=x86_64|aarch64 [-DGODOT_CPP_DIR=tmp/godot-cpp]
# Direct3D 12 and DXGI come from mingw-w64's own headers and import libraries.
set(CMAKE_SYSTEM_NAME Windows)
if(NOT MINGW_ARCH)
	set(MINGW_ARCH x86_64)
endif()
if(MINGW_ARCH STREQUAL "x86_64")
	set(CMAKE_SYSTEM_PROCESSOR AMD64)
else()
	set(CMAKE_SYSTEM_PROCESSOR ARM64)
endif()
set(CMAKE_C_COMPILER "${LLVM_MINGW}/bin/${MINGW_ARCH}-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "${LLVM_MINGW}/bin/${MINGW_ARCH}-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "${LLVM_MINGW}/bin/${MINGW_ARCH}-w64-mingw32-windres")
set(CMAKE_FIND_ROOT_PATH "${LLVM_MINGW}/${MINGW_ARCH}-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# (cmake passes these to try_compile too)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW MINGW_ARCH)
