// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Stockpiling (Sim/Weapons/Weapon.cpp: CWeapon::UpdateStockpile; CCommandAI:
// AddStockpileWeapon, CMD_STOCKPILE in ExecuteStateCommand, StockpileChanged;
// LuaSyncedCtrl::SetUnitStockpile, LuaSyncedRead::GetUnitStockpile,
// GetProjectileTarget).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// CUnit::stockpileWeapon: CWeapon::Init of every stockpile weapon sets it, so
// it is the last of them
Weapon* Sim::StockpileWeapon(Unit& u) {
	for (size_t i = u.weapons.size(); i-- > 0;) {
		Weapon& w = u.weapons[i];
		if (w.def >= 0 && defs_.combat.weaponDefs[size_t(w.def)].stockpile) return &w;
	}
	return nullptr;
}

const Weapon* Sim::StockpileWeapon(const Unit& u) const {
	for (size_t i = u.weapons.size(); i-- > 0;) {
		const Weapon& w = u.weapons[i];
		if (w.def >= 0 && defs_.combat.weaponDefs[size_t(w.def)].stockpile) return &w;
	}
	return nullptr;
}

// CWeapon::UpdateStockpile
bool Sim::WeaponUpdateStockpile(Unit& u, Weapon& w) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	if (!weaponDef.stockpile) return true;

	if (weaponDef.stockpileTime > 0.0f && w.numStockpileQued > 0) {
		const float p = 1.0f / weaponDef.stockpileTime;

		if (UseResources(u, SResourcePack(weaponDef.metalCost, weaponDef.energyCost) * p)) w.buildPercent += p;

		if (w.buildPercent >= 1) {
			const int oldCount = w.numStockpiled;
			w.buildPercent = 0;
			w.numStockpileQued--;
			w.numStockpiled++;
			StockpileChanged(u, w, oldCount);
		}
	}

	return (w.numStockpiled > 0) || (w.salvoLeft > 0);
}

// owner->commandAI->StockpileChanged(this) (the command's name, for the UI)
// and eventHandler.StockpileChanged(owner, this, oldCount)
void Sim::StockpileChanged(Unit& u, Weapon& w, int oldCount) {
	const int unitId = u.id;
	const int weaponNum = w.weaponNum;
	const int newCount = w.numStockpiled;
	PushCombatEvent(CombatEvent::StockpileChanged, unitId, weaponNum, newCount, EngineWeaponDefId(w.def), float(oldCount),
	                float(w.numStockpileQued), u.pos);
	if (listener_ != nullptr) listener_->StockpileChanged(unitId, weaponNum, oldCount, newCount);
	if (gameHooks_ != nullptr) {
		if (Unit* self = Find(unitId)) gameHooks_->StockpileChanged(*this, *self, newCount);
	}
}

// CCommandAI::ExecuteStateCommand, case CMD_STOCKPILE
bool Sim::ExecuteStockpileCommand(Unit& u, const Command& c) {
	Weapon* stockpileWeapon = StockpileWeapon(u);
	if (stockpileWeapon == nullptr) return false;

	int change = 1;
	if (c.options & OPT_RIGHT)   { change *= -1; }
	if (c.options & OPT_SHIFT)   { change *=  5; }
	if (c.options & OPT_CONTROL) { change *= 20; }

	stockpileWeapon->numStockpileQued += change;
	stockpileWeapon->numStockpileQued = std::max(stockpileWeapon->numStockpileQued, 0);

	// (UpdateStockpileIcon: the UI's)
	return true;
}

bool Sim::GetUnitStockpile(int unitId, int& numStockpiled, int& numStockpileQued, float& buildPercent) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr) return false;
	const Weapon* w = StockpileWeapon(*u);
	if (w == nullptr) return false;
	numStockpiled = w->numStockpiled;
	numStockpileQued = w->numStockpileQued;
	buildPercent = w->buildPercent;
	return true;
}

// LuaSyncedCtrl::SetUnitStockpile
bool Sim::SetUnitStockpile(int unitId, int numStockpiled, float buildPercent) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	Weapon* w = StockpileWeapon(*u);
	if (w == nullptr) return false;

	if (numStockpiled >= 0) w->numStockpiled = numStockpiled;
	if (buildPercent >= 0.0f) w->buildPercent = std::clamp(buildPercent, 0.0f, 1.0f);
	return true;
}

// LuaSyncedRead::GetProjectileTarget
bool Sim::GetProjectileTarget(int projectileId, char& type, int& targetId, Vec3& pos) const {
	const Projectile* p = FindProjectile(projectileId);
	if (p == nullptr || !p->weapon) return false;

	pos = p->targetPos;
	targetId = -1;
	type = 'g';

	if (p->targetUnitId >= 0 && GetUnit(p->targetUnitId) != nullptr) {
		type = 'u';
		targetId = p->targetUnitId;
	} else if (p->interceptTargetId >= 0 && FindProjectile(p->interceptTargetId) != nullptr) {
		type = 'p';
		targetId = p->interceptTargetId;
	}
	return true;
}

}  // namespace barsim
