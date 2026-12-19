// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CPlasmaRepulser (Sim/Weapons/PlasmaRepulser.cpp), the shield: its power,
// regeneration and recharge delay, the sphere that projectiles and beams
// meet (CProjectileHandler::CheckShieldCollisions, TraceRay::TraceRayShields,
// CQuadField's repulser lists). SIM-WEAP: a shield that bounces projectiles
// instead of taking them (shield.repulser, a "repulsor": each projectile
// class's ShieldRepulse) and reflects beams (weapon_beam.cpp), as in Recoil;
// no BAR weapon definition is one unless the "bounce" shield mod options are
// on. What a hit costs is
// BAR's unit_shield_behaviour's business (ShieldPreDamaged): the damage to
// the engine's shield armor class is 0 in BAR.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {
// WeaponDef::shieldArmorType: every BAR shield names the class "shields"
size_t ShieldArmorType(const CombatDefs& combat) {
	for (size_t i = 0; i < combat.armorTypes.size(); ++i) {
		if (combat.armorTypes[i] == "shields") return i;
	}
	return 0;
}
}  // namespace

// CUnit::shieldWeapon: the largest one, the first of equals
Weapon* Sim::ShieldWeapon(Unit& u) {
	Weapon* best = nullptr;
	for (Weapon& w : u.weapons) {
		if (w.def < 0 || w.type != WeaponType::Shield) continue;
		if (best == nullptr || defs_.combat.weaponDefs[size_t(best->def)].shieldRadius < defs_.combat.weaponDefs[size_t(w.def)].shieldRadius) best = &w;
	}
	return best;
}

// CPlasmaRepulser::Init, before and after CWeapon::Init
void Sim::ShieldInit(Unit& u, Weapon& w) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	w.shieldCurPower = (weaponDef.shieldPower != 0.0f) ? weaponDef.shieldStartingPower : (10.0f * 1000.0f * 1000.0f);
	ShieldMovedRepulser(u, w);
	if (weaponDef.shieldRepulser) repulsorWeapons_.emplace_back(u.id, w.weaponNum);
}

// CPlasmaRepulser::IsRepulsing
bool Sim::ShieldIsRepulsing(const Weapon& w, int projectileId) const {
	return defs_.combat.weaponDefs[size_t(w.def)].shieldRepulser &&
	       std::find(w.shieldRepulsed.begin(), w.shieldRepulsed.end(), projectileId) != w.shieldRepulsed.end();
}

// CWeaponProjectile::ShieldRepulse and its overrides (CLaserProjectile,
// CExplosiveProjectile, CEmgProjectile, CFlameProjectile, CMissileProjectile,
// CStarburstProjectile; the rest are never pushed)
int Sim::ProjectileShieldRepulse(Projectile& p, const Vec3& shieldPos, float shieldForce, float shieldMaxSpeed) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	// SetVelocityAndSpeed
	const auto setVelocityAndSpeed = [](Projectile& q, const Vec3& v) {
		q.speed = v;
		q.speedLen = v.Length();
		if (q.speedLen > 0.0f) q.dir = q.speed / q.speedLen;
	};
	switch (p.type) {
		case ProjectileType::Laser: {
			if (p.luaMoveCtrl) return 0;
			const Vec3 rdir = (p.pos - shieldPos).Normalized();
			if (rdir.Dot(p.speed) < 0.0f) {
				setVelocityAndSpeed(p, p.speed - (rdir * rdir.Dot(p.speed) * 2.0f));
				return 1;
			}
			return 0;
		}
		case ProjectileType::Explosive:
		case ProjectileType::Emg:
		case ProjectileType::Flame: {
			if (p.luaMoveCtrl) return 0;
			const Vec3 rdir = (p.pos - shieldPos).Normalized();
			if (rdir.Dot(p.speed) < shieldMaxSpeed) {
				setVelocityAndSpeed(p, p.speed + (rdir * shieldForce));
				return 2;
			}
			return 0;
		}
		case ProjectileType::Missile: {
			if (p.luaMoveCtrl) return 0;
			if (p.ttl > 0) {
				const Vec3 sdir = (p.pos - shieldPos).Normalized();
				// steer away twice as fast as we can steer toward target
				Vec3 dif2 = sdir - p.dir;

				const float tracking = std::max(shieldForce * 0.05f, weaponDef.turnRate * 2);

				if (dif2.SqLength() < Square(tracking)) {
					p.dir = sdir;
				} else {
					dif2 = (dif2 - (p.dir * (dif2.Dot(p.dir)))).Normalized();
					p.dir = (p.dir + (dif2 * tracking)).Normalized();
				}
				return 2;
			}
			return 0;
		}
		case ProjectileType::Starburst: {
			if (p.ttl <= 0) return 0;
			const Vec3 rdir = (p.pos - shieldPos).Normalized();
			Vec3 dif2 = rdir - p.dir;

			// steer away twice as fast as we can steer toward target
			const float tracking = std::max(shieldForce * 0.05f, weaponDef.turnRate * 2.0f);

			if (dif2.SqLength() < Square(tracking)) {
				p.dir = rdir;
			} else {
				dif2 = (dif2 - (p.dir * (dif2.Dot(p.dir)))).Normalized();
				p.dir = (p.dir + (dif2 * tracking)).Normalized();
			}
			return 2;
		}
		default: return 0;
	}
}

// CQuadField::MovedRepulser
void Sim::ShieldMovedRepulser(Unit& u, Weapon& w) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	std::vector<int> quads;
	GetQuads(w.weaponMuzzlePos, weaponDef.shieldRadius, quads);
	if (quads == w.shieldQuads) return;
	ShieldRemoveRepulser(u, w);
	for (const int qi : quads) quadRepulsers_[qi].emplace_back(u.id, w.weaponNum);
	w.shieldQuads = std::move(quads);
}

// CQuadField::RemoveRepulser (spring::VectorErase: the last takes its place)
void Sim::ShieldRemoveRepulser(Unit& u, Weapon& w) {
	const std::pair<int, int> self(u.id, w.weaponNum);
	for (const int qi : w.shieldQuads) {
		const auto q = quadRepulsers_.find(qi);
		if (q == quadRepulsers_.end()) continue;
		const auto it = std::find(q->second.begin(), q->second.end(), self);
		if (it != q->second.end()) {
			*it = q->second.back();
			q->second.pop_back();
		}
		if (q->second.empty()) quadRepulsers_.erase(q);
	}
	w.shieldQuads.clear();
}

// CPlasmaRepulser::IsActive
bool Sim::ShieldIsActive(const Unit& u, const Weapon& w) const { return w.shieldEnabled && !u.stunned && !u.beingBuilt; }

// CPlasmaRepulser::CanIntercept
bool Sim::ShieldCanIntercept(const Unit& u, const Weapon& w, unsigned interceptedType, int allyTeam) const {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	if ((unsigned(weaponDef.shieldInterceptType) & interceptedType) == 0) return false;
	if (weaponDef.smartShield && allyTeam >= 0 && AlliedAllyTeams(allyTeam, u.allyTeam)) return false;
	return ShieldIsActive(u, w);
}

// CPlasmaRepulser::Update
void Sim::ShieldUpdate(Unit& u, Weapon& w) {
	constexpr float INV_GAME_SPEED = 1.0f / float(GAME_SPEED);
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	w.shieldRechargeDelay -= int(w.shieldRechargeDelay > 0);

	if (ShieldIsActive(u, w) && (w.shieldCurPower < weaponDef.shieldPower) && w.shieldRechargeDelay <= 0) {
		const SResourcePack regenCost = SResourcePack(0.0f, weaponDef.shieldPowerRegenEnergy) * INV_GAME_SPEED;
		const float powerRegen = weaponDef.shieldPowerRegen * INV_GAME_SPEED;

		w.shieldCurPower += (powerRegen * float(UseResources(u, regenCost)));
	}

	WeaponUpdateWeaponVectors(u, w);

	// (float3::operator!= / ==: within the comparison epsilon)
	if (!w.weaponMuzzlePos.Equals(w.shieldLastMuzzlePos)) ShieldMovedRepulser(u, w);

	if (!w.shieldLastMuzzlePos.Equals(Vec3())) w.shieldDeltaMuzzlePos = w.weaponMuzzlePos - w.shieldLastMuzzlePos;
	w.shieldLastMuzzlePos = w.weaponMuzzlePos;
}

// CPlasmaRepulser::SlowUpdate
void Sim::ShieldSlowUpdate(Unit& u, Weapon& w) {
	WeaponUpdateWeaponPieces(u, w);
	WeaponUpdateWeaponVectors(u, w);
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->AimShieldWeapon(w.weaponNum);
}

// CPlasmaRepulser::SetRechargeDelay
void Sim::ShieldSetRechargeDelay(Weapon& w, int delay, bool overwrite) {
	w.shieldRechargeDelay = overwrite ? delay : std::max(w.shieldRechargeDelay, delay);
}

// CPlasmaRepulser::IncomingProjectile: true if the projectile is destroyed
bool Sim::ShieldIncomingProjectile(int unitId, int weaponNum, int projectileId, const Vec3& hitPos) {
	Unit* u = Find(unitId);
	const Projectile* p = FindProjectile(projectileId);
	if (u == nullptr || p == nullptr) return false;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(u->weapons[size_t(weaponNum)].def)];

	// gadget handles the collision event, don't touch the projectile
	// start-pos only makes sense for beams, pass current p->pos here
	if (listener_ != nullptr) {
		const Vec3 pos = p->pos;
		if (listener_->ShieldPreDamaged(projectileId, p->ownerId, weaponNum, unitId, weaponDef.shieldRepulser, -1, -1, pos, hitPos)) return false;
		u = Find(unitId);
		p = FindProjectile(projectileId);
		if (u == nullptr || p == nullptr) return false;
	}
	Weapon& w = u->weapons[size_t(weaponNum)];

	Weapon scratch;
	scratch.def = p->weaponDefIndex;
	const DamageArray damageArray = WeaponDynamicDamages(scratch, p->startPos, p->pos);
	const float shieldDamage = damageArray.damages[ShieldArmorType(defs_.combat)];

	// shield does not have enough power, don't touch the projectile
	if (w.shieldCurPower < shieldDamage) return false;

	const SResourcePack resourceUse(0.0f, weaponDef.shieldEnergyUse);

	// team does not have enough resources, don't touch the projectile
	if (!HaveResources(*u, resourceUse)) return false;

	ShieldSetRechargeDelay(w, weaponDef.shieldRechargeDelay, false);

	if (weaponDef.shieldRepulser) {
		// bounce the projectile
		Projectile* q = MutableProjectile(projectileId);
		if (q == nullptr) return false;
		switch (ProjectileShieldRepulse(*q, w.weaponMuzzlePos, weaponDef.shieldForce, weaponDef.shieldMaxSpeed)) {
			case 0: { return false; } break;
			case 1: {
				UseResources(*u, resourceUse);

				w.shieldCurPower -= (shieldDamage * float(weaponDef.shieldPower != 0.0f));
			} break;
			default: {
				// NOTE:
				//   all weapons except Lasers do only (1 / GAME_SPEED) damage
				//   (Lasers are insta-bounced, others spend time "inside" the
				//   shield dealing damage every frame)
				// (SResourcePack / GAME_SPEED: each part divided)
				UseResources(*u, SResourcePack(resourceUse.metal / float(GAME_SPEED), resourceUse.energy / float(GAME_SPEED)));

				w.shieldCurPower -= ((shieldDamage / float(GAME_SPEED)) * float(weaponDef.shieldPower != 0.0f));
			} break;
		}

		// spring::VectorInsertUnique: projectile was not repulsed before
		// (the repulse effect is not synced)
		if (std::find(w.shieldRepulsed.begin(), w.shieldRepulsed.end(), projectileId) == w.shieldRepulsed.end()) w.shieldRepulsed.push_back(projectileId);

		return false;
	}

	// kill the projectile
	if (UseResources(*u, resourceUse)) {
		if (weaponDef.shieldPower != 0.0f) {
			w.shieldCurPower -= shieldDamage;
			w.shieldCurPower = std::min(weaponDef.shieldPower, w.shieldCurPower); // damage can be negative
		}

		{
			CombatEvent ev;
			ev.type = CombatEvent::ShieldHit;
			ev.frame = frame_;
			ev.a = unitId;
			ev.b = weaponNum;
			ev.c = projectileId;
			ev.weaponDef = p->weaponDef;
			ev.pos = hitPos;
			ev.f = w.shieldCurPower;
			combatEvents_.push_back(ev);
		}

		// p->Collision(this): CWeaponProjectile::Collision(CWeapon*)
		for (Projectile& q : projectiles_) {
			if (q.id != projectileId) continue;
			Vec3 impactPos = q.pos;
			Vec3 impactDir = q.speed;
			WeaponProjectileExplode(q, -1, -1, impactPos, impactDir);
			break;
		}
		return true;
	}

	return false;
}

// CPlasmaRepulser::IncomingBeam
bool Sim::ShieldIncomingBeam(int unitId, int weaponNum, Unit& emitterOwner, Weapon& emitter, const Vec3& startPos, const Vec3& hitPos, float damageMultiplier) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(u->weapons[size_t(weaponNum)].def)];

	if (listener_ != nullptr) {
		if (listener_->ShieldPreDamaged(-1, -1, weaponNum, unitId, weaponDef.shieldRepulser, emitter.weaponNum, emitterOwner.id, startPos, hitPos)) return false;
		if ((u = Find(unitId)) == nullptr) return false;
	}
	Weapon& w = u->weapons[size_t(weaponNum)];

	const DamageArray damageArray = WeaponDynamicDamages(emitter, startPos, w.weaponMuzzlePos);
	const float shieldDamage = damageArray.damages[ShieldArmorType(defs_.combat)];

	if (w.shieldCurPower < shieldDamage) return false;

	// team does not have enough resources, don't touch the projectile
	if (!HaveResources(*u, SResourcePack(0.0f, weaponDef.shieldEnergyUse))) return false;

	w.shieldCurPower -= (shieldDamage * damageMultiplier * float(weaponDef.shieldPower > 0.0f));
	return true;
}

// CProjectileHandler::CheckShieldCollisions, with the list of shields the
// quad field gives for the projectile (GetUnitsAndFeaturesColVol)
void Sim::CheckShieldCollisions(int projectileId, const Vec3& ppos0, const Vec3& ppos1) {
	const Projectile* p = FindProjectile(projectileId);
	if (p == nullptr || !p->checkCol || !p->weapon) return;

	const unsigned interceptType = unsigned(defs_.combat.weaponDefs[size_t(p->weaponDefIndex)].interceptedByShieldType);
	const int projAllyTeam = p->allyTeam;

	// the quad field's part
	std::vector<std::pair<int, int>> tempRepulsers;
	{
		const float radius = p->speedLen + p->radius;
		std::vector<int> quads;
		GetQuads(p->pos, radius, quads);
		for (const int qi : quads) {
			const auto q = quadRepulsers_.find(qi);
			if (q == quadRepulsers_.end()) continue;
			for (const auto& r : q->second) {
				// prevent double adding
				if (std::find(tempRepulsers.begin(), tempRepulsers.end(), r) != tempRepulsers.end()) continue;
				const Unit* u = GetUnit(r.first);
				if (u == nullptr) continue;
				const Weapon& w = u->weapons[size_t(r.second)];
				const float totRad = radius + defs_.combat.weaponDefs[size_t(w.def)].shieldRadius;
				if ((p->pos - w.weaponMuzzlePos).SqLength() >= (totRad * totRad)) continue;
				tempRepulsers.push_back(r);
			}
		}
	}

	// bail early
	if (interceptType == 0) return;

	CollisionQuery cq;

	for (const auto& [unitId, weaponNum] : tempRepulsers) {
		const Unit* u = GetUnit(unitId);
		if (u == nullptr) continue;
		const Weapon& w = u->weapons[size_t(weaponNum)];
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

		if (!ShieldCanIntercept(*u, w, interceptType, projAllyTeam)) continue;

		// we sometimes get false inside hits due to the movement of the shield
		// a very hacky solution is to nudge the start of the intersecting ray
		// back (proportional to how far the shield moved last frame) so as to
		// increase its length.
		const Vec3 rpvec = ppos0 - ppos1;
		const Vec3 rppos0 = ppos0 + rpvec * w.shieldDeltaMuzzlePos.Length();
		const Vec3 cvpos = w.weaponMuzzlePos - u->cs.relMidPos;

		// shield volumes are always spherical, transform directly
		// (CollisionHandler will cancel out the relmidpos offset)
		Mat44 m;
		m.Translate(cvpos);
		CollisionVolume vol;
		vol.InitSphere(weaponDef.shieldRadius);
		if (!DetectHitUnit(*u, m, rppos0, ppos1, &cq, false, &vol)) continue;

		// IgnoreInteriorHit: an exterior shield lets out what is inside it, but
		// a repulsor keeps pushing what it has started on
		if (cq.InsideHit() && weaponDef.exteriorShield && !ShieldIsRepulsing(w, projectileId)) continue;

		if (ShieldIncomingProjectile(unitId, weaponNum, projectileId, cq.GetHitPos())) return;
	}
}

// TraceRay::TraceRayShields, and the loop over its result that CBeamLaser and
// CLightningCannon share: the length of the beam up to the first shield that
// takes it. `length` is how far the shields are looked for, `beamLength` how
// far the beam goes. True if one took it.
bool Sim::BeamMeetsShields(Unit& emitterOwner, Weapon& emitter, const Vec3& start, const Vec3& dir, float length, float damageMultiplier, float& beamLength,
                           std::pair<int, int>* hitShield) {
	if (quadRepulsers_.empty()) return false;
	const unsigned interceptType = unsigned(defs_.combat.weaponDefs[size_t(emitter.def)].interceptedByShieldType);

	struct ShieldDist { int unitId, weaponNum; float dist; };
	std::vector<ShieldDist> hitShields;
	std::vector<int> quads;
	GetQuadsOnRay(start, dir, length, quads);

	for (const int qi : quads) {
		const auto q = quadRepulsers_.find(qi);
		if (q == quadRepulsers_.end()) continue;
		for (const auto& [unitId, weaponNum] : q->second) {
			const Unit* u = GetUnit(unitId);
			if (u == nullptr) continue;
			const Weapon& w = u->weapons[size_t(weaponNum)];
			const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
			if (!ShieldCanIntercept(*u, w, interceptType, emitterOwner.allyTeam)) continue;

			CollisionQuery cq;
			CollisionVolume vol;
			vol.InitSphere(weaponDef.shieldRadius);
			if (!DetectHitUnit(*u, UnitTransformMatrix(*u), start, start + dir * length, &cq, true, &vol)) continue;
			if (cq.InsideHit() && weaponDef.exteriorShield) continue;

			const float len = cq.GetHitPosDist(start, dir);
			if (len <= 0.0f) continue;

			const auto insPos = std::upper_bound(hitShields.begin(), hitShields.end(), len, [](float a, const ShieldDist& b) { return a < b.dist; });
			hitShields.insert(insPos, ShieldDist{unitId, weaponNum, len});
		}
	}

	for (const ShieldDist& sd : hitShields) {
		if (sd.dist < beamLength && ShieldIncomingBeam(sd.unitId, sd.weaponNum, emitterOwner, emitter, start, start + dir * sd.dist, damageMultiplier)) {
			beamLength = sd.dist;
			if (hitShield != nullptr) *hitShield = {sd.unitId, sd.weaponNum};
			return true;
		}
	}
	return false;
}

// ---- for hosts ----------------------------------------------------------------

namespace {
Weapon* ShieldOf(Unit& u, int weaponNum, Weapon* byDefault) {
	if (weaponNum < 0 || size_t(weaponNum) >= u.weapons.size()) return byDefault;
	Weapon& w = u.weapons[size_t(weaponNum)];
	return (w.def >= 0 && w.type == WeaponType::Shield) ? &w : nullptr;
}
}  // namespace

// LuaSyncedRead::GetUnitShieldState (weaponNum from 0; -1 = the unit's shield)
bool Sim::GetUnitShieldState(int unitId, int weaponNum, bool& enabled, float& power) const {
	Unit* u = const_cast<Sim*>(this)->Find(unitId);
	if (u == nullptr) return false;
	const Weapon* w = ShieldOf(*u, weaponNum, const_cast<Sim*>(this)->ShieldWeapon(*u));
	if (w == nullptr) return false;
	enabled = w->shieldEnabled;
	power = w->shieldCurPower;
	return true;
}

// LuaSyncedCtrl::SetUnitShieldState
bool Sim::SetUnitShieldState(int unitId, int weaponNum, const bool* enabled, const float* power) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	Weapon* w = ShieldOf(*u, weaponNum, ShieldWeapon(*u));
	if (w == nullptr) return false;
	if (enabled != nullptr) w->shieldEnabled = *enabled;
	if (power != nullptr) w->shieldCurPower = *power;
	return true;
}

// LuaSyncedCtrl::SetUnitShieldRechargeDelay: frames < 0 emulates a hit
bool Sim::SetUnitShieldRechargeDelay(int unitId, int weaponNum, int frames) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	Weapon* w = ShieldOf(*u, weaponNum, ShieldWeapon(*u));
	if (w == nullptr) return false;
	if (frames >= 0) {
		ShieldSetRechargeDelay(*w, frames, true);
	} else {
		ShieldSetRechargeDelay(*w, defs_.combat.weaponDefs[size_t(w->def)].shieldRechargeDelay, false);
	}
	return true;
}

}  // namespace barsim
