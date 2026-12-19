# Cross build for Linux (x86_64 or arm64) from another system with clang and lld,
# against a Debian 12 sysroot (glibc 2.36, libstdc++ of gcc 12), so the libraries
# load on Debian 12, Raspberry Pi OS 12, Ubuntu 22.04 and anything newer.
#   -DCMAKE_TOOLCHAIN_FILE=sim/cmake/linux-clang-debian.cmake -DLINUX_ARCH=x86_64|aarch64
#   -DLINUX_SYSROOT=<dir> [-DLINUX_LLVM=<llvm bin dir>] [-DLINUX_LLD=<ld.lld>]
# The sysroot: scripts/platforms/debian-sysroot.sh (the downloaded Debian packages, checked).
# Used by scripts/build-platforms.sh; on Linux itself none of this is needed.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LINUX_ARCH LINUX_SYSROOT LINUX_LLVM LINUX_LLD)
if(NOT LINUX_SYSROOT OR NOT LINUX_ARCH)
	message(FATAL_ERROR "linux-clang-debian: set LINUX_ARCH and LINUX_SYSROOT")
endif()
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR ${LINUX_ARCH})
if(NOT LINUX_LLVM)
	set(LINUX_LLVM /opt/homebrew/opt/llvm/bin)
endif()
if(NOT LINUX_LLD)
	set(LINUX_LLD /opt/homebrew/bin/ld.lld)
endif()
set(CMAKE_SYSROOT "${LINUX_SYSROOT}")
foreach(language C CXX)
	set(CMAKE_${language}_COMPILER_TARGET ${LINUX_ARCH}-linux-gnu)
endforeach()
set(CMAKE_C_COMPILER "${LINUX_LLVM}/clang")
set(CMAKE_CXX_COMPILER "${LINUX_LLVM}/clang++")
set(CMAKE_AR "${LINUX_LLVM}/llvm-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB "${LINUX_LLVM}/llvm-ranlib" CACHE FILEPATH "")
set(CMAKE_NM "${LINUX_LLVM}/llvm-nm" CACHE FILEPATH "")
set(CMAKE_STRIP "${LINUX_LLVM}/llvm-strip" CACHE FILEPATH "")
set(CMAKE_OBJCOPY "${LINUX_LLVM}/llvm-objcopy" CACHE FILEPATH "")
# clang's own configuration files are for the machine it runs on
set(CMAKE_C_FLAGS_INIT "--no-default-config")
set(CMAKE_CXX_FLAGS_INIT "--no-default-config")
set(CMAKE_EXE_LINKER_FLAGS_INIT "--no-default-config --ld-path=${LINUX_LLD}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "--no-default-config --ld-path=${LINUX_LLD}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "--no-default-config --ld-path=${LINUX_LLD}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
