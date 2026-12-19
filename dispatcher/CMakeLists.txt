cmake_minimum_required(VERSION 3.20)
project(dispatcher LANGUAGES C CXX)

# The dispatcher (docs/DISPATCHER.md): the core, its test and its command. With -DGODOT_CPP_DIR=<godot-cpp> also the
# plugin for Godot. Nothing else is needed.
#   cmake -S dispatcher -B dispatcher/build.nosync -G Ninja [-DGODOT_CPP_DIR=...] && cmake --build dispatcher/build.nosync
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(GODOT_CPP_DIR "" CACHE PATH "godot-cpp (none: no plugin)")

add_library(dispatcher STATIC src/dispatcher.cpp)
target_include_directories(dispatcher PUBLIC include)
set_target_properties(dispatcher PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
	target_compile_options(dispatcher PRIVATE -Wall -Wextra)
endif()

add_executable(dispatcher_tool tools/dispatcher.cpp)
set_target_properties(dispatcher_tool PROPERTIES OUTPUT_NAME dispatcher)
target_link_libraries(dispatcher_tool PRIVATE dispatcher)
add_executable(test_dispatcher tests/test_dispatcher.cpp)
target_link_libraries(test_dispatcher PRIVATE dispatcher)

if(GODOT_CPP_DIR)
	set(GODOTCPP_CUSTOM_API_FILE "${PROJECT_ROOT}/godot/extension_api.json" CACHE FILEPATH "" FORCE)
	set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/godot/build_profile.json" CACHE FILEPATH "" FORCE)
	set(GODOTCPP_TARGET "template_release" CACHE STRING "" FORCE)
	set(GODOTCPP_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
	set(GODOTCPP_GENERATE_TEMPLATE_GET_NODE OFF CACHE BOOL "" FORCE)
	add_subdirectory("${GODOT_CPP_DIR}" "${CMAKE_BINARY_DIR}/godot-cpp")
	add_library(dispatcher_gdextension SHARED godot/plugin.cpp)
	target_link_libraries(dispatcher_gdextension PRIVATE dispatcher godot-cpp)
	set_target_properties(dispatcher_gdextension PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out" CXX_VISIBILITY_PRESET hidden)
endif()
