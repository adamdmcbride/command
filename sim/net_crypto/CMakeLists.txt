cmake_minimum_required(VERSION 3.20)
project(net_crypto LANGUAGES C CXX)

# What a match password is proved with (CPace on libsodium): a library of its
# own, never linked into the simulation. The Godot class (godot/) is built with
# sim/godot; on its own this builds the tests:
#   cmake -S sim/net_crypto -B sim/build-net-crypto.nosync -G Ninja
#   cmake --build sim/build-net-crypto.nosync
#   sim/build-net-crypto.nosync/net_crypto_tests
#
# libsodium 1.0.22 (ISC) is not in Git and nothing here downloads it. The archive
# is libsodium-1.0.22.tar.gz, SHA-256
#   adbdd8f16149e81ac6078a03aca6fc03b592b89ef7b5ed83841c086191be3349
# and NET_CRYPTO_LIBSODIUM_DIR is where it was unpacked. Only the few files that
# are needed are compiled, after each has been compared with
# libsodium-1.0.22.sha256; nothing of libsodium's own build is run. Without it
# the game builds, and matches with a password are refused.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
option(NET_CRYPTO_SANITIZE "Address and undefined behaviour sanitizers" OFF)
set(NET_CRYPTO_LIBSODIUM_DIR "${CMAKE_CURRENT_LIST_DIR}/../../tmp/net-src-20261124/src/libsodium-1.0.22" CACHE PATH "libsodium 1.0.22, unpacked")

set(NET_CRYPTO_AVAILABLE OFF)
set(SODIUM "${NET_CRYPTO_LIBSODIUM_DIR}/src/libsodium")
if(NET_CRYPTO_LIBSODIUM_DIR AND EXISTS "${SODIUM}/sodium/utils.c")
	set(NET_CRYPTO_AVAILABLE ON)
	file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/libsodium-1.0.22.sha256" NET_CRYPTO_PINS)
	set(NET_CRYPTO_SODIUM_SOURCES "")
	foreach(pin IN LISTS NET_CRYPTO_PINS)
		string(SUBSTRING "${pin}" 0 64 expected)
		string(SUBSTRING "${pin}" 66 -1 name)
		if(NOT EXISTS "${SODIUM}/${name}")
			message(FATAL_ERROR "net_crypto: ${SODIUM}/${name} is missing: that is not libsodium 1.0.22")
		endif()
		file(SHA256 "${SODIUM}/${name}" found)
		if(NOT found STREQUAL expected)
			message(FATAL_ERROR "net_crypto: ${SODIUM}/${name} is not the file of libsodium 1.0.22 (SHA-256 ${found}, pinned ${expected})")
		endif()
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SODIUM}/${name}")
		if(name MATCHES "\\.c$")
			list(APPEND NET_CRYPTO_SODIUM_SOURCES "${SODIUM}/${name}")
		endif()
	endforeach()
else()
	message(WARNING "net_crypto: libsodium 1.0.22 is not in '${NET_CRYPTO_LIBSODIUM_DIR}': matches with a password will be refused. Set NET_CRYPTO_LIBSODIUM_DIR to its source.")
endif()

# a password's characters: needs no libsodium
add_library(net_crypto_password STATIC src/opaque_string.cpp)
target_include_directories(net_crypto_password PUBLIC include)
set(NET_CRYPTO_TARGETS net_crypto_password)

if(NET_CRYPTO_AVAILABLE)
	add_library(net_crypto_sodium STATIC ${NET_CRYPTO_SODIUM_SOURCES} src/sodium_shim.c)
	target_include_directories(net_crypto_sodium SYSTEM PUBLIC "${SODIUM}/include/sodium" "${SODIUM}/include")
	target_compile_definitions(net_crypto_sodium PUBLIC SODIUM_STATIC=1 PRIVATE CONFIGURED=1)
	# what its configure would find out
	if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT MSVC)
		target_compile_definitions(net_crypto_sodium PRIVATE HAVE_TI_MODE=1)
	endif()
	if(CMAKE_C_BYTE_ORDER STREQUAL "LITTLE_ENDIAN")
		target_compile_definitions(net_crypto_sodium PRIVATE NATIVE_LITTLE_ENDIAN=1)
	endif()
	if(UNIX)
		target_compile_definitions(net_crypto_sodium PRIVATE HAVE_INLINE_ASM=1 HAVE_WEAK_SYMBOLS=1 HAVE_C_VARARRAYS=1 HAVE_ALLOCA_H=1 HAVE_ALLOCA=1 HAVE_RAISE=1
			HAVE_SYS_MMAN_H=1 HAVE_SYS_PARAM_H=1 HAVE_MMAP=1 HAVE_MPROTECT=1 HAVE_MLOCK=1 HAVE_MADVISE=1 HAVE_SYSCONF=1 HAVE_POSIX_MEMALIGN=1)
	endif()
	if(APPLE)
		target_compile_definitions(net_crypto_sodium PRIVATE HAVE_MEMSET_S=1)
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		target_compile_definitions(net_crypto_sodium PRIVATE _GNU_SOURCE=1 HAVE_EXPLICIT_BZERO=1 HAVE_SYS_RANDOM_H=1 HAVE_GETRANDOM=1)
	elseif(WIN32)
		target_link_libraries(net_crypto_sodium PUBLIC advapi32)
	endif()
	if(NOT MSVC)
		# (as libsodium's configure has it)
		target_compile_options(net_crypto_sodium PRIVATE -fno-strict-aliasing -fno-strict-overflow -w)
	endif()
	find_package(Threads REQUIRED)
	add_library(net_crypto STATIC src/cpace.cpp)
	target_link_libraries(net_crypto PUBLIC net_crypto_password PRIVATE net_crypto_sodium PUBLIC Threads::Threads)
	list(APPEND NET_CRYPTO_TARGETS net_crypto net_crypto_sodium)
endif()

foreach(target IN LISTS NET_CRYPTO_TARGETS)
	set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON INTERPROCEDURAL_OPTIMIZATION OFF)
	if(NOT MSVC AND NOT target STREQUAL "net_crypto_sodium")
		target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
	endif()
	if(NET_CRYPTO_SANITIZE)
		target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
		target_link_options(${target} PUBLIC -fsanitize=address,undefined)
	endif()
endforeach()

if(PROJECT_IS_TOP_LEVEL AND NET_CRYPTO_AVAILABLE)
	add_executable(net_crypto_tests tests/test_net_crypto.cpp)
	target_link_libraries(net_crypto_tests PRIVATE net_crypto)
	if(NET_CRYPTO_SANITIZE)
		target_compile_options(net_crypto_tests PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
	endif()
	enable_testing()
	add_test(NAME net_crypto_tests COMMAND net_crypto_tests)
endif()
if(TARGET godot-cpp)
	add_subdirectory(godot)
endif()
