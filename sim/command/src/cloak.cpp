// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Cloaking (Sim/Units/Unit.cpp: SlowUpdateCloak, GetNewCloakState,
// ScriptDecloak; LuaSyncedCtrl::SetUnitCloak). The engine only keeps the two
// flags and asks the game: a cloaked unit's energy upkeep and "an enemy is
// too close" are Command's own gadget's business (AllowUnitCloak), which the
// listener answers; without a listener every cloak is allowed, as in Recoil
// without a gadget.
#include "commandsim/sim.h"

#include <cmath>

namespace commandsim {

// CUnit::GetNewCloakState
bool Sim::GetNewCloakState(Unit& u, bool stunCheck) {
	// grab nearest enemy wrt our default decloak-distance
	// (pass NoLosTest=true s.t. gadgets can decide how to
	// react to cloaked enemy units within decloakDistance)
	//
	// NB: for stun checks, set enemy to <this> instead of
	// a nullptr s.t. Lua can deduce the context
	int closestEnemy = u.id;
	const int unitId = u.id;

	if (!stunCheck) {
		// (decloakRequiresLineOfSight: the search's checkSightDist; Command leaves it off)
		closestEnemy = GetClosestEnemyUnitNoLosTest(u.id, UnitMidPos(u), u.los.decloakDistance, u.allyTeam, SensorDefOf(*u.def).decloakSpherical);
	}

	if (listener_ == nullptr) return true;
	return listener_->AllowUnitCloak(unitId, closestEnemy);
}

// CUnit::SlowUpdateCloak
void Sim::SlowUpdateCloak(Unit& u, bool stunCheck) {
	if (!los_.enabled || !u.los.inited) return;
	const int unitId = u.id;
	const bool oldCloak = u.los.isCloaked;
	const bool newCloak = u.los.wantCloak && GetNewCloakState(u, stunCheck);
	Unit* unit = Find(unitId);
	if (unit == nullptr) return;

	if (oldCloak != newCloak) {
		PushLosEvent(newCloak ? LosEvent::Cloaked : LosEvent::Decloaked, unitId, -1);
		if (listener_ != nullptr) {
			if (newCloak) listener_->UnitCloaked(unitId); else listener_->UnitDecloaked(unitId);
			if ((unit = Find(unitId)) == nullptr) return;
		}
	}

	unit->los.isCloaked = newCloak;
}

// CUnit::ScriptDecloak
bool Sim::ScriptDecloak(Unit& u, int objectUnitId, int weaponNum) {
	if (!los_.enabled || !u.los.inited) return true;
	const int unitId = u.id;
	// horrific ScriptCloak asymmetry for Lua's sake
	// maintaining internal consistency requires the
	// decloak event to only fire if isCloaked
	if (!u.los.isCloaked) return (!u.los.wantCloak || listener_ == nullptr || listener_->AllowUnitDecloak(unitId, objectUnitId, weaponNum));

	if (listener_ != nullptr && !listener_->AllowUnitDecloak(unitId, objectUnitId, weaponNum)) return false;

	Unit* unit = Find(unitId);
	if (unit == nullptr) return false;
	// wantCloak = false;
	unit->los.isCloaked = false;

	PushLosEvent(LosEvent::Decloaked, unitId, -1);
	if (listener_ != nullptr) listener_->UnitDecloaked(unitId);
	return true;
}

bool Sim::UnitScriptDecloak(int unitId, int objectUnitId, int weaponNum) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	return ScriptDecloak(*u, objectUnitId, weaponNum);
}

// LuaSyncedCtrl::SetUnitCloak: the unit {de}cloaks at its next slow update
bool Sim::SetUnitCloak(int unitId, bool wantCloak, const float* decloakDistance) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->los.wantCloak = wantCloak;
	if (decloakDistance != nullptr) u->los.decloakDistance = *decloakDistance;
	return true;
}

}  // namespace commandsim
