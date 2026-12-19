// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What game Lua can do to a unit's or feature's place in the world besides
// giving orders: Spring.MoveCtrl (CUnit::EnableScriptMoveType,
// CScriptMoveType) and Spring.SetFeaturePosition (CFeature::ForcedMove).
// A unit whose script mover has only a velocity (what BAR's gadgets use) runs
// UpdateScriptMove as it always did; once Lua sets any other member
// (Spring.MoveCtrl.SetGravity, SetTrackGround, ...: lane L, ported from Recoil
// 2026.06.08's CScriptMoveType and LuaSyncedMoveCtrl, GPL v2 or later) the
// unit runs the whole of CScriptMoveType::Update (ScriptMoveFrameWithSettings).
#include "barsim/sim.h"
#include "barsim/state_hash.h"

#include <algorithm>
#include <cmath>

namespace barsim {

// CUnit::EnableScriptMoveType / DisableScriptMoveType
bool Sim::SetUnitMoveCtrl(int unitId, bool enable) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (u->scriptMoveCtrl == enable) return true;
	u->scriptMoveCtrl = enable;
	// (a new CScriptMoveType each time: its settings start afresh)
	scriptMoveSettings_.erase(unitId);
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
	// Move(newPos - pos, true): adds the difference, which can differ from newPos
	// in the last bit
	const Vec3 dv = pos - f->pos;
	SYNC_ONLY(SyncFeatureMove(*f, dv);)
	f->pos += dv;
	FeatureBlock(*f);                           // Block()
	SYNC_ONLY({ FeatureCombatState cs = f->cs; FeatureUpdateDirVectors(*f); f->cs = cs; })   // UpdateTransformAndPhysState()
	UpdateFeaturePhysicalState(*f, 0.1f);       // UpdateTransformAndPhysState()
	AddFeatureToQuads(*f);
	++featureRevision_;
	return true;
}

}  // namespace barsim

namespace barsim {

// CLuaUnitScript::CreateScript, the Sim's side: the unit runs a host's script
// from here on. The hand-written models of BAR's Lua unit scripts (the Armada
// commander's arm, the Cortex labs' opening) are for a Sim without Lua and stop
// for this unit.
CUnitScript* Sim::ReplaceUnitScript(int unitId, std::unique_ptr<CUnitScript> script) {
	Unit* u = Find(unitId);
	if (u == nullptr) return nullptr;
	CUnitScript* installed = scripts_.ReplaceScript(unitId, std::move(script));
	if (installed == nullptr) return nullptr;
	u->builder.arm = nullptr;
	u->builder.lua = BuilderState::LuaArmScript();
	u->factory.luaOpenFrames = 0;
	return installed;
}

}  // namespace barsim

namespace barsim {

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
	float closeSqDist = searchRadius * searchRadius;
	float closeDist = searchRadius;
	int closeUnit = -1;

	std::vector<int> allyTeams;
	int last = -1;
	for (const int id : active_) {
		const int at = units_[size_t(id)].allyTeam;
		if (at == last && !allyTeams.empty()) continue;      // (most stand beside one of their own)
		last = at;
		if (std::find(allyTeams.begin(), allyTeams.end(), at) == allyTeams.end()) allyTeams.push_back(at);
	}
	std::sort(allyTeams.begin(), allyTeams.end());

	const uint32_t stamp = ++queryStamp_;
	for (const int t : allyTeams) {
		if (t == searchAllyteam) continue;          // Filter::Enemy::Team
		ForQuadsWith(t & 7, pos, queryRadius, [&](int qi) {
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
		});
	}
	return closeUnit;
}

}  // namespace barsim

namespace barsim {

// CCommandAI::GiveCommand(c, fromSynced = true): what the engine does with an
// order of its own making before the unit takes it
bool Sim::GiveCommandSynced(Unit& u, const Command& c) {
	if (u.id != slowUnit_) SettleTargeting(false);
	if (listener_ != nullptr) {
		const int unitId = u.id;
		if (!listener_->AllowCommand(unitId, c, true, false)) return false;
		listener_->UnitCommand(unitId, c, true, false);
		if (Find(unitId) == nullptr) return false;
	}
	return GiveCommandReal(u, c);
}

bool Sim::SetFeatureDirVectors(int featureId, const Vec3& front, const Vec3& right, const Vec3& up, int16_t heading SYNC_ONLY(, bool spin)) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->cs.frontdir = front;
	f->cs.rightdir = right;
	f->cs.updir = up;
	f->heading = heading;
	// UpdateMidAndAimPos
	const Vec3& r = f->cs.relMidPos;
	f->cs.midPos = f->pos + (front * r.z) + (right * r.x) + (up * r.y);
	// CSolidObject::SetDirVectorsEuler / ForcedSpin
	SYNC_ONLY(if (spin) SYNC_DIRS(f->cs, SYNC_FEATURE(*f)); else SYNC_DIR_MATRIX(f->cs, SYNC_FEATURE(*f));)
	SYNC_SHORT(heading, SYNC_FEATURE(*f));
	SYNC_ONLY(if (!spin) SYNC_SHORT(((uint16_t(heading) + 8192u) >> 14) & 3, SYNC_FEATURE(*f));)
	SYNC_ONLY(f->cs.syncMid = f->cs.syncAim = f->cs.midPos;)
	SYNC_F3(f->cs.midPos, SYNC_FEATURE(*f));
	SYNC_F3(f->cs.midPos, SYNC_FEATURE(*f));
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

// The combat questions go to the callins a host set (the stand-ins for BAR's
// gadgets) and then to the listener (BAR's gadgets themselves, sim/lua).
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

}  // namespace barsim

// ---- lane L: CScriptMoveType's settings (Spring.MoveCtrl.Set*) ------------

namespace barsim {

namespace {

// CMatrix44f, column-major, only the rotation: m[0..2] x axis, m[4..6] y, m[8..10] z
struct RotMat {
	float m[12] = {1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0};
};

// SpringMath ClampRad
float ScriptClampRad(float f) {
	f += 0.0f;
	return f - TWOPI * std::floor(f / TWOPI);
}

// CMatrix44f::RotateX / RotateY / RotateZ (only the rows a direction uses)
void RotateX(RotMat& mat, float angle) {
	float* m = mat.m;
	angle = ScriptClampRad(angle);
	const float sr = Sin(angle), cr = Cos(angle);
	for (int i = 0; i < 4; ++i) {
		const float a = m[4 + i];
		m[4 + i] = cr * a - sr * m[8 + i];
		m[8 + i] = sr * a + cr * m[8 + i];
	}
}
void RotateY(RotMat& mat, float angle) {
	float* m = mat.m;
	angle = ScriptClampRad(angle);
	const float sr = Sin(angle), cr = Cos(angle);
	for (int i = 0; i < 4; ++i) {
		const float a = m[i];
		m[i] = cr * a + sr * m[8 + i];
		m[8 + i] = -sr * a + cr * m[8 + i];
	}
}
void RotateZ(RotMat& mat, float angle) {
	float* m = mat.m;
	angle = ScriptClampRad(angle);
	const float sr = Sin(angle), cr = Cos(angle);
	for (int i = 0; i < 4; ++i) {
		const float a = m[i];
		m[i] = cr * a - sr * m[4 + i];
		m[4 + i] = sr * a + cr * m[4 + i];
	}
}

// float3::operator!= ZeroVector (equal within float3's epsilon)
bool NotZero(const Vec3& v) { return !v.Equals(Vec3()); }

// AMoveType::SetMemberValue reads a Lua number given for a bool member through
// a bool* to the float: its lowest byte
bool FloatAsBool(float v) { return (FloatBits(v) & 0xffu) != 0u; }

}  // namespace

Sim::ScriptMoveSettings* Sim::UnitMoveCtrlSettings(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->scriptMoveCtrl) return nullptr;
	const auto it = scriptMoveSettings_.find(unitId);
	if (it != scriptMoveSettings_.end()) return &it->second;
	ScriptMoveSettings& s = scriptMoveSettings_[unitId];
	// (AMoveType::oldPos: where the unit was after its last update that moved it;
	// a script mover without settings leaves it there)
	s.oldPos = u->pos;
	return &s;
}

const Sim::ScriptMoveSettings* Sim::FindUnitMoveCtrlSettings(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || !u->scriptMoveCtrl) return nullptr;
	const auto it = scriptMoveSettings_.find(unitId);
	return (it != scriptMoveSettings_.end()) ? &it->second : nullptr;
}

// CScriptMoveType::SetPosition: owner->Move(pos, false). (No settings: a unit
// that only has a velocity and a position moves as it always did.)
bool Sim::SetUnitMoveCtrlPosition(int unitId, const Vec3& pos) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->scriptMoveCtrl) return false;
	UnitMove(*u, pos - u->pos);
	return true;
}

// CSolidObject::SetDirVectorsEuler: RotateEulerXYZ on the identity,
// SetDirVectors, SetHeadingFromDirection, SetFacingFromHeading, UpdateMidAndAimPos
void Sim::ScriptMoveSetDirVectorsEuler(Unit& u, const Vec3& angles) {
	RotMat mat;
	if (angles.x != 0.0f) RotateX(mat, angles.x);
	if (angles.y != 0.0f) RotateY(mat, angles.y);
	if (angles.z != 0.0f) RotateZ(mat, angles.z);
	SetUnitDirVectors(u.id, Vec3(mat.m[8], mat.m[9], mat.m[10]), Vec3(-mat.m[0], -mat.m[1], -mat.m[2]),
	                  Vec3(mat.m[4], mat.m[5], mat.m[6]), true);
}

bool Sim::SetUnitMoveCtrlRotation(int unitId, const Vec3& rot) {
	ScriptMoveSettings* s = UnitMoveCtrlSettings(unitId);
	if (s == nullptr) return false;
	s->rot = rot;
	ScriptMoveSetDirVectorsEuler(*Find(unitId), s->rot);
	return true;
}

bool Sim::SetUnitMoveCtrlRelativeVelocity(int unitId, const Vec3& relVel) {
	ScriptMoveSettings* s = UnitMoveCtrlSettings(unitId);
	if (s == nullptr) return false;
	s->relVel = relVel;
	s->useRelVel = NotZero(relVel);
	return true;
}

bool Sim::SetUnitMoveCtrlRotationVelocity(int unitId, const Vec3& rotVel) {
	ScriptMoveSettings* s = UnitMoveCtrlSettings(unitId);
	if (s == nullptr) return false;
	s->rotVel = rotVel;
	s->useRotVel = NotZero(rotVel);
	return true;
}

// CSolidObject::UpdateDirVectors(useGroundNormal, useObjectNormal, dirSmoothing)
// (Sim::UpdateDirVectors with the smoothing given instead of the definition's)
void Sim::ScriptMoveUpdateDirVectors(Unit& u, bool useGroundNormal, bool useObjectNormal, float dirSmoothing) {
	const Vec3 up(0.0f, 1.0f, 0.0f);
	const Vec3 groundUp = map_.SmoothNormal(u.pos.x, u.pos.z);
	const Vec3 objectUp = Mix(up, u.updir, useObjectNormal ? 1.0f : 0.0f);
	const Vec3 targetUp = Mix(objectUp, groundUp, useGroundNormal ? 1.0f : 0.0f);
	const Vec3 uDir = Mix(targetUp, u.updir, dirSmoothing).Normalized();

	const Vec3 fDir = VectorFromHeading(u.heading);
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
	u.frontdir = rotate(fDir);
	u.rightdir = rotate(rDir);
	u.updir = uDir;
	SYNC_DIRS(u, u.id);
}

// CScriptMoveType::SetHeading: owner->SetHeading(heading, trackSlope, false, 0)
bool Sim::SetUnitMoveCtrlHeading(int unitId, int16_t heading) {
	Unit* found = Find(unitId);
	if (found == nullptr || !found->scriptMoveCtrl) return false;
	Unit& u = *found;
	const ScriptMoveSettings* s = FindUnitMoveCtrlSettings(unitId);
	u.heading = heading;
	SYNC_SHORT(u.heading, u.id);
	ScriptMoveUpdateDirVectors(u, s != nullptr && s->trackSlope, false, 0.0f);
	UpdateMidAndAimPos(u);
	return true;
}

// CScriptMoveType::SetNoBlocking: off the blocking map, or (false) on it at once
bool Sim::SetUnitMoveCtrlNoBlocking(int unitId, bool noBlocking) {
	ScriptMoveSettings* s = UnitMoveCtrlSettings(unitId);
	if (s == nullptr) return false;
	Unit& u = *Find(unitId);
	s->noBlocking = noBlocking;
	if (noBlocking) MobileUnBlock(u); else MobileBlock(u);
	return true;
}

// CScriptMoveType::CheckNotify
bool Sim::ScriptMoveCheckNotify(Unit& u, ScriptMoveSettings& s) {
	if (s.scriptNotify == 0) return false;
	if (listener_ != nullptr && listener_->MoveCtrlNotify(u.id, s.scriptNotify)) {
		// (Recoil deletes the script mover here and its Update goes on in freed
		// memory; here the update stops)
		SetUnitMoveCtrl(u.id, false);
		return true;
	}
	s.scriptNotify = 0;
	return false;
}

// CScriptMoveType::CheckLimits
bool Sim::ScriptMoveCheckLimits(Unit& u, ScriptMoveSettings& s) {
	Vec3 pos = u.pos;
	Vec3 vel = u.speed;
	if (pos.x < s.mins.x) { pos.x = s.mins.x; vel.x = 0.0f; }
	if (pos.x > s.maxs.x) { pos.x = s.maxs.x; vel.x = 0.0f; }
	if (pos.y < s.mins.y) { pos.y = s.mins.y; vel.y = 0.0f; }
	if (pos.y > s.maxs.y) { pos.y = s.maxs.y; vel.y = 0.0f; }
	if (pos.z < s.mins.z) { pos.z = s.mins.z; vel.z = 0.0f; }
	if (pos.z > s.maxs.z) { pos.z = s.maxs.z; vel.z = 0.0f; }

	// bail if still within limits
	if (pos.Equals(u.pos)) return false;

	if (s.limitsStop) {
		UnitMove(u, pos - u.pos);
		SetUnitVelocityAndSpeed(u, vel);
	}
	if (s.trackLimits) {
		s.scriptNotify = 2;
		return ScriptMoveCheckNotify(u, s);
	}
	return false;
}

// CScriptMoveType::Update, for a unit whose settings Lua has touched
bool Sim::ScriptMoveFrameWithSettings(Unit& u) {
	const auto it = scriptMoveSettings_.find(u.id);
	if (it == scriptMoveSettings_.end()) return false;
	ScriptMoveSettings& s = it->second;

	if (s.useRotVel) ScriptMoveSetDirVectorsEuler(u, s.rot += s.rotVel);

	if (s.extrapolate) {
		// only gravitational acceleration builds up velocity; strong wind plus
		// low gravity can drift a lot
		const float gravity = -std::max(0.001f, map_.gravity) / float(GAME_SPEED * GAME_SPEED);   // mapInfo->map.gravity
		const Vec3 gravVec = Vec3(0.0f, 1.0f, 0.0f) * (gravity * s.gravityFactor);
		const Vec3 windVec = env_.curWindVec * s.windFactor;
		const Vec3 unitVec = s.useRelVel ? (u.frontdir * s.relVel.z) + (u.updir * s.relVel.y) + (u.rightdir * -s.relVel.x) : Vec3();

		UnitMove(u, gravVec + u.scriptVel);
		UnitMove(u, windVec);
		UnitMove(u, unitVec);

		// quadratic drag does not work well here
		u.scriptVel += gravVec;
		u.scriptVel *= (1.0f - s.drag);
		SetUnitVelocityAndSpeed(u, u.scriptVel);
	}

	if (s.trackGround) {
		const float gndMin = map_.HeightReal(u.pos.x, u.pos.z) + s.groundOffset;
		if (u.pos.y <= gndMin) {
			UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * (gndMin - u.pos.y));
			u.speed.y = 0.0f;
			if (s.groundStop) {
				u.scriptVel = Vec3();
				s.relVel = Vec3();
				s.rotVel = Vec3();
				s.scriptNotify = 1;
			}
		}
	}

	// positional clamps
	if (ScriptMoveCheckLimits(u, s)) {
		// Recoil: CheckLimits' CheckNotify deleted the script mover, and Update
		// goes on in its freed memory to the CheckNotify at its end, whose
		// scriptNotify is still HitLimit: the gadgets hear MoveCtrlNotify a
		// second time on the same frame (the Recoil probe saw two calls). The
		// rest of that Update (slope, blocking) is not reproduced.
		if (listener_ != nullptr) listener_->MoveCtrlNotify(u.id, 2);
		return true;
	}

	if (s.trackSlope) {
		ScriptMoveUpdateDirVectors(u, u.onGround, u.inAir, u.def->upDirSmoothing);
		UpdateMidAndAimPos(u);
	}

	// nothing more when the position has not changed
	if (s.oldPos.Equals(u.pos)) {
		ScriptMoveCheckNotify(u, s);
		return true;
	}
	s.oldPos = u.pos;

	// owner->Block(): as UpdateScriptMove follows the blocking map
	if (!s.noBlocking && u.moveDef != nullptr && u.groundBlocking) UpdateGroundBlockMap(u);

	ScriptMoveCheckNotify(u, s);
	return true;
}

// ---- Spring.MoveCtrl.SetGroundMoveTypeData, SetMoveDef ------------------------

// LuaSyncedMoveCtrl::ParseDerivedMoveType<CGroundMoveType>: a unit moving
// over the ground by its own mover (not under MoveCtrl, not an aircraft or a
// structure)
bool Sim::HasGroundMoveType(int unitId) const {
	const Unit* u = GetUnit(unitId);
	return u != nullptr && u->moveDef != nullptr && !u->isAir && !u->scriptMoveCtrl;
}

// CGroundMoveType::SetMemberValue (AMoveType::SetMemberValue first)
int Sim::SetGroundMoveTypeValue(int unitId, std::string_view key, const float* number, const bool* boolean) {
	if (!HasGroundMoveType(unitId)) return 0;
	GroundMover& m = Find(unitId)->mover;
	const auto boolValue = [&](bool& member) {
		member = (boolean != nullptr) ? *boolean : FloatAsBool(*number);
		return 1;
	};
	// AMoveType's
	if (key == "useWantedSpeed[0]" || key == "useWantedSpeed[1]") return 2;
	if (key == "maxSpeed") {
		if (number == nullptr) return 2;
		m.maxSpeed = std::max(0.001f, *number / float(GAME_SPEED));   // AMoveType::SetMaxSpeed
		return 1;
	}
	if (key == "maxWantedSpeed") {
		if (number == nullptr) return 2;
		m.maxWantedSpeed = *number / float(GAME_SPEED);
		return 1;
	}
	if (key == "maneuverLeash" || key == "waterline") return 2;
	// CGroundMoveType's
	if (key == "maxReverseSpeed") {
		if (number == nullptr) return 2;
		m.maxReverseSpeed = *number / float(GAME_SPEED);
		return 1;
	}
	if (key == "atGoal") return boolValue(m.atGoal);
	if (key == "atEndOfPath") return boolValue(m.atEndOfPath);
	if (key == "pushResistant") return boolValue(m.pushResistant);
	if (key == "minScriptChangeHeading") return 2;
	float* floatMember = nullptr;
	if (key == "turnRate") floatMember = &m.turnRate;
	else if (key == "turnAccel") floatMember = &m.turnAccel;
	else if (key == "accRate") floatMember = &m.accRate;
	else if (key == "decRate") floatMember = &m.decRate;
	else if (key == "myGravity" || key == "maxReverseDist" || key == "minReverseAngle" || key == "sqSkidSpeedMult") return 2;
	if (floatMember == nullptr) return 0;
	// (a boolean for a float member: Recoil reads the bool's bytes as a float)
	if (number == nullptr) return 2;
	*floatMember = *number;
	return 1;
}

int Sim::MoveDefIndexByName(std::string_view name) const {
	for (size_t i = 0; i < defs_.moveDefs.size(); ++i) {
		if (defs_.moveDefs[i].name == name) return int(i);
	}
	return -1;
}

// LuaSyncedMoveCtrl::SetMoveDef
bool Sim::SetUnitMoveDef(int unitId, int moveDefIndex) {
	Unit* u = Find(unitId);
	if (u == nullptr || u->moveDef == nullptr) return false;
	if (moveDefIndex < 0 || moveDefIndex >= int(defs_.moveDefs.size())) return false;
	// the path finder might have cached data by path type: (prev)moveType->StopMoving()
	StopMoving(*u);
	u->moveDef = &defs_.moveDefs[size_t(moveDefIndex)];
	return true;
}

void Sim::HashScriptMove(const Unit& u, StateSink& sink) const {
	if (u.moveDef != nullptr && u.def->moveDef >= 0 && u.moveDef != &defs_.moveDefs[size_t(u.def->moveDef)]) {
		sink.Put(0x4d4f5645u, int(u.moveDef - defs_.moveDefs.data()));
	}
	if (scriptMoveSettings_.empty() || !u.scriptMoveCtrl) return;
	const auto it = scriptMoveSettings_.find(u.id);
	if (it == scriptMoveSettings_.end()) return;
	const ScriptMoveSettings& s = it->second;
	const uint32_t flags = uint32_t(s.extrapolate) | uint32_t(s.useRelVel) << 1 | uint32_t(s.useRotVel) << 2 |
	                       uint32_t(s.trackSlope) << 3 | uint32_t(s.trackGround) << 4 | uint32_t(s.trackLimits) << 5 |
	                       uint32_t(s.noBlocking) << 6 | uint32_t(s.groundStop) << 7 | uint32_t(s.limitsStop) << 8 |
	                       uint32_t(s.scriptNotify) << 9 | uint32_t(s.progressState) << 11;
	sink.Put(0x534d5654u, flags, s.tag);
	sink.Put(s.relVel, s.rot, s.rotVel, s.mins, s.maxs, s.oldPos);
	sink.Put(s.drag, s.groundOffset, s.gravityFactor, s.windFactor);
}

}  // namespace barsim
