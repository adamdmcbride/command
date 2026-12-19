if(NOT COMMAND command_check_dso)
	message(FATAL_ERROR "Configure native network extensions through sim/godot with Studio 4.8")
endif()
# libcommandrtc_gdextension: the Godot classes CommandRtc*, in a library of their own.
add_library(commandrtc_gdextension SHARED command_rtc.cpp)
target_link_libraries(commandrtc_gdextension PRIVATE godot-cpp)
if(NET_RTC_AVAILABLE)
	target_link_libraries(commandrtc_gdextension PRIVATE net_rtc)
	target_compile_definitions(commandrtc_gdextension PRIVATE NET_RTC_AVAILABLE=1)
endif()
set_target_properties(commandrtc_gdextension PROPERTIES
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	LIBRARY_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}"
	RUNTIME_OUTPUT_DIRECTORY "${GODOT_EXTENSION_OUTPUT_DIR}"
)
# (nothing but the entry is anybody else's to find)
if(APPLE)
	target_link_options(commandrtc_gdextension PRIVATE "LINKER:-exported_symbol,_commandrtc_library_init" "LINKER:-exported_symbol,_command_lib_sources_commandrtc_gdextension")
elseif(UNIX)
	target_link_options(commandrtc_gdextension PRIVATE "LINKER:--exclude-libs,ALL")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/extension_name.cmake")
extension_library_name(commandrtc_gdextension)
command_check_dso(commandrtc_gdextension)
# the sources it was built from, inside it (scripts/check-native-libs.sh)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/source_stamp.cmake")
command_source_stamp(commandrtc_gdextension sim/net_rtc sim/cmake)
