# BAR native simulation: Recoil's Lua 5.1 fork as a static library (see README.md).
set(BARSIM_LUA_VM_DIR ${CMAKE_CURRENT_LIST_DIR})

file(GLOB BARSIM_LUA_VM_SOURCES CONFIGURE_DEPENDS
	${BARSIM_LUA_VM_DIR}/src/*.cpp
	${BARSIM_LUA_VM_DIR}/streflop_libm/flt-32/*.cpp)

add_library(barsim_luavm STATIC
	${BARSIM_LUA_VM_SOURCES}
	${BARSIM_LUA_VM_DIR}/barsim/LuaUser.cpp
	${BARSIM_LUA_VM_DIR}/barsim/lua_clone.cpp)
target_include_directories(barsim_luavm PUBLIC
	${BARSIM_LUA_VM_DIR}/include
	${BARSIM_LUA_VM_DIR}/shim)
target_include_directories(barsim_luavm PRIVATE
	${BARSIM_LUA_VM_DIR}/src
	${BARSIM_LUA_VM_DIR}/streflop_libm)
set_target_properties(barsim_luavm PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(barsim_luavm PRIVATE LIBM_COMPILING_FLT32)
# Recoil builds with REPORT_LUANAN: a NaN or Inf handed to the engine (or to
# string.format) is a Lua error, which synced code can observe.
target_compile_definitions(barsim_luavm PUBLIC REPORT_LUANAN BARSIM_NO_LUA_LOCK)
# Lua's numbers are synced state: the same strict IEEE rules as barsim_core.
if(MSVC)
	target_compile_options(barsim_luavm PUBLIC /fp:strict)
else()
	target_compile_options(barsim_luavm PUBLIC -ffp-contract=off -fno-fast-math)
	target_compile_options(barsim_luavm PRIVATE -w)
	if(UNIX)
		target_compile_definitions(barsim_luavm PRIVATE LUA_USE_MKSTEMP)
	endif()
endif()
