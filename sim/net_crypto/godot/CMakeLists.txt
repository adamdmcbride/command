if(NOT COMMAND command_check_dso)
	message(FATAL_ERROR "Configure native network extensions through sim/godot with Studio 4.8")
endif()
# libcommandnet_gdextension: the Godot class CommandPake, in a library of its own.
add_library(commandnet_gdextension SHARED command_pake.cpp)
target_link_libraries(commandnet_gdextension PRIVATE godot-cpp net_crypto_password)
if(NET_CRYPTO_AVAILABLE)
	target_link_libraries(commandnet_gdextension PRIVATE net_crypto)
	target_compile_definitions(commandnet_gdextension PRIVATE NET_CRYPTO_AVAILABLE=1)
endif()
set_target_properties(commandnet_gdextension PROPERTIES
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	LIBRARY_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}"
	RUNTIME_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}"
)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/extension_name.cmake")
extension_library_name(commandnet_gdextension)
command_check_dso(commandnet_gdextension)
# the sources it was built from, inside it (scripts/check-native-libs.sh)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/source_stamp.cmake")
command_source_stamp(commandnet_gdextension sim/net_crypto sim/cmake)
