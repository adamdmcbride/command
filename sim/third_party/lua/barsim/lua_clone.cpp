// BAR native simulation: an addition to the Lua API (GPL v2 or later). See lua_clone.h.
#include "lua_clone.h"

#include "lapi.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"

void lua_clonetable(lua_State* L, int index) {
	luaC_checkGC(L);
	StkId o = (index > 0) ? L->base + (index - 1) : L->top + index;
	Table* t = luaH_clone(L, hvalue(o));
	sethvalue(L, L->top, t);
	L->top++;
}
