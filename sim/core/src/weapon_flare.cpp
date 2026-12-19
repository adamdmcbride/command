// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// SIM-WEAP: flares (UnitDef::canDropFlare and the rest; no BAR unit has them).
// CUnit::IncomingMissile: a missile fired at a unit that can drop flares makes
// it drop one (at most one per flareReload seconds) and is remembered, eight
// at most. CFlareProjectile (Sim/Projectiles/FlareProjectile.cpp): a synced
// projectile that is neither a weapon's nor a piece; from its activation
// frame on it drifts and falls, and on each of its sub-flares it tries to
// draw every remembered missile onto itself (flareEfficiency). A missile that
// a flare took follows the flare (CMissileProjectile::UpdateTargeting) and
// follows nothing once the flare is gone.
//
// And the death dependences SIM-WEAP's features keep: a missile's death frees
// its place on the unit, a flare's frees the missiles it took, a projectile's
// takes it off the repulsors pushing it.
#include "barsim/sim.h"

#include <algorithm>
#include <cstdint>

namespace barsim {

namespace {
const Vec3 UpVector(0.0f, 1.0f, 0.0f);
}  // namespace

// CUnit::IncomingMissile (called by the CMissileProjectile constructor when its
// target is a unit, after the missile was added)
void Sim::UnitIncomingMissile(Unit& u, int missileId) {
	if (!u.ws.flares) return;
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	if (cu == nullptr) return;

	// always drop a flare for dramatic effect; only the
	// first <N> missiles have a chance to go after this
	if (float(u.ws.lastFlareDrop) < (float(frame_) - cu->flareReloadTime * float(GAME_SPEED))) {
		u.ws.lastFlareDrop = frame_;
		const int activateFrame = ToInt(float(frame_) + cu->flareDelay * (1.0f + rng_.NextFloat()) * 15.0f);

		// CFlareProjectile(pos, speed, owner, activateFrame): CProjectile's
		// constructor (synced, neither weapon nor piece) adds it
		Projectile p;
		p.type = ProjectileType::Flare;
		p.weapon = false;
		p.ownerId = u.id;
		p.ownerDefId = u.def->id;
		p.teamId = u.team;
		p.allyTeam = u.allyTeam;
		p.pos = u.pos;
		p.speed = u.speed;
		p.speedLen = p.speed.Length();
		if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
		p.prevPos = p.pos;
		p.flareActivateFrame = activateFrame;
		p.flareDeathFrame = activateFrame + cu->flareTime;
		p.flareNumSubProjs = 0;
		p.flareMaxSubProjs = std::min(cu->flareSalvoSize, 16);
		p.flareLastSubProj = 0;
		p.checkCol = false;
		// SetRadiusAndHeight(45.0f, 0.0f)
		p.radius = 45.0f;
		// flares fall slower (mygravity: mapInfo->map.gravity)
		p.myGravity = (-map_.gravity / float(GAME_SPEED * GAME_SPEED)) * 0.3f;
		AddProjectile(p);
	}

	int* slot = std::find(std::begin(u.ws.incomingMissiles), std::end(u.ws.incomingMissiles), -1);
	if (slot == std::end(u.ws.incomingMissiles)) return;

	// no risk of duplicates; only caller is MissileProjectile ctor
	*slot = missileId;
}

// CFlareProjectile::Update
void Sim::UpdateFlareProjectile(Projectile& p) {
	Unit* owner = Find(p.ownerId);
	const CombatUnitDef* ownerDef = (owner != nullptr) ? defs_.CombatOf(*owner->def) : nullptr;
	if (ownerDef == nullptr) owner = nullptr;
	// SetVelocityAndSpeed
	const auto setVelocityAndSpeed = [](Projectile& q, const Vec3& v) {
		q.speed = v;
		q.speedLen = v.Length();
		if (q.speedLen > 0.0f) q.dir = q.speed / q.speedLen;
	};

	if (frame_ == p.flareActivateFrame) {
		if (owner != nullptr) {
			p.pos = owner->pos;
			Vec3 speed = owner->speed;
			speed = speed + (owner->rightdir * ownerDef->flareDropVector.x);
			speed = speed + (owner->updir    * ownerDef->flareDropVector.y);
			speed = speed + (owner->frontdir * ownerDef->flareDropVector.z);
			setVelocityAndSpeed(p, speed);
		} else {
			p.deleteMe = true;
		}
	}
	if (frame_ >= p.flareActivateFrame) {
		p.pos = p.pos + p.speed;
		setVelocityAndSpeed(p, (p.speed * 0.95f) + (UpVector * p.myGravity));

		//FIXME: just spawn new flares, if new missiles incoming?
		// (lastSubProj is unsigned in Recoil)
		if (owner != nullptr && uint32_t(p.flareLastSubProj) < uint32_t(frame_ - ownerDef->flareSalvoDelay) && p.flareNumSubProjs < p.flareMaxSubProjs) {
			// (the sub-flare's place and speed only draw)
			p.flareNumSubProjs += 1;
			p.flareLastSubProj = frame_;

			// try to trick at least one missile into retargeting us
			// (this means flares can steal missiles from each other)
			const int flareId = p.id;
			const Vec3 flarePos = p.pos;
			for (const int missileId : owner->ws.incomingMissiles) {
				if (missileId < 0) continue;

				if (rng_.NextFloat() >= ownerDef->flareEfficiency) continue;

				// missile->SetTargetObject(this)
				if (Projectile* missile = MutableProjectile(missileId)) {
					missile->targetPos = flarePos;
					missile->targetUnitId = -1;
					missile->decoyFlareId = flareId;
				}
			}
		}
	}

	p.deleteMe = p.deleteMe || (frame_ >= p.flareDeathFrame);
}

// CObject::~CObject of a projectile, for SIM-WEAP's dependences
void Sim::WeapProjectileDied(int projectileId, ProjectileType type) {
	// CUnit::DependentDied: a missile it was told of
	if (type == ProjectileType::Missile) {
		for (const int unitId : flareUnits_) {
			Unit* u = Find(unitId);
			if (u == nullptr) continue;
			for (int& m : u->ws.incomingMissiles) {
				if (m == projectileId) m = -1;
			}
		}
	}
	// CWeaponProjectile::DependentDied: the flare it followed
	if (type == ProjectileType::Flare) {
		for (Projectile& q : projectiles_) {
			if (q.decoyFlareId == projectileId) q.decoyFlareId = -1;
		}
	}
	// CPlasmaRepulser::DependentDied: spring::VectorErase (the last takes its place)
	for (const auto& [unitId, weaponNum] : repulsorWeapons_) {
		Unit* u = Find(unitId);
		if (u == nullptr || size_t(weaponNum) >= u->weapons.size()) continue;
		std::vector<int>& list = u->weapons[size_t(weaponNum)].shieldRepulsed;
		const auto it = std::find(list.begin(), list.end(), projectileId);
		if (it == list.end()) continue;
		*it = list.back();
		list.pop_back();
	}
}

void Sim::WeapUnitDeleted(int unitId) {
	flareUnits_.erase(std::remove(flareUnits_.begin(), flareUnits_.end(), unitId), flareUnits_.end());
	repulsorWeapons_.erase(std::remove_if(repulsorWeapons_.begin(), repulsorWeapons_.end(),
		[unitId](const std::pair<int, int>& e) { return e.first == unitId; }), repulsorWeapons_.end());
}

}  // namespace barsim
