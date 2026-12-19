// BAR native simulation core (GPL v2 or later).
//
// Zones for the Tracy profiler (-DBARSIM_TRACY=ON), or counted by instructions
// and allocations (-DBARSIM_COUNTERS=ON, profile_counters.cpp). Off by default;
// then every macro here is nothing at all. Zones only look at the clock or the
// processor's counters: nothing in the simulation reads them.
#pragma once

#if defined(BARSIM_TRACY) || defined(BARSIM_COUNTERS)
#define BARSIM_ZONES 1
#endif

#ifdef BARSIM_ZONES

#include <cstddef>

namespace barsim {

// Zones nest per thread. `name` is copied.
void ProfileZoneBegin(const char* name, size_t length);
void ProfileZoneEnd();
size_t ProfileDepth();
// Ends what is open above `depth` (a Lua error left zones open).
void ProfileUnwind(size_t depth);
void ProfileMessage(const char* text, size_t length);
void ProfileFrame();

struct ProfileScope {
	ProfileScope(const char* name, size_t length) : depth(ProfileDepth()) { ProfileZoneBegin(name, length); }
	~ProfileScope() { ProfileUnwind(depth); }
	ProfileScope(const ProfileScope&) = delete;
	ProfileScope& operator=(const ProfileScope&) = delete;
	// ends the part before and begins the next one, at the same depth
	void Next(const char* name, size_t length) { ProfileUnwind(depth); ProfileZoneBegin(name, length); }
	size_t depth;
};

}  // namespace barsim

#define BARSIM_ZONE(name) const ::barsim::ProfileScope barsimZone(name, sizeof(name) - 1)
#define BARSIM_ZONE_TEXT(text) const ::barsim::ProfileScope barsimZone(text, std::strlen(text))
#define BARSIM_PHASES(name) ::barsim::ProfileScope barsimPhase(name, sizeof(name) - 1)
#define BARSIM_PHASE(name) barsimPhase.Next(name, sizeof(name) - 1)
#define BARSIM_FRAME_MARK() ::barsim::ProfileFrame()

#else

#define BARSIM_ZONE(name) ((void)0)
#define BARSIM_ZONE_TEXT(text) ((void)0)
#define BARSIM_PHASES(name) ((void)0)
#define BARSIM_PHASE(name) ((void)0)
#define BARSIM_FRAME_MARK() ((void)0)

#endif
