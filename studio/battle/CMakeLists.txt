# The battle simulation (../../sim/core), built for ../build.sh with the simulation's own rules for floating point.
cmake_minimum_required(VERSION 3.21)
project(battle LANGUAGES CXX)
set(CMAKE_CXX_VISIBILITY_PRESET hidden) # Command's own library holds the same names
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if(PROJECT_IS_TOP_LEVEL) # Command, which builds this too (../../sim/godot), keeps its own
	set(BARSIM_LTO OFF CACHE BOOL "")
endif()
add_subdirectory(../../sim sim EXCLUDE_FROM_ALL)
add_custom_target(battle ALL DEPENDS barsim_core)
