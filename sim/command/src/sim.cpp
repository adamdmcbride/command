// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// World state, orders and the frame step. Ground movement itself lives in
// ground_move.cpp.
#include "commandsim/sim.h"
#include "commandsim/fnv.h"
#include "commandsim/profile.h"

#include <algorithm>

namespace commandsim {

namespace {

struct Hasher {
	uint64_t h = FNV_OFFSET;   // FNV-1a (fnv.h)
	void Bytes(const void* data, size_t n) {
		// (nearly always one word)
		if (n == 4) { uint32_t v; std::memcpy(&v, data, 4); h = FnvWord(h, v); } else h = FnvBytes(h, data, n);
	}
	void U32(uint32_t v) { Bytes(&v, sizeof v); }
	void I32(int32_t v) { Bytes(&v, sizeof v); }
	void F32(float v) { U32(HashBits(v)); }
	void V3(const Vec3& v) { F32(v.x); F32(v.y); F32(v.z); }
};

}  // namespace

bool Sim::Init(Map map, DefTable defs, std::string& error) {
	if (!map.Valid() || map.mapx < 4 || map.mapy < 4) { error = "sim: map is empty or too small"; return false; }
	if (map.corner.size() != size_t(map.mapx + 1) * size_t(map.mapy + 1)) { error = "sim: map heights do not match its size"; return false; }
	InitHeadingTable();
	map_ = std::move(map);
	defs_ = std::move(defs);
	rules_ = RulesForMap(map_);
	defs_.ApplyModRules(rules_);
	path_.Init(&map_, &rules_);
	// built on the bare terrain, as in Recoil: structures and features are
	// worked in afterwards through TerrainChange
	pathLayers_.Init(&map_, &defs_, &rules_, &path_);
	pathingFinalized_ = false;
	ownerSource_.sim = this;
	pathManager_.Init(&pathLayers_, &map_, &defs_, &rules_, &path_, &ownerSource_);
	units_.clear();
	// units hold references to each other's slots while one is being created
	// (a builder starting a build), so the table never moves
	units_.reserve(MAX_UNITS);
	active_.clear();
	// Step() walks this list while a builder that arrives at its site creates
	// the unit under construction (UpdatePreCollisions -> ExecuteBuildCmd ->
	// CreateNanoframe), so it must never move either
	active_.reserve(MAX_UNITS);
	allyOfTeam_.clear();
	unitIdPool_.Clear();
	yardmapStatus_.assign(size_t(map_.mapx) * size_t(map_.mapy), 0);
	blockingCells_.clear();
	unitEvents_.clear();
	factoryEvents_.clear();
	heightMapUpdated_ = false;
	heightMapEdits_ = 0;
	slowUpdateCursor_ = 0;
	frame_ = -1;
	stepped_ = false;
	features_.clear();
	featureIndex_.clear();
	featureCrushEvents_.clear();
	featureMoveEvents_.clear();
	updateFeatures_.clear();
	updatingFeatures_ = false;
	featureRevision_ = 0;
	nextFeatureId_ = 0;
	dyingFeatures_ = 0;
	rng_.SetSeed(SyncedRNG::DEFAULT_SEED);
	// economy: no teams yet, no metal, no wind
	teams_.clear();
	metalMap_.Init(map_.hmapx, map_.hmapy, {});
	metalMapEdits_ = 0;
	env_ = EnvResourceState();
	maxExtractionRange_ = 0.0f;
	unitsToBeRemoved_.clear();
	InitQuadField();
	generalMoveUnits_.clear();
	smoothGround_.Init(&map_, rules_.smoothMeshResDivider, rules_.smoothMeshSmoothRadius, rules_.enableSmoothMesh);
	// unit scripts: none yet; the script library, if any, stays
	scriptHost_.sim = this;
	scripts_.Init(&scriptHost_);
	scripts_.SetWorkers(&workers_);
	pathLayers_.SetWorkers(&workers_);
	pathManager_.SetWorkers(&workers_);
	ready_ = true;
	return true;
}

// PathManager reads object->pos, object->team and object->objectUsable
// (which nothing in Recoil ever clears, so it means "still exists").
bool Sim::OwnerSource::GetOwnerInfo(int ownerId, qtpfs::OwnerInfo& out) const {
	const Unit* u = sim->GetUnit(ownerId);
	if (u == nullptr) return false;
	out.pos = u->pos;
	out.team = u->team;
	out.objectUsable = true;
	return true;
}

// A push-resistant unit standing still is on the blocking map; Recoil's raw
// search skips the collider itself.
void Sim::OwnerSource::BeginOwnerRawSearch(int ownerId) {
	const Unit* u = sim->GetUnit(ownerId);
	if (u != nullptr) sim->BlockSelf(*u, -1);
}

void Sim::OwnerSource::EndOwnerRawSearch(int ownerId) {
	const Unit* u = sim->GetUnit(ownerId);
	if (u != nullptr) sim->BlockSelf(*u, +1);
}

void Sim::BlockSelf(const Unit& u, int delta) {
	if (!u.blocksAsStructure || u.moveDef == nullptr) return;
	path_.BlockSquares(u.blockSx, u.blockSz, u.xsize, u.zsize, delta, u.blockedUnderWater);
}

void Sim::GetUnitPathWayPoints(int unitId, std::vector<Vec3>& points) const {
	points.clear();
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || u->moveDef == nullptr || u->mover.pathID == 0) return;
	std::vector<int> starts;
	pathManager_.GetPathWayPoints(u->mover.pathID, points, starts);
}

void Sim::FinalizePathing() {
	pathingFinalized_ = true;
	if (pathLayers_.Valid()) pathLayers_.PostFinalizeRefresh();
}

bool Sim::SetAllyTeam(int team, int allyTeam) {
	if (team < 0 || team > 255 || allyTeam < 0 || allyTeam > 255) return false;
	for (int id : active_) {
		if (units_[size_t(id)].team == team) return false;
	}
	if (allyOfTeam_.empty()) {
		allyOfTeam_.resize(256);
		for (int i = 0; i < 256; ++i) allyOfTeam_[size_t(i)] = i;
	}
	allyOfTeam_[size_t(team)] = allyTeam;
	return true;
}

bool Sim::SetStartFrame(int frame) {
	if (!ready_ || stepped_ || frame < 0) return false;
	frame_ = frame - 1;
	return true;
}

// See sim.h. Step()'s frame counting, pathManager->Update() and
// featureHandler.Update(), with nothing in between.
bool Sim::AdvanceIdleFrames(int frames) {
	if (!ready_ || stepped_ || frames < 0) return false;
	if (!pathingFinalized_) FinalizePathing();
	for (int i = 0; i < frames; ++i) {
		++frame_;
		pathManager_.SetFrameNum(frame_);
	// CGame::SimFrame: eventHandler.GameFrame(gs->frameNum) comes before
	// anything is simulated
	if (listener_ != nullptr) { inFrameStart_ = true; listener_->GameFrame(frame_); inFrameStart_ = false; }
		UpdateHeightBounds();
		pathManager_.Update(frame_);
		UpdateFeatures();
		// (line of sight runs in these frames as in any other)
		UpdateUnitLosStates();
		LosUpdate();
	}
	return true;
}

Unit* Sim::Find(int unitId) {
	if (unitId < 0 || unitId >= int(units_.size())) return nullptr;
	Unit& u = units_[size_t(unitId)];
	return u.id == unitId ? &u : nullptr;
}

const Unit* Sim::GetUnit(int unitId) const {
	if (unitId < 0 || unitId >= int(units_.size())) return nullptr;
	const Unit& u = units_[size_t(unitId)];
	return u.id == unitId ? &u : nullptr;
}

std::vector<int> Sim::UnitIds() const {
	std::vector<int> ids = active_;
	std::sort(ids.begin(), ids.end());
	return ids;
}

bool Sim::SetUnitIdPool(uint64_t seed, uint32_t drawsBefore) {
	if (!ready_ || !active_.empty()) return false;
	PCG32 rng;
	rng.seed(seed);
	for (uint32_t i = 0; i < drawsBefore; ++i) rng.next();
	unitIdPool_.Clear();
	unitIdPool_.Expand(RECOIL_MAX_UNITS, rng);
	// CGame::LoadSimulation: featureHandler.Init() comes right after
	// unitHandler.Init() and draws its own permutation (MAX_FEATURES = 32000)
	// from the same generator; new features (wrecks) get their ids from it
	featureIdPool_.Clear();
	featureIdPool_.Expand(32000, rng);
	for (const Feature& f : features_) {
		if (f.id < 32000 && featureIdPool_.HasID(uint32_t(f.id))) featureIdPool_.ReserveID(uint32_t(f.id));
	}
	// (CProjectileHandler::Init seeds its free ids in order, without drawing)
	return true;
}

int Sim::CreateUnit(int unitDefId, int team, float x, float z, int16_t heading, std::string* error, int requestedId) {
	auto fail = [&](const char* why) { if (error) *error = why; return -1; };
	if (!ready_) return fail("sim not initialised");
	const UnitDef* ud = defs_.Find(unitDefId);
	if (ud == nullptr) return fail("unknown unit definition");
	if (!(x == x) || !(z == z)) return fail("position is not a number");
	// a structure stands along the map axes: its facing is the nearest quarter turn
	int facing = 0;
	if (ud->moveDef < 0) facing = int((uint16_t(heading) + 8192u) >> 14) & 3;
	return CreateUnitInternal(ud, team, Vec3(x, 0.0f, z), true, heading, facing, error, requestedId, false, -1);
}

int Sim::CreateUnitAt(int unitDefId, int team, const Vec3& pos, int16_t heading, std::string* error, int requestedId) {
	auto fail = [&](const char* why) { if (error) *error = why; return -1; };
	if (!ready_) return fail("sim not initialised");
	const UnitDef* ud = defs_.Find(unitDefId);
	if (ud == nullptr) return fail("unknown unit definition");
	if (!(pos.x == pos.x) || !(pos.y == pos.y) || !(pos.z == pos.z)) return fail("position is not a number");
	// (CUnit::buildFacing: of any unit; a footprint that is no square turns with it)
	const int facing = int((uint16_t(heading) + 8192u) >> 14) & 3;
	return CreateUnitInternal(ud, team, pos, false, heading, facing, error, requestedId, false, -1);
}

// CUnitLoader::LoadUnit: CUnit::PreInit, then CUnit::PostInit. `posOnGround`
// puts the unit on the terrain at (x, z); a unit under construction is created
// at its build position instead, height included.
int Sim::CreateUnitInternal(const UnitDef* ud, int team, const Vec3& pos, bool posOnGround, int16_t heading, int facing,
                            std::string* error, int requestedId, bool beingBuilt, int builderId) {
	auto fail = [&](const char* why) { if (error) *error = why; return -1; };
	if (!ready_) return fail("sim not initialised");
	if (team < 0 || team > 255) return fail("team out of range");

	int id = -1;
	if (requestedId >= 0) {
		if (requestedId >= MAX_UNITS) return fail("requested unit id is too large");
		if (size_t(requestedId) < units_.size() && units_[size_t(requestedId)].id != -1) return fail("requested unit id is in use");
		if (unitIdPool_.Initialized()) {
			if (requestedId >= RECOIL_MAX_UNITS || !unitIdPool_.HasID(uint32_t(requestedId))) return fail("requested unit id is not free in the id pool");
			unitIdPool_.ReserveID(uint32_t(requestedId));
		}
		if (size_t(requestedId) >= units_.size()) units_.resize(size_t(requestedId) + 1);
		id = requestedId;
	} else if (unitIdPool_.Initialized()) {
		// Recoil's order: the next id of the shuffled pool
		if (unitIdPool_.IsEmpty()) return fail("unit limit reached");
		id = int(unitIdPool_.ExtractID());
		if (size_t(id) >= units_.size()) units_.resize(size_t(id) + 1);
	} else {
		// lowest free id, so ids are reproducible
		for (size_t i = 0; i < units_.size(); ++i) {
			if (units_[i].id == -1) { id = int(i); break; }
		}
		if (id == -1) {
			if (units_.size() >= size_t(MAX_UNITS)) return fail("unit limit reached");
			id = int(units_.size());
			units_.emplace_back();
		}
	}

	Unit& u = units_[size_t(id)];
	u = Unit();
	u.id = id;
	u.team = team;
	u.allyTeam = allyOfTeam_.empty() ? team : allyOfTeam_[size_t(team)];
	u.def = ud;
	u.radius = ud->radius;
	u.moveDef = (ud->moveDef >= 0) ? &defs_.moveDefs[size_t(ud->moveDef)] : nullptr;
	u.buildFacing = facing;
	u.xsize = ((facing & 1) == 0) ? ud->xsize : ud->zsize;
	u.zsize = ((facing & 1) == 1) ? ud->xsize : ud->zsize;
	// CGroundMoveType: "Override the unit size, it should match the MoveDef's
	// to avoid conflicts elsewhere in the code."
	if (u.moveDef != nullptr) {
		u.xsize = u.moveDef->xsize;
		u.zsize = u.moveDef->zsize;
	}
	u.isAir = ud->IsAirUnit();
	// UnitDef::IsImmobileUnit
	u.immobile = ud->isImmobile || !u.IsMobile();
	u.buildeeRadius = (ud->buildeeBuildRadius >= 0.0f) ? ud->buildeeBuildRadius : u.radius;
	u.lastNanoAdd = frame_;
	u.pos = Vec3(Clamp(pos.x, 0.0f, map_.MaxX()), pos.y, Clamp(pos.z, 0.0f, map_.MaxZ()));
	u.heading = heading;
	u.beingBuilt = beingBuilt;
	// (a unit under construction keeps CSolidObject's default mass)
	u.mass = beingBuilt ? 1e5f : ud->mass;
	u.maxHealth = ud->health;
	u.health = beingBuilt ? 0.1f : ud->health;
	// (CUnit::buildProgress is 0 until FinishedBuilding, also for a unit that is
	// created finished: its script's Create reads BUILD_PERCENT_LEFT as 100)
	u.buildProgress = 0.0f;
	// CUnit::PreInit: sensor parameters, losStatus for its own ally team (unit_los.cpp)
	InitUnitLos(u);

	if (u.moveDef != nullptr) {
		GroundMover& m = u.mover;
		m.maxSpeed = m.maxWantedSpeed = m.maxSpeedDef = ud->speed / float(GAME_SPEED);
		m.pushResistant = ud->pushResistant;
		m.maxReverseSpeed = ud->rSpeed / float(GAME_SPEED);
		// turn rate must fit a signed 16-bit heading delta
		m.turnRate = Clamp(ud->turnRate, 1.0f, float(CIRCLE_DIVS) * 0.5f - 1.0f);
		// (mix: 0.333 + (0.033 - 0.333), not 0.033, for a ship)
		m.turnAccel = m.turnRate * Mix(0.333f, 0.033f, float(u.moveDef->speedModClass == MoveDef::Ship));
		m.accRate = std::max(0.01f, ud->maxAcc);
		m.decRate = std::max(0.01f, ud->maxDec);
		m.ownerRadius = u.moveDef->FootprintMinExteriorRadius();
		m.canReverse = ud->rSpeed > 0.0f;

		// rough turn radius at full speed decides how early queued moves hand over
		const float turnFrames = float(CIRCLE_DIVS) / std::max(ud->turnRate, 1.0f);
		const float staticTurnRadius = (m.maxSpeed * turnFrames) / TWOPI;
		m.cancelDistanceSq = Clamp(Square(staticTurnRadius + float(SQUARE_SIZE << 1)), 1024.0f, 2048.0f);
	}
	// GeneralMoveSystem's storage: aircraft and structures
	if (u.moveDef == nullptr) GeneralMoveConnect(id);
	// CUnit::PreInit: the mover (and its draw) comes before the command AI
	if (u.isAir) {
		if (posOnGround) u.pos.y = GroundHeight(u, u.pos);
		InitAirMover(u);
	}
	// CUnit::PostInit: a unit whose definition names no move state takes its
	// builder's (else CUnit's default, manoeuvre); the fire state likewise,
	// from a factory only
	if (ud->canMove || u.IsMobile() || ud->isBuilder) {
		if (ud->moveState <= MOVESTATE_NONE) {
			if (const Unit* builder = GetUnit(builderId)) u.moveState = builder->moveState;
		} else {
			u.moveState = ud->moveState;
		}
	} else {
		// CCommandAI::CCommandAI: a unit without the move-state order (it
		// neither moves nor builds) is on hold position
		u.moveState = MOVESTATE_HOLDPOS;
	}
	if (ud->canFireControl && (ud->canKamikaze || ud->numWeapons > 0 || ud->isFactory)) {
		if (ud->fireState <= FIRESTATE_NONE) {
			const Unit* builder = GetUnit(builderId);
			if (builder != nullptr && builder->def->isFactory) u.fireState = builder->fireState;
		} else {
			u.fireState = ud->fireState;
		}
	}
	if (ud->isBuilder && !ud->isFactory) InitBuilder(u);
	if (ud->isFactory) InitFactory(u);
	// CMobileCAI::CMobileCAI (CUnit::PreInit -> CUnitLoader::NewCommandAI): the
	// side a unit circles its target on, the first draw of every unit whose
	// order logic is a CMobileCAI, CBuilderCAI or CAirCAI (everything but
	// factories and structures that do not build)
	if (!ud->isFactory && (ud->isBuilder || u.moveDef != nullptr || ud->canFly)) u.cai.moveDir = (rng_.NextFloat() > 0.5f);

	if (posOnGround) u.pos.y = GroundHeight(u, u.pos);
	// (the physical state is "on ground" until the first update, also for a
	// ship: its mid and aim position start from the tilt of the sea floor)
	UpdateDirVectors(u, !ud->upright && u.IsMobile());
	u.mover.flatFrontDir = u.frontdir.Flat().Normalized2D();
	u.mover.oldPos = u.pos;
	u.mover.goalPos = u.isAir ? u.pos : u.pos.Flat();
	u.cai.lastUserGoal = u.pos;

	// structures block the ground they stand on (by their yardmap); so does
	// a push-resistant unit until it moves
	u.solidObjects = u.def->collidable;
	if (!u.IsMobile() || u.mover.pushResistant) BlockStructure(u, +1);
	// a mobile unit stands on the blocking map where it was created
	// (CUnit::PostInit: Block()), until a slow update finds it elsewhere
	if (u.IsMobile()) {
		u.oldSlowUpdatePos = u.pos;
		u.mapSquare = std::clamp(ToInt(u.pos.x) / SQUARE_SIZE, 0, map_.mapx - 1) + std::clamp(ToInt(u.pos.z) / SQUARE_SIZE, 0, map_.mapy - 1) * map_.mapx;
		MobileBlock(u);
	}
	UpdatePhysicalState(u, 0.1f);
	u.oldCollisionUpdatePos = u.pos;
	MovedUnit(u);
	active_.push_back(id);
	GroundMoveConnect(u);
	// CUnit::PostInit: CWeaponLoader::LoadWeapons, then script->Create()
	// (no-op without a script library)
	LoadWeapons(u);
	InitUnitCombat(u);
	CreateUnitScript(u);
	// (stand-in for a Lua-scripted builder: its script.Create)
	if (u.builder.luaStandIn && scripts_.GetScript(u.id) != nullptr) LuaArmCreate(u);
	UpdateTerrainType(u);
	// CUnit::PostInit: UpdatePosErrorParams(true, true), after script->Create()
	UpdatePosErrorParams(u, true, true);
	// (then what floats and is in water is put on it)
	if (!posOnGround && !beingBuilt && u.inWater && (u.moveDef != nullptr ? u.moveDef->FloatOnWater() : ud->floatOnWater)) {
		UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * (std::max(map_.HeightReal(u.pos.x, u.pos.z), -ud->waterline) - u.pos.y));
	}
	InitUnitEconomy(u);
	TeamRef(u.team).CurrentStats().unitsProduced++;   // CTeam::AddUnit

	UnitEvent ev;
	ev.type = UnitEvent::Created;
	ev.frame = frame_;
	ev.id = id;
	ev.defId = ud->id;
	ev.team = team;
	ev.pos = u.pos;
	ev.facing = facing;
	ev.builder = builderId;
	unitEvents_.push_back(ev);
	if (listener_ != nullptr) {
		listener_->OnUnitEvent(ev);
		// (a gadget may have destroyed it in UnitCreated)
		if (Find(id) == nullptr) return id;
	}
	if (barStockpile_) CommandStockpileUnitCreated(units_[size_t(id)]);

	// a unit created finished switches on if its definition says so and its
	// storage joins the team's (CUnit::PostInit -> FinishedBuilding); one
	// under construction waits for its last build step
	if (!beingBuilt) FinishedBuilding(units_[size_t(id)], true);
	return id;
}

// CGroundMoveType::Connect / Disconnect
void Sim::GroundMoveConnect(const Unit& u) {
	if (u.moveDef != nullptr) groundMoveOrder_.push_back(u.id);
}

void Sim::GroundMoveDisconnect(int unitId) {
	const auto it = std::find(groundMoveOrder_.begin(), groundMoveOrder_.end(), unitId);
	if (it == groundMoveOrder_.end()) return;
	*it = groundMoveOrder_.back();
	groundMoveOrder_.pop_back();
}

std::vector<Sim::UnitEvent> Sim::TakeUnitEvents() {
	std::vector<UnitEvent> out;
	out.swap(unitEvents_);
	return out;
}

std::vector<Sim::FactoryEvent> Sim::TakeFactoryEvents() {
	std::vector<FactoryEvent> out;
	out.swap(factoryEvents_);
	return out;
}

bool Sim::DestroyUnit(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	TeamRef(u->team).CurrentStats().unitsDied++;   // CTeam::RemoveUnit
	// (a unit that was killed first has had its event: eventHandler.UnitDestroyed
	// fires when it dies, two frames before it is deleted)
	if (!u->isDead) {
		UnitEvent ev;
		ev.type = UnitEvent::Destroyed;
		ev.frame = frame_;
		ev.id = unitId;
		ev.defId = u->def->id;
		ev.team = u->team;
		ev.pos = u->pos;
		ev.facing = u->buildFacing;
		unitEvents_.push_back(ev);
		if (listener_ != nullptr) listener_->OnUnitEvent(ev);
	}
	// a builder that dies lets go of what it was working on
	if (u->def->isBuilder && !u->def->isFactory) StopBuild(*u, false);
	// CBuilderCAI::~CBuilderCAI
	reclaimers_.erase(unitId);
	featureReclaimers_.erase(unitId);
	resurrecters_.erase(unitId);
	// extraction area back to the map, storage off the team
	ReleaseUnitEconomy(*u);
	// the unit's script and its threads go with it (CCobInstance::~CCobInstance)
	scripts_.DestroyScript(unitId);
	GeneralMoveDisconnect(unitId);
	if (u->moveDef != nullptr) DeleteUnitPaths(*u);
	BlockStructure(*u, -1);
	RemoveUnitFromQuads(*u);
	const auto it = std::find(active_.begin(), active_.end(), unitId);
	if (it != active_.end()) {
		const size_t index = size_t(it - active_.begin());
		active_.erase(it);
		if (index < slowUpdateCursor_) --slowUpdateCursor_;
	}
	TransportUnitDeleted(*u);
	if (u->scriptMoveCtrl) --scriptMoveUnits_;
	GroundMoveDisconnect(unitId);
	LosUnitDeleted(*u);
	RemoveInterceptorWeapons(unitId);
	for (Weapon& w : u->weapons) {
		if (!w.shieldQuads.empty()) ShieldRemoveRepulser(*u, w);
	}
	barStockpileTarget_.erase(unitId);
	*u = Unit();
	// the id goes back to the pool, to be used again only when all others were
	if (unitIdPool_.Initialized() && unitId < RECOIL_MAX_UNITS) unitIdPool_.FreeID(uint32_t(unitId), true);
	// CObject::~CObject: whoever depended on the unit hears of it now, with
	// the unit already gone
	AirDependentDied(unitId);
	BuilderDependentDied(unitId, -1);
	FactoryDependentDied(unitId);
	CommandDependentDied(unitId);
	// weapons that aimed at it, units ordered to attack it, its attackers' memory
	WeaponDependentDied(unitId);
	return true;
}

void Sim::SlowUpdateUnits() {
	// every unit gets one slow update per 15 frames, spread across them
	if ((frame_ % UNIT_SLOWUPDATE_RATE) == 0) slowUpdateCursor_ = 0;
	const size_t first = slowUpdateCursor_;
	const size_t logicalCount = active_.size() / UNIT_SLOWUPDATE_RATE + 1;
	for (size_t n = 0; n < logicalCount && slowUpdateCursor_ < active_.size(); ++n) {
		const int id = active_[slowUpdateCursor_++];
		Unit& u = units_[size_t(id)];
		// orders, movement, then resources; structures too (economy.cpp)
		SlowUpdateUnit(u);
		// CUnitHandler::SlowUpdateUnits: unit->SlowUpdateWeapons() follows
		SlowUpdateWeapons(u);
	}
	for (size_t n = first; n < slowUpdateCursor_ && n < active_.size(); ++n) {
		Unit& u = units_[size_t(active_[n])];
		if (!u.isDead) UpdateModelBounds(u);
	}
}

void Sim::Step() {
	if (!ready_) return;
	COMMANDSIM_FRAME_MARK();
	COMMANDSIM_ZONE("Sim::Step");
	COMMANDSIM_PHASES("GameFrame");
	if (listener_ != nullptr) listener_->BetweenFrames();
	++frame_;
	if (!stepped_) {
		// A match picked up mid-way (SetStartFrame): the slow-update round is
		// where Recoil's is on this frame, not at its start.
		const size_t perFrame = active_.size() / UNIT_SLOWUPDATE_RATE + 1;
		slowUpdateCursor_ = std::min(active_.size(), size_t(frame_ % UNIT_SLOWUPDATE_RATE) * perFrame);
	}
	stepped_ = true;
	if (!pathingFinalized_) FinalizePathing();
	pathManager_.SetFrameNum(frame_);
	// CGame::SimFrame: eventHandler.GameFrame(gs->frameNum) comes before
	// anything is simulated
	if (listener_ != nullptr) { inFrameStart_ = true; listener_->GameFrame(frame_); inFrameStart_ = false; }
	// (stand-in for Command's unit_dgun_behaviour: gadget:GameFrame)
	if (barDgun_ && !barDgunRows_.empty() && CommandDgunActive()) CommandDgunGameFrame();
	if (keepFrameStartProjectiles_) frameStartProjectiles_ = projectiles_;
	if (frameStartHook_) frameStartHook_();

	// (stand-in for Lua-scripted builders: the Lua script framework's GameFrame,
	// in which sleeping script threads wake)
	if (scripts_.HasLibrary()) {
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.luaStandIn) LuaArmGameFrame(u);
		}
	}

	COMMANDSIM_PHASE("explosions, map damage");
	// scripts run before the simulation in a frame; fallen trees go here
	RemoveDyingFeatures();

	// CGame::SimFrame: helper->Update() (explosion damage whose shock front
	// arrives now), then mapDamage->Update() (craters sink a step)
	HelperUpdate();
	// readMap->Update(): also clears the "heights changed" flag that lets
	// RecalcArea work, every 30 frames
	UpdateHeightBounds();
	// smoothGround.UpdateSmoothMesh() is between the two
	smoothGround_.UpdateSmoothMesh(frame_);
	MapDamageUpdate();

	// CUnitHandler::Update: units that died last frame are deleted first
	DeleteUnits();

	COMMANDSIM_PHASE("ground movement");
	// Same phase order as Recoil's ground move system, each phase over all
	// units before the next begins.
	UpdateTraversalPlans();
	for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		Unit& u = units_[size_t(groundMoveOrder_[i])];
		if (u.moveDef && u.mover.headingEvent) {
			ChangeHeading(u, u.mover.headingEventTarget);
			u.mover.headingEvent = false;
		}
	}
	// (the ChangeMainHeadingEvent view: a unit that wants to stop keeps its
	// heading, or turns its first weapon onto what it was told to point at)
	for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		Unit& u = units_[size_t(groundMoveOrder_[i])];
		if (u.moveDef && u.mover.mainHeadingEvent) {
			SetMainHeading(u);
			u.mover.mainHeadingEvent = false;
		}
	}
	for (int id : active_) { Unit& u = units_[size_t(id)]; if (u.moveDef) UpdateUnitPosition(u); }
	// (newest first: see groundMoveOrder_)
	for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		if (i < groundMoveOrder_.size()) UpdatePreCollisions(units_[size_t(groundMoveOrder_[i])]);
	}
	COMMANDSIM_PHASE("collisions");
	// every unit works out its pushes from the same positions, then all move
	HandleAllObjectCollisions();
	ProcessFeatureCrushEvents();
	ProcessFeatureMoveEvents();
	for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		if (i < groundMoveOrder_.size()) UpdateMover(units_[size_t(groundMoveOrder_[i])]);
	}
	COMMANDSIM_PHASE("aircraft, script movement");
	// GeneralMoveSystem::Update: aircraft
	UpdateAirUnits();
	// units a script moves (Spring.MoveCtrl: CScriptMoveType::Update)
	if (scriptMoveUnits_ > 0) {
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (!u.scriptMoveCtrl) continue;
			// (CScriptMoveType::Update: owner->Move(gravVec + velVec, true)
			// takes midPos and aimPos along; nothing computes them anew)
			const Vec3 mid = UnitMidPos(u), aim = UnitAimPos(u), vel = u.scriptVel;
			UpdateScriptMove(u);
			u.cs.midPos = mid + vel;
			u.cs.aimPos = aim + vel;
			u.cs.midAimSyncPos = u.pos;
		}
	}
	// UnitTrapCheckSystem::Update
	UpdateUnitTrapChecks();

	// dead units are queued for deletion after the movement update; they
	// still get this frame's slow update if it is their turn
	QueueDeleteUnits();
	COMMANDSIM_PHASE("unit LOS states");
	// CUnitHandler::UpdateUnitLosStates: what every ally team knows of every unit
	UpdateUnitLosStates();
	COMMANDSIM_PHASE("slow updates");
	SlowUpdateUnits();
	COMMANDSIM_PHASE("units");

	// CUnitHandler::UpdateUnits: unit->Update() (a builder works on its target
	// here), then the unit's quad cells. Units created meanwhile wait a frame.
	for (size_t i = 0, n = active_.size(); i < n && i < active_.size(); ++i) {
		Unit& u = units_[size_t(active_[i])];
		if (u.def->isBuilder && !u.def->isFactory) UpdateBuilder(u);
		if (u.def->isFactory) UpdateFactory(u);
		// CUnit::Update
		UpdatePhysicalState(u, 0.1f);
		UpdatePosErrorParams(u, true, false);
		UpdateUnitCombat(u);
		if (u.IsMobile()) UpdateCollisionMap(u);
	}
	COMMANDSIM_PHASE("weapons");
	// CUnitHandler::UpdateUnitWeapons: every weapon's vectors, then (not
	// ported yet) every weapon's Update
	// (from the unit's own pieces and the ground: workers share the units out)
	workers_.Run(active_.size(), 16, 64, [this](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) UpdateWeaponVectors(units_[size_t(active_[i])]);
	});
	// then every unit's weapons: target, aim, fire (CUnit::UpdateWeapons)
	for (size_t i = 0; i < active_.size(); ++i) UpdateWeapons(units_[size_t(active_[i])]);

	// CGame::SimFrame: pathManager->Update() comes right after
	// unitHandler.Update(). Requests made by the units above get their
	// straight-line check here; searched routes reach their units at the
	// start of the next frame's call.
	COMMANDSIM_PHASE("paths");
	pathManager_.Update(frame_);
	COMMANDSIM_PHASE("projectiles");

	// CGame::SimFrame: projectileHandler.Update()
	ProjectileHandlerUpdate();

	COMMANDSIM_PHASE("features");
	// CGame::SimFrame: featureHandler.Update() is next; features that were
	// reclaimed to nothing go here, falling ones fall
	UpdateFeatures();

	COMMANDSIM_PHASE("unit scripts");
	// CGame::SimFrame: unitScriptEngine->Tick(1000 / GAME_SPEED) comes after
	// the units, the path manager, projectiles and features.
	if (scripts_.HasLibrary()) {
		scripts_.Tick(1000 / GAME_SPEED);
		// (stand-in for Lua-scripted builders, see Sim::ScriptStartBuilding)
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.luaStandIn) LuaArmTick(u);
			if (u.def->isFactory && u.factory.luaOpenFrames > 0) LuaFactoryTick(u);
		}
	}

	// unitHandler.UpdatePostAnimation()
	for (size_t i = 0; i < active_.size(); ++i) {
		Unit& u = units_[size_t(active_[i])];
		if (!u.tr.transported.empty()) UpdateTransportees(u);
	}

	// later in CGame::SimFrame: the wind, then the teams (every 30th frame
	// they close their interval and share or lose what is above storage)
	UpdateEnvResources();
	COMMANDSIM_PHASE("line of sight");
	// losHandler->Update(): every unit's sight and sensors move to where it is
	LosUpdate();
	// interceptHandler.Update(false)
	COMMANDSIM_PHASE("teams, GameFramePost");
	InterceptHandlerUpdate(false);
	TeamHandlerGameFrame(frame_);
	// CGame::SimFrame: eventHandler.GameFramePost(gs->frameNum), last
	if (listener_ != nullptr) listener_->GameFramePost(frame_);
	// (stand-in for Command's unit_dgun_behaviour: gadget:GameFramePost)
	if (barDgun_ && !barDgunRows_.empty() && CommandDgunActive()) CommandDgunGameFramePost();
}

uint64_t Sim::StateHash() const {
	COMMANDSIM_ZONE("Sim::StateHash");
	Hasher h;
	h.I32(frame_);
	h.U32(uint32_t(active_.size()));
	for (int id : active_) {
		const Unit& u = units_[size_t(id)];
		const GroundMover& m = u.mover;
		h.I32(u.id); h.I32(u.team); h.I32(u.def->id);
		h.V3(u.pos); h.V3(u.speed); h.I32(u.heading);
		h.F32(u.health); h.F32(u.buildProgress);
		// capture, resurrect and restore (nothing while none is under way)
		if (u.captureProgress != 0.0f) h.F32(u.captureProgress);
		if (u.builder.curResurrect >= 0 || u.builder.curCapture >= 0 || u.builder.restoring || u.builder.lastResurrected != 0) {
			h.I32(u.builder.curResurrect); h.I32(u.builder.curCapture); h.I32(u.builder.lastResurrected); h.U32(uint32_t(u.builder.restoring));
		}
		if (u.cs.experience != 0.0f && expGrade_ != 0.0f) h.F32(expGrade_);
		if (u.scriptMoveCtrl) { h.U32(1); h.V3(u.scriptVel); }
		h.U32(uint32_t(u.queue.size()));
		for (const Command& c : u.queue) {
			h.I32(c.id); h.U32(c.options);
			for (int i = 0; i < c.numParams; ++i) h.F32(c.params[i]);
		}
		h.V3(m.goalPos); h.V3(m.currWayPoint); h.V3(m.nextWayPoint);
		h.F32(m.currentSpeed); h.F32(m.turnSpeed); h.I32(m.wantedHeading);
		h.V3(m.earlyCurrWayPoint); h.V3(m.earlyNextWayPoint);
		h.U32(m.pathID); h.U32(m.nextPathId); h.U32(m.deletePathId);
		h.U32(uint32_t(m.progress) | (uint32_t(m.atGoal) << 8) | (uint32_t(m.atEndOfPath) << 9) | (uint32_t(m.reversing) << 10)
		      | (uint32_t(u.moving) << 11) | (uint32_t(m.lastWaypoint) << 12) | (uint32_t(m.avoidingUnits) << 13)
		      | (uint32_t(m.positionStuck) << 14) | (uint32_t(m.pushResistanceBlockActive) << 15) | (uint32_t(u.blocksAsStructure) << 16) | (uint32_t(u.solidObjects) << 17));
		h.I32(u.allyTeam); h.I32(m.limitSpeedForTurning); h.I32(int(m.forceStaticObjectCheck));
		h.V3(m.lastAvoidanceDir); h.V3(m.waypointDir); h.V3(u.frontdir);
		h.U32(uint32_t(u.quads.size()));
		for (int qi : u.quads) h.I32(qi);

		// construction
		const BuilderState& b = u.builder;
		const CommandAIState& cai = u.cai;
		h.I32(u.buildFacing); h.I32(u.blockSx); h.I32(u.blockSz);
		h.U32(uint32_t(u.blockMask) | (uint32_t(u.yardOpen) << 8) | (uint32_t(u.groundLevelled) << 9) | (uint32_t(b.terraforming) << 10)
		      | (uint32_t(b.reclaimingUnit) << 11) | (uint32_t(cai.building) << 12));
		h.I32(u.lastNanoAdd); h.F32(u.terraformLeft); h.I32(u.soloBuilder); h.F32(u.repairAmount);
		h.I32(b.curBuild); h.I32(b.curReclaimUnit); h.I32(b.curReclaimFeature); h.I32(b.helpTerraform);
		h.F32(b.terraformHelp); h.I32(b.tx1); h.I32(b.tx2); h.I32(b.tz1); h.I32(b.tz2);
		h.V3(b.terraformCenter); h.F32(b.terraformRadius); h.I32(b.luaStanceFramesLeft);
		h.F32(b.luaArmAngle); h.I32(b.luaRestoreFramesLeft);
		if (b.luaStandIn) {
			const BuilderState::LuaArmScript& lua = b.lua;
			h.I32(lua.clock); h.I32(lua.seq); h.F32(lua.animSpeed); h.F32(lua.armCur); h.F32(lua.armDest); h.F32(lua.armSpeed);
			h.U32(uint32_t(lua.created) | (uint32_t(lua.bMoving) << 1) | (uint32_t(lua.armMoving) << 2) | (uint32_t(lua.armWaited) << 3));
			h.U32(uint32_t(lua.sleepers.size()));
			for (const BuilderState::LuaSleeper& sl : lua.sleepers) { h.I32(sl.wake); h.I32(sl.seq); h.U32(uint32_t(sl.kind) | (uint32_t(sl.stage) << 8)); }
		}
		h.I32(cai.inCommand); h.I32(cai.targetLostTimer); h.I32(cai.lastBuggerOffTime);
		h.V3(cai.buggerOffPos); h.F32(cai.buggerOffRadius); h.I32(cai.buggerOffAttempts); h.V3(cai.lastUserGoal);
		h.I32(cai.buildDefId); h.V3(cai.buildPos); h.I32(cai.buildFacing); h.I32(cai.buildRetries); h.I32(cai.randomCounter);
		h.U32(uint32_t(cai.commandDeathDependences.size()));
		for (const int ref : cai.commandDeathDependences) h.I32(ref);
		for (const Command& c : u.queue) { h.I32(c.timeOut); h.U32(c.tag); }
		h.I32(u.queue.tagCounter); h.I32(u.moveState); h.I32(u.fireState);
		h.U32(uint32_t(cai.tempOrder) | (uint32_t(cai.slowGuard) << 1));
		h.V3(cai.commandPos1); h.V3(cai.commandPos2);
		h.I32(cai.lastPC1); h.I32(cai.lastPC2); h.I32(cai.lastPC3); h.I32(cai.lastCommandFrame);
		h.F32(m.maxWantedSpeed);
		if (u.isAir) HashAir(u, [&h](const void* data, size_t n) { h.Bytes(data, n); });
		HashTransport(u, [&h](const void* data, size_t n) { h.Bytes(data, n); });
		// weapons, position error, nano pieces (weapon.cpp)
		HashWeapons(u, [&h](const void* data, size_t n) { h.Bytes(data, n); });

		// factories, and where mobile units stand on the blocking map
		const FactoryState& f = u.factory;
		h.U32(uint32_t(cai.repeatOrders) | (uint32_t(u.groundBlocking) << 1) | (uint32_t(u.blockOnFinished) << 2)
		      | (uint32_t(u.onGround) << 3) | (uint32_t(u.inWater) << 4) | (uint32_t(u.inAir) << 5) | (uint32_t(u.underWater) << 6));
		h.I32(u.groundBlockSx); h.I32(u.groundBlockSz); h.V3(u.groundBlockPos); h.V3(u.oldSlowUpdatePos); h.I32(u.mapSquare);
		if (u.def->isFactory) {
			h.I32(f.curBuild); h.I32(f.curBuildDefId); h.I32(f.lastBuildUpdateFrame);
			h.I32(f.luaOpenFrames); h.I32(f.luaStanceFrame); h.I32(f.luaCloseFrame); h.U32(uint32_t(f.luaInBuildStance));
			h.F32(f.luaDoor.cur); h.F32(f.luaDoor.dest); h.F32(f.luaDoor.speed); h.F32(f.luaCrane.cur); h.F32(f.luaCrane.dest); h.F32(f.luaCrane.speed);
			h.U32(uint32_t(f.luaDoor.moving) | (uint32_t(f.luaCrane.moving) << 1) | (uint32_t(f.luaOpenWait) << 2) | (uint32_t(f.luaCloseWait) << 4) | (uint32_t(f.luaWaitsOnMoves) << 6) | (uint32_t(f.luaMovesAtRest) << 7) | (uint32_t(f.luaCraneThread) << 8));
			h.I32(f.finishedBuildCommand.id); h.U32(f.finishedBuildCommand.options);
			h.U32(uint32_t(f.newUnitCommands.size()));
			h.I32(f.newUnitCommands.tagCounter);
			for (const Command& c : f.newUnitCommands) {
				h.I32(c.id); h.U32(c.options); h.U32(c.tag);
				for (int i = 0; i < c.numParams; ++i) h.F32(c.params[i]);
			}
			for (const auto& option : f.buildOptions) { h.I32(option.first); h.I32(option.second); }
		}
	}
	for (const int id : groundMoveOrder_) h.I32(id);
	h.U32(uint32_t(factoryUnblocking_));
	h.U32(uint32_t(reclaimers_.size()));
	for (const int id : reclaimers_) h.I32(id);
	h.U32(uint32_t(featureReclaimers_.size()));
	for (const int id : featureReclaimers_) h.I32(id);
	// terrain changes, the id pool, yardmap flags
	h.Bytes(&heightMapEdits_, sizeof heightMapEdits_);
	h.U32(uint32_t(heightMapUpdated_) | (uint32_t(processingHeightBounds_) << 1));
	h.F32(map_.currMinHeight); h.F32(map_.currMaxHeight); h.F32(tempMinHeight_); h.F32(tempMaxHeight_);
	const uint64_t pool = unitIdPool_.Hash();
	h.Bytes(&pool, sizeof pool);
	h.U32(uint32_t(blockingCells_.size()));
	for (const auto& cell : blockingCells_) {
		h.I32(cell.first);
		for (const int ref : cell.second) h.I32(ref);
		h.U32(YardmapStatus(cell.first % map_.mapx, cell.first / map_.mapx));
	}
	h.U32(uint32_t(features_.size()));
	// the synced random stream: where it is (seed and position fix its state)
	h.Bytes(&rng_.seed, sizeof rng_.seed);
	h.Bytes(&rng_.steps, sizeof rng_.steps);
	h.Bytes(&rng_.gen.val, sizeof rng_.gen.val);
	for (const Feature& f : features_) {
		h.I32(f.id); h.I32(f.defIndex); h.I32(f.team);
		h.V3(f.pos); h.I32(f.heading);
		h.F32(f.health); h.F32(f.crushResistance); h.I32(f.removeFrame);
		h.F32(f.reclaimLeft); h.F32(f.resources.metal); h.F32(f.resources.energy); h.I32(f.lastReclaimFrame); h.U32(uint32_t(f.deleteMe));
		if (f.ownMetal >= 0.0f || f.ownEnergy >= 0.0f || f.ownReclaimTime > 0.0f) { h.F32(f.ownMetal); h.F32(f.ownEnergy); h.F32(f.ownReclaimTime); }
		h.U32(uint32_t(f.collidable) | (uint32_t(f.crushable) << 1) | (uint32_t(f.blocking) << 2) | (uint32_t(f.inUpdateQue) << 3)
		      | (uint32_t(f.onGround) << 4) | (uint32_t(f.inWater) << 5) | (uint32_t(f.inAir) << 6));
		h.F32(f.speedY); h.V3(f.groundBlockPos); h.I32(f.creationFrame);
	}
	h.U32(uint32_t(updateFeatures_.size()));
	for (const int id : updateFeatures_) h.I32(id);
	// the pathfinder's queued quad-tree updates, per move class in queue order
	pathLayers_.HashQueuedUpdates([&h](const void* data, size_t n) { h.Bytes(data, n); });
	// every path and queued search, in the path manager's storage order
	pathManager_.HashState([&h](const void* data, size_t n) { h.Bytes(data, n); });
	// teams, unit resources, extraction claims, wind (economy.cpp)
	const uint64_t economy = EconomyStateHash();
	h.Bytes(&economy, sizeof economy);
	// unit scripts: threads, static variables, piece transforms, animations
	// (nothing is added when no script library is loaded)
	if (scripts_.HasLibrary()) HashScripts([&h](const void* data, size_t n) { h.Bytes(data, n); });
	// damage, death, wrecks, craters, projectiles (damage.cpp)
	HashCombat([&h](const void* data, size_t n) { h.Bytes(data, n); });
	// line of sight: the sensor maps, instances, every unit's losStatus and
	// cloak state (nothing when it is off)
	HashLos([&h](const void* data, size_t n) { h.Bytes(data, n); });
	// the smoothed height field aircraft fly over
	smoothGround_.Hash([&h](const void* data, size_t n) { h.Bytes(data, n); });
	// what a listener keeps that is synced (the Lua host: rules params and the like)
	if (listener_ != nullptr) listener_->HashState([&h](const void* data, size_t n) { h.Bytes(data, n); });
	return h.h;
}

}  // namespace commandsim
