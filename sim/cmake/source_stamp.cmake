# command_source_stamp(<target> <path>...): the sources a library was built from, inside it.
#
# At every build (not only at configure) the git tree hash of each <path> (relative to the
# repository root) as the working tree has it, uncommitted edits included, goes into one
# exported string of the library:
#   COMMAND_LIB_SOURCES=sim/core:<tree> sim/godot:<tree> ...
# scripts/check-native-libs.sh reads it (`strings`) and hashes the same paths of a checkout the
# same way: equal, the library is that checkout's; not, it is STALE. (LIBCHECK-1: on 2026-12-03
# checkouts twice ran libraries built from other sources, and results changed silently.)
# Outside a git checkout the stamp says "unknown". The hashes come from a temporary index in
# the build folder; the checkout's own index is not touched.
set(COMMAND_SOURCE_STAMP_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." CACHE INTERNAL "")
get_filename_component(COMMAND_SOURCE_STAMP_ROOT "${COMMAND_SOURCE_STAMP_ROOT}" ABSOLUTE)
set(COMMAND_SOURCE_STAMP_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/source_stamp_run.cmake" CACHE INTERNAL "")

function(command_source_stamp target)
	string(JOIN "|" paths ${ARGN})
	set(out "${CMAKE_CURRENT_BINARY_DIR}/source_stamp/${target}_sources.cpp")
	set(args -DROOT=${COMMAND_SOURCE_STAMP_ROOT} -DOUT=${out} -DSYMBOL=command_lib_sources_${target}
		"-DPATHS=${paths}" -DINDEX=${CMAKE_CURRENT_BINARY_DIR}/source_stamp/${target}.index)
	# (made once now, so the file is there to compile; then again before every build)
	execute_process(COMMAND ${CMAKE_COMMAND} ${args} -P "${COMMAND_SOURCE_STAMP_SCRIPT}")
	add_custom_target(${target}_source_stamp
		COMMAND ${CMAKE_COMMAND} ${args} -P "${COMMAND_SOURCE_STAMP_SCRIPT}"
		BYPRODUCTS "${out}"
		COMMENT "Source stamp of ${target}"
		VERBATIM)
	add_dependencies(${target} ${target}_source_stamp)
	target_sources(${target} PRIVATE "${out}")
	# (exported with default visibility; a library that lists what it exports on Apple, rtc's
	# -exported_symbol, lists _command_lib_sources_<target> too)
endfunction()
