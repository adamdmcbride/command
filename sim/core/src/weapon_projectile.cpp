// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Weapon projectiles (Sim/Projectiles/WeaponProjectiles/*): CWeaponProjectile
// (creation, Explode, the Collision overloads), CExplosiveProjectile (a
// Cannon's shell), CBeamLaserProjectile (the row a beam leaves for its TTL;
// the beam itself is traced by the weapon), CLaserProjectile and
// CMissileProjectile (weapon_missile.cpp holds their Update). Ground bounces
// are in weapon_torpedo.cpp, shields in weapon_shield.cpp and interception in
// intercept_handler.cpp.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

const Projectile* Sim::FindProjectile(int projectileId) const {
	for (const Projectile& p : projectiles_) {
		if (p.id == projectileId) return &p;
	}
	return nullptr;
}

// WeaponProjectileFactory::LoadProjectile: CWeaponProjectile's constructor
// and the subclass's. `p` comes in with what ProjectileParams carries (pos,
// speed, targetPos as `end`, ttl, myGravity, targetUnitId) and its type.
// Returns the projectile's id.
int Sim::LoadWeaponProjectile(Unit* owner, const Weapon* w, Projectile p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

	// CProjectile::CProjectile(pos, speed, owner, synced, weapon, piece, hitscan)
	p.weapon = true;
	p.weaponDef = weaponDef.id;
	p.radius = 1.7f;
	p.checkCol = true;
	p.deleteMe = false;
	if (owner != nullptr) {
		p.ownerId = owner->id;
		p.ownerDefId = owner->def->id;
		p.allyTeam = owner->allyTeam;
		p.teamId = owner->team;
	}
	// SetVelocityAndSpeed(speed)
	p.speedLen = p.speed.Length();
	if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	p.prevPos = p.pos;
	// mygravity: mapInfo->map.gravity
	const float mapGravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	const float paramsGravity = p.myGravity;
	p.myGravity = mapGravity;

	// CWeaponProjectile::CWeaponProjectile
	p.startPos = p.pos;
	// (targetPos: params.end, set by the caller)
	p.hitscan = (p.type == ProjectileType::BeamLaser || p.type == ProjectileType::Lightning);
	if (p.hitscan) {
		// ray projectiles must all set this to false because their collision
		// detection is handled by the weapons firing them, ProjectileHandler
		// will skip any tests for these
		p.checkCol = false;

		// NOTE:
		//   {BeamLaser, Lightning}Projectile's do NOT actually move (their
		//   speed is never added to pos) and never alter their speed either
		p.pos = p.startPos;
		p.speed = p.targetPos - p.startPos;
		p.speedLen = p.speed.Length();
		if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;

		p.radius = (p.targetPos - p.startPos).Length();
	}

	p.myRange = weaponDef.range;
	p.collisionFlags = weaponDef.collisionFlags;
	p.ignoreWater = weaponDef.waterWeapon;

	if (w != nullptr) {
		p.weaponNum = w->weaponNum;
		p.myRange = w->range;
		// inherit from weapon instance if possible since Lua can change the flags at runtime
		p.collisionFlags = w->collisionFlags;
		// CWeapon::GetProjectileParams: params.target = currentTarget.intercept
		if (w->currentTarget.type == WeaponTarget::Intercept) p.interceptTargetId = w->currentTarget.interceptId;
	}
	if (p.interceptTargetId >= 0) {
		for (Projectile& po : projectiles_) {
			// po->SetBeingIntercepted
			if (po.id == p.interceptTargetId) po.targeted = po.targeted || weaponDef.interceptSolo;
		}
	}

	// the subclass
	switch (p.type) {
		case ProjectileType::Explosive: {
			// CExplosiveProjectile
			p.myGravity = paramsGravity;
			p.radius = weaponDef.collisionSize;
			p.invTtl = (p.ttl <= 0) ? 1.0f : (1.0f / float(p.ttl));
		} break;
		case ProjectileType::BeamLaser: {
			// CBeamLaserProjectile: only what it draws with
		} break;
		case ProjectileType::Laser: {
			// CLaserProjectile (the rest is set by LaserCannonFireImpl)
			p.radius = weaponDef.collisionSize;
		} break;
		case ProjectileType::Missile: {
			// CMissileProjectile: mygravity = mix(mygravity, params.gravity, params.gravity != 0.0f)
			p.myGravity = Mix(p.myGravity, paramsGravity, float(paramsGravity != 0.0f));
			// (SetRadiusAndHeight(model): the projectile's model is not known; the
			// radius only widens the search for what its path may cross)
		} break;
		case ProjectileType::FireBall: {
			// CFireBallProjectile: SetRadiusAndHeight(weaponDef->collisionSize, 0.0f)
			p.radius = weaponDef.collisionSize;
		} break;
		case ProjectileType::Starburst: StarburstProjectileInit(p); break;
		case ProjectileType::Flame: FlameProjectileInit(p); break;
		case ProjectileType::Emg: {
			// CEmgProjectile: SetRadiusAndHeight(weaponDef->collisionSize, 0.0f)
			p.radius = weaponDef.collisionSize;
			p.intensity = weaponDef.intensity;
		} break;
		default: break;
	}

	// must happen after setting position and velocity
	// projectileHandler.AddProjectile(this)
	const int pid = AddProjectile(p);
	if (weaponDef.targetable) AddInterceptTarget(pid);
	// CLightningProjectile's constructor draws its shape
	if (p.type == ProjectileType::Lightning) LightningDisplacementDraws();
	return pid;
}

// LuaSyncedCtrl::SpawnProjectile (ParseProjectileParams filled `s`)
int Sim::SpawnProjectile(int weaponDefId, const SpawnProjectileParams& s) {
	int index = -1;
	for (size_t i = 0; i < defs_.combat.weaponDefs.size(); ++i) {
		if (defs_.combat.weaponDefs[i].id == weaponDefId) { index = int(i); break; }
	}
	if (index < 0) return -1;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(index)];

	Projectile p;
	// WeaponDef::ParseWeaponType: which projectile class a weapon has
	switch (weaponDef.type) {
		case WeaponType::Cannon: p.type = ProjectileType::Explosive; break;
		case WeaponType::BeamLaser: p.type = ProjectileType::BeamLaser; break;
		case WeaponType::LightningCannon: p.type = ProjectileType::Lightning; break;
		case WeaponType::Flame: p.type = ProjectileType::Flame; break;
		case WeaponType::AircraftBomb: p.type = ProjectileType::Explosive; break;
		case WeaponType::LaserCannon: p.type = ProjectileType::Laser; break;
		case WeaponType::MissileLauncher: p.type = ProjectileType::Missile; break;
		case WeaponType::StarburstLauncher: p.type = ProjectileType::Starburst; break;
		case WeaponType::TorpedoLauncher: p.type = ProjectileType::Torpedo; break;
		case WeaponType::DGun: p.type = ProjectileType::FireBall; break;
		case WeaponType::EmgCannon: p.type = ProjectileType::Emg; break;
		default: return -1;   // (melee weapons, rifles, shields: no projectile)
	}
	p.weaponDefIndex = index;
	p.pos = s.pos;
	p.targetPos = s.end;
	p.speed = s.speed;
	p.spread = s.spread;
	p.aimError = s.error;
	p.ttl = s.ttl;
	p.myGravity = s.gravity;
	p.tracking = s.tracking;
	p.distanceToTravel = s.maxRange;
	p.uptime = s.upTime;

	// the part of the subclass's constructor that does not need the weapon (its
	// FireImpl does the same here)
	switch (p.type) {
		case ProjectileType::Laser: {
			p.speedf = p.speed.Length();
			p.maxLength = weaponDef.duration * (p.speedf * float(GAME_SPEED));
			p.intensity = weaponDef.intensity;
			p.intensityFalloff = p.intensity * weaponDef.falloffRate;
		} break;
		case ProjectileType::Missile: MissileProjectileInit(p); break;
		case ProjectileType::Torpedo: {
			p.maxSpeed = weaponDef.projectileSpeed;
			p.nextBubble = 4;
		} break;
		default: break;
	}

	// (params.owner is never set: the owner is known by id only, and with a
	// weapon number its weapon gives the range and the collision flags)
	const Unit* owner = GetUnit(s.ownerId);
	p.ownerId = s.ownerId;
	p.weaponNum = s.weaponNum;
	p.ownerDefId = (owner != nullptr) ? owner->def->id : 0;
	p.allyTeam = (s.team >= 0) ? AllyTeamOf(s.team) : -1;
	p.teamId = s.team;
	const Weapon* w = (owner != nullptr && s.weaponNum >= 0 && size_t(s.weaponNum) < owner->weapons.size()) ? &owner->weapons[size_t(s.weaponNum)] : nullptr;
	return LoadWeaponProjectile(nullptr, w, p);
}

// CWeaponProjectile::Explode
void Sim::WeaponProjectileExplode(Projectile& p, int hitUnitId, int hitFeatureId, const Vec3& impactPos, Vec3 impactDir) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	const int pid = p.id;

	// damages->GetDynamicDamages(startPos, impactPos)
	Weapon scratch;
	scratch.def = p.weaponDefIndex;
	const DamageArray damageArray = WeaponDynamicDamages(scratch, p.startPos, impactPos);

	ExplosionParams params;
	params.pos = impactPos;
	params.dir = impactDir.Normalized();
	params.damages = damageArray;
	params.weaponDef = p.weaponDefIndex;
	params.ownerId = (GetUnit(p.ownerId) != nullptr) ? p.ownerId : -1;
	params.hitUnitId = hitUnitId;
	params.hitFeatureId = hitFeatureId;
	params.craterAreaOfEffect = weaponDef.craterAreaOfEffect;
	params.damageAreaOfEffect = weaponDef.damageAreaOfEffect;
	params.edgeEffectiveness = weaponDef.edgeEffectiveness;
	params.explosionSpeed = weaponDef.explosionSpeed;
	params.gfxMod = weaponDef.noExplode ? 0.3f : 1.0f;
	params.maxGroundDeformation = 0.0f;
	params.impactOnly = weaponDef.impactOnly;
	params.ignoreOwner = weaponDef.noExplode || weaponDef.noSelfDamage;
	params.damageGround = true;
	params.projectileId = pid;

	Explosion(params);

	// (an explosion may add projectiles: the table may have moved)
	Projectile* self = nullptr;
	for (Projectile& q : projectiles_) {
		if (q.id == pid) { self = &q; break; }
	}
	if (self == nullptr) return;

	// TraveledRange()
	if (weaponDef.noExplode && !((self->pos - self->startPos).SqLength() > (self->myRange * self->myRange))) return;

	// remove ourselves from the simulation (otherwise
	// keep traveling and generating more explosions)
	// CProjectile::Collision()
	self->deleteMe = true;
	self->checkCol = false;
}

// CWeaponProjectile::Collision(): what the ground (or the end of its time)
// does to it
void Sim::WeaponProjectileGroundCollision(Projectile& p) {
	if (p.type == ProjectileType::Flame) { FlameProjectileGroundCollision(p); return; }

	Vec3 impactPos = p.pos;
	Vec3 impactDir = p.speed;

	if (p.hitscan) {
		impactPos = p.targetPos;
		impactDir = p.targetPos - p.startPos;
	}

	const bool laser = (p.type == ProjectileType::Laser);
	const bool fireBall = (p.type == ProjectileType::FireBall);
	const int pid = p.id;
	const Vec3 oldPos = p.pos;
	WeaponProjectileExplode(p, -1, -1, impactPos, impactDir);
	// CLaserProjectile::Collision(): CollisionCommon(oldPos)
	if (laser) LaserProjectileCollisionCommon(pid, oldPos);
	// CFireBallProjectile::Collision(): deleteMe = false (it goes when its
	// last spark has)
	if (fireBall) {
		for (Projectile& q : projectiles_) {
			if (q.id == pid) { q.deleteMe = false; break; }
		}
	}
}

// CWeaponProjectile::Collision(CUnit*) / Collision(CFeature*)
void Sim::WeaponProjectileCollision(Projectile& p, int unitId, int featureId) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	Vec3 impactPos = p.pos;
	Vec3 impactDir = p.speed;
	const bool laser = (p.type == ProjectileType::Laser);
	const int pid = p.id;
	const Vec3 oldPos = p.pos;

	if (featureId >= 0) {
		const Feature* feature = GetFeature(featureId);
		if (p.hitscan) {
			if (feature != nullptr) impactPos = feature->pos;
			impactDir = p.targetPos - p.startPos;
		}

		if (rng_.NextFloat() < weaponDef.fireStarter) FeatureStartFire(featureId);

		WeaponProjectileExplode(p, -1, featureId, impactPos, impactDir);
		if (laser) LaserProjectileCollisionCommon(pid, oldPos);
		return;
	}

	if (p.hitscan) {
		const Unit* unit = GetUnit(unitId);
		if (unit != nullptr) impactPos = unit->pos;
		impactDir = p.targetPos - p.startPos;
	}

	WeaponProjectileExplode(p, unitId, -1, impactPos, impactDir);
	if (laser) LaserProjectileCollisionCommon(pid, oldPos);
}

// Update() of each weapon projectile class
void Sim::UpdateWeaponProjectile(Projectile& p) {
	const int projectileId = p.id;
	const bool interceptor = (p.interceptTargetId >= 0);
	switch (p.type) {
		case ProjectileType::Explosive: {
			// CExplosiveProjectile::Update
			// CProjectile::Update
			if (!p.luaMoveCtrl) {
				// SetVelocityAndSpeed(speed + (UpVector * mygravity))
				p.speed = p.speed + (Vec3(0.0f, 1.0f, 0.0f) * p.myGravity);
				p.speedLen = p.speed.Length();
				if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
				p.pos = p.pos + p.speed;
			}

			const int pid = p.id;
			if (--p.ttl == 0) {
				// Collision(): explodes where it is (it may move the table)
				WeaponProjectileGroundCollision(p);
			}
			// (the trail's explosion generator is not synced)

			Projectile* self = nullptr;
			for (Projectile& q : projectiles_) {
				if (q.id == pid) { self = &q; break; }
			}
			if (self == nullptr) return;

			self->curTime += self->invTtl;
			self->curTime = std::min(self->curTime, 1.0f);

			const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(self->weaponDefIndex)];
			if (weaponDef.noExplode && ((self->pos - self->startPos).SqLength() > (self->myRange * self->myRange))) {
				// CProjectile::Collision()
				self->deleteMe = true;
				self->checkCol = false;
				return;
			}
			WeaponProjectileUpdateGroundBounce(*self);
		} break;
		case ProjectileType::BeamLaser: {
			// CBeamLaserProjectile::Update
			if ((--p.ttl) <= 0) p.deleteMe = true;
		} break;
		case ProjectileType::Laser: UpdateLaserProjectile(p); break;
		case ProjectileType::Missile: UpdateMissileProjectile(p); break;
		case ProjectileType::FireBall: UpdateFireBallProjectile(p); break;
		case ProjectileType::Starburst: UpdateStarburstProjectile(p); break;
		case ProjectileType::Lightning: UpdateLightningProjectile(p); break;
		case ProjectileType::Flame: UpdateFlameProjectile(p); break;
		case ProjectileType::Torpedo: UpdateTorpedoProjectile(p); break;
		case ProjectileType::Emg: UpdateEmgProjectile(p); break;
		default: break;
	}
	// the last thing in every class's Update() (`p` may be gone)
	if (interceptor) WeaponProjectileUpdateInterception(projectileId);
}

}  // namespace barsim
