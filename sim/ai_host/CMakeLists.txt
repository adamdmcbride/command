# Command Engine, Skirmish AI host (GPL v2 or later). See README.md.
#
# Two ways in (sim/CMakeLists.txt does the first when Python 3 is there):
#   - from sim/CMakeLists.txt with add_subdirectory(ai_host) after barsim_core
#     exists: the host, the link library, the fake AI and the tests;
#   - on its own (cmake -S sim/ai_host): the host process only, which needs
#     nothing of the Sim.
cmake_minimum_required(VERSION 3.20)
if(NOT DEFINED PROJECT_NAME)
	project(barsim_ai_host CXX)
	set(CMAKE_CXX_STANDARD 20)
	set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(AIH_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(AIH_GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(AIH_GENERATED ${AIH_GEN}/host_proxy.inc ${AIH_GEN}/link_dispatch.inc ${AIH_GEN}/events.inc ${AIH_GEN}/commands.inc ${AIH_GEN}/def_export.inc)
add_custom_command(
	OUTPUT ${AIH_GENERATED}
	COMMAND ${Python3_EXECUTABLE} ${AIH_DIR}/tools/ai_callbacks.py --out ${AIH_GEN}
	DEPENDS ${AIH_DIR}/tools/ai_callbacks.py ${AIH_DIR}/link/callbacks_impl.cpp ${AIH_DIR}/link/defs_impl.cpp
	        ${AIH_DIR}/generated/def_fields.tsv
	        ${AIH_DIR}/ai_interface/ExternalAI/Interface/SSkirmishAICallback.h
	        ${AIH_DIR}/ai_interface/ExternalAI/Interface/AISEvents.h
	        ${AIH_DIR}/ai_interface/ExternalAI/Interface/AISCommands.h
	COMMENT "Skirmish AI interface tables"
	VERBATIM)
set(AIH_SIM_H ${AIH_DIR}/../core/include/barsim/sim.h)
add_custom_command(
	OUTPUT ${AIH_GEN}/listener_tee.inc
	COMMAND ${Python3_EXECUTABLE} ${AIH_DIR}/tools/listener_tee.py ${AIH_SIM_H} ${AIH_GEN}/listener_tee.inc
	DEPENDS ${AIH_DIR}/tools/listener_tee.py ${AIH_SIM_H}
	COMMENT "Skirmish AI listener (from sim.h)"
	VERBATIM)
list(APPEND AIH_GENERATED ${AIH_GEN}/listener_tee.inc)
add_custom_target(barsim_ai_generated DEPENDS ${AIH_GENERATED})

set(AIH_INCLUDES ${AIH_DIR}/include ${AIH_DIR}/ai_interface ${AIH_GEN})

add_library(barsim_ai_wire STATIC ${AIH_DIR}/src/wire.cpp)
target_include_directories(barsim_ai_wire PUBLIC ${AIH_INCLUDES})
target_compile_features(barsim_ai_wire PUBLIC cxx_std_20)

# BarsimDefExport: a Skirmish AI that writes Recoil's answers to every definition
# entry (tests/def_export_ai.cpp); run on the oracle
add_library(barsim_def_export_ai MODULE ${AIH_DIR}/tests/def_export_ai.cpp)
add_dependencies(barsim_def_export_ai barsim_ai_generated)
target_include_directories(barsim_def_export_ai PRIVATE ${AIH_DIR}/ai_interface ${AIH_GEN})
set_target_properties(barsim_def_export_ai PROPERTIES OUTPUT_NAME SkirmishAI PREFIX lib SUFFIX ".dylib" LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/def_export)
if(WIN32)
	set_target_properties(barsim_def_export_ai PROPERTIES SUFFIX ".dll")
elseif(NOT APPLE)
	set_target_properties(barsim_def_export_ai PROPERTIES SUFFIX ".so")
endif()

# the AI's process: no Sim, no Godot
add_executable(barsim_ai_host ${AIH_DIR}/src/host_main.cpp)
add_dependencies(barsim_ai_host barsim_ai_generated)
target_link_libraries(barsim_ai_host PRIVATE barsim_ai_wire ${CMAKE_DL_LIBS})
if(MINGW)
	# The AI subprocess must run without a compiler runtime on the player's PATH.
	target_link_options(barsim_ai_host PRIVATE -static)
endif()

if(TARGET barsim_core)
	enable_testing()
	add_library(barsim_ai_link STATIC
		${AIH_DIR}/link/ai_link.cpp
		${AIH_DIR}/link/ai_events.cpp
		${AIH_DIR}/link/callbacks_impl.cpp
		${AIH_DIR}/link/commands_impl.cpp
		${AIH_DIR}/link/ai_runner.cpp
		${AIH_DIR}/link/defs_impl.cpp)
	add_dependencies(barsim_ai_link barsim_ai_generated)
	target_link_libraries(barsim_ai_link PUBLIC barsim_ai_wire barsim_core)
	set_target_properties(barsim_ai_link barsim_ai_wire PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

# the fake AI and the tests (off where another project, the Godot binding, takes the link)
option(AIH_TESTS "Build the Skirmish AI host's tests" ON)
if(AIH_TESTS)
	add_executable(barsim_ai_wire_tests tests/test_ai_wire.cpp)
	target_link_libraries(barsim_ai_wire_tests PRIVATE barsim_ai_wire)
	add_test(NAME barsim_ai_wire_tests COMMAND barsim_ai_wire_tests)
endif()
if(TARGET barsim_core AND AIH_TESTS)

	add_library(barsim_fake_ai MODULE ${AIH_DIR}/tests/fake_ai.cpp)
	target_include_directories(barsim_fake_ai PRIVATE ${AIH_DIR}/ai_interface)
	set_target_properties(barsim_fake_ai PROPERTIES OUTPUT_NAME SkirmishAI PREFIX lib)

	add_executable(barsim_ai_host_tests ${AIH_DIR}/tests/test_ai_host.cpp)
	target_link_libraries(barsim_ai_host_tests PRIVATE barsim_ai_link)
	add_dependencies(barsim_ai_host_tests barsim_ai_host barsim_fake_ai)
	add_executable(barsim_ai_probe ${AIH_DIR}/tests/ai_probe.cpp)
	target_link_libraries(barsim_ai_probe PRIVATE barsim_ai_link)
	add_dependencies(barsim_ai_probe barsim_ai_host)
	add_test(NAME barsim_ai_host_tests COMMAND barsim_ai_host_tests $<TARGET_FILE:barsim_ai_host> $<TARGET_FILE:barsim_fake_ai>)
	add_test(NAME barsim_ai_callbacks_table COMMAND ${Python3_EXECUTABLE} ${AIH_DIR}/tools/ai_callbacks.py --check --out ${AIH_GEN})
endif()
