// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The resource side of a unit: Recoil's CUnit::SlowUpdate (the part after the
// order and movement updates), UpdateResources, Use/Add Metal/Energy/Resources,
// IssueResourceOrder, SetStorage, Activate/Deactivate, FinishedBuilding and the
// kill-then-delete sequence of CUnitHandler; plus wind and tidal strength
// (EnvResourceHandler, rts/Sim/Misc/Wind.cpp). Statements keep Recoil's order:
// every Add and Use is a float added to a team's running totals.
#include "barsim/state_hash.h"
#include "barsim/sim.h"

#include <algorithm>
#include <utility>

namespace barsim {

namespace {

// e.g. [+1, -9] -> { [1, 0], [0, 9] }. BAR defines its solar collectors with a
// negative energy upkeep; Recoil turns that into income while activated.
std::pair<SResourcePack, SResourcePack> SplitResourcePackIntoPositiveNegative(const SResourcePack& pack) {
	SResourcePack positive{0.0f}, negative{0.0f};

	for (int resourceID = 0; resourceID < SResourcePack::MAX_RESOURCES; ++resourceID) {
		const float value = pack[size_t(resourceID)];
		if (value < 0.0f)
			negative[size_t(resourceID)] = -value;
		else
			positive[size_t(resourceID)] = value;
	}

	return std::make_pair(positive, negative);
}

void GetScale(const float x1, const float x2, float* scale) {
	const float v = std::min(x1, x2);
	*scale = (x1 == 0.0f) ? *scale : std::min(*scale, v / x1);
}

}  // namespace

// ---- creation, completion, death -------------------------------------------

// CUnit::PreInit / CExtractorBuilding::PreInit / CUnit::PostInit, resource part.
void Sim::InitUnitEconomy(Unit& u) {
	TeamRef(u.team).active = true;

	UnitEconomy& e = u.eco;
	e.harvestStorage = u.def->harvestStorage;

	// UnitHandler: a static non-builder structure that extracts metal is a
	// CExtractorBuilding
	const float range = ExtractRangeOf(*u.def);
	e.isExtractor = u.def->isBuilding && !u.def->isBuilder && (u.def->extractsMetal > 0.0f) && (range > 0.0f);
	e.extractionRange = range;
	e.extractionDepth = u.def->extractsMetal;

	if (!u.def->windGenerator.empty()) AddGenerator(u);
}

// CUnit::FinishedBuilding. `postInit` is the call a unit that was created
// already finished gets right after creation.
void Sim::FinishedBuilding(Unit& u, bool postInit) {
	if (!u.beingBuilt && !postInit) return;

	u.beingBuilt = false;
	u.buildProgress = 1.0f;
	u.mass = u.def->mass;
	u.soloBuilder = -1;

	if (u.isDead) return;

	// ChangeLos(realLosRadius, realAirLosRadius): a finished unit sees
	UnitChangeLos(u);

	if (u.def->activateWhenBuilt) Activate(u);

	SetStorage(u, u.def->storage);

	// Sets the frontdir in sync with heading (a factory turns the unit it
	// builds without tilting it to the ground)
	if (u.IsMobile()) UpdateDirVectors(u, !u.def->upright && u.onGround);
	SYNC_ONLY(else SYNC_DIRS(u, u.id);)

	if (!u.def->windGenerator.empty()) {
		// re-add so the generator hears the current wind (script callback)
		DelGenerator(u);
		AddGenerator(u);
	}

	// eventHandler.UnitFinished
	UnitEvent ev;
	ev.type = UnitEvent::Finished;
	ev.frame = frame_;
	ev.id = u.id;
	ev.defId = u.def->id;
	ev.team = u.team;
	ev.pos = u.pos;
	ev.facing = u.buildFacing;
	unitEvents_.push_back(ev);
	if (listener_ != nullptr) listener_->OnUnitEvent(ev);

	// NOT RECOIL: BAR's unit_factory_unblocking gadget, UnitFinished:
	// Spring.SetUnitBlocking(unitID, true) (see Sim::SetFactoryUnblocking)
	if (u.blockOnFinished) {
		u.blockOnFinished = false;
		if (u.isAir) {
			// Spring.SetUnitBlocking(unitID, false, false)
			u.solidObjects = false;
			MobileUnBlock(u);
		} else {
			MobileBlock(u);
		}
	}
}

// What the destructors do (~CExtractorBuilding, then ~CUnit): give the
// extraction area back and take the unit's storage off its team.
void Sim::ReleaseUnitEconomy(Unit& u) {
	// no longer waiting to be deleted (the id may be handed out again)
	unitsToBeRemoved_.erase(std::remove(unitsToBeRemoved_.begin(), unitsToBeRemoved_.end(), u.id), unitsToBeRemoved_.end());
	if (u.eco.isExtractor) ResetExtraction(u);
	if (!u.def->windGenerator.empty()) DelGenerator(u);
	SetStorage(u, SResourcePack(0.0f));
}

// CUnit::ForcedKillUnit. The death script would run from here; there is none
// yet, so the unit is ready for deletion at once in every case.
void Sim::ForcedKillUnit(Unit& u, bool selfDestruct, bool reclaimed, int attackerId, bool byReclaim, int weaponDefID) {
	// (the whole sequence, with the death explosion, the script's Killed and
	// the wreck, is in unit_death.cpp)
	KillUnitInternal(u, Find(attackerId), selfDestruct, reclaimed, byReclaim ? -DAMAGE_RECLAIMED : weaponDefID);
	return;
#if 0
	if (u.isDead) return;

	// CFactory::KillUnit: the unit under construction goes with the factory
	if (u.def->isFactory && u.factory.curBuild >= 0) {
		if (Unit* curBuild = Find(u.factory.curBuild)) ForcedKillUnit(*curBuild, false, true);
		u.factory.curBuild = -1;
	}

	u.isDead = true;

	// eventHandler.UnitDestroyed
	UnitEvent ev;
	ev.type = UnitEvent::Destroyed;
	ev.frame = frame_;
	ev.id = u.id;
	ev.defId = u.def->id;
	ev.team = u.team;
	ev.pos = u.pos;
	ev.facing = u.buildFacing;
	// CUnit::KillUnit(attacker, ..., weaponDefID): a reclaimed unit names its
	// reclaimer and -DAMAGE_RECLAIMED
	ev.attacker = attackerId;
	ev.reclaimed = byReclaim;
	unitEvents_.push_back(ev);
	if (listener_ != nullptr) listener_->OnUnitEvent(ev);
	if (callins_.unitDestroyed) callins_.unitDestroyed(u.id, attackerId);

	if (!u.def->windGenerator.empty()) DelGenerator(u);

	u.deathScriptFinished = true;
#endif
}

bool Sim::KillUnit(int unitId, bool selfDestruct, bool reclaimed) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	ForcedKillUnit(*u, selfDestruct, reclaimed);
	return true;
}

// CUnitHandler::QueueDeleteUnits: runs after the movement update.
void Sim::QueueDeleteUnits() {
	for (const int id : active_) {
		Unit& u = units_[size_t(id)];
		if (!u.deathScriptFinished) continue;

		ForcedKillUnit(u, false, true);
		unitsToBeRemoved_.push_back(id);
	}
}

// CUnitHandler::DeleteUnits: first thing in the next frame's unit update.
void Sim::DeleteUnits() {
	while (!unitsToBeRemoved_.empty()) {
		const int id = unitsToBeRemoved_.back();
		unitsToBeRemoved_.pop_back();
		// CUnitHandler::DeleteUnit: eventHandler.RenderUnitDestroyed
		if (listener_ != nullptr) listener_->RenderUnitDestroyed(id);
		// CUnit::~CUnit: the wreck the Killed script asked for
		if (Unit* dead = Find(id)) {
			// CBuilding::~CBuilding: a structure is off the blocking map before
			// CUnit::~CUnit leaves its wreck (the pathfinder hears of the two in
			// that order); everything else after it, in DestroyUnit
			const bool isBuilding = dead->def->isFactory || (dead->def->isBuilding && !dead->def->isBuilder);
			if (isBuilding) BlockStructure(*dead, -1);
			if (dead->cs.delayedWreckLevel >= 0) UnitCreateWreck(*dead, dead->cs.delayedWreckLevel - 1, 1);
			// CUnit::~CUnit: fpsControlPlayer->StopControllingUnit()
			if (dead->dc.active || dead->dc.jump.active) ReleaseDirectControl(*dead);
		}
		DestroyUnit(id);
	}
}

// ---- on and off ------------------------------------------------------------

// CUnit::Activate, and CExtractorBuilding::Activate for extractors.
void Sim::Activate(Unit& u) {
	if (u.activated) return;

	u.activated = true;
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->SetActivated(true);
	LosTargfacActivated(u, true);   // unitDef->targfac: losHandler->DecreaseAllyTeamRadarErrorSize

	// finds the amount of metal to extract
	if (u.eco.isExtractor) SetExtractionRangeAndDepth(u, u.eco.extractionRange, u.eco.extractionDepth);
}

void Sim::Deactivate(Unit& u) {
	if (!u.activated) return;

	u.activated = false;
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->SetActivated(false);
	LosTargfacActivated(u, false);  // losHandler->IncreaseAllyTeamRadarErrorSize

	if (u.eco.isExtractor) ResetExtraction(u);
}

// ---- a unit's own resource calls -------------------------------------------

void Sim::UpdateResources(Unit& u) {
	UnitEconomy& e = u.eco;
	e.resourcesMake = e.resourcesMakeI + e.resourcesMakeOld;
	e.resourcesUse = e.resourcesUseI + e.resourcesUseOld;

	e.resourcesMakeOld = e.resourcesMakeI;
	e.resourcesUseOld = e.resourcesUseI;

	e.resourcesMakeI = e.resourcesUseI = SResourcePack(0.0f);
}

bool Sim::UseMetal(Unit& u, float metal) {
	if (metal < 0.0f) {
		AddMetal(u, -metal);
		return true;
	}

	Team& myTeam = TeamRef(u.team);
	myTeam.resPull.metal += metal;

	if (myTeam.UseMetal(metal)) {
		u.eco.resourcesUseI.metal += metal;
		return true;
	}

	return false;
}

void Sim::AddMetal(Unit& u, float metal, bool useIncomeMultiplier) {
	if (metal < 0.0f) {
		UseMetal(u, -metal);
		return;
	}

	u.eco.resourcesMakeI.metal += metal;
	TeamRef(u.team).AddMetal(metal, useIncomeMultiplier);
}

bool Sim::UseEnergy(Unit& u, float energy) {
	if (energy < 0.0f) {
		AddEnergy(u, -energy);
		return true;
	}

	Team& myTeam = TeamRef(u.team);
	myTeam.resPull.energy += energy;

	if (myTeam.UseEnergy(energy)) {
		u.eco.resourcesUseI.energy += energy;
		return true;
	}

	return false;
}

void Sim::AddEnergy(Unit& u, float energy, bool useIncomeMultiplier) {
	if (energy < 0.0f) {
		UseEnergy(u, -energy);
		return;
	}
	u.eco.resourcesMakeI.energy += energy;
	TeamRef(u.team).AddEnergy(energy, useIncomeMultiplier);
}

bool Sim::AddHarvestedMetal(Unit& u, float metal) {
	UnitEconomy& e = u.eco;
	if (e.harvestStorage.metal <= 0.0f) {
		AddMetal(u, metal, false);
		return true;
	}

	if (e.harvested.metal >= e.harvestStorage.metal) {
		if (listener_ != nullptr) listener_->UnitHarvestStorageFull(u.id);   // lane L
		return false;
	}

	e.harvested.metal = std::min(e.harvested.metal + metal, e.harvestStorage.metal);
	if (e.harvested.metal >= e.harvestStorage.metal && listener_ != nullptr) listener_->UnitHarvestStorageFull(u.id);   // lane L
	return true;
}

void Sim::SetStorage(Unit& u, const SResourcePack& newStorage) {
	Team& team = TeamRef(u.team);
	team.resStorage -= u.eco.storage;
	u.eco.storage = newStorage;
	team.resStorage += u.eco.storage;
}

bool Sim::HaveResources(const Unit& u, const SResourcePack& pack) const {
	const Team* team = GetTeam(u.team);
	return team != nullptr && team->HaveResources(pack);
}

// All or nothing, and the whole request counts as pull whether it succeeds
// or not: that is how a stalled team shows more pull than expense.
bool Sim::UseResources(Unit& u, const SResourcePack& pack) {
	Team& myTeam = TeamRef(u.team);
	myTeam.resPull += pack;

	if (myTeam.UseResources(pack)) {
		u.eco.resourcesUseI += pack;
		return true;
	}
	return false;
}

void Sim::AddResources(Unit& u, const SResourcePack& pack, bool useIncomeMultiplier) {
	u.eco.resourcesMakeI += pack;
	TeamRef(u.team).AddResources(pack, useIncomeMultiplier);
}

namespace {

bool CanDispatch(const Unit& u, const Team& team, const SResourceOrder& order) {
	const bool haveEnoughResources = (team.res >= order.use);
	bool canDispatch = haveEnoughResources;

	if (order.overflow) return canDispatch;

	if (u.eco.harvestStorage.empty()) {
		const bool haveEnoughStorageFree = ((order.add + team.res) <= team.resStorage);
		canDispatch = canDispatch && haveEnoughStorageFree;
	} else {
		const bool haveEnoughHarvestStorageFree = ((order.add + u.eco.harvested) <= u.eco.harvestStorage);
		canDispatch = canDispatch && haveEnoughHarvestStorageFree;
	}

	return canDispatch;
}

bool LimitToFullStorage(const Unit& u, const Team& team, SResourceOrder* order) {
	float scales[SResourcePack::MAX_RESOURCES];

	for (int i = 0; i < SResourcePack::MAX_RESOURCES; ++i) {
		scales[i] = 1.0f;
		float& scale = order->separate ? scales[i] : scales[0];

		GetScale(order->use[size_t(i)], team.res[size_t(i)], &scale);

		if (u.eco.harvestStorage.empty()) {
			GetScale(order->add[size_t(i)], team.resStorage[size_t(i)] - team.res[size_t(i)], &scale);
		} else {
			GetScale(order->add[size_t(i)], u.eco.harvestStorage[size_t(i)] - u.eco.harvested[size_t(i)], &scale);
		}
	}

	if (order->separate) {
		bool nonempty = false;
		for (int i = 0; i < SResourcePack::MAX_RESOURCES; ++i) {
			if ((order->use[size_t(i)] != 0.0f || order->add[size_t(i)] != 0.0f) && scales[i] != 0.0f) nonempty = true;
			order->use[size_t(i)] *= scales[i];
			order->add[size_t(i)] *= scales[i];
		}
		return nonempty;
	}

	order->use *= scales[0];
	order->add *= scales[0];
	return (scales[0] != 0.0f);
}

}  // namespace

// A combined use-and-add (reclaim, resurrect, repair). Unless the order is
// a quantum it is scaled down to what the team has and has room for; the
// order is modified to what was actually dispatched.
bool Sim::IssueResourceOrder(Unit& u, SResourceOrder* order) {
	Team& myTeam = TeamRef(u.team);
	myTeam.resPull += order->use;

	if (!CanDispatch(u, myTeam, *order)) {
		if (order->quantum) return false;

		if (!LimitToFullStorage(u, myTeam, order)) return false;
	}

	if (!order->use.empty()) {
		UseResources(u, order->use);
	}

	if (!order->add.empty()) {
		UnitEconomy& e = u.eco;
		if (e.harvestStorage.empty()) {
			AddResources(u, order->add, order->useIncomeMultiplier);
		} else {
			bool isFull = false;
			for (int i = 0; i < SResourcePack::MAX_RESOURCES; ++i) {
				if (order->add[size_t(i)] > 0.0f) {
					e.harvested[size_t(i)] += order->add[size_t(i)];
					e.harvested[size_t(i)] = std::min(e.harvested[size_t(i)], e.harvestStorage[size_t(i)]);
					isFull |= (e.harvested[size_t(i)] >= e.harvestStorage[size_t(i)]);
				}
			}
			if (isFull && listener_ != nullptr) listener_->UnitHarvestStorageFull(u.id);   // lane L
		}
	}

	return true;
}

// ---- the slow update -------------------------------------------------------

// CUnit::SlowUpdate. Not ported (nothing can cause them yet): paralysis,
// self-destruct countdown, cloaking, auto-heal. Construction decay
// of a unit being built belongs to the construction work and goes where the
// comment below marks it.
void Sim::SlowUpdateUnit(Unit& u) {
	UpdatePosErrorParams(u, false, true);

	// CUnit::DoWaterDamage (water.damage in the map's mapinfo.lua: lava and acid
	// maps). Inert for BAR's maps, whose water does no damage: the first test
	// returns. Hovercraft are hurt too; a game that does not want it removes the
	// damage in UnitPreDamaged (weaponDefID -DAMAGE_EXTSOURCE_WATER).
	if (map_.waterDamage > 0.0f && InBounds(u.pos) && u.inWater) {
		DoDamage(u, DamageArray(map_.waterDamage), Vec3{}, nullptr, -DAMAGE_EXTSOURCE_WATER, -1);
	}
	if (u.health < 0.0f) {
		// (CUnit::KillUnit: a crashing aircraft goes on until it hits the ground)
		if (!u.crashing || u.beingBuilt) KillUnitInternal(u, nullptr, false, true, -DAMAGE_NEGATIVE_HEALTH);
		return;
	}

	u.repairAmount = 0.0f;

	const bool isStunned = SlowUpdateParalysis(u);

	UpdateResources(u);

	if (isStunned) {
		// call this because we can be pushed into a different quad while stunned
		if (u.isAir) AirSlowUpdate(u); else if (u.moveDef != nullptr) SlowUpdateMover(u); else StaticMoveTypeSlowUpdate(u);
		SlowUpdateStunned(u);
		SlowUpdateCloak(u, true);
		return;
	}

	{
		bool killed = false;
		SlowUpdateSelfD(u, killed);
		if (killed) return;
	}

	if (u.beingBuilt) {
		// abandoned build frames decay (modInfo.constructionDecay)
		ConstructionDecay(u);
		if (u.isAir) AirSlowUpdate(u); else if (u.moveDef != nullptr) SlowUpdateMover(u); else StaticMoveTypeSlowUpdate(u);
		ScriptDecloak(u, -1, -1);
		return;
	}

	// CBuilder::SlowUpdate: while terraforming, what is derived from the
	// heightmap catches up with the heights here
	if (u.def->isBuilder && !u.def->isFactory && u.builder.terraforming) {
		constexpr int tsr = TERRA_SMOOTHING_RADIUS;
		RecalcArea(u.builder.tx1 - tsr, u.builder.tx2 + tsr, u.builder.tz1 - tsr, u.builder.tz2 + tsr);
	}

	// commandAI->SlowUpdate(), moveType->SlowUpdate()
	ExecuteQueue(u);
	if (u.isAir) {
		AirSlowUpdate(u);
	} else if (u.moveDef != nullptr) {
		SlowUpdateMover(u);
	} else {
		StaticMoveTypeSlowUpdate(u);
	}

	const UnitDef& ud = *u.def;
	UnitEconomy& e = u.eco;

	AddResources(u, e.resourcesUncondMake);
	UseResources(u, e.resourcesUncondUse);

	if (u.activated && UseResources(u, e.resourcesCondUse)) AddResources(u, e.resourcesCondMake);

	AddResources(u, ud.resourceMake * 0.5f);

	if (u.activated) {
		const auto [positiveUpkeep, negativeUpkeep] = SplitResourcePackIntoPositiveNegative(ud.upkeep);
		AddResources(u, negativeUpkeep * 0.5f);

		if (UseResources(u, positiveUpkeep * 0.5f)) {
			AddResources(u, ud.makesResources * 0.5f);

			if (ud.extractsMetal > 0.0f) AddResources(u, {e.metalExtract * 0.5f, 0.0f});
		}

		AddResources(u, SResourcePack(env_.curWindStrength).cap_at(ud.windGenerator) * 0.5f);
	}

	// (Recoil: "tidal part should be under if (activated)?" - it is not)
	AddResources(u, ud.tidalGenerator * (env_.curTidalStrength * 0.5f));

	AutoHeal(u);

	SlowUpdateCloak(u, false);
	SlowUpdateKamikaze(u, u.fireState >= FIRESTATE_FIREATWILL);

	if (u.IsMobile() && u.mover.progress == MoveProgress::Active) DoSeismicPing(u);

	CalculateTerrainType(u);
	UpdateTerrainType(u);
}

// ---- script-style access ---------------------------------------------------

// LuaSyncedCtrl SetUnitResourceParam: [u|c][u|m][m|e] = unconditional or
// conditional, use or make, metal or energy. The value is per second.
bool Sim::SetUnitResourcing(int unitId, std::string_view name, float value) {
	Unit* u = Find(unitId);
	if (u == nullptr || name.size() < 3 || !(value == value)) return false;
	UnitEconomy& e = u->eco;

	value *= 0.5f;

	SResourcePack* pack = nullptr;
	if (name[0] == 'u' && name[1] == 'u') pack = &e.resourcesUncondUse;
	if (name[0] == 'u' && name[1] == 'm') pack = &e.resourcesUncondMake;
	if (name[0] == 'c' && name[1] == 'u') pack = &e.resourcesCondUse;
	if (name[0] == 'c' && name[1] == 'm') pack = &e.resourcesCondMake;
	if (pack == nullptr) return false;

	if (name[2] == 'm') { pack->metal = value; return true; }
	if (name[2] == 'e') { pack->energy = value; return true; }
	return false;
}

bool Sim::AddUnitResource(int unitId, std::string_view what, float amount) {
	Unit* u = Find(unitId);
	if (u == nullptr || what.empty() || !(amount == amount)) return false;
	amount = std::max(0.0f, amount);
	if (what[0] == 'm') { AddResources(*u, {amount, 0.0f}); return true; }
	if (what[0] == 'e') { AddResources(*u, {0.0f, amount}); return true; }
	return false;
}

bool Sim::UseUnitResource(int unitId, std::string_view what, float amount) {
	Unit* u = Find(unitId);
	if (u == nullptr || what.empty() || !(amount == amount)) return false;
	amount = std::max(0.0f, amount);
	if (what[0] == 'm') return UseResources(*u, {amount, 0.0f});
	if (what[0] == 'e') return UseResources(*u, {0.0f, amount});
	return false;
}

bool Sim::IssueUnitResourceOrder(int unitId, SResourceOrder* order) {
	Unit* u = Find(unitId);
	if (u == nullptr || order == nullptr) return false;
	return IssueResourceOrder(*u, order);
}

// CUnit::TurnIntoNanoframe. `activated` is left as it is, as in Recoil.
bool Sim::TurnIntoNanoframe(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (u->beingBuilt) return true;

	u->beingBuilt = true;
	SetStorage(*u, SResourcePack(0.0f));

	// make sure neighbor extractors update
	if (u->eco.isExtractor) ResetExtraction(*u);
	if (listener_ != nullptr) listener_->UnitReverseBuilt(u->id);   // lane L: eventHandler.UnitReverseBuilt
	return true;
}

bool Sim::FinishUnit(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	FinishedBuilding(*u, false);
	return true;
}

// ---- wind and tidal --------------------------------------------------------

// EnvResourceHandler::LoadWind
void Sim::SetWind(float minStrength, float maxStrength) {
	env_.minWindStrength = std::min(minStrength, maxStrength);
	env_.maxWindStrength = std::max(minStrength, maxStrength);
	if (env_.maxWindStrength <= 0.0f) {
		env_.curWindStrength = 0.0f;
		return;
	}

	// initial wind direction
	float strength = 0.0f;

	do {
		env_.curWindDir.x = rng_.NextFloat();
		env_.curWindDir.y = 0.0f;
		env_.curWindDir.z = rng_.NextFloat();
		strength = env_.curWindDir.Length();
		if (strength > 1e-12f) env_.curWindDir = env_.curWindDir * (1.0f / strength);
	} while (strength == 0.0f);

	env_.curWindVec = env_.curWindDir * ((env_.minWindStrength + env_.maxWindStrength) * 0.5f);
	env_.oldWindVec = env_.curWindVec;
}

// The wind a match starts with (what Spring.GetWind gives before frame 0).
// Recoil draws its direction in LoadWind while the map loads, before the
// match seeds its synced stream; a host that replays a match sets what the
// engine had.
void Sim::SetWindVector(float x, float z) {
	const Vec3 vec(x, 0.0f, z);
	const float length = vec.Length();
	if (length <= 0.0f || env_.maxWindStrength <= 0.0f) return;
	env_.curWindDir = vec * (1.0f / length);
	env_.curWindVec = vec;
	env_.oldWindVec = vec;
	env_.curWindStrength = Clamp(length, env_.minWindStrength, env_.maxWindStrength);
}

void Sim::AddGenerator(Unit& u) {
	std::vector<int>& ids = env_.newGeneratorIDs;
	if (std::find(ids.begin(), ids.end(), u.id) == ids.end()) ids.push_back(u.id);
}

void Sim::DelGenerator(Unit& u) {
	// swap with the last, as Recoil's VectorErase does
	for (std::vector<int>* ids : {&env_.newGeneratorIDs, &env_.allGeneratorIDs}) {
		const auto it = std::find(ids->begin(), ids->end(), u.id);
		if (it == ids->end()) continue;
		*it = ids->back();
		ids->pop_back();
		return;
	}
}

// EnvResourceHandler::Update, once per frame after the unit update. Every
// WIND_UPDATE_RATE + 1 frames a new target is drawn; in between the wind
// vector eases from the old target to the new one, and the strength is its
// length clamped to the map's range.
void Sim::UpdateEnvResources() {
	// zero-strength wind does not need updates
	if (env_.maxWindStrength <= 0.0f) return;

	if (env_.windDirTimer == 0) {
		env_.oldWindVec = env_.curWindVec;
		env_.newWindVec = env_.oldWindVec;

		float newStrength = 0.0f;

		do {
			env_.newWindVec.x -= (rng_.NextFloat() - 0.5f) * env_.maxWindStrength;
			env_.newWindVec.z -= (rng_.NextFloat() - 0.5f) * env_.maxWindStrength;
			newStrength = env_.newWindVec.Length();
		} while (newStrength == 0.0f);

		// normalize and clamp s.t. minWindStrength <= strength <= maxWindStrength
		env_.newWindVec = env_.newWindVec / newStrength;
		newStrength = Clamp(newStrength, env_.minWindStrength, env_.maxWindStrength);
		env_.newWindVec = env_.newWindVec * newStrength;
	}

	// smoothstep(0, 1, t)
	const float t = Clamp(float(env_.windDirTimer) / float(WIND_UPDATE_RATE), 0.0f, 1.0f);
	const float mod = t * t * (3.0f - 2.0f * t);

	// blend between old & new wind directions
	env_.curWindVec = Mix(env_.oldWindVec, env_.newWindVec, mod);
	const float len = env_.curWindVec.Length();
	if (len > 1e-12f) env_.curWindVec = env_.curWindVec * (1.0f / len);
	env_.curWindStrength = Clamp(len, env_.minWindStrength, env_.maxWindStrength);

	env_.curWindDir = env_.curWindVec;
	env_.curWindVec = env_.curWindDir * env_.curWindStrength;

	// update generators every modInfo.windChangeReportPeriod frames (BAR keeps
	// the engine's default, WIND_UPDATE_RATE): their scripts' SetSpeed and
	// SetDirection, which in BAR's wind generators draw from the synced stream
	if ((frame_ % WIND_UPDATE_RATE) == 0) {
		for (const int unitID : env_.allGeneratorIDs) {
			if (Unit* generator = Find(unitID)) UpdateWind(*generator, env_.curWindDir.x, env_.curWindDir.z, env_.curWindStrength);
		}
	}

	// needs to be done immediately to rotate the generator according to the wind direction correctly
	for (const int unitID : env_.newGeneratorIDs) {
		// make newly added generators point in direction of wind
		if (Unit* generator = Find(unitID)) UpdateWind(*generator, env_.curWindDir.x, env_.curWindDir.z, env_.curWindStrength);
		env_.allGeneratorIDs.push_back(unitID);
	}
	env_.newGeneratorIDs.clear();

	env_.windDirTimer = (env_.windDirTimer + 1) % (WIND_UPDATE_RATE + 1);
}

// ---- state hash ------------------------------------------------------------

void Sim::HashEconomy(StateSink& sink) const {
	sink.Put(uint32_t(teams_.size()));
	for (const Team& t : teams_) {
		sink.Put(t.teamNum,
		         uint32_t(t.active) | (uint32_t(t.isDead) << 1),
		         t.incomeMultiplier,
		         t.maxUnits,
		         t.res.metal, t.res.energy, t.resStorage.metal, t.resStorage.energy,
		         t.resPull.metal, t.resPull.energy, t.resPrevPull.metal, t.resPrevPull.energy,
		         t.resIncome.metal, t.resIncome.energy, t.resPrevIncome.metal, t.resPrevIncome.energy,
		         t.resExpense.metal, t.resExpense.energy, t.resPrevExpense.metal, t.resPrevExpense.energy,
		         t.resShare.metal, t.resShare.energy, t.resDelayedShare.metal, t.resDelayedShare.energy);
		sink.Put(t.resSent.metal, t.resSent.energy, t.resPrevSent.metal, t.resPrevSent.energy,
		         t.resReceived.metal, t.resReceived.energy, t.resPrevReceived.metal, t.resPrevReceived.energy,
		         t.resPrevExcess.metal, t.resPrevExcess.energy);
		if (EngineAtLeast(kEngine2026_09_03)) sink.Put(t.resExcessThisFrame.metal, t.resExcessThisFrame.energy);
		const TeamStatistics& ts = t.CurrentStats();
		sink.Put(uint32_t(t.statHistory.size()), uint32_t(t.nextHistoryEntry), uint32_t(ts.frame));
		for (const float v : {ts.metalUsed, ts.energyUsed, ts.metalProduced, ts.energyProduced, ts.metalExcess, ts.energyExcess, ts.metalReceived,
		                      ts.energyReceived, ts.metalSent, ts.energySent, ts.damageDealt, ts.damageReceived}) sink.Put(v);
		for (const int v : {ts.unitsProduced, ts.unitsDied, ts.unitsReceived, ts.unitsSent, ts.unitsCaptured, ts.unitsOutCaptured, ts.unitsKilled}) sink.Put(uint32_t(v));
	}
	sink.Count(unitTrapChecks_.size());
	for (const int object : unitTrapChecks_) sink.Put(object);
	// (a decided match; nothing is added before that, so earlier hashes stand)
	if (gameResult_.over) {
		sink.Put(gameResult_.frame,
		         uint32_t(gameResult_.winningAllyTeams.size()));
		for (const int a : gameResult_.winningAllyTeams) sink.Put(a);
	}

	for (const int id : active_) {
		const Unit& u = units_[size_t(id)];
		const UnitEconomy& e = u.eco;
		sink.Put(u.id);
		sink.Put(uint32_t(u.activated) | (uint32_t(u.isDead) << 1) | (uint32_t(u.deathScriptFinished) << 2)
		      | (uint32_t(u.beingBuilt) << 3) | (uint32_t(e.isExtractor) << 4));
		sink.Put(e.resourcesCondUse.metal, e.resourcesCondUse.energy, e.resourcesCondMake.metal, e.resourcesCondMake.energy,
		         e.resourcesUncondUse.metal, e.resourcesUncondUse.energy, e.resourcesUncondMake.metal, e.resourcesUncondMake.energy,
		         e.resourcesUse.metal, e.resourcesUse.energy, e.resourcesMake.metal, e.resourcesMake.energy,
		         e.resourcesUseI.metal, e.resourcesUseI.energy, e.resourcesMakeI.metal, e.resourcesMakeI.energy,
		         e.resourcesUseOld.metal, e.resourcesUseOld.energy, e.resourcesMakeOld.metal, e.resourcesMakeOld.energy,
		         e.storage.metal, e.storage.energy, e.harvestStorage.metal, e.harvestStorage.energy, e.harvested.metal, e.harvested.energy,
		         e.metalExtract, e.extractionRange, e.extractionDepth);
		// the extraction map is the sum of these claims
		sink.Put(uint32_t(e.metalAreaOfControl.size()));
		for (const MetalSquareOfControl& sq : e.metalAreaOfControl) { sink.Put(sq.x, sq.z, sq.extractionDepth); }
		sink.Put(uint32_t(e.neighbours.size()));
		for (const int n : e.neighbours) sink.Put(n);
	}
	sink.Put(uint32_t(unitsToBeRemoved_.size()));
	for (const int id : unitsToBeRemoved_) sink.Put(id);

	sink.U64(metalMapEdits_);
	sink.Put(maxExtractionRange_,
	         rules_.extractorRadius);

	sink.Put(env_.curTidalStrength, env_.curWindStrength,
	         env_.minWindStrength, env_.maxWindStrength,
	         env_.curWindDir, env_.curWindVec, env_.newWindVec, env_.oldWindVec,
	         env_.windDirTimer,
	         uint32_t(env_.allGeneratorIDs.size()));
	for (const int id : env_.allGeneratorIDs) sink.Put(id);
	sink.Put(uint32_t(env_.newGeneratorIDs.size()));
	for (const int id : env_.newGeneratorIDs) sink.Put(id);

}

}  // namespace barsim
