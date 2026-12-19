// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// NOT RECOIL: stand-ins for BAR gadgets that act inside a frame
// (barsim/command_frame_gadgets.h). Lua numbers are floats and `^` is the library's
// pow; tables are walked in ascending id where the gadget walks a Lua hash
// table with next().
#include "barsim/command_frame_gadgets.h"

#include "barsim/cob.h"
#include "barsim/state_hash.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace barsim {

namespace {
#include "command_continuous_aim.inc"
#include "command_stockpile_limit.inc"

constexpr int kBarDefaultStockpileLimit = 99;   // customParams.stockpilelimit when unset

bool NameStartsWith(const std::string& name, const char* prefix) {
	const std::string p(prefix);
	if (name.size() < p.size()) return false;
	for (size_t i = 0; i < p.size(); ++i) {
		if (char(std::tolower(static_cast<unsigned char>(name[i]))) != p[i]) return false;
	}
	return true;
}
// unit_dgun_behaviour tells commanders and decoys by customParams; here by the
// name of their definition
bool IsCommanderName(const std::string& n) { return NameStartsWith(n, "armcom") || NameStartsWith(n, "corcom") || NameStartsWith(n, "legcom"); }
bool IsDecoyCommanderName(const std::string& n) { return NameStartsWith(n, "armdecom") || NameStartsWith(n, "cordecom") || NameStartsWith(n, "legdecom"); }

bool ListenerRuns(const Sim& sim, std::string_view gadget) {
	const Sim::Listener* l = sim.GetListener();
	return l != nullptr && l->Runs(gadget);
}

// unit_stockpile_limit: the definition's weapons walked, the last limit kept
int StockpileLimit(const DefTable& defs, const Unit& u) {
	int limit = -1;
	bool canStockpile = false;
	for (const Weapon& w : u.weapons) {
		if (w.def < 0) continue;
		const WeaponDef& weaponDef = defs.combat.weaponDefs[size_t(w.def)];
		if (!weaponDef.stockpile) continue;
		canStockpile = true;
		for (const auto& row : kBarStockpileLimit) {
			if (weaponDef.name == row.name) { limit = row.limit; break; }
		}
	}
	if (!canStockpile) return -1;
	return (limit >= 0) ? limit : kBarDefaultStockpileLimit;
}
}  // namespace

bool BarFrameGadgets::Enable(std::string_view name) {
	if (name == "map_geofix") geoFix_ = true;
	else if (name == "unit_preaim") preaim_ = true;
	else if (name == "unit_continuous_aim") continuousAim_ = true;
	else if (name == "unit_dgun_behaviour") dgun_ = true;
	else if (name == "unit_stockpile_limit") stockpile_ = true;
	else return false;
	return true;
}

bool BarFrameGadgets::Enabled(std::string_view name) const {
	if (name == "map_geofix") return geoFix_;
	if (name == "unit_preaim") return preaim_;
	if (name == "unit_continuous_aim") return continuousAim_;
	if (name == "unit_dgun_behaviour") return dgun_;
	if (name == "unit_stockpile_limit") return stockpile_;
	return false;
}

bool BarFrameGadgets::DgunActive(const Sim& sim) const { return dgun_ && !ListenerRuns(sim, "unit_dgun_behaviour"); }
bool BarFrameGadgets::StockpileActive(const Sim& sim) const { return stockpile_ && !ListenerRuns(sim, "unit_stockpile_limit"); }

// ---- map_geofix ----------------------------------------------------------------

// gadget:GameFrame of the first frame: Spring.GetAllFeatures in id order, as
// the Lua host gives it
void BarFrameGadgets::GameFrameFirst(Sim& sim) {
	if (!geoFix_) return;
	geoFix_ = false;
	for (int id : sim.FeatureIds()) {
		const Feature* f = sim.GetFeature(id);
		if (f == nullptr || !f->def->geoThermal) continue;
		sim.SetFeaturePosition(id, Vec3(f->pos.x, sim.GetMap().HeightReal(f->pos.x, f->pos.z), f->pos.z));
	}
}

// ---- unit_preaim, unit_continuous_aim (through Spring.SetUnitWeaponState) --------

void BarFrameGadgets::UnitWeaponsLoaded(Sim& sim, Unit& u) {
	if (preaim_ && !u.def->canFly) {
		for (Weapon& w : u.weapons) {
			if (w.def < 0) continue;
			const WeaponDef& weaponDef = sim.Defs().combat.weaponDefs[size_t(w.def)];
			if (weaponDef.excludePreaim) continue;
			const float range = weaponDef.range;
			// math.max(20, range * 0.10, (param or 0) - range), in Lua's floats
			const float boost = std::max(20.0f, std::max(range * 0.10f, weaponDef.preaimRange - range));
			// LuaSyncedCtrl::SetUnitWeaponState "autoTargetRangeBoost"
			w.autoTargetRangeBoost = std::max(0.0f, boost);
		}
	}

	if (!continuousAim_ || u.weapons.empty()) return;
	std::string name = u.def->name;
	std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	// a definition named <base>_scav gets its base's entry
	std::string base = name;
	if (base.size() > 5 && base.compare(base.size() - 5, 5, "_scav") == 0) base.resize(base.size() - 5);

	int reaimTime = -1;
	for (const auto& row : kBarContinuousAim) {
		if (name == row.name || base == row.name) { reaimTime = row.reaimTime; break; }
	}
	if (reaimTime < 0) return;

	int currentReaimTime = reaimTime;
	bool spam = false;
	for (const char* spamName : kBarContinuousAimSpam) spam = spam || (name == spamName) || (base == spamName);
	if (spam) {
		const std::pair<int, int> key(u.def->id, u.team);
		const auto it = spamCount_.find(key);
		if (it == spamCount_.end()) {
			spamCount_[key] = std::make_pair(1, reaimTime);
		} else {
			const int count = it->second.first + 1;
			it->second.first = count;
			currentReaimTime = it->second.second;
			if ((count % kBarContinuousAimSpamThreshold) == 0 && currentReaimTime < kBarContinuousAimMaxReaimTime)
				it->second.second = currentReaimTime + 1;
		}
	}
	if (currentReaimTime < 15) {
		// LuaSyncedCtrl::SetUnitWeaponState "reaimTime": std::max(1, value)
		for (Weapon& w : u.weapons) w.reaimTime = std::max(1, currentReaimTime);
	}
}

// ---- unit_dgun_behaviour -------------------------------------------------------
//
//   ProjectileCreated   a DGun's projectile is noted with the frame it must
//                       be gone by: now + (range - how far along its
//                       direction it already is from its owner) / speed
//   GameFrame           a flying one that is within 1 elmo of the ground (or
//                       under y = 1) gets its whole speed along the ground
//                       and is "grounded"; every grounded one is put 1 elmo
//                       under the ground (or the water) each frame
//   GameFramePost       every flying one explodes where it is
//                       (Spring.SetProjectileCollision: the area damage the
//                       engine only does on the ground); one past its frame
//                       is deleted
//   UnitPreDamaged      a commander's D-gun on a commander does the weapon's
//                       plain damage for the target's armor class and the
//                       projectile is deleted; on a decoy commander the
//                       default damage
// Not stood in for: the shield half (ShieldPreDamaged).

void BarFrameGadgets::ProjectileCreated(Sim& sim, const Projectile& p) {
	if (!DgunActive(sim)) return;
	if (!p.weapon || p.weaponDefIndex < 0) return;
	const WeaponDef& weaponDef = sim.Defs().combat.weaponDefs[size_t(p.weaponDefIndex)];
	if (weaponDef.type != WeaponType::DGun) return;

	DgunRow row;
	row.ownerId = p.ownerId;
	row.weaponDefIndex = p.weaponDefIndex;
	row.flying = true;

	// generateWeaponTtlFunction
	const float range = weaponDef.range;
	const float speed = weaponDef.projectileSpeed;
	float ttl = 0.0f;
	if (const Unit* owner = sim.GetUnit(p.ownerId)) {
		if (weaponDef.cylinderTargeting >= 1.0f) {
			const float projection = (p.pos.x - owner->pos.x) * p.dir.x + (p.pos.z - owner->pos.z) * p.dir.z;
			ttl = (range - projection) / speed;
		} else {
			const Vec3 mid = sim.GetUnitMidPos(owner->id);
			const float projection = (p.pos.x - mid.x) * p.dir.x + (p.pos.y - mid.y) * p.dir.y + (p.pos.z - mid.z) * p.dir.z;
			ttl = (range - projection) / speed;
		}
	}
	row.timeout = float(sim.Frame()) + ttl;
	dgunRows_[p.id] = row;
}

void BarFrameGadgets::ProjectileDestroyed(Sim& /*sim*/, int projectileId) {
	if (!dgunRows_.empty()) dgunRows_.erase(projectileId);
}

void BarFrameGadgets::GameFrame(Sim& sim) {
	if (dgunRows_.empty() || !DgunActive(sim)) return;
	const Map& map = sim.GetMap();
	for (auto& [proID, row] : dgunRows_) {
		if (!row.flying) continue;
		const Projectile* p = sim.FindProjectile(proID);
		if (p == nullptr) continue;
		const float h = map.HeightReal(p->pos.x, p->pos.z);

		if (p->pos.y < h + 1.0f || p->pos.y < 1.0f) { // assume ground or water collision
			// normalize horizontal velocity
			const float dx = p->speed.x, dz = p->speed.z, speed = p->speedLen;
			const float horizontalMagnitude = Sqrt(LibmPow(dx, 2.0f) + LibmPow(dz, 2.0f));

			if (horizontalMagnitude > 1e-5f && speed > 0.0f) {
				const float norm = speed / horizontalMagnitude;
				sim.SetProjectileVelocity(proID, Vec3(dx * norm, 0.0f, dz * norm));
			}

			row.flying = false;
		}
	}

	for (auto& [proID, row] : dgunRows_) {
		if (row.flying) continue;
		const Projectile* p = sim.FindProjectile(proID);
		if (p == nullptr) continue;
		// place projectile slightly under ground to ensure fiery trail
		const float verticalOffset = 1.0f;
		sim.SetProjectilePosition(proID, Vec3(p->pos.x, std::max(map.HeightReal(p->pos.x, p->pos.z), 0.0f) - verticalOffset, p->pos.z));
	}
}

void BarFrameGadgets::GameFramePost(Sim& sim) {
	if (dgunRows_.empty() || !DgunActive(sim)) return;
	// (a collision may kill units and so add projectiles; the rows do not change)
	std::vector<int> flying;
	std::vector<int> late;
	for (const auto& [proID, row] : dgunRows_) {
		if (row.flying) flying.push_back(proID);
	}
	for (const int proID : flying) sim.SetProjectileCollision(proID);

	for (const auto& [proID, row] : dgunRows_) {
		if (float(sim.Frame()) > row.timeout) late.push_back(proID);
	}
	for (const int proID : late) sim.DeleteProjectile(proID);
}

void BarFrameGadgets::UnitPreDamaged(Sim& sim, const Unit& u, const Unit* attacker, int weaponDefId, int projectileId, float* damage) {
	if (!DgunActive(sim)) return;
	if (weaponDefId < 0 || attacker == nullptr) return;
	const WeaponDef* weaponDef = sim.Defs().combat.WeaponDefById(weaponDefId);
	if (weaponDef == nullptr || weaponDef->type != WeaponType::DGun) return;
	if (!IsCommanderName(attacker->def->name)) return;

	if (IsDecoyCommanderName(u.def->name)) {
		*damage = weaponDef->damages.empty() ? 0.0f : weaponDef->damages[0];
		return;
	}
	if (!IsCommanderName(u.def->name)) return;

	sim.DeleteProjectile(projectileId);
	// (Spring.SpawnCEG "dgun-deflect": the client's)
	const size_t armorClass = (u.cs.def != nullptr) ? size_t(u.cs.def->armorType) : 0u;
	*damage = (armorClass < weaponDef->damages.size()) ? weaponDef->damages[armorClass] : 0.0f;
}

// ---- unit_stockpile_limit, unit_stockpile_script --------------------------------

void BarFrameGadgets::UnitCreated(Sim& sim, Unit& u) {
	if (!stockpile_ || !StockpileActive(sim)) return;
	const int limit = StockpileLimit(sim.Defs(), u);
	if (limit < 0) return;
	stockpileTarget_[u.id] = limit;
	StockpileUpdate(sim, u);
}

void BarFrameGadgets::UnitDeleted(Sim& /*sim*/, int unitId) { stockpileTarget_.erase(unitId); }

// UpdateStockpile(unitID, unitDefID): STOCKPILE orders until stock + queue is
// the wanted number (the engine clamps the queue at 0)
void BarFrameGadgets::StockpileUpdate(Sim& sim, Unit& u) {
	const auto it = stockpileTarget_.find(u.id);
	if (it == stockpileTarget_.end()) return;
	Weapon* w = sim.StockpileWeapon(u);
	if (w == nullptr) return;
	const int limit = StockpileLimit(sim.Defs(), u);
	const int maxStockpile = std::clamp(limit, 0, std::max(0, it->second));
	const int count = w->numStockpiled + w->numStockpileQued - maxStockpile;
	w->numStockpileQued = std::max(w->numStockpileQued - count, 0);
}

// gadget:AllowCommand for CMD_STOCKPILE from a player: the wanted number
// moves and the order itself is refused
bool BarFrameGadgets::AllowCommand(Sim& sim, Unit& u, const Command& c) {
	if (c.id != CMD_STOCKPILE || !stockpile_ || !StockpileActive(sim)) return true;
	if (sim.StockpileWeapon(u) == nullptr) return true;

	int addQ = 1;
	if (c.options & OPT_SHIFT) {
		addQ = (c.options & OPT_CONTROL) ? 100 : 5;
	} else if (c.options & OPT_CONTROL) {
		addQ = 20;
	}
	if (c.options & OPT_RIGHT) addQ = -addQ;

	const auto it = stockpileTarget_.find(u.id);
	const int limit = StockpileLimit(sim.Defs(), u);
	if (it != stockpileTarget_.end() && limit >= 0) {
		it->second = std::clamp(it->second + addQ, 0, limit);
		StockpileUpdate(sim, u);
	}
	return false;
}

// unit_stockpile_limit, then unit_stockpile_script (both layer 0)
void BarFrameGadgets::StockpileChanged(Sim& sim, Unit& u, int newCount) {
	if (!StockpileActive(sim)) return;
	StockpileUpdate(sim, u);
	CUnitScript* script = sim.Scripts().GetScript(u.id);
	if (script != nullptr && script->IsCob()) {
		CobArgs args = {{0}};
		args[0] = 1;
		args[1] = newCount;
		static_cast<CobInstance*>(script)->Call("SetStockpile", args);
	}
}

// ---- state hash ------------------------------------------------------------------

void BarFrameGadgets::HashProjectileState(StateSink& sink) const {
	sink.Put(int(preaim_) | (int(continuousAim_) << 1) | (int(dgun_) << 2), int(spamCount_.size()), int(dgunRows_.size()));
	for (const auto& [key, row] : dgunRows_) { sink.Put(key, row.ownerId, row.weaponDefIndex, row.timeout, int(row.flying)); }
	for (const auto& [key, value] : spamCount_) { sink.Put(key.first, key.second, value.first, value.second); }
}

void BarFrameGadgets::HashInterceptState(StateSink& sink) const {
	if (stockpileTarget_.empty()) return;
	sink.Put(int(stockpile_));
	for (const auto& [id, target] : stockpileTarget_) { sink.Put(id, target); }
}

}  // namespace barsim
