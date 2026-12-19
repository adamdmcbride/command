// BAR native simulation core (GPL v2 or later).
//
// A frame as a fixed list of systems (docs/NEXT_ENGINE_ARCHITECTURE_2026-11-25.md
// section 2.3, slice NE-3). Each system declares what it reads and writes, by the
// state hash's sections (barsim/state_hash.h), how it may be run, whether scripts
// are called in it and whether it draws synced random numbers. Sim::Step runs the
// list in order; for the Recoil profile the list is CGame::SimFrame's order.
//
// The declarations are checked in a check build (-DBARSIM_CHECK_SYSTEMS=ON): after
// every system on a sampled frame the sections' digests are made anew, and a section
// that changed without being declared a write is counted (Sim::SystemsCheckReport).
// In a system that calls scripts, a script may write anything: those are counted
// apart. Nothing here names a unit, a weapon or a game.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include "barsim/state_hash.h"

namespace barsim {

// How a system may be run (2.3): in order on the caller; each row writing only its own
// (workers share the rows out); workers propose from frozen data and the caller commits
// in order.
enum class SystemMode : uint8_t { Serial, Rows, GatherCommit };
// Synced random numbers: none, drawn from the one stream in order.
enum class SystemRandom : uint8_t { None, Stream };

constexpr uint32_t ALL_SECTIONS = (1u << HASH_SECTIONS) - 1;

struct SystemInfo {
	const char* name;
	uint32_t reads, writes;           // bits of HashSection
	SystemMode mode;
	bool scripts;                     // calls scripts (a call-in, a unit script, a stand-in for one)
	SystemRandom random;
	const char* recoil;               // where it is in Recoil's CGame::SimFrame
};

inline const char* SystemModeName(SystemMode m) {
	switch (m) {
	case SystemMode::Serial: return "serial";
	case SystemMode::Rows: return "rows";
	case SystemMode::GatherCommit: return "gather-commit";
	}
	return "?";
}

}  // namespace barsim
