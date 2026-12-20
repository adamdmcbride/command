// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
// Ported from Recoil 2026.06.08, which is GPL v2 or later.
//
// Lane L (SIM-LUA): the core side of what the synced Lua API of sim/lua asks
// for (units, features, projectiles, ally teams). Nothing here runs unless Lua
// calls it, and nothing it keeps is hashed until Lua has set it.
#include "barsim/sim.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "barsim/unit_script.h"

namespace barsim {

namespace {

// (transport.cpp's: a unit Recoil makes a CBuilding, whose ForcedMove keeps it on the build grid)
bool IsBuildingUnit(const Unit& u) { return u.def->isBuilding && !u.IsMobile() && (u.def->isFactory || !u.def->isBuilder); }

constexpr int PSTATE_BIT_ONGROUND = 1 << 0;
constexpr int PSTATE_BIT_INWATER = 1 << 1;
constexpr int PSTATE_BIT_UNDERWATER = 1 << 2;
constexpr int PSTATE_BIT_UNDERGROUND = 1 << 3;
constexpr int PSTATE_BIT_INAIR = 1 << 4;
constexpr int PSTATE_BIT_MOVING = 1 << 6;
constexpr int PSTATE_BIT_FLYING = 1 << 7;
constexpr int PSTATE_BIT_FALLING = 1 << 8;
constexpr int PSTATE_BIT_SKIDDING = 1 << 9;
constexpr int PSTATE_BIT_CRASHING = 1 << 10;
constexpr int PSTATE_BIT_BLOCKING = 1 << 11;

}  // namespace

// ---- ally teams ----------------------------------------------------------------

// CTeamHandler::SetAlly. The matrix is made on the first call (every ally team
// allied with itself only, as AllyTeam::allies starts) and grows with the ally
// teams named.
void Sim::SetAllyTeamAlly(int firstAllyTeam, int secondAllyTeam, bool ally) {
	if (firstAllyTeam < 0 || secondAllyTeam < 0) return;
	const int need = std::max(firstAllyTeam, secondAllyTeam) + 1;
	if (need > allyAlliesN_ || allyAllies_.empty()) {
		const int n = std::max(need, allyAlliesN_);
		std::vector<uint8_t> grown(size_t(n) * size_t(n), 0);
		for (int a = 0; a < n; ++a) {
			for (int b = 0; b < n; ++b) {
				grown[size_t(a * n + b)] = (a < allyAlliesN_ && b < allyAlliesN_ && !allyAllies_.empty())
					? allyAllies_[size_t(a * allyAlliesN_ + b)] : uint8_t(a == b);
			}
		}
		allyAllies_.swap(grown);
		allyAlliesN_ = n;
	}
	allyAllies_[size_t(firstAllyTeam * allyAlliesN_ + secondAllyTeam)] = ally ? 1 : 0;
}

// ---- units -----------------------------------------------------------------------

// LuaSyncedCtrl::SetUnitPosition: CUnit::ForcedMove (UnBlock, Move, Block,
// quadField.MovedUnit), or CBuilding::ForcedMove for a structure
bool Sim::SetUnitPosition(int unitId, const Vec3& pos) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (IsBuildingUnit(*u)) {
		BuildingForcedMove(*u, pos);
		return true;
	}
	TransportUnBlock(*u);
	UnitMove(*u, pos - u->pos);
	TransportBlock(*u);
	MovedUnit(*u);
	return true;
}

// CSolidObject::SetHeadingAndUpDir (LuaSyncedCtrl's SetSolidObjectHeadingAndUpDir):
// heading, UpdateDirVectors(updir), SetFacingFromHeading, UpdateMidAndAimPos
bool Sim::SetUnitHeadingAndUpDir(int unitId, int16_t heading, const Vec3& up) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->heading = heading;
	// CSolidObject::UpdateDirVectors(const float3& uDir)
	const Vec3 fDir = VectorFromHeading(heading);
	const Vec3 rDir(-fDir.z, 0.0f, fDir.x);
	// (CQuaternion(uDir.z, 0, -uDir.x, 1 + uDir.y).ANormalize() * v, as ground_move.cpp's UpdateDirVectors has it)
	Vec3 q(up.z, 0.0f, -up.x);
	float r = 1.0f + up.y;
	const float sqn = q.x * q.x + q.y * q.y + q.z * q.z + r * r;
	if (!(sqn < 1e-12f)) {
		const float inv = ISqrt(sqn);
		q = q * inv;
		r *= inv;
	}
	const auto rotate = [&](const Vec3& v) { return q * (2.0f * q.Dot(v)) + v * (r * r - q.Dot(q)) + q.Cross(v) * (2.0f * r); };
	u->frontdir = rotate(fDir);
	u->rightdir = rotate(rDir);
	u->updir = up;
	SYNC_ONLY(SYNC_DIRS(*u, u->id);)
	const int h = u->heading;
	u->buildFacing = (h >= 0) ? ((h < 8192) ? 0 : (h < 24576) ? 1 : 2) : ((h >= -8192) ? 0 : (h >= -24576) ? 3 : 2);
	UpdateMidAndAimPos(*u);
	return true;
}

// CUnit::buildTime and cost as LuaSyncedCtrl::SetUnitCosts sets them (each at
// least 1); the definition's until then
bool Sim::SetUnitCosts(int unitId, const float* buildTime, const float* metalCost, const float* energyCost) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	UnitLuaCosts& c = unitLuaCosts_[unitId];
	if (c.buildTime < 0.0f) { c.buildTime = u->def->buildTime; c.metal = u->def->metalCost; c.energy = u->def->energyCost; }
	if (buildTime != nullptr) c.buildTime = std::max(1.0f, *buildTime);
	if (metalCost != nullptr) c.metal = std::max(1.0f, *metalCost);
	if (energyCost != nullptr) c.energy = std::max(1.0f, *energyCost);
	return true;
}

float Sim::UnitBuildTime(const Unit& u) const {
	if (unitLuaCosts_.empty()) return u.def->buildTime;
	const auto it = unitLuaCosts_.find(u.id);
	return (it == unitLuaCosts_.end()) ? u.def->buildTime : it->second.buildTime;
}
float Sim::UnitMetalCost(const Unit& u) const {
	if (unitLuaCosts_.empty()) return u.def->metalCost;
	const auto it = unitLuaCosts_.find(u.id);
	return (it == unitLuaCosts_.end()) ? u.def->metalCost : it->second.metal;
}
float Sim::UnitEnergyCost(const Unit& u) const {
	if (unitLuaCosts_.empty()) return u.def->energyCost;
	const auto it = unitLuaCosts_.find(u.id);
	return (it == unitLuaCosts_.end()) ? u.def->energyCost : it->second.energy;
}

// a deleted unit's id may come again: what Lua set goes with the unit
void Sim::LuaObjectsUnitDeleted(int unitId) {
	if (!unitLuaCosts_.empty()) unitLuaCosts_.erase(unitId);
}

// LuaSyncedCtrl::SetUnitMaxHealth
bool Sim::SetUnitMaxHealth(int unitId, float maxHealth) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->maxHealth = std::max(0.1f, maxHealth);
	u->health = std::min(u->maxHealth, u->health);
	return true;
}

// CUnit::SetStorage: the team's storage follows
bool Sim::SetUnitStorage(int unitId, const SResourcePack& storage) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	SetStorage(*u, storage);
	return true;
}

// LuaSyncedCtrl::SetUnitMetalExtraction: CExtractorBuilding::ResetExtraction,
// SetExtractionRangeAndDepth (null range: the extractor's own)
bool Sim::SetUnitMetalExtraction(int unitId, float depth, const float* range) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->eco.isExtractor) return false;
	const float r = (range != nullptr) ? *range : u->eco.extractionRange;
	ResetExtraction(*u);
	SetExtractionRangeAndDepth(*u, r, depth);
	return true;
}

bool Sim::SetUnitHarvestStorage(int unitId, const SResourcePack& harvested, const SResourcePack& harvestStorage) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->eco.harvested = harvested;
	u->eco.harvestStorage = harvestStorage;
	return true;
}

// LuaSyncedCtrl::SetUnitBuildParams: CBuilder::buildDistance, range3D
bool Sim::SetUnitBuildParams(int unitId, const float* buildDistance, const bool* range3D) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->def->isBuilder || u->def->isFactory) return false;
	if (buildDistance != nullptr) u->builder.buildDistance = *buildDistance;
	if (range3D != nullptr) u->builder.range3D = *range3D;
	return true;
}

// LuaSyncedCtrl::SetUnitFlanking
bool Sim::SetUnitFlanking(int unitId, const int* mode, const Vec3* dir, const float* moveFactor, const float* minDamage, const float* maxDamage) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	UnitCombatState& cs = u->cs;
	if (mode != nullptr) cs.flankingBonusMode = *mode;
	if (dir != nullptr) cs.flankingBonusDir = dir->Normalized();
	if (moveFactor != nullptr) cs.flankingBonusMobilityAdd = *moveFactor;
	if (minDamage != nullptr) {
		const float maxD = cs.flankingBonusAvgDamage + cs.flankingBonusDifDamage;
		cs.flankingBonusAvgDamage = (maxD + *minDamage) * 0.5f;
		cs.flankingBonusDifDamage = (maxD - *minDamage) * 0.5f;
	}
	if (maxDamage != nullptr) {
		const float minD = cs.flankingBonusAvgDamage - cs.flankingBonusDifDamage;
		cs.flankingBonusAvgDamage = (*maxDamage + minD) * 0.5f;
		cs.flankingBonusDifDamage = (*maxDamage - minD) * 0.5f;
	}
	return true;
}

bool Sim::SetUnitBuildeeRadius(int unitId, float radius) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->buildeeRadius = std::max(0.0f, radius);
	return true;
}

// CWorldObject::useAirLos
bool Sim::SetUnitUseAirLos(int unitId, bool useAirLos) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->useAirLos = useAirLos;
	return true;
}

// CSolidObject::physicalState as the Sim's unit keeps it in parts, as of its
// last UpdatePhysicalState (the probe: a unit moved by Lua keeps its bits until
// then). INVOID (mapinfo voidGround) and FALLING never happen here.
int Sim::GetUnitPhysicalState(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr) return -1;
	int bits = 0;
	if (u->onGround) bits |= PSTATE_BIT_ONGROUND;
	if (u->inWater) bits |= PSTATE_BIT_INWATER;
	if (u->underWater) bits |= PSTATE_BIT_UNDERWATER;
	if (u->underGround) bits |= PSTATE_BIT_UNDERGROUND;
	if (u->inAir) bits |= PSTATE_BIT_INAIR;
	if (u->moving) bits |= PSTATE_BIT_MOVING;
	if (u->cs.flying) bits |= PSTATE_BIT_FLYING;
	if (u->cs.skidding) bits |= PSTATE_BIT_SKIDDING;
	if (u->crashing) bits |= PSTATE_BIT_CRASHING;
	if (u->groundBlocking || u->blocksAsStructure) bits |= PSTATE_BIT_BLOCKING;
	(void)PSTATE_BIT_FALLING;
	return bits;
}

// CSolidObject::SetPhysicalStateBit: physicalState |= bit. The position bits
// are worked out again on the unit's next update; of the rest the ones the
// Sim keeps as their own state are set.
bool Sim::SetUnitPhysicalStateBit(int unitId, int bits) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (bits & PSTATE_BIT_ONGROUND) u->onGround = true;
	if (bits & PSTATE_BIT_INWATER) u->inWater = true;
	if (bits & PSTATE_BIT_UNDERWATER) u->underWater = true;
	if (bits & PSTATE_BIT_INAIR) u->inAir = true;
	if (bits & PSTATE_BIT_MOVING) u->moving = true;
	if (bits & PSTATE_BIT_FLYING) u->cs.flying = true;
	if (bits & PSTATE_BIT_SKIDDING) u->cs.skidding = true;
	if (bits & PSTATE_BIT_CRASHING) u->crashing = true;
	return true;
}

// LuaSyncedCtrl::SetUnitMoveGoal: moveType->StartMoving(pos, radius[, speed])
// (every move type ignores the speed) or, with `raw`, StartMovingRaw (only
// CGroundMoveType has one)
bool Sim::SetUnitMoveGoal(int unitId, const Vec3& pos, float radius, bool raw) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (u->scriptMoveCtrl) return true;        // CScriptMoveType: nothing
	if (u->isAir) {
		if (!raw) AirStartMoving(*u, pos, radius);
		return true;
	}
	if (u->moveDef == nullptr) return true;    // CStaticMoveType
	if (!raw) {
		StartMoving(*u, pos, radius);
		return true;
	}
	// CGroundMoveType::StartMovingRaw: straight at the goal, no path
	GroundMover& m = u->mover;
	const float deltaRadius = std::max(0.0f, m.ownerRadius - radius);
	m.goalPos = pos.TimesXZ();
	m.goalRadius = radius;
	const bool goalOpen = path_.SquareOpen(*u->moveDef, ToSquare(pos.x / float(SQUARE_SIZE)), ToSquare(pos.z / float(SQUARE_SIZE)));
	m.extraRadius = deltaRadius * (goalOpen ? 0.0f : 1.0f);
	m.earlyCurrWayPoint = m.currWayPoint = m.goalPos;
	m.earlyNextWayPoint = m.nextWayPoint = m.goalPos;
	m.atGoal = (pos.SqDistance2D(u->pos) < Square(m.goalRadius + m.extraRadius));
	m.atEndOfPath = false;
	m.lastWaypoint = false;
	m.useMainHeading = false;
	m.useRawMovement = true;
	m.progress = MoveProgress::Active;
	m.numIdlingUpdates = 0;
	m.numIdlingSlowUpdates = 0;
	m.currWayPointDist = 0.0f;
	m.prevWayPointDist = 0.0f;
	m.pathingArrived = false;
	m.pathingFailed = false;
	return true;
}

// LuaSyncedCtrl::SetUnitLandGoal: AAirMoveType::LandAt. 0: not an aircraft.
int Sim::SetUnitLandGoal(int unitId, const Vec3& pos, float radiusSq) {
	Unit* u = Find(unitId);
	if (u == nullptr) return -1;
	if (!u->isAir || u->scriptMoveCtrl) return 0;
	AirLandAt(*u, pos, radiusSq);
	return 1;
}

// LuaSyncedCtrl::ClearUnitGoal: moveType->StopMoving(false, false, cancelRaw)
bool Sim::ClearUnitGoal(int unitId, bool cancelRaw) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (u->scriptMoveCtrl) return true;
	if (u->isAir) { AirStopMoving(*u); return true; }
	if (u->moveDef == nullptr) return true;
	StopMoving(*u);
	// (CGroundMoveType::StopMoving's last lines for a raw move)
	u->mover.atEndOfPath |= u->mover.useRawMovement;
	if (cancelRaw) u->mover.useRawMovement = false;
	return true;
}

bool Sim::SetFactoryBuggerOff(int unitId, const bool* perform, const float* offset, const float* radius, const int* relHeading,
                              const bool* spherical, const bool* forced, FactoryState* out) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->def->isFactory) return false;
	FactoryState& f = u->factory;
	if (perform != nullptr) f.boPerform = *perform;
	if (offset != nullptr) f.boOffset = *offset;
	if (radius != nullptr) f.boRadius = *radius;
	if (relHeading != nullptr) f.boRelHeading = *relHeading;
	if (spherical != nullptr) f.boSherical = *spherical;
	if (forced != nullptr) f.boForced = *forced;
	if (out != nullptr) *out = f;
	return true;
}

// CGameHelper::BuggerOff (BuggerOffImpl) with Lua's list of definitions to leave alone
void Sim::LuaBuggerOff(const Vec3& pos, float radius, bool spherical, bool forced, int teamId, int excludeUnit,
                       const std::vector<int>& excludeDefs) {
	std::vector<int> found;
	if (spherical) {
		QuadSolidsExact(pos, radius + float(SQUARE_SIZE), found);
	} else {
		QuadUnitsExact(pos, radius + float(SQUARE_SIZE), found);
	}
	const int allyTeamId = AllyTeamOf(teamId);
	for (const int id : found) {
		Unit* u = Find(id);
		if (u == nullptr || u->id == excludeUnit) continue;
		if (std::find(excludeDefs.begin(), excludeDefs.end(), u->def->id) != excludeDefs.end()) continue;
		if (!AlliedAllyTeams(u->allyTeam, allyTeamId) && !AlliedAllyTeams(allyTeamId, u->allyTeam)) continue;
		if (!forced && (u->mover.pushResistant || u->scriptMoveCtrl)) continue;
		BuggerOff(*u, pos, radius + float(SQUARE_SIZE));
	}
}

// LuaSyncedCtrl::UnitFinishCommand: commandAI->FinishCommand() when it has orders
bool Sim::UnitFinishCommand(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (!u->queue.empty()) FinishCommand(*u);
	return true;
}

// AMoveType::UpdateCollisionMap(true)
bool Sim::ForceUnitCollisionUpdate(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->IsMobile()) return false;
	if (!u->pos.Equals(u->oldCollisionUpdatePos)) {
		u->oldCollisionUpdatePos = u->pos;
		MovedUnit(*u);
	}
	return true;
}

// CUnit::CreateWreck(wreckLevel, smokeTime): its corpse, as if it had died
int Sim::CreateUnitWreck(int unitId, int wreckLevel, int smokeTime) {
	Unit* u = Find(unitId);
	if (u == nullptr || u->cs.featureDef < 0) return -1;
	FeatureLoadParams params;
	params.parentUnit = u;
	params.unitDef = u->def;
	params.featureDef = u->cs.featureDef;
	params.team = u->team;
	params.allyTeam = -1;
	params.heading = u->heading;
	params.facing = u->buildFacing;
	params.wreckLevels = wreckLevel;
	params.smokeTime = smokeTime;
	const int featureId = CreateWreckage(params);
	if (featureId >= 0) PushCombatEvent(CombatEvent::FeatureCreated, featureId, unitId, 0, 0, 0.0f, 0.0f, u->pos);
	return featureId;
}

bool Sim::UnitInBuildStance(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr) return false;
	return u->def->isFactory ? FactoryInBuildStance(*u) : InBuildStance(*u);
}

// NanoPieceCache::GetBuildPower: of the last MASK_BITS frames, on how many build
// power was applied. Recoil shifts the mask at the start of every CBuilder /
// CFactory::Update and sets its top bit in GetNanoPiece; the Sim keeps the
// mask as of the frame it was last set (CreateNanoParticle) and shifts on
// reading. A read in GameFrame (before the units' update) sees frame - 1's
// mask, as in Recoil; one from a call-in after the builder's own update is
// one shift short.
float Sim::UnitCurrentBuildPower(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || u->buildPowerMask == 0) return 0.0f;
	const int shifts = std::max(0, frame_ - 1 - u->buildPowerFrame);
	const uint32_t mask = (shifts >= 32) ? 0u : (u->buildPowerMask >> shifts);
	return float(std::popcount(mask)) / float(BUILD_POWER_MASK_BITS);
}

// CGameHelper::GetClosestFriendlyUnit(excludeUnit, pos, radius, allyTeam):
// QueryUnits with Filter::Friendly (every ally team allied with the searcher,
// in order; per quad its units), Query::ClosestUnit by midpoint, 2D, `<=`
int Sim::GetUnitNearestAlly(int unitId, float range) {
	const Unit* self = GetUnit(unitId);
	if (self == nullptr) return -1;
	const Vec3 pos = self->pos;
	const int searchAllyteam = self->allyTeam;
	float closeSqDist = range * range;
	int closeUnit = -1;
	std::vector<int> allyTeams;
	for (const int id : active_) {
		const int at = units_[size_t(id)].allyTeam;
		if (std::find(allyTeams.begin(), allyTeams.end(), at) == allyTeams.end()) allyTeams.push_back(at);
	}
	std::sort(allyTeams.begin(), allyTeams.end());
	const uint32_t stamp = ++queryStamp_;
	for (const int t : allyTeams) {
		if (!AlliedAllyTeams(searchAllyteam, t)) continue;
		ForQuadsWith(QUAD_ANY, pos, range, [&](int qi) {
			for (const int id : quadUnits_[size_t(qi)]) {
				Unit& o = units_[size_t(id)];
				if (o.allyTeam != t) continue;
				if (o.queryStamp == stamp) continue;
				o.queryStamp = stamp;
				if (o.id == unitId) continue;
				const float sqDist = (pos - UnitMidPos(o)).SqLength2D();
				if (sqDist <= closeSqDist) {
					closeSqDist = sqDist;
					closeUnit = id;
				}
			}
		});
	}
	return closeUnit;
}

// ---- features ----------------------------------------------------------------

// CFeature::ChangeTeam (a valid team: LuaSyncedCtrl::TransferFeature checks it)
bool Sim::TransferFeature(int featureId, int team) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	if (f->team != team) {
		f->team = team;
		++featureRevision_;
	}
	return true;
}

int Sim::CreateFeatureWreck(int featureId, int wreckLevel, int smokeTime) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return -1;
	return FeatureCreateWreck(*f, wreckLevel, smokeTime);
}

bool Sim::SetFeatureMaxHealth(int featureId, float maxHealth) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->cs.maxHealth = std::max(0.1f, maxHealth);
	f->health = std::min(f->health, f->cs.maxHealth);
	return true;
}

// CSolidObject::SetMass: clamped to [CSolidObject::MINIMUM_MASS, MAXIMUM_MASS]
bool Sim::SetFeatureMass(int featureId, float mass) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->mass = std::clamp(mass, 1.0f, 1e6f);
	return true;
}

// LuaSyncedCtrl::SetFeatureFireTime / SetFeatureSmokeTime (frames); a feature
// that starts to burn or smoke goes into the update queue (a burning one is
// removed when its fire runs out: CFeature::Update)
bool Sim::SetFeatureFireTime(int featureId, int frames) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	const int prev = f->cs.fireTime;
	f->cs.fireTime = frames;
	if (prev <= 0 && frames > 0) SetFeatureUpdateable(*f);
	return true;
}

bool Sim::SetFeatureSmokeTime(int featureId, int frames) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	const int prev = f->cs.smokeTime;
	f->cs.smokeTime = frames;
	if (prev <= 0 && frames > 0) SetFeatureUpdateable(*f);
	return true;
}

// ---- projectiles -------------------------------------------------------------

// LuaSyncedCtrl::SetPieceProjectileParams (null: kept)
bool Sim::SetPieceProjectileParams(int projectileId, const int* explFlags, const float* spinAngle, const float* spinSpeed, const float* spinVec) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		if (p.type != ProjectileType::Piece) return false;
		if (explFlags != nullptr) p.explFlags = *explFlags;
		if (spinAngle != nullptr) p.spinAngle = *spinAngle;
		if (spinSpeed != nullptr) p.spinSpeed = *spinSpeed;
		if (spinVec != nullptr) {
			if (!std::isnan(spinVec[0])) p.spinVec.x = spinVec[0];
			if (!std::isnan(spinVec[1])) p.spinVec.y = spinVec[1];
			if (!std::isnan(spinVec[2])) p.spinVec.z = spinVec[2];
		}
		return true;
	}
	return false;
}

// ---- what else Lua reads -----------------------------------------------------------

// LocalModelPiece::GetCollisionVolume of a model piece (counted from 0); null
// without a script or for a piece the model does not have
const CollisionVolume* Sim::GetUnitPieceCollisionVolume(int unitId, int modelPiece) {
	const Unit* u = GetUnit(unitId);
	CUnitScript* script = (u != nullptr) ? scripts_.GetScript(unitId) : nullptr;
	if (script == nullptr || !script->localModel.HasPiece(modelPiece)) return nullptr;
	EnsurePieceVolumes(*u, script->localModel);
	if (size_t(modelPiece) >= u->cs.pieceVols.size()) return nullptr;
	return &u->cs.pieceVols[size_t(modelPiece)];
}

// CGameHelper::ClosestBuildPos: the nearest build position on the offset table
// (GetSearchOffsetTable: kept from the largest radius asked for so far, as
// Recoil's static table is) that can be built on (or holds a feature of the
// ally team's) and has no structure or feature within minDistance squares,
// nor an open factory yard two squares further. (-1, 0, 0) when there is none.
Vec3 Sim::ClosestBuildPos(int team, int unitDefId, const Vec3& worldPos, float searchRadius, int minDistance, int buildFacing) {
	const UnitDef* unitDef = defs_.Find(unitDefId);
	if (unitDef == nullptr) return Vec3(-1.0f, 0.0f, 0.0f);
	struct SearchOffset { int dx, dy, qdist; };
	static std::vector<SearchOffset> searchOffsets;
	const int allyTeam = AllyTeamOf(team);
	const int rawRadius = int(searchRadius / float(BUILD_SQUARE_SIZE));
	const int maxRadius = std::clamp(rawRadius, 1, 128);
	{
		const unsigned diam = unsigned(maxRadius) * 2;
		const unsigned size = diam * diam;
		if (size > searchOffsets.size()) {
			searchOffsets.resize(size);
			for (unsigned y = 0; y < diam; y++) {
				for (unsigned x = 0; x < diam; x++) {
					SearchOffset& i = searchOffsets[y * diam + x];
					i.dx = int(x) - maxRadius;
					i.dy = int(y) - maxRadius;
					i.qdist = i.dx * i.dx + i.dy * i.dy;
				}
			}
			std::stable_sort(searchOffsets.begin(), searchOffsets.end(), [](const SearchOffset& a, const SearchOffset& b) { return a.qdist < b.qdist; });
		}
	}
	const auto blocker = [this](int x, int z, bool needYardOpen) {
		const int ref = GroundBlocked(x, z);
		if (ref < 0) return false;
		if (ref >= RECOIL_MAX_UNITS) return !needYardOpen;     // a feature: immobile, no yard
		const Unit* o = GetUnit(ref);
		if (o == nullptr || !o->immobile) return false;
		return !needYardOpen || o->yardOpen;
	};
	for (int i = 0, n = (maxRadius * 2) * (maxRadius * 2); i < n; i++) {
		const float wxpos = worldPos.x + float(searchOffsets[size_t(i)].dx * BUILD_SQUARE_SIZE);
		const float wzpos = worldPos.z + float(searchOffsets[size_t(i)].dy * BUILD_SQUARE_SIZE);
		BuildInfo bi;
		bi.def = unitDef;
		bi.pos = Vec3(wxpos, 0.0f, wzpos);
		bi.buildFacing = (buildFacing < 0 ? -buildFacing : buildFacing) % NUM_FACINGS;
		bi.pos = Pos2BuildPos(bi);
		int featureId = -1;
		if (TestUnitBuildSquare(bi, featureId, allyTeam, true) == BUILDSQUARE_BLOCKED) {
			const Feature* f = (featureId >= 0) ? GetFeature(featureId) : nullptr;
			if (f == nullptr || f->team < 0 || AllyTeamOf(f->team) != allyTeam) continue;
		}
		const int xsqr = int(wxpos / float(SQUARE_SIZE));
		const int zsqr = int(wzpos / float(SQUARE_SIZE));
		const int xsize = bi.GetXSize();
		const int zsize = bi.GetZSize();
		int xmin = std::max(0, xsqr - (xsize) / 2 - minDistance);
		int zmin = std::max(0, zsqr - (zsize) / 2 - minDistance);
		int xmax = std::min(map_.mapx, xsqr + (xsize + 1) / 2 + minDistance);
		int zmax = std::min(map_.mapy, zsqr + (zsize + 1) / 2 + minDistance);
		bool free = true;
		for (int z = zmin; z < zmax && free; ++z) {
			for (int x = xmin; x < xmax; ++x) if (blocker(x, z, false)) { free = false; break; }
		}
		if (free) {
			xmin = std::max(0, xmin - 2);
			zmin = std::max(0, zmin - 2);
			xmax = std::min(map_.mapx, xmax + 2);
			zmax = std::min(map_.mapy, zmax + 2);
			for (int z = zmin; z < zmax && free; ++z) {
				for (int x = xmin; x < xmax; ++x) if (blocker(x, z, true)) { free = false; break; }
			}
		}
		if (free) return bi.pos;
	}
	return Vec3(-1.0f, 0.0f, 0.0f);
}

// ---- call-ins ----------------------------------------------------------------------

// GroundMoveSystem's issue_events<UnitCollisionEvents>, then <FeatureCollisionEvents>:
// each storage walked newest unit first (groundMoveOrder_ backwards), every
// unit's events in the order it found them
void Sim::ProcessCollisionCallins() {
	if (unitCollisionEvents_.empty() && featureCollisionEvents_.empty()) return;
	std::vector<std::pair<int, int>> unitEvents, featureEvents;
	unitEvents.swap(unitCollisionEvents_);
	featureEvents.swap(featureCollisionEvents_);
	if (listener_ == nullptr) return;
	const auto issue = [this](const std::vector<std::pair<int, int>>& events, bool features) {
		for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
			const int unitId = groundMoveOrder_[i];
			for (const auto& ev : events) {
				if (ev.first != unitId) continue;
				if (GetUnit(ev.first) == nullptr) continue;
				if (features) {
					if (GetFeature(ev.second) != nullptr) listener_->UnitFeatureCollision(ev.first, ev.second);
				} else {
					if (GetUnit(ev.second) != nullptr) listener_->UnitUnitCollision(ev.first, ev.second);
				}
			}
		}
	};
	issue(unitEvents, false);
	issue(featureEvents, true);
}

// ---- the state hash --------------------------------------------------------------

void Sim::HashLuaObjects(StateSink& sink) const {
	if (!allyAllies_.empty()) {
		sink.Put(uint32_t(0x414c4c59u), allyAlliesN_);   // "ALLY"
		for (const uint8_t v : allyAllies_) sink.Byte(v);
	}
	if (!unitLuaCosts_.empty()) {
		sink.Put(uint32_t(0x434f5354u));                 // "COST"
		sink.Count(unitLuaCosts_.size());
		for (const auto& kv : unitLuaCosts_) sink.Put(kv.first, kv.second.buildTime, kv.second.metal, kv.second.energy);
	}
}

}  // namespace barsim
