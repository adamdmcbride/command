cmake_minimum_required(VERSION 3.20)
project(barplanet_gdextension LANGUAGES CXX)

# The planet game (sim/core's PlanetSim) as the Godot class BarPlanetSim, in a library of
# its own: the flat game's does not have to be rebuilt for it, nor it for the flat game.
#   cmake -S sim/planet_godot -B sim/build-planet.nosync -G Ninja -DGODOT_CPP_DIR=tmp/godot-cpp
#   cmake --build sim/build-planet.nosync

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(GODOT_CPP_DIR "" CACHE PATH "Path to a godot-cpp checkout")
include("${PROJECT_ROOT}/sim/cmake/studio48.cmake")
set(GODOTCPP_BUILD_PROFILE "${PROJECT_ROOT}/sim/godot/godot_cpp_build_profile.json" CACHE FILEPATH "" FORCE)
set(GODOTCPP_TARGET "template_debug" CACHE STRING "" FORCE)
# Windows: the C++ runtime inside each library (godot-cpp means to, but its Linux
# option of the same name, OFF, is declared first and wins): a player's Godot folder
# has no libc++.dll or libunwind.dll (scripts/check-windows-extensions.sh)
if(WIN32)
	set(GODOTCPP_USE_STATIC_CPP ON CACHE BOOL "" FORCE)
endif()
add_subdirectory("${GODOT_CPP_DIR}" "${CMAKE_BINARY_DIR}/godot-cpp")
add_subdirectory("${PROJECT_ROOT}/sim" "${CMAKE_BINARY_DIR}/barsim")
add_library(barplanet_gdextension SHARED command_planet_sim.cpp)
target_link_libraries(barplanet_gdextension PRIVATE godot-cpp barsim_planet barsim_game_ext)
set(GODOT_EXTENSION_OUTPUT_DIR "${PROJECT_ROOT}/godot/bin" CACHE PATH "Output directory for Godot extension libraries")
set_target_properties(barplanet_gdextension PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}" RUNTIME_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}")
include("${PROJECT_ROOT}/sim/cmake/extension_name.cmake")
extension_library_name(barplanet_gdextension)
command_check_dso(barplanet_gdextension)
# the sources it was built from, inside it (scripts/check-native-libs.sh)
include("${PROJECT_ROOT}/sim/cmake/source_stamp.cmake")
command_source_stamp(barplanet_gdextension sim/CMakeLists.txt sim/cmake sim/core sim/planet_godot sim/third_party)
