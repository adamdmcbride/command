// BAR native simulation: an addition to the Lua API (GPL v2 or later).
#pragma once

#include "lua.h"

// Pushes a copy of the table at `index` (a stack index) and of the tables in it: the
// same keys in the same places, so `next` walks it, and it grows, just as that one
// would. The table has no metatable and no keys but strings, numbers and booleans.
void lua_clonetable(lua_State* L, int index);
