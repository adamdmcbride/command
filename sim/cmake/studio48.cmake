# All four native game libraries share this single-precision Studio ABI.
set(_studio_cpp "7d69bf214ce5f4bd2a75ce9047f606bdd536e679")
set(_studio_sha "c0be5e2f1eaf3243e32acaf7bce04c591bcae6a6cab1246c446db9c6e3e81af5")
if(NOT GODOT_CPP_DIR)
    message(FATAL_ERROR "Set GODOT_CPP_DIR to godot-cpp at ${_studio_cpp}")
endif()
file(REAL_PATH "${GODOT_CPP_DIR}" GODOT_CPP_DIR BASE_DIRECTORY "${PROJECT_ROOT}")
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${GODOT_CPP_DIR}" rev-parse HEAD
    RESULT_VARIABLE _result OUTPUT_VARIABLE _head OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT _result EQUAL 0 OR NOT _head STREQUAL _studio_cpp)
    message(FATAL_ERROR "Studio 4.8 requires godot-cpp at ${_studio_cpp}")
endif()
set(_gdext "${GODOT_CPP_DIR}/gdextension")
set(_api "${_gdext}/extension_api-4-8.json")
file(SHA256 "${_api}" _actual)
if(NOT _actual STREQUAL _studio_sha)
    message(FATAL_ERROR "Studio 4.8 API SHA-256 mismatch")
endif()
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${GODOT_CPP_DIR}" status --porcelain --untracked-files=normal
    RESULT_VARIABLE _result OUTPUT_VARIABLE _dirty)
if(NOT _result EQUAL 0 OR NOT _dirty STREQUAL "")
    message(FATAL_ERROR "Studio 4.8 requires a clean godot-cpp checkout")
endif()
if((GODOTCPP_CUSTOM_API_FILE AND NOT GODOTCPP_CUSTOM_API_FILE STREQUAL _api)
    OR (GODOTCPP_GDEXTENSION_DIR AND NOT GODOTCPP_GDEXTENSION_DIR STREQUAL _gdext)
    OR (GODOTCPP_API_VERSION AND NOT GODOTCPP_API_VERSION STREQUAL "4.8")
    OR (GODOTCPP_PRECISION AND NOT GODOTCPP_PRECISION STREQUAL "single"))
    message(FATAL_ERROR "Conflicting Studio 4.8 inputs. Use a fresh build directory without overrides.")
endif()
set(GODOTCPP_API_VERSION "4.8" CACHE STRING "Studio binding API" FORCE)
set(GODOTCPP_CUSTOM_API_FILE "${_api}" CACHE FILEPATH "Studio binding definitions" FORCE)
set(GODOTCPP_GDEXTENSION_DIR "${_gdext}" CACHE PATH "Studio GDExtension interface" FORCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_api}" "${_gdext}/gdextension_interface.json")
include("${CMAKE_CURRENT_LIST_DIR}/dso.cmake")

# Each DSO links a private godot-cpp. Its class names must be released before
# the engine's StringName table is destroyed, even with a corrected player.
# Windows too (WIN-BINDING, 2026-12-18): studio/build.sh stages this binding for
# the Studio's own Windows kit, but the game's four DLLs (scripts/check-windows-extensions.sh,
# scripts/export-command-native.sh) were built without it.
if((CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    OR CMAKE_SYSTEM_NAME STREQUAL "Windows" OR COMMAND_STUDIO_BINDING_DIR)
    if(NOT COMMAND_STUDIO_BINDING_DIR)
        set(COMMAND_STUDIO_BINDING_DIR "${PROJECT_ROOT}/studio/engine")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${COMMAND_STUDIO_BINDING_DIR}/windows_binding.py" "${COMMAND_STUDIO_BINDING_DIR}/binding-lifetime.patch")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_binding "${CMAKE_CURRENT_BINARY_DIR}/binding-src-v2")
    execute_process(COMMAND "${Python3_EXECUTABLE}" -I -B "${COMMAND_STUDIO_BINDING_DIR}/windows_binding.py"
        "${GODOT_CPP_DIR}" "${GODOTCPP_CUSTOM_API_FILE}" "${_binding}" COMMAND_ERROR_IS_FATAL ANY)
    set(GODOT_CPP_DIR "${_binding}")
    set(GODOTCPP_GDEXTENSION_DIR "${_binding}/gdextension")
    set(GODOTCPP_CUSTOM_API_FILE "${GODOTCPP_GDEXTENSION_DIR}/extension_api-4-8.json")
endif()
