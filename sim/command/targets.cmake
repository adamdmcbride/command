# Native Command simulation shared by the game, headless tools and the standalone build.
add_library(commandsim_core STATIC
	"${CMAKE_CURRENT_LIST_DIR}/src/fmath.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/json.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/map.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/command_engine_orbit.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/command_engine_flight.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/planet.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/planet_sim.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/planet_vision.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/defs.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/defs_economy.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/team.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/economy.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/extractor.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_ids.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/yardmap.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/build_placement.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/builder.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/builder_cai.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/factory.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/factory_cai.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/terraform.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/path.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/qtpfs_nodes.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/qtpfs_search.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/qtpfs_manager.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/sim.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/collisions.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/feature_push.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/features.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/ground_move.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/model_pieces.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_script.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/cob.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/sim_scripts.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/command_gadgets.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/script_move.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/synced_rng.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_defs.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/fmath_libm.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/collision_volume.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/damage.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/explosion.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/map_damage.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_death.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/feature_damage.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/skid.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/projectile.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/ground_trace.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/collision_handler.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/piece_volumes.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_projectile.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_trap_check.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/projectile_control.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_base.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_targeting.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/trace_ray.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_beam.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_cannon.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_missile.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/mobile_attack_cai.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/command_weapon_gadgets.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_dgun.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_starburst.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/command_dgun_gadget.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/los_map.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/los_handler.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_los.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/cloak.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_admin.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/builder_resurrect.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/unit_transfer.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/smooth_height_mesh.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/defs_air.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/air_move.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/hover_air_move.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/strafe_air_move.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/air_cai.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/transport.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/mobile_guard_cai.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/map_bounds.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_bomb.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_stockpile.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/intercept_handler.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_lightning.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_flame.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_shield.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/weapon_torpedo.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/net_orders.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/worker_pool.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/view.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/view_stream.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/profile.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/profile_counters.cpp"
)
# Zones for the Tracy profiler (commandsim/profile.h): off by default, and then not
# compiled at all. The source is the copy in the Recoil checkout, used where it
# lies. COMMANDSIM_TRACY is PUBLIC: the Lua host has zones too.
option(COMMANDSIM_TRACY "Zones for the Tracy profiler" OFF)
set(COMMANDSIM_TRACY_DIR "${CMAKE_CURRENT_LIST_DIR}/../../upstream/RecoilEngine/rts/lib/tracy/public" CACHE PATH "Tracy's public directory")
if(COMMANDSIM_TRACY)
	if(NOT EXISTS "${COMMANDSIM_TRACY_DIR}/TracyClient.cpp")
		message(FATAL_ERROR "COMMANDSIM_TRACY: no TracyClient.cpp in ${COMMANDSIM_TRACY_DIR}")
	endif()
	add_library(commandsim_tracy STATIC "${COMMANDSIM_TRACY_DIR}/TracyClient.cpp")
	target_include_directories(commandsim_tracy SYSTEM PUBLIC "${COMMANDSIM_TRACY_DIR}")
	# (on demand: nothing is collected until a profiler connects, as in Recoil)
	target_compile_definitions(commandsim_tracy PUBLIC TRACY_ENABLE TRACY_ON_DEMAND TRACY_ONLY_LOCALHOST TRACY_NO_BROADCAST)
	set_target_properties(commandsim_tracy PROPERTIES POSITION_INDEPENDENT_CODE ON)
	find_package(Threads REQUIRED)
	target_link_libraries(commandsim_tracy PUBLIC Threads::Threads)
	target_compile_definitions(commandsim_core PUBLIC COMMANDSIM_TRACY)
	target_link_libraries(commandsim_core PUBLIC commandsim_tracy)
endif()
# The same zones as counters (instructions, cycles, allocations a zone)
option(COMMANDSIM_COUNTERS "Count instructions and allocations per zone (profile_counters.cpp)" OFF)
if(COMMANDSIM_COUNTERS)
	if(COMMANDSIM_TRACY)
		message(FATAL_ERROR "COMMANDSIM_COUNTERS and COMMANDSIM_TRACY are two backends for the same zones")
	endif()
	target_compile_definitions(commandsim_core PUBLIC COMMANDSIM_COUNTERS)
endif()
# Lockstep (core/include/lockstep): the wire format and the sessions of a
# multiplayer match. Game-neutral: no commandsim headers, no sockets. The simulation's
# own meaning of an order is core/src/net_orders.cpp (above).
add_library(lockstep STATIC
	"${CMAKE_CURRENT_LIST_DIR}/src/lockstep/wire.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/lockstep/session.cpp"
)
target_include_directories(lockstep PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
set_target_properties(lockstep PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
	target_compile_options(lockstep PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(commandsim_core PUBLIC lockstep)
# pow, atan2 and atan for the core (fmath_libm.cpp): streflop's libm files,
# vendored with the Lua VM, compiled once more in a namespace of the core's
# (core/src/libm/*.cpp are one-line wrappers that set the namespace)
set(COMMANDSIM_CORE_LIBM
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_fabsf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_isinff.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_copysignf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_scalbnf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_sqrtf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_atanf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_atan2f.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_powf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_logf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_asinf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_acosf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_cbrtf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_hypotf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_tanf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/k_tanf.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/e_rem_pio2f.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/k_rem_pio2f.cpp"
	"${CMAKE_CURRENT_LIST_DIR}/src/libm/s_floorf.cpp"
)
target_sources(commandsim_core PRIVATE ${COMMANDSIM_CORE_LIBM})
set_source_files_properties(${COMMANDSIM_CORE_LIBM} PROPERTIES
	INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/../third_party/lua/streflop_libm")
if(NOT MSVC)
	set_source_files_properties(${COMMANDSIM_CORE_LIBM} PROPERTIES COMPILE_OPTIONS "-w")
endif()
find_package(Threads REQUIRED)
target_link_libraries(commandsim_core PUBLIC Threads::Threads)
target_include_directories(commandsim_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
set_target_properties(commandsim_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Determinism: the simulation must produce bit-identical floats on every
# machine. That needs strict IEEE semantics: no fused multiply-add, no
# fast-math, no x87. These flags are part of the simulation's contract and are
# PUBLIC so everything that links the core is compiled the same way.
if(MSVC)
	target_compile_options(commandsim_core PUBLIC /fp:strict)
	target_compile_options(commandsim_core PRIVATE /W4)
else()
	target_compile_options(commandsim_core PUBLIC -ffp-contract=off -fno-fast-math)
	target_compile_options(commandsim_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# The whole program as one (-DCOMMANDSIM_LTO=ON), tuned for one processor
# (-DCOMMANDSIM_CPU=cortex-a72; see sim/CMakePresets.json), with a recorded profile
# (-DCOMMANDSIM_PGO=generate, run, llvm-profdata merge, -DCOMMANDSIM_PGO=file.profdata).
# None of them changes a result: the rules above stay.
option(COMMANDSIM_LTO "Link time optimisation" OFF)
set(COMMANDSIM_CPU "" CACHE STRING "-mcpu= for the simulation (empty: the compiler's default)")
set(COMMANDSIM_PGO "" CACHE STRING "generate, or a .profdata file to use (clang)")
set(COMMANDSIM_TUNING "")
if(NOT MSVC)
	if(COMMANDSIM_LTO)
		list(APPEND COMMANDSIM_TUNING $<IF:$<CXX_COMPILER_ID:GNU>,-flto,-flto=thin>)
	endif()
	if(COMMANDSIM_CPU)
		list(APPEND COMMANDSIM_TUNING -mcpu=${COMMANDSIM_CPU})
	endif()
	if(COMMANDSIM_PGO STREQUAL "generate")
		list(APPEND COMMANDSIM_TUNING -fprofile-instr-generate)
	elseif(COMMANDSIM_PGO)
		list(APPEND COMMANDSIM_TUNING -fprofile-instr-use=${COMMANDSIM_PGO} -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date)
	endif()
	target_compile_options(commandsim_core PUBLIC ${COMMANDSIM_TUNING})
	target_link_options(commandsim_core PUBLIC ${COMMANDSIM_TUNING})
endif()

# A cache model run along (tools/cache_model.cpp; the runner only, clang)
option(COMMANDSIM_CACHE_MODEL "Count the cache misses a small processor would have" OFF)
if(COMMANDSIM_CACHE_MODEL)
	list(APPEND COMMANDSIM_TUNING -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
	target_compile_options(commandsim_core PRIVATE -fsanitize-coverage=func,trace-pc-guard,trace-loads,trace-stores)
endif()
