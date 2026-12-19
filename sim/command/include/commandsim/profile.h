// Command native simulation core (GPL v2 or later).
//
// Zones for the Tracy profiler (-DCOMMANDSIM_TRACY=ON), or counted by instructions
// and allocations (-DCOMMANDSIM_COUNTERS=ON, profile_counters.cpp). Off by default;
// then every macro here is nothing at all. Zones only look at the clock or the
// processor's counters: nothing in the simulation reads them.
#pragma once

#if defined(COMMANDSIM_TRACY) || defined(COMMANDSIM_COUNTERS)
#define COMMANDSIM_ZONES 1
#endif

#ifdef COMMANDSIM_ZONES

#include <cstddef>

namespace commandsim {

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

}  // namespace commandsim

#define COMMANDSIM_ZONE(name) const ::commandsim::ProfileScope commandsimZone(name, sizeof(name) - 1)
#define COMMANDSIM_ZONE_TEXT(text) const ::commandsim::ProfileScope commandsimZone(text, std::strlen(text))
#define COMMANDSIM_PHASES(name) ::commandsim::ProfileScope commandsimPhase(name, sizeof(name) - 1)
#define COMMANDSIM_PHASE(name) commandsimPhase.Next(name, sizeof(name) - 1)
#define COMMANDSIM_FRAME_MARK() ::commandsim::ProfileFrame()

#else

#define COMMANDSIM_ZONE(name) ((void)0)
#define COMMANDSIM_ZONE_TEXT(text) ((void)0)
#define COMMANDSIM_PHASES(name) ((void)0)
#define COMMANDSIM_PHASE(name) ((void)0)
#define COMMANDSIM_FRAME_MARK() ((void)0)

#endif
