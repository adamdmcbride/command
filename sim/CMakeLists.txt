cmake_minimum_required(VERSION 3.21)
project(barsim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# The platform (layer L1 of docs/NEXT_ENGINE_ARCHITECTURE_2026-11-25.md): maths, the
# libm copies, JSON, the worker pool, the profiler's zones. Nothing here knows a world,
# a unit or a rule (sim/tests/layer_check.py). The simulation's flags are set on it and
# reach everything that links the core.
add_library(barsim_platform STATIC
	core/src/fmath.cpp
	core/src/fmath_libm.cpp
	core/src/json.cpp
	core/src/data_file.cpp
	core/src/worker_pool.cpp
	core/src/profile.cpp
	core/src/profile_counters.cpp
)
add_library(barsim_core STATIC
	core/src/map.cpp
	core/src/defs.cpp
	core/src/defs_economy.cpp
	core/src/unit_tags.cpp
	core/src/team.cpp
	core/src/economy.cpp
	core/src/extractor.cpp
	core/src/unit_ids.cpp
	core/src/yardmap.cpp
	core/src/build_placement.cpp
	core/src/builder.cpp
	core/src/builder_cai.cpp
	core/src/factory.cpp
	core/src/factory_cai.cpp
	core/src/terraform.cpp
	core/src/path.cpp
	core/src/qtpfs_nodes.cpp
	core/src/qtpfs_search.cpp
	core/src/qtpfs_manager.cpp
	core/src/group_path.cpp
	core/src/sim.cpp
	core/src/sync_writes.cpp
	core/src/collisions.cpp
	core/src/feature_push.cpp
	core/src/features.cpp
	core/src/ground_move.cpp
	core/src/model_pieces.cpp
	core/src/unit_script.cpp
	core/src/cob.cpp
	core/src/sim_scripts.cpp
	core/src/script_move.cpp
	core/src/lua_api_terrain.cpp
	core/src/lua_api_objects.cpp
	core/src/synced_rng.cpp
	core/src/weapon_defs.cpp
	core/src/weapon.cpp
	core/src/collision_volume.cpp
	core/src/damage.cpp
	core/src/explosion.cpp
	core/src/map_damage.cpp
	core/src/unit_death.cpp
	core/src/feature_damage.cpp
	core/src/skid.cpp
	core/src/projectile.cpp
	core/src/ground_trace.cpp
	core/src/collision_handler.cpp
	core/src/piece_volumes.cpp
	core/src/weapon_projectile.cpp
	core/src/unit_trap_check.cpp
	core/src/projectile_control.cpp
	core/src/weapon_base.cpp
	core/src/weapon_targeting.cpp
	core/src/slow_targets.cpp
	core/src/direct_control.cpp
	core/src/trace_ray.cpp
	core/src/weapon_beam.cpp
	core/src/weapon_cannon.cpp
	core/src/weapon_missile.cpp
	core/src/mobile_attack_cai.cpp
	core/src/weapon_dgun.cpp
	core/src/weapon_starburst.cpp
	core/src/weapon_emg.cpp
	core/src/weapon_flare.cpp
	core/src/los_map.cpp
	core/src/los_handler.cpp
	core/src/unit_los.cpp
	core/src/cloak.cpp
	core/src/kamikaze.cpp
	core/src/transport_unload.cpp
	core/src/submersible.cpp
	core/src/hapfs_def.cpp
	core/src/hapfs_cache.cpp
	core/src/unit_admin.cpp
	core/src/builder_resurrect.cpp
	core/src/unit_transfer.cpp
	core/src/state_hash.cpp
	core/src/smooth_height_mesh.cpp
	core/src/defs_air.cpp
	core/src/air_move.cpp
	core/src/hover_air_move.cpp
	core/src/strafe_air_move.cpp
	core/src/air_cai.cpp
	core/src/transport.cpp
	core/src/mobile_guard_cai.cpp
	core/src/map_bounds.cpp
	core/src/weapon_bomb.cpp
	core/src/weapon_stockpile.cpp
	core/src/intercept_handler.cpp
	core/src/weapon_lightning.cpp
	core/src/weapon_flame.cpp
	core/src/weapon_shield.cpp
	core/src/weapon_torpedo.cpp
	core/src/net_orders.cpp
	core/src/view.cpp
	core/src/view_stream.cpp
)
# Zones for the Tracy profiler (barsim/profile.h): off by default, and then not
# compiled at all. The source is the copy in the Recoil checkout, used where it
# lies. BARSIM_TRACY is PUBLIC: the Lua host has zones too.
option(BARSIM_TRACY "Zones for the Tracy profiler" OFF)
set(BARSIM_TRACY_DIR "${CMAKE_CURRENT_LIST_DIR}/../upstream/RecoilEngine/rts/lib/tracy/public" CACHE PATH "Tracy's public directory")
if(BARSIM_TRACY)
	if(NOT EXISTS "${BARSIM_TRACY_DIR}/TracyClient.cpp")
		message(FATAL_ERROR "BARSIM_TRACY: no TracyClient.cpp in ${BARSIM_TRACY_DIR}")
	endif()
	add_library(barsim_tracy STATIC "${BARSIM_TRACY_DIR}/TracyClient.cpp")
	target_include_directories(barsim_tracy SYSTEM PUBLIC "${BARSIM_TRACY_DIR}")
	# (on demand: nothing is collected until a profiler connects, as in Recoil)
	target_compile_definitions(barsim_tracy PUBLIC TRACY_ENABLE TRACY_ON_DEMAND TRACY_ONLY_LOCALHOST TRACY_NO_BROADCAST)
	set_target_properties(barsim_tracy PROPERTIES POSITION_INDEPENDENT_CODE ON)
	find_package(Threads REQUIRED)
	target_link_libraries(barsim_tracy PUBLIC Threads::Threads)
	target_compile_definitions(barsim_platform PUBLIC BARSIM_TRACY)
	target_link_libraries(barsim_platform PUBLIC barsim_tracy)
endif()
# The same zones as counters (instructions, cycles, allocations a zone)
option(BARSIM_SYNC_WRITES "Write down what Recoil's sync checksum would hash (sync_writes.h)" OFF)
if(BARSIM_SYNC_WRITES)
	target_compile_definitions(barsim_platform PUBLIC BARSIM_SYNC_WRITES)
endif()
# A check of the frame's systems (barsim/systems.h): what each changed on sampled frames
# against what it declares (slow: the state hash's sections after every system)
option(BARSIM_CHECK_SYSTEMS "Record which sections each system of a frame changes" OFF)
if(BARSIM_CHECK_SYSTEMS)
	target_compile_definitions(barsim_platform PUBLIC BARSIM_CHECK_SYSTEMS)
endif()
option(BARSIM_COUNTERS "Count instructions and allocations per zone (profile_counters.cpp)" OFF)
if(BARSIM_COUNTERS)
	if(BARSIM_TRACY)
		message(FATAL_ERROR "BARSIM_COUNTERS and BARSIM_TRACY are two backends for the same zones")
	endif()
	target_compile_definitions(barsim_platform PUBLIC BARSIM_COUNTERS)
endif()
# Lockstep (core/include/lockstep): the wire format and the sessions of a
# multiplayer match. Game-neutral: no barsim headers, no sockets. The simulation's
# own meaning of an order is core/src/net_orders.cpp (above).
add_library(lockstep STATIC
	core/src/lockstep/wire.cpp
	core/src/lockstep/session.cpp
	core/src/lockstep/datagrams.cpp
)
target_include_directories(lockstep PUBLIC core/include)
set_target_properties(lockstep PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
	target_compile_options(lockstep PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(barsim_core PUBLIC lockstep)
# pow, atan2 and atan for the core (fmath_libm.cpp): streflop's libm files,
# vendored with the Lua VM, compiled once more in a namespace of the core's
# (core/src/libm/*.cpp are one-line wrappers that set the namespace)
set(BARSIM_CORE_LIBM
	core/src/libm/s_fabsf.cpp
	core/src/libm/s_isinff.cpp
	core/src/libm/s_copysignf.cpp
	core/src/libm/s_scalbnf.cpp
	core/src/libm/e_sqrtf.cpp
	core/src/libm/s_atanf.cpp
	core/src/libm/e_atan2f.cpp
	core/src/libm/e_powf.cpp
	core/src/libm/e_logf.cpp
	core/src/libm/e_asinf.cpp
	core/src/libm/e_acosf.cpp
	core/src/libm/s_cbrtf.cpp
	core/src/libm/e_hypotf.cpp
	core/src/libm/s_tanf.cpp
	core/src/libm/k_tanf.cpp
	core/src/libm/e_rem_pio2f.cpp
	core/src/libm/k_rem_pio2f.cpp
	core/src/libm/s_floorf.cpp
)
target_sources(barsim_platform PRIVATE ${BARSIM_CORE_LIBM})
set_source_files_properties(${BARSIM_CORE_LIBM} PROPERTIES
	INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/streflop_libm")
if(NOT MSVC)
	set_source_files_properties(${BARSIM_CORE_LIBM} PROPERTIES COMPILE_OPTIONS "-w")
endif()
find_package(Threads REQUIRED)
target_link_libraries(barsim_platform PUBLIC Threads::Threads)
# zlib: packed data files (core/src/data_file.cpp); the system's on macOS and Linux, the
# copy in third_party/zlib on Windows, which has none (PC-1: nothing here built for it)
if(WIN32)
	enable_language(C)
	file(GLOB BARSIM_ZLIB_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlib/*.c")
	add_library(barsim_zlib STATIC ${BARSIM_ZLIB_SOURCES})
	target_include_directories(barsim_zlib SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/zlib")
	set_target_properties(barsim_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
	add_library(ZLIB::ZLIB ALIAS barsim_zlib)
else()
	find_package(ZLIB REQUIRED)
endif()
target_link_libraries(barsim_platform PUBLIC ZLIB::ZLIB)
target_include_directories(barsim_platform PUBLIC core/include)
set_target_properties(barsim_platform PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(barsim_core PUBLIC barsim_platform)
target_include_directories(barsim_core PUBLIC core/include)
set_target_properties(barsim_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Determinism: the simulation must produce bit-identical floats on every
# machine. That needs strict IEEE semantics: no fused multiply-add, no
# fast-math, no x87. These flags are part of the simulation's contract and are
# PUBLIC so everything that links the core is compiled the same way.
if(MSVC)
	target_compile_options(barsim_platform PUBLIC /fp:strict)
	target_compile_options(barsim_platform PRIVATE /W4)
	target_compile_options(barsim_core PRIVATE /W4)
else()
	target_compile_options(barsim_platform PUBLIC -ffp-contract=off -fno-fast-math)
	target_compile_options(barsim_platform PRIVATE -Wall -Wextra -Wpedantic)
	target_compile_options(barsim_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# The whole program as one (-DBARSIM_LTO=ON), tuned for one processor
# (-DBARSIM_CPU=cortex-a72, or x86-64-v3 and the like; see sim/CMakePresets.json), with a recorded profile
# (-DBARSIM_PGO=generate, run, llvm-profdata merge, -DBARSIM_PGO=file.profdata).
# None of them changes a result: the rules above stay.
# Link time optimisation is on by default where it is known to build and to give the
# same results: clang on a Mac, for the Mac (arm64, and x86_64 under Rosetta), 7 to 9 %
# fewer instructions a step (CPU-2, P1). Elsewhere (gcc, cross builds such as
# scripts/build-platforms.sh's, whose archivers are not checked with LLVM bitcode) it
# stays off unless asked for. (An existing build folder keeps the value it has.)
set(BARSIM_LTO_DEFAULT OFF)
if(APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT CMAKE_CROSSCOMPILING)
	set(BARSIM_LTO_DEFAULT ON)
endif()
option(BARSIM_LTO "Link time optimisation" ${BARSIM_LTO_DEFAULT})
set(BARSIM_CPU "" CACHE STRING "-mcpu= (x86: -march=) for the simulation (empty: the compiler's default)")
set(BARSIM_PGO "" CACHE STRING "generate, or a .profdata file to use (clang)")
set(BARSIM_TUNING "")
if(NOT MSVC)
	if(BARSIM_LTO)
		list(APPEND BARSIM_TUNING $<IF:$<CXX_COMPILER_ID:GNU>,-flto,-flto=thin>)
	endif()
	if(BARSIM_CPU)
		# (an x86 name: what may be used, not only what to tune for. A processor
		# with fused multiply-add still gets none: -ffp-contract=off above.)
		if(BARSIM_CPU MATCHES "^x86-64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i.86)$")
			list(APPEND BARSIM_TUNING -march=${BARSIM_CPU})
		else()
			list(APPEND BARSIM_TUNING -mcpu=${BARSIM_CPU})
		endif()
	endif()
	# (off unless asked for; tools/profile_build.py trains a profile and builds with it)
	if(BARSIM_PGO AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
		message(FATAL_ERROR "BARSIM_PGO needs clang (its -fprofile-instr-* options); this is ${CMAKE_CXX_COMPILER_ID}")
	endif()
	if(BARSIM_PGO STREQUAL "generate")
		list(APPEND BARSIM_TUNING -fprofile-instr-generate)
	elseif(BARSIM_PGO)
		get_filename_component(BARSIM_PGO "${BARSIM_PGO}" ABSOLUTE)
		if(NOT EXISTS "${BARSIM_PGO}")
			message(FATAL_ERROR "BARSIM_PGO: no profile at ${BARSIM_PGO} (sim/tools/profile_build.py makes one)")
		endif()
		list(APPEND BARSIM_TUNING -fprofile-instr-use=${BARSIM_PGO} -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date)
		# (a new profile is a new program: its digest in the flags rebuilds what used the old one)
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BARSIM_PGO}")
		file(SHA256 "${BARSIM_PGO}" BARSIM_PGO_DIGEST)
		string(SUBSTRING "${BARSIM_PGO_DIGEST}" 0 16 BARSIM_PGO_DIGEST)
		set(BARSIM_PGO_DEFINE "BARSIM_PGO_PROFILE=0x${BARSIM_PGO_DIGEST}")
	endif()
	target_compile_options(barsim_platform PUBLIC ${BARSIM_TUNING})
	target_link_options(barsim_platform PUBLIC ${BARSIM_TUNING})
	if(BARSIM_PGO_DEFINE)
		target_compile_definitions(barsim_platform PUBLIC ${BARSIM_PGO_DEFINE})
	endif()
endif()

# The planet game (layer L3, a second rules set; planet.cpp, planet_sim.cpp): its own
# library over the core, linked by what plays it (tests, sim/planet_godot).
add_library(barsim_planet STATIC
	core/src/planet.cpp
	core/src/planet_sim.cpp
)
target_link_libraries(barsim_planet PUBLIC barsim_core)
set_target_properties(barsim_planet PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
	target_compile_options(barsim_planet PRIVATE /W4)
else()
	target_compile_options(barsim_planet PRIVATE -Wall -Wextra -Wpedantic)
endif()

# The game's extension (sim/game_ext, layer L3 beside the rules): stand-ins for one
# game's own scripts that a host installs on its Sim (BarGadgets). Nothing in the core
# names a game (tests/layer_check.py counts what is left there); hosts that play
# that game link this.
add_library(barsim_game_ext STATIC
	game_ext/src/command_gadgets.cpp
	game_ext/src/command_frame_gadgets.cpp
	game_ext/src/command_spawn_drop.cpp
	game_ext/src/fair_ai.cpp
	game_ext/src/command_units.cpp
)
target_include_directories(barsim_game_ext PUBLIC game_ext/include)
target_link_libraries(barsim_game_ext PUBLIC barsim_core)
set_target_properties(barsim_game_ext PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
	target_compile_options(barsim_game_ext PRIVATE /W4)
else()
	target_compile_options(barsim_game_ext PRIVATE -Wall -Wextra -Wpedantic)
endif()

# 0 A.D. compatibility (sim/compat_0ad, layer L3 beside game_ext): 0 A.D.'s template
# rules, fixed-point numbers, file system and replays (docs/ZEROAD_COMPAT.md).
# Nothing in the core or the BAR profile links it.
add_library(zeroad_compat STATIC
	compat_0ad/src/fixed.cpp
	compat_0ad/src/xml.cpp
	compat_0ad/src/param_node.cpp
	compat_0ad/src/template_loader.cpp
	compat_0ad/src/replay.cpp
)
target_include_directories(zeroad_compat PUBLIC compat_0ad/include core/include)
set_target_properties(zeroad_compat PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(zeroad_compat PUBLIC barsim_platform)
if(MSVC)
	target_compile_options(zeroad_compat PRIVATE /W4)
else()
	target_compile_options(zeroad_compat PRIVATE -Wall -Wextra -Wpedantic)
endif()

# A cache model run along (tools/cache_model.cpp; the runner only, clang)
option(BARSIM_CACHE_MODEL "Count the cache misses a small processor would have" OFF)
if(BARSIM_CACHE_MODEL)
	list(APPEND BARSIM_TUNING -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
	target_compile_options(barsim_platform PRIVATE -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
	target_compile_options(barsim_core PRIVATE -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
	target_compile_options(barsim_planet PRIVATE -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
	target_compile_options(barsim_game_ext PRIVATE -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
endif()

# Lua (sim/lua, sim/third_party/lua): Recoil's Lua VM and the host that runs
# BAR's own synced Lua (its gadgets) on a Sim. The core does not depend on it;
# nothing builds it unless something links it.
include(third_party/lua/CMakeLists.txt)
set_target_properties(barsim_luavm PROPERTIES EXCLUDE_FROM_ALL ON)
target_compile_options(barsim_luavm PRIVATE ${BARSIM_TUNING})
if(BARSIM_PGO_DEFINE)
	target_compile_definitions(barsim_luavm PRIVATE ${BARSIM_PGO_DEFINE})
endif()
add_library(barsim_lua STATIC EXCLUDE_FROM_ALL
	lua/src/vfs.cpp
	lua/src/budget.cpp
	lua/src/host.cpp
	lua/src/api_spring.cpp
	lua/src/api_rotation.cpp
	lua/src/api_los.cpp
	lua/src/api_air.cpp
	lua/src/api_transport.cpp
	lua/src/api_match.cpp
	lua/src/api_pieces.cpp
	lua/src/api_projectile.cpp
	lua/src/api_weapon_lane.cpp
	lua/src/api_team_stats.cpp
	lua/src/access.cpp
	lua/src/api_game.cpp
	lua/src/api_objects.cpp
	lua/src/api_terrain.cpp
	lua/src/api_movectrl.cpp
	lua/src/unit_script_lua.cpp
	lua/src/unsynced.cpp
	lua/src/multiplied_defs.cpp
)
target_include_directories(barsim_lua PUBLIC lua/include)
target_link_libraries(barsim_lua PUBLIC barsim_core barsim_luavm)
set_target_properties(barsim_lua PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
	target_compile_options(barsim_lua PRIVATE -Wall -Wextra)
endif()

# Tests and the command-line runner are only built when this is the top-level
# project, not when the Godot binding pulls the core in.
if(PROJECT_IS_TOP_LEVEL)
	# Comparison only. Consumers embedding the core always use the shipping profile.
	option(BARSIM_COMPARE_SEPTEMBER_QUEUE "Replay September with upstream builder queue rules" OFF)
	if(BARSIM_COMPARE_SEPTEMBER_QUEUE)
		set_property(SOURCE core/src/builder_cai.cpp tests/test_core.cpp APPEND PROPERTY
			COMPILE_DEFINITIONS BARSIM_COMPARE_SEPTEMBER_QUEUE=1)
		message(STATUS "September queue comparison enabled. Do not publish replay baselines.")
	endif()
	# The layering (tests/layer_check.py, tests/layer_rules.json): a new violation fails
	# the build before anything of the simulation is compiled. About a second; -DBARSIM_LAYER_CHECK=OFF skips it.
	option(BARSIM_LAYER_CHECK "Check sim/'s layering before building the core" ON)
	find_package(Python3 COMPONENTS Interpreter)
	if(BARSIM_LAYER_CHECK AND Python3_Interpreter_FOUND)
		add_custom_target(barsim_layer_check
			COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/layer_check.py --sim ${CMAKE_CURRENT_SOURCE_DIR}
			COMMENT "Layers of sim/ (tests/layer_check.py)" VERBATIM)
		add_dependencies(barsim_platform barsim_layer_check)
	endif()

	add_executable(zeroad_tests compat_0ad/tests/test_zeroad.cpp)
	target_link_libraries(zeroad_tests PRIVATE zeroad_compat)
	add_executable(zeroad_inspect compat_0ad/tools/zeroad_inspect.cpp)
	target_link_libraries(zeroad_inspect PRIVATE zeroad_compat)

	add_executable(barsim_tests tests/test_core.cpp)
	target_link_libraries(barsim_tests PRIVATE barsim_core barsim_game_ext)

	add_executable(barsim_los_bench EXCLUDE_FROM_ALL tests/los_bench.cpp)
	target_link_libraries(barsim_los_bench PRIVATE barsim_core)

	# the frame's systems: order and declarations (tests/data/systems.txt)
	add_executable(barsim_systems_tests tests/test_systems.cpp)
	target_link_libraries(barsim_systems_tests PRIVATE barsim_core)

	# unit tags: grammar, a pack's units, and the equivalence check over exported data
	add_executable(barsim_tags_tests tests/test_tags.cpp)
	target_link_libraries(barsim_tags_tests PRIVATE barsim_core)

	add_executable(barsim_sync_writes_tests tests/test_sync_writes.cpp)
	target_link_libraries(barsim_sync_writes_tests PRIVATE barsim_core)

	# native skirmish AIs in their own process (ai_host/README.md); barsim_run
	# starts one only with --skirmish-ai
	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		add_subdirectory(ai_host)
	endif()

	add_executable(barsim_run tools/barsim_run.cpp)
	target_link_libraries(barsim_run PRIVATE barsim_core barsim_lua barsim_game_ext)
	if(TARGET barsim_ai_link)
		target_link_libraries(barsim_run PRIVATE barsim_ai_link)
		target_compile_definitions(barsim_run PRIVATE BARSIM_AI_HOST)
		add_dependencies(barsim_run barsim_ai_host)
	endif()
	if(BARSIM_CACHE_MODEL)
		target_sources(barsim_run PRIVATE tools/cache_model.cpp)
		target_compile_definitions(barsim_run PRIVATE BARSIM_CACHE_MODEL)
		target_compile_options(barsim_lua PRIVATE -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
	endif()

	# group orders measured (tools/path_lab.cpp)
	add_executable(path_lab tools/path_lab.cpp)
	target_link_libraries(path_lab PRIVATE barsim_core)

	add_executable(barsim_group_path_tests tests/test_group_path.cpp)
	target_link_libraries(barsim_group_path_tests PRIVATE barsim_core)

	# planet rules on a compiled spherical bundle (tools/mapbundle/test_planet.py runs it)
	add_executable(barsim_planet_tests tests/test_planet.cpp)
	target_link_libraries(barsim_planet_tests PRIVATE barsim_planet)
	add_executable(barsim_planet_sim_tests tests/test_planet_sim.cpp)
	target_link_libraries(barsim_planet_sim_tests PRIVATE barsim_planet barsim_game_ext)
	add_executable(barsim_cob_tests tests/test_cob.cpp)
	target_link_libraries(barsim_cob_tests PRIVATE barsim_core barsim_game_ext)

	# the game's definitions under mod options (multiplied_defs.h)
	add_executable(barsim_defs tools/barsim_defs.cpp)
	target_link_libraries(barsim_defs PRIVATE barsim_lua)

	add_executable(barsim_lua_tests tests/test_lua.cpp)
	target_link_libraries(barsim_lua_tests PRIVATE barsim_lua barsim_game_ext)
	target_include_directories(barsim_lua_tests PRIVATE lua/src)

	add_executable(barsim_lowend_tests tests/test_lowend.cpp)
	target_link_libraries(barsim_lowend_tests PRIVATE barsim_core)

	# what the binding tells of a match, without Godot (godot/barsim_published.h)
	add_executable(barsim_published_tests tests/test_published.cpp godot/barsim_published.cpp godot/barsim_step_ahead.cpp)
	target_include_directories(barsim_published_tests PRIVATE godot)
	target_link_libraries(barsim_published_tests PRIVATE barsim_core)

	add_executable(barsim_fx_colormap_tests tests/test_fx_colormap.cpp)
	add_executable(barsim_fx_expression_tests tests/test_fx_expression.cpp)

	add_executable(barsim_cores tools/cores.cpp)
	target_link_libraries(barsim_cores PRIVATE barsim_core)

	# heat, power and memory of the machine (godot/machine_state.h), without Godot
	add_executable(machine_state_tests tests/test_machine_state.cpp godot/machine_state.cpp)
	target_include_directories(machine_state_tests PRIVATE godot)
	target_link_libraries(machine_state_tests PRIVATE Threads::Threads)
	if(NOT MSVC)
		target_compile_options(machine_state_tests PRIVATE -Wall -Wextra)
	endif()
	if(APPLE)
		target_link_libraries(machine_state_tests PRIVATE "-framework IOKit" "-framework CoreFoundation")
	endif()

	# Metal's and the system's facts of this Apple device (godot/apple_device.h), read for real
	if(APPLE)
		enable_language(OBJCXX)
		add_executable(apple_device_tests tests/test_apple_device.cpp godot/apple_device.cpp godot/apple_device.mm)
		target_include_directories(apple_device_tests PRIVATE godot)
		set_source_files_properties(godot/apple_device.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
		target_link_libraries(apple_device_tests PRIVATE "-framework Foundation" "-framework Metal" "-framework IOKit" "-framework AppKit")
	endif()

	enable_testing()
	add_test(NAME machine_state_tests COMMAND machine_state_tests)
	add_test(NAME barsim_published_tests COMMAND barsim_published_tests)
	add_test(NAME barsim_fx_colormap_tests COMMAND barsim_fx_colormap_tests)
	add_test(NAME barsim_fx_expression_tests COMMAND barsim_fx_expression_tests)
	add_test(NAME barsim_group_path_tests COMMAND barsim_group_path_tests)
	add_test(NAME barsim_lowend_tests COMMAND barsim_lowend_tests)
	add_test(NAME barsim_tests COMMAND barsim_tests)
	add_test(NAME barsim_sync_writes_tests COMMAND barsim_sync_writes_tests)
	add_test(NAME barsim_systems_tests COMMAND barsim_systems_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/systems.txt)
	add_test(NAME barsim_cob_tests COMMAND barsim_cob_tests)
	add_test(NAME barsim_lua_tests COMMAND barsim_lua_tests)
endif()

# Cross-play (XP-3): watching a live match of a stock Recoil server on a private
# network as a spectator (sim/net_crossplay/README.md); off by default. With it
# barsim_run takes --watch-recoil (the sync checksum needs BARSIM_SYNC_WRITES too).
option(BARSIM_CROSSPLAY_LAN "Build the LAN spectator of a stock Recoil server (sim/net_crossplay)" OFF)
if(BARSIM_CROSSPLAY_LAN AND PROJECT_IS_TOP_LEVEL)
	if(WIN32)
		message(FATAL_ERROR "BARSIM_CROSSPLAY_LAN: the spectator's sockets are POSIX only so far")
	endif()
	find_package(Threads REQUIRED)
	add_library(barsim_lan_spectator STATIC net_crossplay/lan_spectator.cpp net_crossplay/lan_wire.cpp
		net_crossplay/lan_client.cpp net_crossplay/lan_feed.cpp)
	target_include_directories(barsim_lan_spectator PUBLIC net_crossplay)
	target_link_libraries(barsim_lan_spectator PUBLIC barsim_core Threads::Threads)
	add_executable(barsim_lan_spectator_tests net_crossplay/test_lan_spectator.cpp)
	target_link_libraries(barsim_lan_spectator_tests PRIVATE barsim_lan_spectator)
	add_test(NAME barsim_lan_spectator_tests COMMAND barsim_lan_spectator_tests)
	if(TARGET barsim_run)
		target_link_libraries(barsim_run PRIVATE barsim_lan_spectator)
		target_compile_definitions(barsim_run PRIVATE BARSIM_CROSSPLAY_LAN)
	endif()
endif()
