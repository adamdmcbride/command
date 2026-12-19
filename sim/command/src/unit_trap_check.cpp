// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// UnitTrapCheckSystem (Sim/MoveTypes/Systems): when a feature appears (a wreck
// next to a unit that stands still) or a push-resistant unit comes to rest,
// the ground units whose footprint it may overlap are told to test whether
// they are stuck (forceStaticObjectCheck), which their collision handling does
// the next frame: a stuck unit slides out sideways.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

// RegisterFeatureForUnitTrapCheck / RegisterUnitForUnitTrapCheck (features as
// id + RECOIL_MAX_UNITS); nothing before the match's first frame
void Sim::RegisterUnitTrapCheck(int object) {
	if (frame_ < 0) return;
	if (std::find(unitTrapChecks_.begin(), unitTrapChecks_.end(), object) == unitTrapChecks_.end()) unitTrapChecks_.push_back(object);
}

void Sim::UpdateUnitTrapChecks() {
	if (unitTrapChecks_.empty()) return;
	for (const int object : unitTrapChecks_) {
		// TagUnitsThatMayBeStuck: collidee->mapPos and its size
		int xmin = 0, zmin = 0, xsize = 0, zsize = 0;
		if (object >= RECOIL_MAX_UNITS) {
			const Feature* f = GetFeature(object - RECOIL_MAX_UNITS);
			if (f == nullptr) continue;
			xmin = f->blockSx; zmin = f->blockSz; xsize = f->xsize; zsize = f->zsize;
		} else {
			const Unit* u = GetUnit(object);
			if (u == nullptr) continue;
			xmin = u->blockSx; zmin = u->blockSz; xsize = u->xsize; zsize = u->zsize;
		}
		const int xmax = xmin + xsize;
		const int zmax = zmin + zsize;

		// (the engine searches a rectangle 50 squares wider than this test)
		for (const int id : active_) {
			Unit& unit = units_[size_t(id)];
			if (unit.moveDef == nullptr || unit.scriptMoveCtrl) continue;
			const int squareX = ToInt(unit.pos.x) / SQUARE_SIZE;
			const int squareZ = ToInt(unit.pos.z) / SQUARE_SIZE;
			if ((squareX - unit.moveDef->xsizeh) > xmax) continue;
			if ((squareZ - unit.moveDef->zsizeh) > zmax) continue;
			if ((squareX + unit.moveDef->xsizeh) < xmin) continue;
			if ((squareZ + unit.moveDef->zsizeh) < zmin) continue;
			unit.mover.forceStaticObjectCheck = true;
		}
	}
	unitTrapChecks_.clear();
}

}  // namespace commandsim
