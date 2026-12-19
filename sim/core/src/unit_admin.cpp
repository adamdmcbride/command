// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What synced Lua sets on a unit or asks of it by hand (LuaSyncedCtrl,
// LuaSyncedRead) and nothing else in the sim does: experience and its grade,
// the longest range, build speeds, impulses, weapon tests.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

const ModelDef* Sim::FindScriptModel(const std::string& modelName) {
	ScriptLibrary* library = scripts_.Library();
	return (library != nullptr) ? library->FindModel(modelName) : nullptr;
}

// LuaSyncedCtrl::SetExperienceGrade (globalUnitParams.expGrade)
void Sim::SetExperienceGrade(float grade) { expGrade_ = grade; }

// LuaSyncedCtrl::SetUnitExperience / AddUnitExperience
bool Sim::SetUnitExperience(int unitId, float experience, bool add) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (add) {
		AddExperience(*u, std::max(-u->cs.experience, experience));
	} else {
		AddExperience(*u, std::max(0.0f, experience) - u->cs.experience);
	}
	return true;
}

bool Sim::SetUnitCaptureProgress(int unitId, float progress) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->captureProgress = std::clamp(progress, 0.0f, 1.0f);
	return true;
}

bool Sim::SetFeatureResurrect(int featureId, bool setDef, int unitDefId, int facing, float progress) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	if (setDef) f->cs.udef = defs_.Find(unitDefId);
	if (facing >= 0) f->cs.buildFacing = facing;
	if (progress >= 0.0f) f->cs.resurrectProgress = std::min(progress, 1.0f);
	return true;
}

// the part of CUnit::AddExperience that tells Lua (eventHandler.UnitExperience)
void Sim::NoteExperienceGrade(int unitId, float oldExperience, float newExperience) {
	if (expGrade_ == 0.0f || listener_ == nullptr) return;
	const int oldGrade = ToInt(oldExperience / expGrade_);
	const int newGrade = ToInt(newExperience / expGrade_);
	if (oldGrade != newGrade) listener_->UnitExperience(unitId, oldExperience);
}

// LuaSyncedCtrl::SetUnitMaxRange
bool Sim::SetUnitMaxRange(int unitId, float range) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->ws.maxRange = std::max(0.0f, range);
	return true;
}

// LuaSyncedCtrl::SetUnitBuildSpeed: build, repair, reclaim, resurrect, capture,
// terraform, per second (null: left as it is)
bool Sim::SetUnitBuildSpeed(int unitId, const float* const speeds[6]) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	const auto perFrame = [](float v) { return (1.0f / float(GAME_SPEED)) * std::max(0.0f, v); };

	if (u->def->isFactory) {
		if (speeds[0] != nullptr) u->factory.buildSpeed = perFrame(*speeds[0]);
		return true;
	}
	if (!u->def->isBuilder) return true;

	BuilderState& b = u->builder;
	float* const fields[6] = {&b.buildSpeed, &b.repairSpeed, &b.reclaimSpeed, &b.resurrectSpeed, &b.captureSpeed, &b.terraformSpeed};
	for (int i = 0; i < 6; ++i) {
		if (speeds[i] != nullptr) *fields[i] = perFrame(*speeds[i]);
	}
	return true;
}

bool Sim::TestMoveOrder(int unitDefId, const Vec3& pos, const Vec3& dir, bool testTerrain, bool testObjects, bool centerOnly) const {
	const UnitDef* ud = defs_.Find(unitDefId);
	if (ud == nullptr) return false;
	// (pathType == -1 is refused first, aircraft too: air_con_build's helper is
	// not told to make way by cmd_build_bugger_off)
	if (ud->moveDef < 0) return false;
	// (CheckCollisionQuery(moveDef, pos): nobody in particular)
	Unit query;
	query.id = -1;
	query.def = ud;
	query.moveDef = &defs_.moveDefs[size_t(ud->moveDef)];
	query.pos = pos;
	return TestMoveSquare(query, pos, dir, testTerrain, testObjects, centerOnly);
}

// LuaSyncedCtrl::AddUnitImpulse
bool Sim::AddUnitImpulse(int unitId, const Vec3& impulse) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	UnitApplyImpulse(*u, impulse);
	return true;
}

// LuaSyncedCtrl::AddFeatureDamage
bool Sim::AddFeatureDamage(int featureId, float damage, int paralyzeTime, int attackerId, int weaponDefId, const Vec3& impulse) {
	if (FindFeature(featureId) == nullptr) return false;
	DamageArray damages(damage);
	if (paralyzeTime != 0) damages.paralyzeDamageTime = paralyzeTime;
	FeatureDoDamage(featureId, damages, impulse, Find(attackerId), weaponDefId, -1);
	return true;
}

// CQuadField::GetFeaturesExact(pos, radius, spherical): the features whose own
// radius reaches into the circle or sphere, in quad order
void Sim::GetFeaturesInRadius(const Vec3& pos, float radius, bool spherical, std::vector<int>& out) {
	out.clear();
	GetQuads(pos, radius, quadScratch_);
	const uint32_t stamp = ++queryStamp_;
	for (const int qi : quadScratch_) {
		for (const int id : quadFeatures_[size_t(qi)]) {
			Feature& f = features_[size_t(featureIndex_[size_t(id)])];
			if (f.queryStamp == stamp) continue;
			f.queryStamp = stamp;
			const float totRad = radius + f.radius;
			const float sqDist = spherical ? pos.SqDistance(f.pos) : pos.SqDistance2D(f.pos);
			if (sqDist >= totRad * totRad) continue;
			out.push_back(id);
		}
	}
}

// LuaSyncedRead::GetUnitWeaponTryTarget / TestTarget / TestRange /
// HaveFreeLineOfFire for a unit or a position
bool Sim::TestUnitWeapon(int unitId, int weaponNum, WeaponTest test, int targetUnitId, const Vec3& targetPos, const Vec3* srcPos, bool& answer) {
	Unit* u = Find(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	Weapon& w = u->weapons[size_t(weaponNum)];
	// (a weapon without a definition: combat is off; found by --fuzz-orders, a
	// gadget's AllowCommand read weaponDefs[-1])
	if (w.def < 0 || size_t(w.def) >= defs_.combat.weaponDefs.size()) return false;
	const Unit* enemy = (targetUnitId >= 0) ? Find(targetUnitId) : nullptr;
	const Vec3 tgtPos = (enemy != nullptr && test != WeaponTest::TryTarget) ? WeaponGetUnitLeadTargetPos(*u, w, *enemy) : targetPos;
	const WeaponTarget trg = (enemy != nullptr) ? WeaponTarget::OfUnit(enemy->id, true) : WeaponTarget::OfPos(tgtPos, true);
	switch (test) {
		case WeaponTest::TryTarget: answer = WeaponTryTarget(*u, w, trg); break;
		case WeaponTest::TestTarget: answer = WeaponTestTarget(*u, w, tgtPos, trg); break;
		case WeaponTest::TestRange: answer = WeaponTestRange(*u, w, tgtPos, trg); break;
		case WeaponTest::HaveFreeLineOfFire: answer = WeaponHaveFreeLineOfFire(*u, w, (srcPos != nullptr) ? *srcPos : w.aimFromPos, tgtPos, trg); break;
	}
	return true;
}

bool Sim::SetUnitBuildProgress(int unitId, float progress) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->buildProgress = progress;
	return true;
}

}  // namespace barsim
