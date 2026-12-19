// BAR native simulation, the game's extension (GPL v2 or later).
// game_initial_spawn's start-unit drop (barsim/command_spawn_drop.h).
#include "barsim/command_spawn_drop.h"

namespace barsim {

void SpawnDropStandIn::Spawned(Sim& sim, int unitId, float paralyzeDamage) {
	sim.SetUnitMoveCtrl(unitId, true);
	if (paralyzeDamage >= 0.0f) sim.SetUnitParalyzeDamage(unitId, paralyzeDamage);
	const Unit* u = sim.GetUnit(unitId);
	if (u == nullptr) return;
	rows_.push_back({unitId, u->IsMobile() ? u->groundBlocking : u->blocksAsStructure, u->solidObjects, u->cs.projCollidable, u->cs.rayCollidable, u->cs.blockHeightChanges});
	sim.SetUnitSolid(unitId, false);
	sim.SetUnitBlocking(unitId, false);
	sim.SetUnitCollidable(unitId, false, false);
	sim.SetUnitBlockHeightChanges(unitId, false);
}

void SpawnDropStandIn::BeforeFrame(Sim& sim, int frame) {
	if (frame != kWarpInFrame) return;
	for (const Row& d : rows_) {
		if (sim.GetUnit(d.id) == nullptr) continue;
		sim.SetUnitMoveCtrl(d.id, false);
		sim.SetUnitParalyzeDamage(d.id, 0.0f);
		// (Spring.SetUnitBlocking(unitID, unpack(unitBlocking)), in its order)
		sim.SetUnitSolid(d.id, d.solid);
		sim.SetUnitBlocking(d.id, d.blocking);
		sim.SetUnitCollidable(d.id, d.proj, d.rays);
		sim.SetUnitBlockHeightChanges(d.id, d.heightChanges);
	}
}

}  // namespace barsim
