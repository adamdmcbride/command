// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// NOT RECOIL: stand-in for Command's unit_dgun_behaviour gadget (luarules/gadgets/
// unit_dgun_behaviour.lua), which makes the engine's fireball the D-gun:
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
//
// Lua numbers are floats and `^` is the library's pow. Differences from the
// gadget: tables are walked in ascending projectile id (the gadget walks Lua
// hash tables with next()); commanders and decoys are told by the name of
// their definition (armcom*, corcom*, legcom*; armdecom*, cordecom*,
// legdecom*) instead of customParams; the shield half (ShieldPreDamaged) is
// not stood in for. Sim::SetBarDgunBehaviour switches it on; it does nothing
// while the listener runs the gadget itself.
#include "commandsim/sim.h"

#include <algorithm>
#include <string>

namespace commandsim {

namespace {
bool NameStartsWith(const std::string& name, const char* prefix) {
	const std::string p(prefix);
	if (name.size() < p.size()) return false;
	for (size_t i = 0; i < p.size(); ++i) {
		if (char(std::tolower(static_cast<unsigned char>(name[i]))) != p[i]) return false;
	}
	return true;
}
bool IsCommanderName(const std::string& n) { return NameStartsWith(n, "armcom") || NameStartsWith(n, "corcom") || NameStartsWith(n, "legcom"); }
bool IsDecoyCommanderName(const std::string& n) { return NameStartsWith(n, "armdecom") || NameStartsWith(n, "cordecom") || NameStartsWith(n, "legdecom"); }
}  // namespace

bool Sim::CommandDgunActive() const {
	return barDgun_ && !(listener_ != nullptr && listener_->RunsGadget("unit_dgun_behaviour"));
}

// gadget:ProjectileCreated
void Sim::CommandDgunProjectileCreated(const Projectile& p) {
	if (!p.weapon || p.weaponDefIndex < 0) return;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	if (weaponDef.type != WeaponType::DGun) return;

	CommandDgunRow row;
	row.ownerId = p.ownerId;
	row.weaponDefIndex = p.weaponDefIndex;
	row.flying = true;

	// generateWeaponTtlFunction
	const float range = weaponDef.range;
	const float speed = weaponDef.projectileSpeed;
	float ttl = 0.0f;
	if (const Unit* owner = GetUnit(p.ownerId)) {
		if (weaponDef.cylinderTargeting >= 1.0f) {
			const float projection = (p.pos.x - owner->pos.x) * p.dir.x + (p.pos.z - owner->pos.z) * p.dir.z;
			ttl = (range - projection) / speed;
		} else {
			const Vec3 mid = UnitMidPos(*owner);
			const float projection = (p.pos.x - mid.x) * p.dir.x + (p.pos.y - mid.y) * p.dir.y + (p.pos.z - mid.z) * p.dir.z;
			ttl = (range - projection) / speed;
		}
	}
	row.timeout = float(frame_) + ttl;
	barDgunRows_[p.id] = row;
}

// gadget:ProjectileDestroyed
void Sim::CommandDgunProjectileDestroyed(int projectileId) {
	barDgunRows_.erase(projectileId);
}

// gadget:GameFrame
void Sim::CommandDgunGameFrame() {
	for (auto& [proID, row] : barDgunRows_) {
		if (!row.flying) continue;
		const Projectile* p = FindProjectile(proID);
		if (p == nullptr) continue;
		const float h = map_.HeightReal(p->pos.x, p->pos.z);

		if (p->pos.y < h + 1.0f || p->pos.y < 1.0f) { // assume ground or water collision
			// normalize horizontal velocity
			const float dx = p->speed.x, dz = p->speed.z, speed = p->speedLen;
			const float horizontalMagnitude = Sqrt(LibmPow(dx, 2.0f) + LibmPow(dz, 2.0f));

			if (horizontalMagnitude > 1e-5f && speed > 0.0f) {
				const float norm = speed / horizontalMagnitude;
				SetProjectileVelocity(proID, Vec3(dx * norm, 0.0f, dz * norm));
			}

			row.flying = false;
		}
	}

	for (auto& [proID, row] : barDgunRows_) {
		if (row.flying) continue;
		const Projectile* p = FindProjectile(proID);
		if (p == nullptr) continue;
		// place projectile slightly under ground to ensure fiery trail
		const float verticalOffset = 1.0f;
		SetProjectilePosition(proID, Vec3(p->pos.x, std::max(map_.HeightReal(p->pos.x, p->pos.z), 0.0f) - verticalOffset, p->pos.z));
	}
}

// gadget:GameFramePost
void Sim::CommandDgunGameFramePost() {
	// (a collision may kill units and so add projectiles; the rows do not change)
	std::vector<int> flying;
	std::vector<int> late;
	for (const auto& [proID, row] : barDgunRows_) {
		if (row.flying) flying.push_back(proID);
	}
	for (const int proID : flying) SetProjectileCollision(proID);

	for (const auto& [proID, row] : barDgunRows_) {
		if (float(frame_) > row.timeout) late.push_back(proID);
	}
	for (const int proID : late) DeleteProjectile(proID);
}

// gadget:UnitPreDamaged
bool Sim::CommandDgunUnitPreDamaged(const Unit& u, const Unit* attacker, int weaponDefId, int projectileId, float* damage) {
	if (weaponDefId < 0 || attacker == nullptr) return false;
	const WeaponDef* weaponDef = defs_.combat.WeaponDefById(weaponDefId);
	if (weaponDef == nullptr || weaponDef->type != WeaponType::DGun) return false;
	if (!IsCommanderName(attacker->def->name)) return false;

	if (IsDecoyCommanderName(u.def->name)) {
		*damage = weaponDef->damages.empty() ? 0.0f : weaponDef->damages[0];
		return true;
	}
	if (!IsCommanderName(u.def->name)) return false;

	DeleteProjectile(projectileId);
	// (Spring.SpawnCEG "dgun-deflect": the client's)
	const size_t armorClass = (u.cs.def != nullptr) ? size_t(u.cs.def->armorType) : 0u;
	*damage = (armorClass < weaponDef->damages.size()) ? weaponDef->damages[armorClass] : 0.0f;
	return true;
}

}  // namespace commandsim
