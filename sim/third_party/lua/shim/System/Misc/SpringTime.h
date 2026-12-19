// BAR native simulation: stand-in for Recoil's System/Misc/SpringTime.h (GPL v2 or later).
// Only os.clock() uses it, which synced Lua does not get (LuaHandleSynced
// removes `os` down to a few names); the answer is fixed so that nothing
// time-dependent can leak into a simulation.
#ifndef BARSIM_SPRING_TIME_H
#define BARSIM_SPRING_TIME_H

struct spring_time {
	static spring_time getelapsedtime() { return {}; }
	float toSecsf() const { return 0.0f; }
};

#endif
