// BAR native simulation, Lua host (GPL v2 or later).
//
// LIM-1: budgets for a call into a Lua state (see LuaBudgets in host.h). A runaway
// loop or a script that eats memory ends with a Lua error instead of hanging or
// crashing the match.
//
// Instructions are counted by a count hook every kBudgetStep VM instructions,
// called without a stack frame of its own (LUA_MASKBUDGET), so it allocates nothing
// and a state's heap, and so when it is collected, is the same with it as without.
// Memory is the allocator's count of Lua's heap bytes, the same on every machine
// (SPD-2 E). Neither depends on time, threads or addresses: a synced call runs out at
// the same instruction everywhere. The unsynced state's calls are timed instead.
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "host_impl.h"

namespace barsim::lua {

namespace {

void* BudgetAlloc(LuaHost::Impl* impl, LuaBudget& b, void* ptr, size_t osize, size_t nsize) {
	const size_t old = (ptr == nullptr) ? 0 : osize;
	// (a block that would take the heap past the hard limit, while a call runs: Lua
	// raises LUA_ERRMEM in that call; nothing is refused to the host outside one)
	// (nor while the gadget a trip is blamed on is being removed: that is what frees it)
	if (nsize > old && b.memoryHard != 0 && b.depth > 0 && !b.removing && b.bytes + (nsize - old) > b.memoryHard) {
		b.refused = true;
		return nullptr;
	}
	void* const block = impl->pool.Alloc(ptr, osize, nsize);
	if (block != nullptr || nsize == 0) {
		b.bytes = b.bytes - old + nsize;
		if (b.bytes > b.peak) b.peak = b.bytes;
	}
	return block;
}

void* SyncedAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
	LuaHost::Impl* impl = static_cast<LuaHost::Impl*>(ud);
	return BudgetAlloc(impl, impl->budget, ptr, osize, nsize);
}

void* UnsyncedAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
	LuaHost::Impl* impl = static_cast<LuaHost::Impl*>(ud);
	return BudgetAlloc(impl, impl->unsyncedBudget, ptr, osize, nsize);
}

// "luarules/gadgets/x.lua" from a chunk's source ("@..." / "=..." / the name given)
std::string SourceName(const char* source) {
	if (source == nullptr) return "";
	if (*source == '@' || *source == '=') ++source;
	return Vfs::Normalize(source);
}

// What was running when the call ran out (reads the stack, changes nothing).
void NoteWhere(lua_State* L, LuaBudget& b) {
	b.where.clear();
	b.sources.clear();
	lua_Debug ar;
	for (int level = 0; level < 200 && lua_getstack(L, level, &ar) != 0; ++level) {
		if (lua_getinfo(L, "Sl", &ar) == 0) continue;
		if (ar.what != nullptr && std::strcmp(ar.what, "C") == 0) continue;
		if (b.where.empty()) b.where = std::string(ar.short_src) + ":" + std::to_string(ar.currentline);
		std::string name = SourceName(ar.source);
		if (!name.empty() && std::find(b.sources.begin(), b.sources.end(), name) == b.sources.end()) b.sources.push_back(std::move(name));
	}
}

const char* KindName(LuaBudget::Kind kind) {
	switch (kind) {
		case LuaBudget::INSTRUCTIONS: return "instructions";
		case LuaBudget::MEMORY: return "memory";
		case LuaBudget::TIME: return "time";
		default: return "none";
	}
}

void BudgetHook(lua_State* L, lua_Debug*) {
	LuaBudget& b = LuaHost::Impl::BudgetOf(L);
	if (b.depth == 0) return;
	if (b.tripped == LuaBudget::NONE) {
		++b.steps;
		if (b.unsynced) {
			if (b.seconds > 0.0 && (b.steps & 15) == 0 &&
			    std::chrono::duration<double>(std::chrono::steady_clock::now() - b.start).count() > b.seconds) b.tripped = LuaBudget::TIME;
		} else if (b.limit != 0 && b.steps * uint64_t(kBudgetStep) > b.limit) {
			b.tripped = LuaBudget::INSTRUCTIONS;
		}
		if (b.tripped == LuaBudget::NONE && b.memory != 0 && b.bytes > b.memory && !b.removing) {
			// (garbage is not use: only what is left after a full collection counts)
			lua_gc(L, LUA_GCCOLLECT, 0);
			if (b.bytes > b.memory) b.tripped = LuaBudget::MEMORY;
		}
		if (b.tripped == LuaBudget::NONE) return;
		NoteWhere(L, b);
	} else if (b.sources.empty()) {
		NoteWhere(L, b);           // (the allocator refused a block and the error was caught)
	}
	// Every instruction of this call from now on ends in the same error: a pcall that
	// caught it does not get to go on.
	lua_sethook(L, BudgetHook, LUA_MASKCOUNT | LUA_MASKBUDGET, 1);
	lua_checkstack(L, LUA_MINSTACK);
	luaL_where(L, 0);
	lua_pushfstring(L, "%s budget of the call exceeded (%s)", KindName(b.tripped), b.callin);
	lua_concat(L, 2);
	lua_error(L);
}

// The allocator refused a block (BudgetAlloc): Lua raises LUA_ERRMEM next.
void OnAllocFail(lua_State* L) {
	void* ud = nullptr;
	const lua_Alloc f = lua_getallocf(L, &ud);
	if (f != SyncedAlloc && f != UnsyncedAlloc) return;
	LuaBudget& b = LuaHost::Impl::BudgetOf(L);
	if (!b.refused) return;
	b.refused = false;
	if (b.tripped != LuaBudget::NONE) return;
	b.tripped = LuaBudget::MEMORY;
	NoteWhere(L, b);
}

// Removes the gadget whose file is innermost on the stack (sources: innermost first),
// without its Shutdown (it may be what ran away). Answers its name, nothing for none.
const char* const kRemoveChunk =
	"local sources = ... "
	"local gh = gadgetHandler "
	"if type(gh) ~= 'table' or type(gh.gadgets) ~= 'table' then return end "
	"for _, src in ipairs(sources) do "
	"  for _, g in ipairs(gh.gadgets) do "
	"    local info = g.ghInfo "
	"    if info and type(info.filename) == 'string' and string.lower(string.gsub(info.filename, '\\\\', '/')) == src then "
	"      rawset(g, 'Shutdown', nil) "
	"      if gh.RemoveGadgetRaw then gh:RemoveGadgetRaw(g) else gh:RemoveGadget(g) end "
	"      return info.name or src "
	"    end "
	"  end "
	"end";

int RawSet(lua_State* L) {
	luaL_checktype(L, 1, LUA_TTABLE);
	lua_settop(L, 3);
	lua_rawset(L, 1);
	return 0;
}

}  // namespace

lua_Alloc BudgetAllocator(bool unsynced) { return unsynced ? UnsyncedAlloc : SyncedAlloc; }

void InstallBudget(LuaHost::Impl& impl, lua_State* L, bool unsynced) {
	static const bool once = (lua_setallocfailf(OnAllocFail), true);
	(void)once;
	LuaBudget& b = unsynced ? impl.unsyncedBudget : impl.budget;
	b.unsynced = unsynced;
	lua_sethook(L, BudgetHook, LUA_MASKCOUNT | LUA_MASKBUDGET, kBudgetStep);
}

LuaBudget& LuaHost::Impl::BudgetOf(lua_State* L) {
	void* ud = nullptr;
	const lua_Alloc f = lua_getallocf(L, &ud);
	Impl* impl = static_cast<Impl*>(ud);
	return (f == UnsyncedAlloc) ? impl->unsyncedBudget : impl->budget;
}

BudgetScope::BudgetScope(LuaHost::Impl& impl, lua_State* state, const char* callin, bool load) : s(impl), L(state), b(LuaHost::Impl::BudgetOf(state)) {
	if (b.depth++ != 0) return;
	b.steps = 0;
	b.tripped = LuaBudget::NONE;
	b.refused = false;
	b.callin = callin;
	b.load = load;
	b.limit = b.unsynced ? 0 : (load ? b.loadInstructions : b.instructions);
	if (b.unsynced) b.start = std::chrono::steady_clock::now();
	// (the count starts again here: what a call uses does not depend on the one before)
	lua_sethook(L, BudgetHook, LUA_MASKCOUNT | LUA_MASKBUDGET, kBudgetStep);
}

BudgetScope::~BudgetScope() {
	if (--b.depth == 0) s.EndBudgetCall(L, b);
}

void LuaHost::Impl::EndBudgetCall(lua_State* state, LuaBudget& b) {
	BudgetUse& use = b.use;
	use.calls++;
	if (b.load) {
		use.loadInstructions = std::max(use.loadInstructions, b.steps * uint64_t(kBudgetStep));
	} else if (b.steps * uint64_t(kBudgetStep) > use.instructions) {
		use.instructions = b.steps * uint64_t(kBudgetStep);
		use.callin = b.callin;
		use.frame = (sim != nullptr) ? sim->Frame() : 0;
	}
	use.heapPeak = b.peak;
	if (b.tripped == LuaBudget::NONE) return;

	BudgetTrip trip;
	trip.frame = (sim != nullptr) ? sim->Frame() : 0;
	trip.unsynced = b.unsynced;
	trip.kind = KindName(b.tripped);
	trip.callin = b.callin;
	trip.instructions = b.steps * uint64_t(kBudgetStep);
	trip.heapBytes = b.bytes;
	trip.where = b.where;
	const std::vector<std::string> sources = b.sources;
	b.tripped = LuaBudget::NONE;
	// (Recoil after LUA_ERRMEM: collect, so the rest can allocate again)
	lua_gc(state, LUA_GCCOLLECT, 0);
	if (!b.removing && !sources.empty()) {
		b.removing = true;
		const int top = lua_gettop(state);
		{
			const BudgetScope scope(*this, state, "budget: remove gadget");
			if (luaL_loadbuffer(state, kRemoveChunk, std::strlen(kRemoveChunk), "=budget") == 0) {
				// (rawset is not in a synced state; the chunk gets its own)
				lua_newtable(state);
				lua_pushstring(state, "rawset");
				lua_pushcfunction(state, RawSet);
				lua_rawset(state, -3);
				lua_newtable(state);
				lua_pushvalue(state, LUA_GLOBALSINDEX);
				lua_setfield(state, -2, "__index");
				lua_setmetatable(state, -2);
				lua_setfenv(state, -2);
				lua_createtable(state, int(sources.size()), 0);
				for (size_t i = 0; i < sources.size(); ++i) {
					lua_pushstring(state, sources[i].c_str());
					lua_rawseti(state, -2, int(i) + 1);
				}
				if (lua_pcall(state, 1, 1, 0) == 0 && lua_isstring(state, -1)) trip.gadget = lua_tostring(state, -1);
			}
			lua_settop(state, top);
		}
		lua_gc(state, LUA_GCCOLLECT, 0);
		b.removing = false;
	}
	const std::string handle = config.handle + (b.unsynced ? " (unsynced)" : "");
	char line[160];
	std::snprintf(line, sizeof line, "%s budget: %llu instructions, heap %zu bytes", trip.kind.c_str(),
	              static_cast<unsigned long long>(trip.instructions), trip.heapBytes);
	std::string message = std::string(line) + " at " + (trip.where.empty() ? "?" : trip.where) +
	                      (trip.gadget.empty() ? "; no gadget removed" : "; removed gadget " + trip.gadget);
	std::fprintf(stderr, "[lua budget] %s frame %d %s: %s\n", handle.c_str(), trip.frame, trip.callin.c_str(), message.c_str());
	// (NoteError marks an unsynced one itself)
	const bool wasUnsynced = inUnsynced;
	inUnsynced = b.unsynced;
	NoteError(std::string("budget ") + trip.callin, message.c_str());
	inUnsynced = wasUnsynced;
	budget.trips.push_back(std::move(trip));   // (both states' in one list)
}

const std::vector<BudgetTrip>& LuaHost::BudgetTrips() const { return impl_->budget.trips; }

BudgetUse LuaHost::GetBudgetUse() const { return impl_->budget.use; }

}  // namespace barsim::lua
