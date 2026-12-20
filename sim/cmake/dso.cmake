# Zig's Linux cross linker can omit crtbeginS/crtendS. Never add a second
# finalizer to a conventional CRT or to our composed sysroot's atexit.o.
option(COMMAND_ZIG_NO_CRT "Supply missing Linux ARM64 Zig DSO finalization" OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    if(COMMAND_ZIG_NO_CRT)
        if(CMAKE_SHARED_LINKER_FLAGS MATCHES "atexit[.]o|crtbegin")
            message(FATAL_ERROR "Existing CRT conflicts with COMMAND_ZIG_NO_CRT")
        endif()
        enable_language(C)
    endif()
elseif(COMMAND_ZIG_NO_CRT)
    message(FATAL_ERROR "COMMAND_ZIG_NO_CRT is only for Linux ARM64")
endif()

function(command_check_dso target)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND target MATCHES "^(barsim|barplanet)_gdextension$")
        # Each extension owns its godot-cpp state. Coalescing the class bindings
        # across dylibs crashes the second initializer. Game renames the entry
        # point, but both clients use the same source stamp.
        target_link_options(${target} PRIVATE
            "LINKER:-exported_symbol,_*_library_init"
            "LINKER:-exported_symbol,_command_lib_sources_${target}")
    endif()
    if(NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$"))
        return()
    endif()
    if(COMMAND_ZIG_NO_CRT)
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/zig_dso.c")
    endif()
    set(check "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/check_dso.py")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${check}")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" -B "${check}" "$<TARGET_FILE:${target}>" "$<IF:$<BOOL:${COMMAND_ZIG_NO_CRT}>,ON,OFF>"
        VERBATIM)
endfunction()
