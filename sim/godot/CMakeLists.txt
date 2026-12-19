cmake_minimum_required(VERSION 3.20)
project(barsim_gdextension LANGUAGES CXX)

# Builds libbarsim_gdextension into godot/bin/ so the Godot project can load
# the native simulation as the `BarSimNative` class.
#
#   cmake -S sim/godot -B sim/build-godot.nosync -G Ninja -DGODOT_CPP_DIR=tmp/godot-cpp
#   cmake --build sim/build-godot.nosync

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(GODOT_CPP_DIR "" CACHE PATH "Path to a godot-cpp checkout")
set(GODOT_EXTENSION_OUTPUT_DIR "${PROJECT_ROOT}/godot/bin" CACHE PATH "Output directory for Godot extension libraries")

include("${PROJECT_ROOT}/sim/cmake/studio48.cmake")
if(NOT GODOTCPP_BUILD_PROFILE)
	set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/godot_cpp_build_profile.json" CACHE FILEPATH "Godot C++ binding trim profile" FORCE)
endif()
set(GODOTCPP_TARGET "template_debug" CACHE STRING "godot-cpp target" FORCE)
set(GODOTCPP_ENABLE_TESTING OFF CACHE BOOL "Disable godot-cpp tests" FORCE)
set(GODOTCPP_GENERATE_TEMPLATE_GET_NODE OFF CACHE BOOL "Keep generated bindings smaller" FORCE)

# Windows: the C++ runtime inside each library (godot-cpp means to, but its Linux
# option of the same name, OFF, is declared first and wins): a player's Godot folder
# has no libc++.dll or libunwind.dll (scripts/check-windows-extensions.sh)
if(WIN32)
	set(GODOTCPP_USE_STATIC_CPP ON CACHE BOOL "" FORCE)
endif()
add_subdirectory("${GODOT_CPP_DIR}" "${CMAKE_BINARY_DIR}/godot-cpp")
# The simulation core, with its determinism flags (see sim/CMakeLists.txt).
# BARSIM_SIM_DIR: another checkout of sim/ to build the core from (the binding
# of a tree whose core is being edited, against the last committed core).
set(BARSIM_SIM_DIR "${PROJECT_ROOT}/sim" CACHE PATH "The sim/ directory the core and the Lua host are built from")
# COMMAND_ENGINE_BATTLE: the engine's battle simulation (studio/battle), as every game made with it has.
option(COMMAND_ENGINE_BATTLE "The battle simulation is the engine's" OFF)
if(COMMAND_ENGINE_BATTLE)
	add_subdirectory("${PROJECT_ROOT}/studio/battle" "${CMAKE_BINARY_DIR}/barsim")
else()
	add_subdirectory("${BARSIM_SIM_DIR}" "${CMAKE_BINARY_DIR}/barsim")
endif()

# The match password (libcommandnet_gdextension, a library of its own: nothing of it
# is linked into the simulation).
add_subdirectory("${PROJECT_ROOT}/sim/net_crypto" "${CMAKE_BINARY_DIR}/net_crypto")
add_subdirectory("${PROJECT_ROOT}/sim/net_rtc" "${CMAKE_BINARY_DIR}/net_rtc")

# Recoil's native Skirmish AIs (BARb) through the Skirmish AI host (sim/ai_host, lane A):
# the link into the binding, the host program next to it (bin/ai/barsim_ai_host). Not on
# iOS, which starts no other process.
set(BARSIM_BINDING_AI_HOST OFF)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		set(AIH_TESTS OFF CACHE BOOL "" FORCE)
		add_subdirectory("${BARSIM_SIM_DIR}/ai_host" "${CMAKE_BINARY_DIR}/ai_host")
		set(BARSIM_BINDING_AI_HOST ON)
	endif()
endif()

add_library(barsim_gdextension SHARED
	barsim_native.cpp
	barsim_native.h
	barsim_native_ai.cpp
	barsim_skirmish_ai.h
	barsim_native_rigs.cpp
	barsim_native_fx.cpp
	barsim_fx_rows.cpp
	barsim_battle_fx.cpp
	mesh_levels.cpp
	mesh_levels.h
	effect_budget.cpp
	effect_budget.h
	motion_batch.cpp
	motion_batch.h
	barsim_published.cpp
	barsim_published.h
	barsim_step_ahead.cpp
	barsim_step_ahead.h
	barsim_net.cpp
	barsim_net.h
	machine_state.cpp
	machine_state.h
	machine_state_source.cpp
	machine_state_source.h
	apple_device.cpp
	apple_device.h
	apple_device_source.cpp
	apple_device_source.h
	engine_memory.cpp
	engine_memory.h
	thread_lift.cpp
	thread_lift.h
	hud_look.cpp
	hud_look.h
	system_game_mode.cpp
	system_game_mode.h
	system_game_mode_source.cpp
	system_game_mode_source.h
	register_types.cpp
)
# Watching a live match of a stock Recoil server on a private network (cross-play
# XP-3, sim/net_crossplay/README.md): BarRecoilWatch runs the command-line runner's
# own watch (sim/tools/barsim_run.cpp, built here as BarsimRunMain) on a thread.
# Inert until a script starts one; the game shows it only with a developer option.
# Its checksum needs BARSIM_SYNC_WRITES (a build of its own); without it a watch is
# drawn but not checked. POSIX sockets: not on Windows yet.
option(BARSIM_RECOIL_WATCH "Watch a live Recoil match (BarRecoilWatch)" ON)
if(BARSIM_RECOIL_WATCH AND NOT WIN32)
	target_sources(barsim_gdextension PRIVATE
		barsim_recoil_watch.cpp
		barsim_recoil_watch.h
		"${BARSIM_SIM_DIR}/tools/barsim_run.cpp"
		"${BARSIM_SIM_DIR}/net_crossplay/lan_spectator.cpp"
		"${BARSIM_SIM_DIR}/net_crossplay/lan_wire.cpp"
		"${BARSIM_SIM_DIR}/net_crossplay/lan_client.cpp"
		"${BARSIM_SIM_DIR}/net_crossplay/lan_feed.cpp")
	target_include_directories(barsim_gdextension PRIVATE "${BARSIM_SIM_DIR}/tools" "${BARSIM_SIM_DIR}/net_crossplay")
	target_compile_definitions(barsim_gdextension PRIVATE BARSIM_RECOIL_WATCH BARSIM_RUN_LIBRARY BARSIM_CROSSPLAY_LAN)
endif()
# Metal's and the system's facts of an Apple device (apple_device.h, APPLE-FIX):
# Objective-C++; MetalFX is opened at run time (the iOS Simulator SDK has none).
if(APPLE)
	enable_language(OBJCXX)
	target_sources(barsim_gdextension PRIVATE apple_device.mm)
	set_source_files_properties(apple_device.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
	target_link_libraries(barsim_gdextension PRIVATE "-framework Foundation" "-framework Metal")
endif()
if(APPLE AND CMAKE_SYSTEM_NAME STREQUAL "iOS")
	target_link_libraries(barsim_gdextension PRIVATE "-framework CoreFoundation" "-framework UIKit")
elseif(APPLE)
	target_link_libraries(barsim_gdextension PRIVATE "-framework IOKit" "-framework CoreFoundation" "-framework AppKit")
elseif(UNIX)
	# (system_game_mode.cpp opens libgamemode.so.0 if it is there)
	target_link_libraries(barsim_gdextension PRIVATE ${CMAKE_DL_LIBS})
endif()
# What two copies of the game compare before they play together
# (BarLockstepGame::source_digest): a digest of every source the simulation is
# built from. Not of the library, which differs between machines that simulate
# the same.
file(GLOB_RECURSE BARSIM_DIGEST_SOURCES CONFIGURE_DEPENDS
	"${BARSIM_SIM_DIR}/core/*.cpp" "${BARSIM_SIM_DIR}/core/*.h" "${BARSIM_SIM_DIR}/core/*.inl" "${BARSIM_SIM_DIR}/core/*.inc"
	"${BARSIM_SIM_DIR}/lua/src/*" "${BARSIM_SIM_DIR}/lua/include/*" "${BARSIM_SIM_DIR}/game_ext/*" "${BARSIM_SIM_DIR}/third_party/*.cpp" "${BARSIM_SIM_DIR}/third_party/*.c" "${BARSIM_SIM_DIR}/third_party/*.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/barsim_native.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/barsim_native_ai.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/barsim_net.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/barsim_net.h")
list(SORT BARSIM_DIGEST_SOURCES)
set(BARSIM_DIGEST_TEXT "")
foreach(source IN LISTS BARSIM_DIGEST_SOURCES)
	file(SHA256 "${source}" digest)
	string(APPEND BARSIM_DIGEST_TEXT "${digest}\n")
endforeach()
string(SHA256 BARSIM_SOURCE_DIGEST "${BARSIM_DIGEST_TEXT}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${BARSIM_DIGEST_SOURCES})
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/barsim_source_digest.h" CONTENT "#pragma once\n#define BARSIM_SOURCE_DIGEST \"@BARSIM_SOURCE_DIGEST@\"\n" @ONLY)
target_include_directories(barsim_gdextension PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# barsim_lua: the host that runs BAR's own gadgets (brings barsim_luavm).
target_link_libraries(barsim_gdextension PRIVATE godot-cpp barsim_core barsim_lua barsim_game_ext)

set_target_properties(barsim_gdextension PROPERTIES
	LIBRARY_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}"
	RUNTIME_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}"
)
include("${PROJECT_ROOT}/sim/cmake/extension_name.cmake")
extension_library_name(barsim_gdextension)
command_check_dso(barsim_gdextension)
# the sources it was built from, inside it (scripts/check-native-libs.sh)
include("${PROJECT_ROOT}/sim/cmake/source_stamp.cmake")
command_source_stamp(barsim_gdextension sim/CMakeLists.txt sim/cmake sim/core sim/game_ext sim/lua sim/godot sim/ai_host
	sim/net_crossplay sim/tools/barsim_run.cpp sim/third_party)

if(BARSIM_BINDING_AI_HOST)
	target_link_libraries(barsim_gdextension PRIVATE barsim_ai_link)
	target_compile_definitions(barsim_gdextension PRIVATE BARSIM_AI_HOST)
	add_dependencies(barsim_gdextension barsim_ai_host)
	# the host program where the game finds it (godot/bin/ai; the Mac app: Contents/MacOS/ai)
	add_custom_command(TARGET barsim_gdextension POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory "${GODOT_EXTENSION_OUTPUT_DIR}/ai"
		COMMAND ${CMAKE_COMMAND} -E rm -f "${GODOT_EXTENSION_OUTPUT_DIR}/ai/barsim_ai_host${CMAKE_EXECUTABLE_SUFFIX}"
		COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:barsim_ai_host>" "${GODOT_EXTENSION_OUTPUT_DIR}/ai/barsim_ai_host${CMAKE_EXECUTABLE_SUFFIX}"
		VERBATIM)
endif()
