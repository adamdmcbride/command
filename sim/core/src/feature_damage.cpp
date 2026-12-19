// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Features in combat: CFeature::DoDamage, CreateWreck and the wreck chain
// (CFeatureHandler::CreateWreckage, LoadFeature, CFeature::Initialize for a
// feature that comes from a unit or another feature), a wreck's motion in
// all three axes (CFeature::UpdatePosition / UpdateVelocity /
// UpdateQuadFieldPosition; features.cpp has the vertical-only case every
// other feature takes), hit volumes and direction vectors of features.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

Vec3 Sim::FeatureMidPos(const Feature& f) const {
	// (the carried midPos while nothing moved the feature past it)
	if (f.pos.Same(f.cs.midSyncPos)) return f.cs.midPos;
	const Vec3& r = f.cs.relMidPos;
	return f.pos + (f.cs.frontdir * r.z) + (f.cs.rightdir * r.x) + (f.cs.updir * r.y);
}

Mat44 Sim::FeatureTransformMatrix(const Feature& f) const {
	return Mat44(f.pos, -f.cs.rightdir, f.cs.updir, f.cs.frontdir);
}

Vec3 Sim::GetFeatureMidPos(int featureId) const {
	const Feature* f = GetFeature(featureId);
	return (f != nullptr) ? FeatureMidPos(*f) : Vec3();
}

// CSolidObject::UpdateDirVectors(!def->upright && IsOnGround(), true, 0.0f)
void Sim::FeatureUpdateDirVectors(Feature& f) {
	const bool useGroundNormal = !f.def->upright && f.onGround;
	// GetWantedUpDir(useGroundNormal, useObjectNormal = true, dirSmoothing = 0)
	const Vec3 up(0.0f, 1.0f, 0.0f);
	const Vec3 groundUp = map_.SmoothNormal(f.pos.x, f.pos.z);
	const Vec3 objectUp = Mix(up, f.cs.updir, 1.0f);
	const Vec3 targetUp = Mix(objectUp, groundUp, useGroundNormal ? 1.0f : 0.0f);
	const Vec3 uDir = Mix(targetUp, f.cs.updir, 0.0f).Normalized();

	const Vec3 fDir = VectorFromHeading(f.heading);
	const Vec3 rDir(-fDir.z, 0.0f, fDir.x);

	Vec3 q(uDir.z, 0.0f, -uDir.x);
	float r = 1.0f + uDir.y;
	const float sqn = q.x * q.x + q.y * q.y + q.z * q.z + r * r;
	if (!(sqn < 1e-12f)) {
		const float inv = ISqrt(sqn);
		q = q * inv;
		r *= inv;
	}
	auto rotate = [&](const Vec3& v) {
		return q * (2.0f * q.Dot(v)) + v * (r * r - q.Dot(q)) + q.Cross(v) * (2.0f * r);
	};
	f.cs.frontdir = rotate(fDir);
	f.cs.rightdir = rotate(rDir);
	f.cs.updir = uDir;
	SYNC_DIRS(f.cs, SYNC_FEATURE(f));
}

// The combat side of CFeature::Initialize: midpoint, hit volume, health.
void Sim::InitFeatureCombat(Feature& f) {
	FeatureCombatState& cs = f.cs;
	cs.maxHealth = f.def->health;

	const ScriptLibrary* library = scripts_.Library();
	const ModelDef* model = (library != nullptr && !f.def->model.empty()) ? library->FindModel(f.def->model) : nullptr;
	const CombatFeatureDef* cf = defs_.combat.loaded ? defs_.combat.FindFeature(f.def->name) : nullptr;
	if (model != nullptr) {
		cs.relMidPos = model->mid;
	} else if (cf != nullptr && cf->model.present) {
		cs.relMidPos = cf->model.mid;
	}

	const FeatureLoadParams* params = createFeatureParams_;
	cs.buildFacing = (params != nullptr) ? params->facing : 0;
	if (params != nullptr) {
		cs.udef = params->unitDef;
		cs.smokeTime = params->smokeTime;
		// CFeature::Initialize: xsize / zsize follow the facing
		const int xs = f.def->xsize, zs = f.def->zsize;
		f.xsize = ((cs.buildFacing & 1) == 0) ? xs : zs;
		f.zsize = ((cs.buildFacing & 1) == 1) ? xs : zs;
	}

	// by default, any feature that is a dead unit can move
	// in all dimensions; all others (trees, rocks, ...) can
	// only move vertically and also do not allow velocity to
	// build in XZ
	cs.moveXZ = (cs.udef != nullptr);
	cs.velXZ = (cs.udef != nullptr);      // (drawType >= DRAWTYPE_TREE: engine trees, which BAR has none of)

	// CFeature::Initialize: SetMidAndAimPos, UpdateMidAndAimPos. Both run
	// before the first UpdateDirVectors: `heading` was only assigned, so the
	// axes are still CSolidObject's initial ones (front +Z, right -X, up +Y)
	// whatever the heading and the ground under it, and nothing recomputes
	// the mid position afterwards (Move only carries it along).
	f.cs.midPos = f.pos + (Vec3(0.0f, 0.0f, 1.0f) * cs.relMidPos.z) + (Vec3(-1.0f, 0.0f, 0.0f) * cs.relMidPos.x) + (Vec3(0.0f, 1.0f, 0.0f) * cs.relMidPos.y);
	f.cs.midSyncPos = f.pos;
#ifdef BARSIM_SYNC_WRITES
	{
		const int o = SYNC_FEATURE(f);
		sync_writes::SolidObject(o, __LINE__);
		SYNC_SHORT(f.heading, o);
		SYNC_SHORT(cs.buildFacing, o);
		SYNC_F3(f.pos, o);     // Move(pos, false) from 0
		SYNC_F3(f.pos, o);
		cs.syncMid = cs.syncAim = f.cs.midPos;
		// (SetMidAndAimPos only with a model)
		if (model != nullptr || (cf != nullptr && cf->model.present)) for (int i = 0; i < 2; ++i) { SYNC_F3(cs.relMidPos, o); SYNC_F3(cs.midPos, o); }
		for (int i = 0; i < 2; ++i) SYNC_F3(cs.midPos, o);                                // UpdateMidAndAimPos
	}
#endif
	// UpdateTransformAndPhysState: UpdateDirVectors
	FeatureUpdateDirVectors(f);

	if (cf != nullptr) {
		// The engine does not show Lua a cylinder's axis, and a feature has no
		// raw unit file to read it from. It is the axis whose scale stands
		// apart (the other two are equal after CollisionVolume::
		// FixTypeAndScale); with all three equal, y, as BAR's wrecks are "CylY".
		CollisionVolumeDef vd = cf->collisionVolume;
		if (vd.present && vd.type == CollisionVolumeDef::Cylinder) {
			if (vd.scales.x == vd.scales.z) vd.primaryAxis = 1;
			else if (vd.scales.y == vd.scales.z) vd.primaryAxis = 0;
			else vd.primaryAxis = 2;
		}
		cs.colVol.InitFromDef(vd);
	} else {
		cs.colVol.InitFromDef(CollisionVolumeDef());
	}
	cs.colVol.InitDefault(f.radius, f.height, float(f.xsize * SQUARE_SIZE), float(f.zsize * SQUARE_SIZE));

	if (params != nullptr) {
		// CWorldObject::SetVelocity((po == nullptr) ? params.speed : po->speed)
		const Vec3 v = (params->parentUnit != nullptr) ? params->parentUnit->speed : params->speed;
		cs.speedX = v.x;
		f.speedY = v.y;
		cs.speedZ = v.z;
	}
}

// CFeatureHandler::CreateWreckage
int Sim::CreateWreckage(const FeatureLoadParams& cparams) {
	int fd = cparams.featureDef;
	if (fd < 0 || size_t(fd) >= defs_.featureDefs.size()) return -1;

	// move down the wreck-chain by <numWreckLevels> steps beyond <fd>
	for (int i = 0; i < cparams.wreckLevels; i++) {
		fd = defs_.featureDefs[size_t(fd)].deathFeature;
		if (fd < 0 || size_t(fd) >= defs_.featureDefs.size()) return -1;
	}

	const FeatureDef& def = defs_.featureDefs[size_t(fd)];
	const Vec3 pos = (cparams.parentUnit != nullptr) ? cparams.parentUnit->pos : cparams.pos;

	if (combatCallins_.allowFeatureCreation && !combatCallins_.allowFeatureCreation(fd, cparams.team, pos)) return -1;

	// 2aecf5120 (2026.11.06): a wreck without a model spawns too
	if (def.model.empty() && !EngineAtLeast(kEngine2026_11_06)) return -1;

	const CombatFeatureDef* cf = defs_.combat.loaded ? defs_.combat.FindFeature(def.name) : nullptr;
	const int resurrectable = (cf != nullptr) ? cf->resurrectable : -1;

	FeatureLoadParams params = cparams;
	params.unitDef = ((resurrectable == 0) || (cparams.wreckLevels > 0 && resurrectable < 0)) ? nullptr : cparams.unitDef;
	params.featureDef = fd;
	// for the CreateWreckage call, params.smokeTime acts as a multiplier
	// (of the feature definition's smokeTime: 300 for every BAR corpse, the
	// engine's default)
	params.smokeTime = 300 * cparams.smokeTime;

	return LoadFeature(params);
}

// CFeatureHandler::LoadFeature / CFeature::Initialize for a feature the sim
// makes itself: where its parent is, with its parent's speed.
int Sim::LoadFeature(const FeatureLoadParams& params) {
	const Vec3 pos = (params.parentUnit != nullptr) ? params.parentUnit->pos : params.pos;
	// (its id: the next of the engine's shuffled feature pool, if the host set it up)
	createFeatureParams_ = &params;
	std::string error;
	const int id = CreateFeatureAt(params.featureDef, pos, params.heading, &error, -1, params.team);
	createFeatureParams_ = nullptr;
	return id;
}

// CFeature::StartFire
void Sim::FeatureStartFire(int featureId) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || f->cs.fireTime != 0) return;
	const CombatFeatureDef* cf = defs_.combat.loaded ? defs_.combat.FindFeature(f->def->name) : nullptr;
	if (cf == nullptr || !cf->burnable) return;

	// burn for a few seconds
	f->cs.fireTime = 200 + int(rng_.NextInt(uint32_t(GAME_SPEED)));
	SetFeatureUpdateable(*f);
}

// CFeatureHandler::DeleteFeature: gone in the next feature update
void Sim::DeleteFeature(Feature& f) {
	SettleTargeting();
	SetFeatureUpdateable(f);
	f.deleteMe = true;
}

// CFeature::SetVelocity
void Sim::FeatureSetVelocity(Feature& f, const Vec3& v) {
	f.cs.speedX = f.cs.velXZ ? v.x : 0.0f;
	f.speedY = v.y;
	f.cs.speedZ = f.cs.velXZ ? v.z : 0.0f;
	const Vec3 speed(f.cs.speedX, f.speedY, f.cs.speedZ);
	if (speed.Length() == 0.0f) return;
	SetFeatureUpdateable(f);
}

bool Sim::SetFeatureVelocity(int featureId, const Vec3& velocity) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	FeatureSetVelocity(*f, velocity);
	return true;
}

// CFeature::DoDamage
void Sim::FeatureDoDamage(int featureId, const DamageArray& damages, const Vec3& impulse, Unit* attacker, int weaponDefID, int projectileID) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return;
	// do nothing if already marked for deletion this frame, i.e. isDead
	if (f->deleteMe) return;
	// paralyzers do not damage features
	if (damages.paralyzeDamageTime) return;

	const int attackerId = (attacker != nullptr) ? attacker->id : -1;

	// features have no armor-type, so use default damage
	float baseDamage = damages.GetDefault();
	// (drawType >= DRAWTYPE_TREE: engine trees, of which BAR has none)
	float impulseMult = float(f->cs.udef != nullptr && f->cs.udef->moveDef >= 0);

	if (combatCallins_.featurePreDamaged &&
	    combatCallins_.featurePreDamaged(featureId, attackerId, baseDamage, weaponDefID, projectileID, &baseDamage, &impulseMult))
		return;
	f = FindFeature(featureId);
	if (f == nullptr) return;

	// NOTE:
	//   for trees, impulse is used to drive their falling animation
	//   this also calls our SetVelocity, which puts us in the update
	//   queue
	// CSolidObject::ApplyImpulse: SetVelocityAndSpeed(speed + impulse)
	{
		const Vec3 speed(f->cs.speedX, f->speedY, f->cs.speedZ);
		FeatureSetVelocity(*f, speed + ((impulse * impulseMult) / f->mass));
	}

	// clamp in case Lua-modified damage is negative
	f->health -= baseDamage;
	f->health = std::min(f->health, f->def->health);

	PushCombatEvent(CombatEvent::FeatureDamaged, featureId, attackerId, 0, weaponDefID, baseDamage, f->health, f->pos);
	if (combatCallins_.featureDamaged) {
		combatCallins_.featureDamaged(featureId, attackerId, baseDamage, weaponDefID, projectileID);
		f = FindFeature(featureId);
		if (f == nullptr) return;
	}

	// (a tree BAR's tree feller has taken over is not the engine's to destroy:
	// features.cpp marks it by its removal frame and zeroes its health)
	if (f->health <= 0.0f && f->def->destructable && !f->Dying()) {
		const Vec3 pos = f->pos;
		const int wreckId = FeatureCreateWreck(*f, 0, 0);
		// (the feature table may have moved)
		f = FindFeature(featureId);
		if (wreckId >= 0) PushCombatEvent(CombatEvent::FeatureCreated, wreckId, featureId + RECOIL_MAX_UNITS, 0, 0, 0.0f, 0.0f, pos);
		if (f == nullptr) return;
		DeleteFeature(*f);
		f->cs.blockHeightChanges = false;
	}
}

// CFeature::CreateWreck
int Sim::FeatureCreateWreck(Feature& f, int wreckLevel, int smokeTime) {
	if (f.def->deathFeature < 0) return -1;
	const int featureId = f.id;
	const SResourcePack resources = f.resources;
	const SResourcePack defResources = f.DefResources();

	FeatureLoadParams params;
	params.featureDef = f.def->deathFeature;
	params.pos = f.pos;
	params.speed = Vec3(f.cs.speedX, f.speedY, f.cs.speedZ);
	params.team = f.team;
	params.allyTeam = -1;
	params.heading = f.heading;
	params.facing = f.cs.buildFacing;
	params.wreckLevels = wreckLevel;
	params.smokeTime = smokeTime;
	(void)featureId;

	const int deathFeatureId = CreateWreckage(params);

	if (Feature* deathFeature = FindFeature(deathFeatureId)) {
		// if a partially reclaimed corpse got blasted,
		// ensure its wreck is not worth the full amount
		// (which might be more than the amount remaining)
		// (SResourcePack::operator/: a component the definition has none of counts as 1)
		deathFeature->resources.metal *= (defResources.metal == 0.0f) ? 1.0f : (resources.metal / defResources.metal);
		deathFeature->resources.energy *= (defResources.energy == 0.0f) ? 1.0f : (resources.energy / defResources.energy);
	}
	return deathFeatureId;
}

bool Sim::SetFeatureResources(int featureId, float metal, float energy) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || !(metal == metal) || !(energy == energy)) return false;
	f->resources = SResourcePack(metal, energy);
	return true;
}

bool Sim::SetFeatureDefResources(int featureId, float metal, float energy, float reclaimTime) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || !(metal >= 0.0f) || !(energy >= 0.0f) || !(reclaimTime > 0.0f)) return false;
	f->ownMetal = (metal != f->def->metal) ? metal : -1.0f;
	f->ownEnergy = (energy != f->def->energy) ? energy : -1.0f;
	f->ownReclaimTime = (reclaimTime != f->def->reclaimTime) ? reclaimTime : -1.0f;
	return true;
}

// LuaSyncedCtrl::SetFeatureHealth: never over the maximum, and nothing dies of it
bool Sim::SetFeatureHealth(int featureId, float health) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || !(health == health)) return false;
	f->health = std::min(f->def->health, health);
	return true;
}

bool Sim::AddFeatureDamage(int featureId, float damage, int attackerId, int weaponDefId, const Vec3& impulse) {
	if (FindFeature(featureId) == nullptr || !(damage == damage)) return false;
	FeatureDoDamage(featureId, DamageArray(damage), impulse, Find(attackerId), weaponDefId, -1);
	return true;
}

// CFeature::UpdatePosition with all three axes (a wreck that still has the
// dead unit's speed, or one an explosion pushed). Returns whether the feature
// stays in the update queue.
bool Sim::UpdateFeaturePositionFull(Feature& f) {
	const Vec3 oldPos = f.pos;
	Vec3 speed(f.cs.speedX, f.speedY, f.cs.speedZ);
	const Vec3 movMask(f.cs.moveXZ ? 1.0f : 0.0f, 1.0f, f.cs.moveXZ ? 1.0f : 0.0f);
	const Vec3 velMask(f.cs.velXZ ? 1.0f : 0.0f, 1.0f, f.cs.velXZ ? 1.0f : 0.0f);
	auto mask = [](const Vec3& v, const Vec3& m) { return Vec3(v.x * m.x, v.y * m.y, v.z * m.z); };

	// GetDragAccelerationVec(atmosphere density, water density, 1.0, 0.1)
	Vec3 dragAccel;
	{
		const float speedW = speed.Length();
		if (speedW * float(GAME_SPEED) < 0.5f) {
			// prevent eternal crawling, also exit early for static objects
			dragAccel = Vec3(-speed.x, -speed.y, -speed.z);
		} else {
			constexpr float MATERIAL_DENSITY = 8000.0f;
			const float assumedRadius = Cbrt((3.0f * f.mass) / (4.0f * PI * MATERIAL_DENSITY));
			const float assumedSectionArea = PI * assumedRadius * assumedRadius;
			auto sign = [](float v) { return float((v > 0.0f) * 2 - 1); };          // Recoil's Sign(): -1 for zero
			const Vec3 speedSignVec(sign(speed.x), sign(speed.y), sign(speed.z));
			const float airScale = float(f.inAir || f.onGround) * 1.0f * (0.5f * rules_.atmosphereDensity * 1.0f * assumedSectionArea);
			const float waterScale = float(f.inWater) * 1.0f * (0.5f * rules_.waterDensity * 1.0f * assumedSectionArea);
			const float groundScale = float(f.onGround) * 1.0f * (0.1f * f.mass);

			dragAccel.x += (speed.x * speed.x * airScale * -speedSignVec.x);
			dragAccel.y += (speed.y * speed.y * airScale * -speedSignVec.y);
			dragAccel.z += (speed.z * speed.z * airScale * -speedSignVec.z);

			dragAccel.x += (speed.x * speed.x * waterScale * -speedSignVec.x);
			dragAccel.y += (speed.y * speed.y * waterScale * -speedSignVec.y);
			dragAccel.z += (speed.z * speed.z * waterScale * -speedSignVec.z);

			dragAccel.x += (Fabs(speed.x) * groundScale * -speedSignVec.x);
			dragAccel.y += (Fabs(speed.y) * groundScale * -speedSignVec.y);
			dragAccel.z += (Fabs(speed.z) * groundScale * -speedSignVec.z);

			// convert from force
			dragAccel = dragAccel / f.mass;

			// limit the acceleration
			dragAccel.x = std::clamp(dragAccel.x, -Fabs(speed.x), Fabs(speed.x));
			dragAccel.y = std::clamp(dragAccel.y, -Fabs(speed.y), Fabs(speed.y));
			dragAccel.z = std::clamp(dragAccel.z, -Fabs(speed.z), Fabs(speed.z));
		}
	}
	const Vec3 gravAccel(0.0f, -map_.gravity / float(GAME_SPEED * GAME_SPEED), 0.0f);

	// CFeature::UpdateVelocity
	// drag is only valid for current speed, needs to be applied first
	speed = mask(speed + dragAccel, velMask);

	if (!f.inWater) {
		// quadratic downward acceleration if not in water
		speed = mask(speed + gravAccel, velMask);
	} else {
		// constant downward speed otherwise, unless floating
		speed = mask(Vec3(speed.x, 0.0f, speed.z) + gravAccel * float(1 - int(f.def->floating)), velMask);
	}

	const float oldGroundHeight = map_.HeightReal(f.pos.x, f.pos.z);
	const float newGroundHeight = map_.HeightReal(f.pos.x + speed.x, f.pos.z + speed.z);

	// adjust vertical speed so we do not sink into the ground
	if ((f.pos.y + speed.y) <= newGroundHeight) {
		speed.y  = std::min(newGroundHeight - f.pos.y, Fabs(newGroundHeight - oldGroundHeight));
		speed.y *= velMask.y;
	}

	// horizontal movement (UpdateQuadFieldPosition)
	if ((speed.x * movMask.x) != 0.0f || (speed.z * movMask.z) != 0.0f) {
		RemoveFeatureFromQuads(f);
		BlockFeature(f, false);
		// Move(moveVec, true): midPos goes along
		const Vec3 before = FeatureMidPos(f);
		const Vec3 moveVec(speed.x * movMask.x, 0.0f, speed.z * movMask.z);
		SYNC_ONLY(SyncFeatureMove(f, moveVec);)
		f.pos += moveVec;
		f.cs.midPos = before + moveVec;
		f.cs.midSyncPos = f.pos;
		FeatureBlock(f);
		AddFeatureToQuads(f);
	}

	// vertical movement: Move((speed * UpVector) * movementMask, true)
	{
		const Vec3 before = FeatureMidPos(f);
		SYNC_ONLY(SyncFeatureMove(f, Vec3(speed.x * 0.0f, speed.y, speed.z * 0.0f));)
		f.pos.y += speed.y;
		// adjusting vertical speed won't help if the ground moved and buried us
		const float lift = (std::max(map_.HeightReal(f.pos.x, f.pos.z), f.pos.y) - f.pos.y);
		SYNC_ONLY(SyncFeatureMove(f, Vec3(0.0f, 1.0f, 0.0f) * lift);)
		f.pos.y += lift;
		f.cs.midPos = before;
		f.cs.midPos.y += speed.y;
		f.cs.midPos.y += lift;
		f.cs.midSyncPos = f.pos;
	}

	// clamp final position
	if (!(f.pos.x >= 0.0f && f.pos.x <= map_.MaxX() + 1.0f && f.pos.z >= 0.0f && f.pos.z <= map_.MaxZ() + 1.0f)) {
		f.pos.x = Clamp(f.pos.x, 0.0f, map_.MaxX() + 1.0f);
		f.pos.z = Clamp(f.pos.z, 0.0f, map_.MaxZ() + 1.0f);
		// ensure that no more horizontal movement is done
		speed = Vec3(0.0f, speed.y, 0.0f);
	}

	f.cs.speedX = speed.x; f.speedY = speed.y; f.cs.speedZ = speed.z;

	// UpdateTransformAndPhysState
	FeatureUpdateDirVectors(f);
	UpdateFeaturePhysicalState(f, 0.1f);
	FeatureBlock(f);   // does the check if wanted itself

	// use an exact comparison for the y-component (gravity is small)
	const bool samePos = EpsEqual(f.pos.x, oldPos.x, 1e-4f) && (f.pos.y == oldPos.y) && EpsEqual(f.pos.z, oldPos.z, 1e-4f);
	if (!samePos || frame_ == f.creationFrame) {
		++featureRevision_;
		return true;
	}

	// position updates should not stop before speed drops to zero, but
	// the epsilon-comparison can cause this to happen on level terrain
	// nullify the vector to prevent visual extrapolation jitter
	f.cs.speedX = 0.0f; f.speedY = 0.0f; f.cs.speedZ = 0.0f;
	return false;
}

}  // namespace barsim
