cmake_minimum_required(VERSION 3.20)
project(command_tiles3d LANGUAGES CXX)

# CommandTiles3D (TILES-1 trial): OGC 3D Tiles drawn in Godot through cesium-native, in a
# library of its own (nothing else links cesium-native). cesium-native is built and installed
# outside the repository (its static libraries and its vcpkg dependencies):
#   cmake -S sim/tiles_godot -B sim/build-tiles.nosync -G Ninja -DGODOT_CPP_DIR=tmp/godot-cpp \
#         -DCESIUM_PREFIX=<cesium-native install> -DCESIUM_DEPS=<vcpkg installed/arm64-osx>
#   cmake --build sim/build-tiles.nosync

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(GODOT_CPP_DIR "" CACHE PATH "Path to a godot-cpp checkout")
set(CESIUM_PREFIX "" CACHE PATH "cesium-native install prefix (include/, lib/)")
set(CESIUM_DEPS "" CACHE PATH "vcpkg installed triplet folder of cesium-native's dependencies")
get_filename_component(GODOT_CPP_DIR "${GODOT_CPP_DIR}" ABSOLUTE BASE_DIR "${PROJECT_ROOT}")
if(COMMAND_STUDIO_BINDING_DIR)
	include("${PROJECT_ROOT}/sim/cmake/studio48.cmake")
else()
	set(GODOTCPP_CUSTOM_API_FILE "${PROJECT_ROOT}/godot/extension_api.json" CACHE FILEPATH "" FORCE)
endif()
set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/godot_cpp_build_profile.json" CACHE FILEPATH "" FORCE)
set(GODOTCPP_TARGET "template_debug" CACHE STRING "" FORCE)
# Windows: the C++ runtime inside the library, as the game's own (sim/godot/CMakeLists.txt)
if(WIN32)
	set(GODOTCPP_USE_STATIC_CPP ON CACHE BOOL "" FORCE)
endif()
add_subdirectory("${GODOT_CPP_DIR}" "${CMAKE_BINARY_DIR}/godot-cpp")
# sim/core's planet geometry (barsim::Planet::Direction): a changed tile rebuilt where the game has it
add_subdirectory("${PROJECT_ROOT}/sim" "${CMAKE_BINARY_DIR}/barsim")

add_library(command_tiles3d SHARED command_tiles3d.cpp)
target_include_directories(command_tiles3d PRIVATE "${CESIUM_PREFIX}/include" "${CESIUM_DEPS}/include")
# (as cesium-native was built: spdlog as its compiled library over an external fmt, one copy of it)
target_compile_definitions(command_tiles3d PRIVATE GLM_FORCE_XYZW_ONLY GLM_FORCE_EXPLICIT_CTOR GLM_FORCE_INTRINSICS GLM_ENABLE_EXPERIMENTAL
	SPDLOG_COMPILED_LIB SPDLOG_FMT_EXTERNAL LIBASYNC_STATIC)
# Windows' headers, without the macros that clash with cesium-native's names (OPAQUE, min, max)
if(WIN32)
	target_compile_definitions(command_tiles3d PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX NOGDI)
endif()
file(GLOB CESIUM_LIBS "${CESIUM_PREFIX}/lib/*.a")
file(GLOB CESIUM_DEP_LIBS "${CESIUM_DEPS}/lib/*.a")
# Apple's linker searches archives in any order; elsewhere they are a group
if(APPLE)
	target_link_libraries(command_tiles3d PRIVATE godot-cpp barsim_planet ${CESIUM_LIBS} ${CESIUM_DEP_LIBS} "-framework CoreFoundation" "-framework Security")
elseif(WIN32)
	target_link_libraries(command_tiles3d PRIVATE godot-cpp barsim_planet -Wl,--start-group ${CESIUM_LIBS} ${CESIUM_DEP_LIBS} -Wl,--end-group
		ws2_32 crypt32 bcrypt advapi32 user32 dbghelp)
	target_link_options(command_tiles3d PRIVATE -static-libgcc -static-libstdc++ -static)
else()
	target_link_libraries(command_tiles3d PRIVATE godot-cpp barsim_planet -Wl,--start-group ${CESIUM_LIBS} ${CESIUM_DEP_LIBS} -Wl,--end-group pthread dl)
	# (the archives' own symbols stay inside: nothing of cesium-native's dependencies is exported)
	target_link_options(command_tiles3d PRIVATE -Wl,--exclude-libs,ALL)
endif()
set(GODOT_EXTENSION_OUTPUT_DIR "${PROJECT_ROOT}/godot/bin" CACHE PATH "Output directory for Godot extension libraries")
set_target_properties(command_tiles3d PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}" RUNTIME_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}")
include("${PROJECT_ROOT}/sim/cmake/extension_name.cmake")
extension_library_name(command_tiles3d)
# the sources it was built from, inside it (scripts/check-native-libs.sh); cesium-native and its
# dependencies are built by scripts/build-tiles3d.sh from the versions it names
include("${PROJECT_ROOT}/sim/cmake/source_stamp.cmake")
command_source_stamp(command_tiles3d sim/tiles_godot scripts/build-tiles3d.sh sim/CMakeLists.txt sim/cmake sim/core sim/third_party godot/extension_api.json)
