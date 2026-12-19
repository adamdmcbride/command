// BAR native simulation, Godot binding (GPL v2 or later).
//
// What BarSimNative keeps of a match's native Skirmish AIs (barsim_native_ai.cpp):
// the host's runner, or nothing in a build without the Skirmish AI host.
#pragma once

#ifdef BARSIM_AI_HOST
#include "ai_host/ai_runner.h"
#endif

namespace barsim { class Sim; }

namespace godot {

struct BarSimNative::SkirmishAis {
#ifdef BARSIM_AI_HOST
	explicit SkirmishAis(barsim::Sim& sim) : runner(sim) {}
	aih::AiRunner runner;
#else
	explicit SkirmishAis(barsim::Sim&) {}
#endif
};

}  // namespace godot
