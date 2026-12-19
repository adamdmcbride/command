// BAR native simulation, the game's extension (GPL v2 or later).
//
// The start units' drop of BAR's game_initial_spawn, for a match whose gadgets
// do not run in Lua: what the gadget does with each start unit it spawns
// (GameStart: MoveCtrl.Enable, the stun, every blocking flag off with the
// earlier values kept) and at its spawnWarpInFrame (90: MoveCtrl.Disable, no
// stun, the blocking flags back). Not stood in for: GG.ComSpawnDefoliate at
// spawnInitialFrame (60), which fells the trees within 125 elmos of a spawn.
// Shared by sim/tools/barsim_run.cpp and the Godot binding, so both start a
// match the same way.
#pragma once

#include <vector>

#include "barsim/sim.h"

namespace barsim {

class SpawnDropStandIn {
public:
	static constexpr int kWarpInFrame = 90;   // game_initial_spawn's spawnWarpInFrame

	// A start unit as the gadget spawns it: MoveCtrl on, `paralyzeDamage` (unless
	// negative; BAR: 1.075 times the unit's health), then every blocking flag off.
	void Spawned(Sim& sim, int unitId, float paralyzeDamage);
	// Before frame `frame` is simulated (the gadget's GameFrame of that frame):
	// at the warp-in frame every start unit still there gets its flags back.
	void BeforeFrame(Sim& sim, int frame);
	bool Empty() const { return rows_.empty(); }
	void Clear() { rows_.clear(); }

private:
	struct Row { int id; bool blocking, solid, proj, rays, heightChanges; };
	std::vector<Row> rows_;
};

}  // namespace barsim
