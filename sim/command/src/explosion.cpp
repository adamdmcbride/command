// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Explosions: CGameHelper::Explosion, DoExplosionDamage (units and features),
// DamageObjectsInExplosionRadius, CalcImpulseScale, the damage that reaches a
// unit some frames later (waitingDamages, CGameHelper::Update) and
// CQuadField::GetUnitsAndFeaturesColVol. Game/GameHelper.cpp.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

namespace {

// CGameHelper::CalcImpulseScale
float CalcImpulseScale(const DamageArray& damages, const float expDistanceMod) {
	// limit the impulse to prevent later FP overflow
	// (several weapons have _default_ damage values in the order of 1e4,
	// which make the simulation highly unstable because they can impart
	// speeds of several thousand elmos/frame to units and throw them far
	// outside the map)
	// DamageArray::operator* scales damage multipliers,
	// not the impulse factor --> need to scale manually
	// by it for impulse
	const float impulseDmgMult = (damages.GetDefault() + damages.impulseBoost);
	const float rawImpulseScale = damages.impulseFactor * expDistanceMod * impulseDmgMult;

	return std::clamp(rawImpulseScale, -MAX_EXPLOSION_IMPULSE, MAX_EXPLOSION_IMPULSE);
}

}  // namespace

int Sim::EngineWeaponDefId(int weaponDefIndex) const {
	if (weaponDefIndex < 0 || size_t(weaponDefIndex) >= defs_.combat.weaponDefs.size()) return -DAMAGE_EXPLOSION_DEBRIS;
	return defs_.combat.weaponDefs[size_t(weaponDefIndex)].id;
}

// CQuadField::GetUnitsAndFeaturesColVol: everything whose hit volume's
// bounding sphere reaches into the radius, in quad order.
void Sim::GetUnitsAndFeaturesColVol(const Vec3& pos, float radius, std::vector<int>& units, std::vector<int>& features) {
	ScratchList quadList(*this);
	std::vector<int>& quads = quadList.list;
	GetQuads(pos, radius, quads);
	const uint32_t stamp = ++queryStamp_;

	for (const int qi : quads) {
		for (const int id : quadUnits_[size_t(qi)]) {
			Unit& u = units_[size_t(id)];
			// prevent double adding
			if (u.queryStamp == stamp) continue;
			u.queryStamp = stamp;

			const CollisionVolume& colvol = u.cs.colVol;
			const float totRad = radius + colvol.volumeBoundingRadius;
			// colvol->GetWorldSpacePos(u): midPos + the offsets in object space
			const Vec3& o = colvol.axisOffsets;
			const Vec3 volPos = UnitMidPos(u) + ((u.frontdir * o.z) + (u.rightdir * o.x) + (u.updir * o.y));

			if (pos.SqDistance(volPos) >= (totRad * totRad)) continue;

			units.push_back(id);
		}

		for (const int id : quadFeatures_[size_t(qi)]) {
			Feature& f = features_[size_t(featureIndex_[size_t(id)])];
			// prevent double adding
			if (f.queryStamp == stamp) continue;
			f.queryStamp = stamp;

			const CollisionVolume& colvol = f.cs.colVol;
			const float totRad = radius + colvol.volumeBoundingRadius;
			const Vec3& o = colvol.axisOffsets;
			const Vec3 volPos = FeatureMidPos(f) + ((f.cs.frontdir * o.z) + (f.cs.rightdir * o.x) + (f.cs.updir * o.y));

			if (pos.SqDistance(volPos) >= (totRad * totRad)) continue;

			features.push_back(id);
		}
	}
}

void Sim::DoExplosionDamageUnit(int unitId, int ownerId, const Vec3& expPos, float expRadius, float expSpeed, float expEdgeEffect,
                                bool ignoreOwner, const DamageArray& damages, int weaponDefID, int projectileID) {
	Unit* unit = Find(unitId);
	if (unit == nullptr) return;
	if (ignoreOwner && (unitId == ownerId)) return;

	// the piece hit on this frame, if any (GetLastHitPiece), and its volume if
	// the unit is hit by its pieces (GetCollisionVolume(lhp))
	const CollisionVolume* vol = &unit->cs.colVol;
	LocalModel* lm = nullptr;
	const int lhp = (unit->cs.lastHitPieceFrame == frame_) ? unit->cs.lastHitPiece : -1;
	if (lhp >= 0 && vol->defaultToPieceTree) {
		if (CUnitScript* script = scripts_.GetScript(unitId); script != nullptr && size_t(lhp) < script->localModel.pieces.size()) {
			lm = &script->localModel;
			EnsurePieceVolumes(*unit, *lm);
			if (size_t(lhp) < unit->cs.pieceVols.size()) vol = &unit->cs.pieceVols[size_t(lhp)];
			else lm = nullptr;
		}
	}

	// GetWorldSpacePos(unit, lhpPos): from the middle of the unit, also for a piece
	const Vec3 o = vol->axisOffsets + ((lm != nullptr) ? lm->GetAbsolutePos(lhp) : Vec3());
	const Vec3 volPos = UnitMidPos(*unit) + ((unit->frontdir * o.z) + (unit->rightdir * o.x) + (unit->updir * o.y));

	// linear damage falloff with distance
	float expDist = 0.0f;
	if (expRadius != 0.0f) {
		if (lm != nullptr) {
			// GetPointSurfaceDistance: transform into piece-space relative to pos
			Mat44 pieceMat;
			const float* pm = lm->GetModelSpaceMatrix(lhp);
			for (int k = 0; k < 16; ++k) pieceMat.m[k] = pm[k];
			Mat44 vm = UnitTransformMatrix(*unit).Mul(pieceMat);
			vm.Translate(vol->axisOffsets);
			vm.InvertAffineInPlace();
			expDist = vol->GetPointSurfaceDistance(vm, expPos);
		} else {
			expDist = vol->GetPointSurfaceDistance(UnitTransformMatrix(*unit), unit->cs.relMidPos, expPos);
		}
	}
	const float expRim = expDist * expEdgeEffect;

	// return early if (distance > radius)
	if (expDist > expRadius) return;

	// expMod will also be in [0, 1], no negatives
	// avoid float calculations when not needed, these can introduce
	// tiny errors where a unit then survives on 0.0001 health
	const float expDistanceMod = (expEdgeEffect == 1.0f || expDist < 1.0f)
		? 1.0f
		: (expRadius + 0.001f - expDist) / (expRadius + 0.001f - expRim);
	const float modImpulseScale = CalcImpulseScale(damages, expDistanceMod);

	// NOTE: if an explosion occurs right underneath a
	// unit's map footprint, it might cause damage even
	// if the unit's collision volume is greatly offset
	// (because CQuadField coverage is based exclusively
	// on unit->radius, so the DoDamage() iteration will
	// include units that should not be touched)
	const Vec3 impulseDir = (volPos - expPos).Normalized();
	const Vec3 expImpulse = impulseDir * modImpulseScale;

	DamageArray expDamages = damages * expDistanceMod;

	if (expDist < (expSpeed * float(DIRECT_EXPLOSION_DAMAGE_SPEED_SCALE))) {
		// damage directly
		DoDamage(*unit, expDamages, expImpulse, Find(ownerId), weaponDefID, projectileID);
	} else {
		// damage later
		WaitingDamage wd;
		wd.damage = expDamages;
		wd.impulse = expImpulse;
		wd.attackerId = ownerId;
		wd.targetId = unitId;
		wd.weaponId = weaponDefID;
		wd.projectileId = projectileID;
		const size_t slot = size_t(uint32_t(frame_) + uint32_t(ToInt(expDist / expSpeed)) - uint32_t(DIRECT_EXPLOSION_DAMAGE_SPEED_SCALE - 1)) & (waitingDamages_.size() - 1);
		waitingDamages_[slot].push_back(wd);
	}
}

void Sim::DoExplosionDamageFeature(int featureId, int ownerId, const Vec3& expPos, float expRadius, float expEdgeEffect,
                                   const DamageArray& damages, int weaponDefID, int projectileID) {
	Feature* feature = FindFeature(featureId);
	if (feature == nullptr) return;

	const CollisionVolume& vol = feature->cs.colVol;
	const Vec3& o = vol.axisOffsets;
	const Vec3 volPos = FeatureMidPos(*feature) + ((feature->cs.frontdir * o.z) + (feature->cs.rightdir * o.x) + (feature->cs.updir * o.y));

	const float expDist = (expRadius != 0.0f) ? vol.GetPointSurfaceDistance(FeatureTransformMatrix(*feature), feature->cs.relMidPos, expPos) : 0.0f;
	const float expRim = expDist * expEdgeEffect;

	if (expDist > expRadius) return;

	const float expDistanceMod = (expEdgeEffect == 1.0f || expDist < 1.0f)
		? 1.0f
		: (expRadius + 0.001f - expDist) / (expRadius + 0.001f - expRim);
	const float modImpulseScale = CalcImpulseScale(damages, expDistanceMod);

	const Vec3 impulseDir = (volPos - expPos).Normalized();
	const Vec3 expImpulse = impulseDir * modImpulseScale;

	FeatureDoDamage(featureId, damages * expDistanceMod, expImpulse, Find(ownerId), weaponDefID, projectileID);
}

void Sim::DamageObjectsInExplosionRadius(const ExplosionParams& params, float expRad, int weaponDefID) {
	const size_t oldNumUnits = explosionUnitCache_.size();
	const size_t oldNumFeatures = explosionFeatureCache_.size();

	GetUnitsAndFeaturesColVol(params.pos, expRad, explosionUnitCache_, explosionFeatureCache_);

	const size_t newNumUnits = explosionUnitCache_.size();
	const size_t newNumFeatures = explosionFeatureCache_.size();

	// damage all units within the explosion radius
	// NOTE:
	//   this can recursively trigger ::Explosion() again
	//   which would overwrite our object cache if we did
	//   not keep track of end-markers --> certain objects
	//   would not be damaged AT ALL (!)
	for (size_t n = oldNumUnits; n < newNumUnits; n++) {
		DoExplosionDamageUnit(explosionUnitCache_[n], params.ownerId, params.pos, expRad, params.explosionSpeed, params.edgeEffectiveness,
		                      params.ignoreOwner, params.damages, weaponDefID, params.projectileId);
	}
	explosionUnitCache_.resize(oldNumUnits);

	// damage all features within the explosion radius
	for (size_t n = oldNumFeatures; n < newNumFeatures; n++) {
		DoExplosionDamageFeature(explosionFeatureCache_[n], params.ownerId, params.pos, expRad, params.edgeEffectiveness,
		                         params.damages, weaponDefID, params.projectileId);
	}
	explosionFeatureCache_.resize(oldNumFeatures);
}

void Sim::Explosion(ExplosionParams& params) {
	const DamageArray& damages = params.damages;

	// if weaponDef is NULL, this is a piece-explosion
	// (implicit damage-type -DAMAGE_EXPLOSION_DEBRIS)
	const int weaponDefID = EngineWeaponDefId(params.weaponDef);

	const float craterAOE = std::max(1.0f, params.craterAreaOfEffect);
	const float damageAOE = std::max(1.0f, params.damageAreaOfEffect);

	const float realHeight = map_.HeightReal(params.pos.x, params.pos.z);
	const float altitude = (params.pos).y - realHeight;

	// NOTE: event triggers before damage is applied to objects
	PushCombatEvent(CombatEvent::Explosion, params.ownerId, params.hitUnitId, params.hitFeatureId, weaponDefID, damageAOE,
	                damages.GetDefault(), params.pos);
	if (combatCallins_.explosion) combatCallins_.explosion(weaponDefID, params);

	if (params.impactOnly) {
		if (params.hitUnitId >= 0) {
			DoExplosionDamageUnit(params.hitUnitId, params.ownerId, params.pos, 0.0f, params.explosionSpeed, params.edgeEffectiveness,
			                      params.ignoreOwner, params.damages, weaponDefID, params.projectileId);
		}

		if (params.hitFeatureId >= 0) {
			DoExplosionDamageFeature(params.hitFeatureId, params.ownerId, params.pos, 0.0f, params.edgeEffectiveness, params.damages,
			                         weaponDefID, params.projectileId);
		}
	} else {
		DamageObjectsInExplosionRadius(params, damageAOE, weaponDefID);

		// deform the map if the explosion was above-ground
		// (but had large enough radius to touch the ground)
		if (altitude >= -1.0f) {
			if (params.damageGround && combatRules_.mapDamage && (craterAOE > altitude) && (damages.craterMult > 0.0f)) {
				// limit the depth somewhat
				const float craterDepth = damages.GetDefault() * (1.0f - (altitude / craterAOE));
				const float damageDepth = std::min(craterAOE * 10.0f, craterDepth);
				const float craterStrength = (damageDepth + damages.craterBoost) * damages.craterMult;
				const float craterRadius = craterAOE - altitude;

				MapDamageExplosion(params.pos, craterStrength, craterRadius, params.maxGroundDeformation);
			}
		}
	}
	// (explosion graphics and sound: the client's, from the event)
}

bool Sim::SpawnExplosion(const Vec3& pos, int weaponDefIndex, int ownerId) {
	if (!ready_ || weaponDefIndex < 0 || size_t(weaponDefIndex) >= defs_.combat.weaponDefs.size()) return false;
	const WeaponDef& wd = defs_.combat.weaponDefs[size_t(weaponDefIndex)];
	ExplosionParams params;
	params.pos = pos;
	params.damages = DamageArray::FromWeaponDef(wd, int(defs_.combat.armorTypes.size()));
	params.weaponDef = weaponDefIndex;
	params.ownerId = ownerId;
	params.craterAreaOfEffect = params.damages.craterAreaOfEffect;
	params.damageAreaOfEffect = params.damages.damageAreaOfEffect;
	params.edgeEffectiveness = params.damages.edgeEffectiveness;
	params.explosionSpeed = params.damages.explosionSpeed;
	params.impactOnly = wd.impactOnly;
	Explosion(params);
	return true;
}

// CGameHelper::Update: explosion damage whose shock front arrives this frame
void Sim::HelperUpdate() {
	std::vector<WaitingDamage>& bucket = waitingDamages_[size_t(frame_) & (waitingDamages_.size() - 1)];

	// need to use explicit indexing because CUnit::DoDamage
	// can add *new* WaitingDamage's for this frame while we
	// are still iterating
	for (size_t n = 0; n < bucket.size(); n++) {
		const WaitingDamage wd = bucket[n];

		Unit* attackee = Find(wd.targetId);
		Unit* attacker = Find(wd.attackerId); // null if wd.attacker is -1

		if (attackee == nullptr) continue;

		DoDamage(*attackee, wd.damage, wd.impulse, attacker, wd.weaponId, wd.projectileId);
	}

	bucket.clear();
}

}  // namespace commandsim
