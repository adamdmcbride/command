// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What game Lua can do to a unit's or feature's place in the world besides
// giving orders: Spring.MoveCtrl (CUnit::EnableScriptMoveType,
// CScriptMoveType) and Spring.SetFeaturePosition (CFeature::ForcedMove).
// Only what Command's gadgets use of CScriptMoveType so far: a velocity, with the
// move type's other settings at their defaults (no gravity, no wind, no
// ground tracking, no rotation).
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

// CUnit::EnableScriptMoveType / DisableScriptMoveType
bool Sim::SetUnitMoveCtrl(int unitId, bool enable) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (u->scriptMoveCtrl == enable) return true;
	u->scriptMoveCtrl = enable;
	scriptMoveUnits_ += enable ? 1 : -1;
	if (enable) GroundMoveDisconnect(unitId); else GroundMoveConnect(*u);
	// (the unit's place in GeneralMoveSystem's storage: the script mover's
	// component comes after, the unit's own goes back to the end)
	if (enable) {
		GeneralMoveDisconnect(unitId);
		GeneralMoveConnect(unitId);
		u->scriptVel = Vec3();
	} else if (u->isAir) {
		GeneralMoveDisconnect(unitId);
		GeneralMoveConnect(unitId);
		u->mover.oldPos = u->pos;
		u->mover.goalPos = u->pos;
		AirStopMoving(*u);
	} else if (u->moveDef != nullptr) {
		// ensure unit does not try to move back to the position it was at
		// when MoveCtrl was enabled: moveType->SetGoal(oldPos = pos); StopMoving()
		u->mover.oldPos = u->pos;
		u->mover.goalPos = u->pos;
		GeneralMoveDisconnect(unitId);
		StopMoving(*u);
	}
	return true;
}

// CScriptMoveType::SetVelocity
bool Sim::SetUnitMoveCtrlVelocity(int unitId, const Vec3& velocity) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->scriptMoveCtrl) return false;
	u->scriptVel = velocity;
	u->speed = velocity;
	u->speedLen = velocity.Length();
	return true;
}

// CScriptMoveType::Update with extrapolate on and everything else off
void Sim::UpdateScriptMove(Unit& u) {
	const Vec3 oldPos = u.pos;
	u.pos += u.scriptVel;
	u.speed = u.scriptVel;
	u.speedLen = u.scriptVel.Length();
	if (oldPos.Same(u.pos)) return;
	// owner->Block(): a unit on the blocking map follows its position
	if (u.moveDef != nullptr && u.groundBlocking) UpdateGroundBlockMap(u);
}

// CFeature::ForcedMove
bool Sim::SetFeaturePosition(int featureId, const Vec3& pos) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || !(pos.x == pos.x) || !(pos.y == pos.y) || !(pos.z == pos.z)) return false;
	RemoveFeatureFromQuads(*f);
	BlockFeature(*f, false);                    // UnBlock()
	f->pos = pos;                               // Move(newPos - pos, true)
	FeatureBlock(*f);                           // Block()
	UpdateFeaturePhysicalState(*f, 0.1f);       // UpdateTransformAndPhysState()
	AddFeatureToQuads(*f);
	++featureRevision_;
	return true;
}

}  // namespace commandsim

namespace commandsim {

// CLuaUnitScript::CreateScript, the Sim's side: the unit runs a host's script
// from here on. The hand-written models of Command's Lua unit scripts (the Armada
// commander's arm, the Cortex labs' opening) are for a Sim without Lua and stop
// for this unit.
CUnitScript* Sim::ReplaceUnitScript(int unitId, std::unique_ptr<CUnitScript> script) {
	Unit* u = Find(unitId);
	if (u == nullptr) return nullptr;
	CUnitScript* installed = scripts_.ReplaceScript(unitId, std::move(script));
	if (installed == nullptr) return nullptr;
	u->builder.luaStandIn = false;
	u->builder.lua = BuilderState::LuaArmScript();
	u->factory.luaOpenFrames = 0;
	return installed;
}

}  // namespace commandsim

namespace commandsim {

// ---- spatial queries a Lua host asks ----------------------------------------

void Sim::GetUnitsInRectangle(const Vec3& mins, const Vec3& maxs, std::vector<int>& out) {
	QuadUnitsRect(mins, maxs, out);
}

// CQuadField::GetFeaturesExact(mins, maxs)
void Sim::GetFeaturesInRectangle(const Vec3& mins, const Vec3& maxs, std::vector<int>& out) {
	out.clear();
	const float qs = float(quadSize_);
	// CQuadField::GetQuadsRectangle: WorldPosToQuadField clamps to the grid
	const int minX = std::clamp(ToInt(mins.x / qs), 0, numQuadsX_ - 1);
	const int minZ = std::clamp(ToInt(mins.z / qs), 0, numQuadsZ_ - 1);
	const int maxX = std::clamp(ToInt(maxs.x / qs), 0, numQuadsX_ - 1);
	const int maxZ = std::clamp(ToInt(maxs.z / qs), 0, numQuadsZ_ - 1);
	if (maxZ < minZ || maxX < minX) return;

	const uint32_t stamp = ++queryStamp_;
	for (int z = minZ; z <= maxZ; ++z) {
		for (int x = minX; x <= maxX; ++x) {
			for (const int id : quadFeatures_[size_t(z * numQuadsX_ + x)]) {
				Feature& f = features_[size_t(featureIndex_[size_t(id)])];
				if (f.queryStamp == stamp) continue;
				f.queryStamp = stamp;

				if (f.pos.x < mins.x || f.pos.x > maxs.x) continue;
				if (f.pos.z < mins.z || f.pos.z > maxs.z) continue;

				out.push_back(id);
			}
		}
	}
}

bool Sim::SetFeatureHeading(int featureId, int16_t heading) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	if (f->heading != heading) {
		f->heading = heading;
		++featureRevision_;
	}
	return true;
}

Vec3 Sim::GetUnitMidPos(int unitId) const {
	const Unit* u = GetUnit(unitId);
	return (u != nullptr) ? UnitMidPos(*u) : Vec3();
}

Vec3 Sim::GetUnitAimPos(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr) return Vec3();
	// (CSolidObject::aimPos, a member that moves with the unit: UnitAimPos)
	return UnitAimPos(*u);
}

// CGameHelper::GetClosestEnemyUnitNoLosTest: QueryUnits(Filter::Enemy,
// Query::ClosestUnit_InLos_Cylinder / ClosestUnit_InLos) with
// checkSightDist = false. Recoil walks the ally teams in order and, per quad,
// the units of that ally team; a later unit at exactly the same distance
// replaces an earlier one (<=). Here the quads' unit lists stand in for the
// per-ally-team lists, which differ in order only after removals.
int Sim::GetClosestEnemyUnitNoLosTest(int excludeUnit, const Vec3& pos, float searchRadius, int searchAllyteam, bool sphereDistTest,
                                      bool checkSightDist, bool losTest) {
	// (the sphere query widens its quad search by the largest unit radius;
	// CUnitHandler::MaxUnitRadius is the largest of the units that exist)
	float queryRadius = searchRadius;
	if (sphereDistTest) {
		float maxUnitRadius = 0.0f;
		for (const int id : active_) maxUnitRadius = std::max(maxUnitRadius, units_[size_t(id)].radius);
		queryRadius += maxUnitRadius;
	}
	GetQuads(pos, queryRadius, quadScratch_);
	// (GetQuads fills the scratch list the loop below reads; nothing in the loop queries quads)
	float closeSqDist = searchRadius * searchRadius;
	float closeDist = searchRadius;
	int closeUnit = -1;

	std::vector<int> allyTeams;
	for (const int id : active_) {
		const int at = units_[size_t(id)].allyTeam;
		if (std::find(allyTeams.begin(), allyTeams.end(), at) == allyTeams.end()) allyTeams.push_back(at);
	}
	std::sort(allyTeams.begin(), allyTeams.end());

	const uint32_t stamp = ++queryStamp_;
	for (const int t : allyTeams) {
		if (t == searchAllyteam) continue;          // Filter::Enemy::Team
		for (const int qi : quadScratch_) {
			for (const int id : quadUnits_[size_t(qi)]) {
				Unit& o = units_[size_t(id)];
				if (o.allyTeam != t) continue;
				if (o.queryStamp == stamp) continue;
				o.queryStamp = stamp;
				if (o.id == excludeUnit || o.cs.neutral) continue;   // Filter::Enemy::Unit
				// Filter::Enemy_InLos (CGameHelper::GetClosestEnemyUnit)
				if (losTest && (UnitLosStatus(o, searchAllyteam) & (LOS_INLOS | LOS_INRADAR)) == 0) continue;

				const Vec3 mid = UnitMidPos(o);
				if (sphereDistTest) {
					const float dist = Sqrt(pos.SqDistance(mid)) - o.radius;
					if (dist <= closeDist && (!checkSightDist || dist <= float(o.los.losRadius))) { closeDist = dist; closeUnit = id; }
				} else {
					const float sqDist = (pos - mid).SqLength2D();
					if (sqDist <= closeSqDist && (!checkSightDist || sqDist <= Square(float(o.los.losRadius)))) { closeSqDist = sqDist; closeUnit = id; }
				}
			}
		}
	}
	return closeUnit;
}

}  // namespace commandsim

namespace commandsim {

// CCommandAI::GiveCommand(c, fromSynced = true): what the engine does with an
// order of its own making before the unit takes it
bool Sim::GiveCommandSynced(Unit& u, const Command& c) {
	if (listener_ != nullptr) {
		const int unitId = u.id;
		if (!listener_->AllowCommand(unitId, c, true, false)) return false;
		listener_->UnitCommand(unitId, c, true, false);
		if (Find(unitId) == nullptr) return false;
	}
	return GiveCommandReal(u, c);
}

bool Sim::SetFeatureDirVectors(int featureId, const Vec3& front, const Vec3& right, const Vec3& up, int16_t heading) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->cs.frontdir = front;
	f->cs.rightdir = right;
	f->cs.updir = up;
	f->heading = heading;
	// UpdateMidAndAimPos
	const Vec3& r = f->cs.relMidPos;
	f->cs.midPos = f->pos + (front * r.z) + (right * r.x) + (up * r.y);
	f->cs.midSyncPos = f->pos;
	++featureRevision_;
	return true;
}

bool Sim::SetFeatureSolidState(int featureId, bool crushable, bool blockHeightChanges) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->crushable = crushable;
	f->cs.blockHeightChanges = blockHeightChanges;
	return true;
}

bool Sim::SetFeatureMoveMasks(int featureId, bool velocityXZ, bool movementXZ) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->cs.velXZ = velocityXZ;
	f->cs.moveXZ = movementXZ;
	return true;
}

bool Sim::UnitWeaponHoldFire(int unitId, int weaponNum) {
	Unit* u = Find(unitId);
	if (u == nullptr || weaponNum < 0 || size_t(weaponNum) >= u->weapons.size()) return false;
	WeaponDropCurrentTarget(u->weapons[size_t(weaponNum)]);
	return true;
}

// The combat questions go to the callins a host set (the stand-ins for Command's
// gadgets) and then to the listener (Command's gadgets themselves, sim/lua).
// Without a listener the host's callins are the sim's, as before.
void Sim::ComposeCombatCallins() {
	combatCallins_ = hostCombatCallins_;
	if (listener_ == nullptr) return;
	Sim* const s = this;
	combatCallins_.unitPreDamaged = [s](int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer,
	                                    float* newDamage, float* impulseMult) {
		const auto& host = s->hostCombatCallins_.unitPreDamaged;
		if (host && host(unitId, attackerId, damage, weaponDefId, projectileId, paralyzer, newDamage, impulseMult)) return true;
		if (s->listener_ == nullptr) return false;
		return s->listener_->UnitPreDamaged(unitId, attackerId, *newDamage, weaponDefId, projectileId, paralyzer, newDamage, impulseMult);
	};
	combatCallins_.unitDamaged = [s](int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer) {
		const auto& host = s->hostCombatCallins_.unitDamaged;
		if (host) host(unitId, attackerId, damage, weaponDefId, projectileId, paralyzer);
		if (s->listener_ != nullptr) s->listener_->UnitDamaged(unitId, attackerId, damage, weaponDefId, projectileId, paralyzer);
	};
	combatCallins_.featurePreDamaged = [s](int featureId, int attackerId, float damage, int weaponDefId, int projectileId,
	                                       float* newDamage, float* impulseMult) {
		const auto& host = s->hostCombatCallins_.featurePreDamaged;
		if (host && host(featureId, attackerId, damage, weaponDefId, projectileId, newDamage, impulseMult)) return true;
		if (s->listener_ == nullptr) return false;
		return s->listener_->FeaturePreDamaged(featureId, attackerId, *newDamage, weaponDefId, projectileId, newDamage, impulseMult);
	};
	combatCallins_.featureDamaged = [s](int featureId, int attackerId, float damage, int weaponDefId, int projectileId) {
		const auto& host = s->hostCombatCallins_.featureDamaged;
		if (host) host(featureId, attackerId, damage, weaponDefId, projectileId);
		if (s->listener_ != nullptr) s->listener_->FeatureDamaged(featureId, attackerId, damage, weaponDefId, projectileId);
	};
	combatCallins_.explosion = [s](int weaponDefId, const ExplosionParams& params) {
		const auto& host = s->hostCombatCallins_.explosion;
		if (host) host(weaponDefId, params);
		if (s->listener_ != nullptr) s->listener_->Explosion(weaponDefId, params);
	};
	combatCallins_.allowFeatureCreation = [s](int featureDefIndex, int team, const Vec3& pos) {
		const auto& host = s->hostCombatCallins_.allowFeatureCreation;
		if (host && !host(featureDefIndex, team, pos)) return false;
		return s->listener_ == nullptr || s->listener_->AllowFeatureCreation(featureDefIndex, team, pos);
	};
	combatCallins_.allowWeaponTargetCheck = [s](int unitId, int weaponNum, int weaponDefId) {
		const auto& host = s->hostCombatCallins_.allowWeaponTargetCheck;
		const int answer = host ? host(unitId, weaponNum, weaponDefId) : -1;
		if (answer != -1 || s->listener_ == nullptr) return answer;
		return s->listener_->AllowWeaponTargetCheck(unitId, weaponNum, weaponDefId);
	};
	combatCallins_.allowWeaponTarget = [s](int unitId, int targetId, int weaponNum, int weaponDefId, float* priority) {
		const auto& host = s->hostCombatCallins_.allowWeaponTarget;
		if (host && !host(unitId, targetId, weaponNum, weaponDefId, priority)) return false;
		return s->listener_ == nullptr || s->listener_->AllowWeaponTarget(unitId, targetId, weaponNum, weaponDefId, priority);
	};
}

}  // namespace commandsim
