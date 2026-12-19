// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What flies: CProjectileHandler (ids drawn from the synced stream, update
// and collision order) and CPieceProjectile, the pieces a dying unit's script
// throws (Sim/Projectiles/ProjectileHandler.cpp, PieceProjectile.cpp).
// Weapon projectiles come with the weapons.
#include "barsim/sim.h"
#include "barsim/cob.h"
#include "barsim/ray_cull.h"

#include <algorithm>
#include <cstring>

namespace barsim {

// CProjectileHandler::AddProjectile: FreeListMap::Add with SyncedRandInt
int Sim::AddProjectile(Projectile p) {
	if (!projectileKeysSeeded_) {
		// projectiles[true].SeedFreeKeys(0, 1 << 14, true)
		projectileFreeKeys_.resize(1 << 14);
		for (int k = 0; k < (1 << 14); ++k) projectileFreeKeys_[size_t(k)] = k;
		projectileKeysSeeded_ = true;
	}

	int key;
	if (projectileFreeKeys_.empty()) {
		key = int(projectiles_.size());
	} else {
		const size_t idx = size_t(rng_.NextInt(uint32_t(projectileFreeKeys_.size())));
		key = projectileFreeKeys_[idx];
		projectileFreeKeys_[idx] = projectileFreeKeys_.back();
		projectileFreeKeys_.pop_back();
	}

	p.id = key;
	p.createMe = false;
	projectiles_.push_back(p);
	PushCombatEvent(CombatEvent::ProjectileCreated, key, p.ownerId, int(p.type), p.weaponDef, 0.0f, 0.0f, p.pos);
	// eventHandler.ProjectileCreated
	if (listener_ != nullptr) listener_->ProjectileCreated(key);
	if (gameHooks_ != nullptr) {
		if (const Projectile* created = FindProjectile(key)) gameHooks_->ProjectileCreated(*this, *created);
	}
	return key;
}

// CPieceProjectile::Collision(unit, feature) and what follows it in the
// three public Collision overloads
void Sim::PieceProjectileCollision(Projectile& p, int unitId, int featureId, bool ground) {
	if (!(unitId >= 0 && unitId == p.ownerId)) {
		if ((p.explFlags & PF_Explode) && (unitId >= 0 || featureId >= 0)) {
			ExplosionParams params;
			params.pos = p.pos;
			params.damages = DamageArray(combatRules_.debrisDamage);
			params.weaponDef = -1;
			params.ownerId = p.ownerId;
			params.hitUnitId = unitId;
			params.hitFeatureId = featureId;
			params.craterAreaOfEffect = combatRules_.debrisDamage * 0.25f;
			params.damageAreaOfEffect = combatRules_.debrisDamage * 0.5f;
			params.edgeEffectiveness = 0.0f;
			params.explosionSpeed = 10.0f;
			params.gfxMod = 1.0f;
			params.impactOnly = true;
			params.ignoreOwner = false;
			params.damageGround = false;
			params.projectileId = p.id;

			const int pid = p.id;
			Explosion(params);
			// (an explosion may add projectiles: the table may have moved)
			for (Projectile& q : projectiles_) {
				if (q.id == pid) { PieceProjectileCollisionTail(q, ground); return; }
			}
			return;
		}
	}
	PieceProjectileCollisionTail(p, ground);
}

void Sim::PieceProjectileCollisionTail(Projectile& p, bool ground) {
	// CPieceProjectile::Collision(CUnit*) / Collision(CFeature*) end in
	// CProjectile::Collision(unit), whose body is the virtual Collision():
	// a piece that met a unit or a feature goes on exactly as one that met
	// the ground does (the draw, and one time in three the "ground bounce",
	// off the ground's normal under the place it hit)
	(void)ground;

	if (rng_.NextFloat() < 0.666f) { // give it a small chance to `ground bounce`
		// CProjectile::Collision()
		p.deleteMe = true;
		p.checkCol = false;
		return;
	}

	// ground bounce
	const int sx = std::clamp(ToSquare(p.pos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
	const int sz = std::clamp(ToSquare(p.pos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
	const Vec3& norm = map_.normal[size_t(sz * map_.mapx + sx)];
	const float ns = p.speed.Dot(norm);

	p.speed = p.speed - (norm * ns * 1.6f);
	p.speedLen = p.speed.Length();
	if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	p.pos = p.pos + (norm * 0.1f);
}

// CPieceProjectile::Update
void Sim::UpdatePieceProjectile(Projectile& p) {
	p.speed.y += p.myGravity;
	p.speed = p.speed * 0.997f;
	p.speedLen = p.speed.Length();
	if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	p.pos = p.pos + p.speed;

	p.spinAngle += p.spinSpeed;
	p.age += 1;
	p.checkCol |= (p.age > 10);
}

// CProjectile::Collision(CUnit*) / Collision(CFeature*): what each kind of
// projectile does when CheckUnitCollisions / CheckFeatureCollisions
// (collision_handler.cpp) found it inside or crossing a hit volume
void Sim::ProjectileCollision(int projectileId, int unitId, int featureId) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		if (p.type == ProjectileType::Piece) {
			PieceProjectileCollision(p, unitId, featureId, false);
		} else {
			WeaponProjectileCollision(p, unitId, featureId);
		}
		return;
	}
}

void Sim::FindPassersBy(size_t first) {
	passersBy_.resize(projectiles_.size());
	workers_.Run(projectiles_.size() - first, 32, 64, [&](int, size_t begin, size_t end) {
		for (size_t i = first + begin; i < first + end; ++i) {
			const Projectile& p = projectiles_[i];
			passersBy_[i] = {p.pos, p.speed, p.speedLen + p.radius, p.id, p.ownerId, p.checkCol && !p.deleteMe && PassesBy(p)};
		}
	});
}

// Nothing on its way: GetUnitsAndFeaturesColVol finds nobody that DetectHitUnit could say
// it hits (ray_cull.h), and no feature.
bool Sim::PassesBy(const Projectile& p) const {
	static thread_local std::vector<int> quads;
	quads.clear();
	const float radius = p.speedLen + p.radius;
	GetQuads(p.pos, radius, quads);
	const float length = p.speed.Length();
	const Vec3 dir = (length > 0.0f) ? p.speed / length : Vec3();
	const float dirSq = dir.SqLength();
	for (const int q : quads) {
		for (const int id : quadUnits_[size_t(q)]) {
			if (id == p.ownerId) continue;
			const Unit& u = units_[size_t(id)];
			const CollisionVolume& v = u.cs.colVol;
			const float reach = radius + v.volumeBoundingRadius;
			const Vec3& o = v.axisOffsets;
			const float distSq = p.pos.SqDistance(UnitMidPos(u) + ((u.frontdir * o.z) + (u.rightdir * o.x) + (u.updir * o.y)));
			if (distSq >= reach * reach) continue;
			const bool line = v.defaultToPieceTree || v.useContHitTest;
			if (!line && distSq > v.volumeBoundingRadiusSq) continue;
			if (!line || u.rayReach < 0.0f || u.rayTree != v.defaultToPieceTree) return false;
			if (!RayMissesReach(u.pos, u.rayReach, u.raySlack, p.pos, dir, dirSq, length)) return false;
		}
		for (const int id : quadFeatures_[size_t(q)]) {
			const Feature& f = features_[size_t(featureIndex_[size_t(id)])];
			const CollisionVolume& v = f.cs.colVol;
			const float reach = radius + v.volumeBoundingRadius;
			const Vec3& o = v.axisOffsets;
			const Vec3 volPos = FeatureMidPos(f) + ((f.cs.frontdir * o.z) + (f.cs.rightdir * o.x) + (f.cs.updir * o.y));
			if (p.pos.SqDistance(volPos) < reach * reach) return false;
		}
	}
	return true;
}

// CProjectileHandler::CheckCollisions: units and features first, then the ground
void Sim::CheckProjectileCollisions() {
	// CheckUnitFeatureCollisions(synced)
	int looks = 0;
	uint64_t epoch = placesEpoch_ - 1;
	for (size_t i = 0; i < projectiles_.size(); ++i) {
		if (!projectiles_[i].checkCol) continue;
		if (projectiles_[i].deleteMe) continue;
		// (the workers look ahead: most are near nothing)
		if (epoch != placesEpoch_ && looks < 4 && !SYNC_WRITES_ON && workers_.Shares() && projectiles_.size() - i >= 256) {
			FindPassersBy(i);
			epoch = placesEpoch_;
			++looks;
		}
		const Projectile& p = projectiles_[i];
		const bool passes = epoch == placesEpoch_ && i < passersBy_.size() && passersBy_[i].passes && passersBy_[i].id == p.id && passersBy_[i].ownerId == p.ownerId
		                    && std::memcmp(&passersBy_[i].pos, &p.pos, sizeof(Vec3)) == 0 && std::memcmp(&passersBy_[i].speed, &p.speed, sizeof(Vec3)) == 0
		                    && passersBy_[i].radius == p.speedLen + p.radius;
		CheckProjectileUnitFeatureCollisions(i, passes);
	}

	// CheckGroundCollisions(synced)
	for (size_t i = 0; i < projectiles_.size(); ++i) {
		Projectile& p = projectiles_[i];
		if (!p.checkCol) continue;

		// NOTE:
		//   if <p> is a MissileProjectile and does not have
		//   selfExplode set, tbis will cause it to never be
		//   removed (!)
		if ((p.collisionFlags * unsigned(p.weapon)) & COLLISION_NOGROUND) continue;

		// don't collide with ground yet if last update scheduled a bounce
		if (p.weapon && p.bounced) continue;

		const float gy = map_.HeightReal(p.pos.x, p.pos.z);
		const bool belowGround = (p.pos.y < gy);
		const bool insideWater = (p.pos.y <= 0.0f);

		if (!belowGround && (!insideWater || p.ignoreWater)) continue;

		if (belowGround) {
			// (blockPreciseCol: a CFireBallProjectile is put on the ground where it is)
			if (p.speedLen > 0.0f && p.type != ProjectileType::FireBall) {
				const float groundDistance = std::clamp(LineGroundCol(p.prevPos, p.pos), 0.0f, p.speedLen);
				p.pos = p.prevPos + p.speed * groundDistance / p.speedLen;
			} else {
				p.pos.y = gy;
			}
		}

		// p->Collision()
		if (p.type == ProjectileType::Piece) {
			PieceProjectileCollision(p, -1, -1, true);
		} else {
			WeaponProjectileGroundCollision(p);
		}
	}
}

// CProjectileHandler::Update
void Sim::ProjectileHandlerUpdate() {
	if (projectiles_.empty()) return;

	CheckProjectileCollisions();

	// UpdateProjectilesImpl: the ones marked for deletion go (the last takes
	// the place of the deleted, FreeListMap::Del), then every one is updated
	for (size_t i = 0; i < projectiles_.size(); /*no-op*/) {
		if (projectiles_[i].deleteMe) {
			const int key = projectiles_[i].id;
			const ProjectileType type = projectiles_[i].type;
			PushCombatEvent(CombatEvent::ProjectileDestroyed, key, projectiles_[i].ownerId, 0, 0, 0.0f, 0.0f, projectiles_[i].pos);
			// CProjectileHandler::DestroyProjectile: eventHandler.ProjectileDestroyed
			if (listener_ != nullptr) listener_->ProjectileDestroyed(key);
			if (gameHooks_ != nullptr) gameHooks_->ProjectileDestroyed(*this, key);
			if (i != projectiles_.size() - 1) projectiles_[i] = projectiles_.back();
			projectiles_.pop_back();
			projectileFreeKeys_.push_back(key);
			if (!interceptables_.empty()) ProjectileDependentDied(key);
			if (!flareUnits_.empty() || !repulsorWeapons_.empty()) WeapProjectileDied(key, type);
			continue;
		}
		++i;
	}

	for (size_t i = 0; i < projectiles_.size(); ++i) {
		Projectile& p = projectiles_[i];
		// PreUpdate: preFrameTra = current transform
		p.prevPos = p.pos;
		if (p.type == ProjectileType::Piece) {
			UpdatePieceProjectile(p);
		} else if (p.type == ProjectileType::Flare) {
			UpdateFlareProjectile(p);
		} else {
			// (it may explode and so add projectiles: p is not used after)
			UpdateWeaponProjectile(p);
		}
	}
}

}  // namespace barsim
