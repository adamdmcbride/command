// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// World state, orders and the frame step. Ground movement itself lives in
// ground_move.cpp.
#include "barsim/sim.h"
#include "barsim/state_hash.h"
#include "barsim/profile.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace barsim {

bool Sim::Init(Map map, DefTable defs, std::string& error) {
	if (!map.Valid() || map.mapx < 4 || map.mapy < 4) { error = "sim: map is empty or too small"; return false; }
	if (map.corner.size() != size_t(map.mapx + 1) * size_t(map.mapy + 1)) { error = "sim: map heights do not match its size"; return false; }
	InitHeadingTable();
	map_ = std::move(map);
	defs_ = std::move(defs);
	defs_.UseRecoilExactData(true);
	rules_ = RulesForMap(map_);
	defs_.ApplyModRules(rules_);
	mapGravity_ = map_.gravity;
	ApplyEngineVersion();   // (before the path layers: they read the move definitions)
	path_.Init(&map_, &rules_);
	objectQuery_.sim = this;
	path_.SetObjectQuery(&objectQuery_);   // complex submersibles (lane M)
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
	blockingCellUsed_.assign(size_t(map_.mapx) * size_t(map_.mapy), 0);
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
bool Sim::OwnerSource::OwnerRawSearchChangesMap(int ownerId) const {
	const Unit* u = sim->GetUnit(ownerId);
	return u != nullptr && u->blocksAsStructure && u->moveDef != nullptr;
}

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

bool Sim::SetGroupPaths(bool on) {
	if (stepped_) return on == GroupPaths();
	pathManager_.SetGroupPaths(on);
	return true;
}

std::string Sim::GroupPathReport() const {
	if (!GroupPaths()) return "{}";
	const qtpfs::GroupPaths::Counts& c = pathManager_.GetGroupPaths()->GetCounts();
	const auto field = [](const char* name, uint64_t v) { return "\"" + std::string(name) + "\":" + std::to_string(v); };
	return "{" + field("fields", c.fields) + "," + field("reused", c.reused) + "," + field("expansions", c.expansions) + "," + field("peak_expansions", c.peakExpansions) + ","
		+ field("routes", c.routes) + "," + field("waits", c.waits) + "," + field("own", c.own) + "," + field("dropped", c.dropped) + "}";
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
		SYNC_ONLY(sync_writes::SimFrame(frame_);)
		pathManager_.SetFrameNum(frame_);
	// CGame::SimFrame: eventHandler.GameFrame(gs->frameNum) comes before
	// anything is simulated
	if (gameHooks_ != nullptr) gameHooks_->GameFrameFirst(*this);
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
	SettleTargeting();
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
	} else if (EngineAtLeast(kEngine2026_11_06) && ud->fireState > FIRESTATE_NONE) {
		// c9552bbfe (2026.11.06): a unit that cannot change its fire state
		// (noAutoFire included) still takes its definition's
		u.fireState = ud->fireState;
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
	{ SYNC_ONLY(const sync_writes::Mute mute;) UpdateDirVectors(u, !ud->upright && u.IsMobile()); }
	u.mover.flatFrontDir = u.frontdir.TimesXZ().Normalized();
	u.mover.oldPos = u.pos;
	// AMoveType's constructor: goalPos = owner->pos, height and all: a unit that
	// never moved compares it with an order's position * XZVector
	// (CGroundMoveType::IsMovingTowards) and sets the goal again (XP-8: a raptor
	// ordered to patrol from where it spawned, pve_raptors_x frame 4,137)
	u.mover.goalPos = u.pos;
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
	SYNC_ONLY(SyncUnitPreInit(u);)
	LoadWeapons(u);
	{ SYNC_ONLY(const sync_writes::Mute mute;) InitUnitCombat(u); }
	CreateUnitScript(u);
	// (stand-in for a Lua-scripted builder: its script.Create)
	if (u.builder.arm && scripts_.GetScript(u.id) != nullptr) LuaArmCreate(u);
	UpdateTerrainType(u);
	// CUnit::PostInit: UpdatePosErrorParams(true, true), after script->Create()
	UpdatePosErrorParams(u, true, true);
	// (then what floats and is in water is put on it)
	// (Recoil: whenever FloatOnWater() && IsInWater(), also on the ground and
	// under construction, XP-10: wpn_torpedo's armtl, given on the sea floor,
	// comes up in PostInit, frame 46)
	if (u.inWater && (u.moveDef != nullptr ? u.moveDef->FloatOnWater() : ud->floatOnWater)) {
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
	if (gameHooks_ != nullptr) gameHooks_->UnitCreated(*this, units_[size_t(id)]);

	// a unit created finished switches on if its definition says so and its
	// storage joins the team's (CUnit::PostInit -> FinishedBuilding); one
	// under construction waits for its last build step
	if (!beingBuilt) FinishedBuilding(units_[size_t(id)], true);
	return id;
}

#ifdef BARSIM_SYNC_WRITES
// What CUnit's constructor and CUnit::PreInit write: before anything the unit does.
void Sim::SyncUnitPreInit(const Unit& u) {
	const int o = u.id;
	sync_writes::SolidObject(o, __LINE__);
	SYNC_SHORT(u.buildFacing, o);
	// (GetHeadingFromFacing: 16384 a quarter turn, but 32767 for north)
	SYNC_SHORT(u.buildFacing == 2 ? 32767 : u.buildFacing == 3 ? -16384 : u.buildFacing * 16384, o);
	// Move(pos, false) from 0
	SYNC_F3(u.pos, o);
	SYNC_F3(u.pos, o);
	SYNC_DIRS(u, o);
	// S3DModel::relMidPos, as InitUnitCombat finds it
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	const ScriptLibrary* library = scripts_.Library();
	const ModelDef* model = (library != nullptr) ? library->FindModel(u.def->modelName) : nullptr;
	const Vec3 rel = (model != nullptr) ? model->mid : (cu != nullptr && cu->model.present) ? cu->model.mid : Vec3();
	const Vec3 mid = u.pos + (u.frontdir * rel.z) + (u.rightdir * rel.x) + (u.updir * rel.y);
	for (int i = 0; i < 2; ++i) { SYNC_F3(rel, o); SYNC_F3(mid, o); }
	SYNC_F3(mid, o);
	SYNC_F3(mid, o);
	// CGroundMoveType's constructor: currWayPoint, nextWayPoint
	if (u.moveDef != nullptr) { SYNC_F3(Vec3(), o); SYNC_F3(Vec3(), o); }
}
#endif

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
	LuaObjectsUnitDeleted(unitId);   // lane L: what Spring.* set on it (lua_api_objects.cpp)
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
	GroundMoveDisconnect(unitId);
	LosUnitDeleted(*u);
	RemoveInterceptorWeapons(unitId);
	WeapUnitDeleted(unitId);
	for (Weapon& w : u->weapons) {
		if (!w.shieldQuads.empty()) ShieldRemoveRepulser(*u, w);
	}
	if (gameHooks_ != nullptr) gameHooks_->UnitDeleted(*this, unitId);
	*u = Unit();
	// the id goes back to the pool, to be used again only when all others were
	if (unitIdPool_.Initialized() && unitId < RECOIL_MAX_UNITS) unitIdPool_.FreeID(uint32_t(unitId), true);
	// CObject::~CObject: whoever depended on the unit hears of it now, with
	// the unit already gone
	AirDependentDied(unitId);
	// (a copy: what is done here may delete a feature)
	const std::vector<int> dependents = DependentsOf(unitId, -1);
	BuilderDependentDied(unitId, -1, dependents);
	FactoryDependentDied(unitId);
	CommandDependentDied(unitId, dependents);
	// weapons that aimed at it, units ordered to attack it, its attackers' memory
	WeaponDependentDied(unitId, dependents);
	return true;
}

void Sim::SlowUpdateUnits() {
	// every unit gets one slow update per 15 frames, spread across them
	if ((frame_ % UNIT_SLOWUPDATE_RATE) == 0) slowUpdateCursor_ = 0;
	const size_t first = slowUpdateCursor_;
	const size_t logicalCount = active_.size() / UNIT_SLOWUPDATE_RATE + 1;
	// Recoil fixes the slice before the loop (idxEnd from the size it had):
	// a unit created during the last slice of a round waits for the next
	// round (XP-10, live6 frame 17,728)
	const size_t end = first + std::min(logicalCount, active_.size() - std::min(first, active_.size()));
#ifdef BARSIM_CHECK_CACHES
	weaponsMayWait_ = !SYNC_WRITES_ON;
#else
	weaponsMayWait_ = !SYNC_WRITES_ON && workers_.Shares() && end - first >= 16;
#endif
	for (size_t n = 0; n < logicalCount && slowUpdateCursor_ < active_.size() && slowUpdateCursor_ < end; ++n) {
		const int id = active_[slowUpdateCursor_++];
		Unit& u = units_[size_t(id)];
		// orders, movement, then resources; structures too (economy.cpp)
		slowUnit_ = id;
		// (the searches ahead are for the world as it is; once it changes they start over)
		if (weaponsMayWait_ && searchAheadEpoch_ != targetingEpoch_ && slowUpdateCursor_ < end) SearchTargetsAhead(slowUpdateCursor_ - 1, std::min(end, active_.size()));
		const size_t ahead = slowUpdateCursor_ - 1 - searchAheadFirst_;
		slowAhead_ = (ahead < searchAhead_.size() && searchAhead_[ahead].unitId == id) ? &searchAhead_[ahead] : nullptr;
		SlowUpdateUnit(u);
		// CUnitHandler::SlowUpdateUnits: unit->SlowUpdateWeapons() follows
		SlowUpdateWeapons(u);
	}
	SettleTargeting(false);
	weaponsMayWait_ = false;
	slowUnit_ = -1;
	slowAhead_ = nullptr;
	searchAhead_.clear();
	++targetingEpoch_;
	// (each unit's own pieces: workers share them out)
	const size_t last = std::min(slowUpdateCursor_, active_.size());
	if (last > first) workers_.Run(last - first, 8, 64, [&](int, size_t begin, size_t end) {
		for (size_t n = first + begin; n < first + end; ++n) {
			Unit& u = units_[size_t(active_[n])];
			if (!u.isDead) UpdateModelBounds(u);
		}
	});
}

const std::vector<int>& Sim::DependentsOf(int unitId, int featureId) {
	const int ref = (unitId >= 0) ? unitId : featureId + RECOIL_MAX_UNITS;
	const auto depends = [&](const Unit& u) {
		for (const int dep : u.cai.commandDeathDependences) {
			if (dep == ref) return true;
		}
		const BuilderState& b = u.builder;
		if (unitId < 0) return u.def->isBuilder && ((!b.reclaimingUnit && b.curReclaimFeature == featureId) || b.curResurrect == featureId);
		if (u.soloBuilder == unitId || u.cs.lastAttackerId == unitId || u.cai.orderTarget == unitId) return true;
		if (u.ws.curTarget.type == WeaponTarget::Unit && u.ws.curTarget.unitId == unitId) return true;
		for (const Weapon& w : u.weapons) {
			if (w.currentTarget.type == WeaponTarget::Unit && w.currentTarget.unitId == unitId) return true;
		}
		return u.def->isBuilder && (b.curBuild == unitId || (b.reclaimingUnit && b.curReclaimUnit == unitId) || b.curCapture == unitId || b.helpTerraform == unitId);
	};
	dependentsFound_.resize(size_t(workers_.Threads()));
	for (std::vector<uint32_t>& found : dependentsFound_) found.clear();
	workers_.Run(active_.size(), 128, 1024, [&](int worker, size_t begin, size_t end) {
		std::vector<uint32_t>& found = dependentsFound_[size_t(worker)];
		for (size_t i = begin; i < end; ++i) {
			if (depends(units_[size_t(active_[i])])) found.push_back(uint32_t(i));
		}
	});
	dependentsAt_.clear();
	for (const std::vector<uint32_t>& found : dependentsFound_) dependentsAt_.insert(dependentsAt_.end(), found.begin(), found.end());
	std::sort(dependentsAt_.begin(), dependentsAt_.end());
	dependents_.clear();
	for (const uint32_t i : dependentsAt_) dependents_.push_back(active_[i]);
	return dependents_;
}

void Sim::ScriptMoveFrame(Unit& u) {
	if (!scriptMoveSettings_.empty() && ScriptMoveFrameWithSettings(u)) return;   // lane L: MoveCtrl settings (script_move.cpp)
	// (CScriptMoveType::Update: owner->Move(gravVec + velVec, true)
	// takes midPos and aimPos along; nothing computes them anew)
	const Vec3 mid = UnitMidPos(u), aim = UnitAimPos(u), vel = u.scriptVel;
	UpdateScriptMove(u);
	u.cs.midPos = mid + vel;
	u.cs.aimPos = aim + vel;
	u.cs.midAimSyncPos = u.pos;
	// (gravity and velocity, then the wind, then the relative velocity: three Moves)
	SYNC_ONLY(for (int i = 0; i < 3; ++i) { SYNC_F3(u.cs.midPos, u.id); SYNC_F3(u.cs.aimPos, u.id); })
}

// ---- the frame: systems (barsim/systems.h), in CGame::SimFrame's order ----

void Sim::SysFrameStart() {
	if (listener_ != nullptr) listener_->BetweenFrames();
	++frame_;
	SYNC_ONLY(sync_writes::SimFrame(frame_);)
	if (!stepped_) {
		// A match picked up mid-way (SetStartFrame): the slow-update round is
		// where Recoil's is on this frame, not at its start.
		const size_t perFrame = active_.size() / UNIT_SLOWUPDATE_RATE + 1;
		slowUpdateCursor_ = std::min(active_.size(), size_t(frame_ % UNIT_SLOWUPDATE_RATE) * perFrame);
	}
	stepped_ = true;
	if (!pathingFinalized_) FinalizePathing();
	pathManager_.SetFrameNum(frame_);
}

void Sim::SysGameFrame() {
	// CGame::SimFrame: eventHandler.GameFrame(gs->frameNum) comes before
	// anything is simulated
	if (gameHooks_ != nullptr) gameHooks_->GameFrameFirst(*this);
	if (listener_ != nullptr) { inFrameStart_ = true; listener_->GameFrame(frame_); inFrameStart_ = false; }
	if (gameHooks_ != nullptr) gameHooks_->GameFrame(*this);
	if (keepFrameStartProjectiles_) frameStartProjectiles_ = projectiles_;
	if (frameStartHook_) frameStartHook_();
	for (ComputerPlayer* player : computerPlayers_) player->GameFrame(*this);

	// (stand-in for Lua-scripted builders: the Lua script framework's GameFrame,
	// in which sleeping script threads wake)
	if (scripts_.HasLibrary()) {
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.arm) LuaArmGameFrame(u);
		}
	}
}

void Sim::SysDyingFeatures() {
	// scripts run before the simulation in a frame; fallen trees go here
	RemoveDyingFeatures();
}

void Sim::SysExplosions() {
	// CGame::SimFrame: helper->Update() (explosion damage whose shock front
	// arrives now), then mapDamage->Update() (craters sink a step)
	HelperUpdate();
}

void Sim::SysHeightBounds() {
	// readMap->Update(): also clears the "heights changed" flag that lets
	// RecalcArea work, every 30 frames
	UpdateHeightBounds();
}

void Sim::SysSmoothMesh() {
	// smoothGround.UpdateSmoothMesh() is between the two
	smoothGround_.UpdateSmoothMesh(frame_);
}

void Sim::SysMapDamage() {
	MapDamageUpdate();
}

void Sim::SysDeleteUnits() {
	// CUnitHandler::Update: units that died last frame are deleted first
	DeleteUnits();
}

void Sim::SysTraversalPlans() {
	// Same phase order as Recoil's ground move system, each phase over all
	// units before the next begins.
	UpdateTraversalPlans();
}

void Sim::SysHeadings() {
	// Headings: what the paths asked for, then (the ChangeMainHeadingEvent view) a
	// unit that wants to stop keeps its heading, or turns its first weapon onto what
	// it was told to point at. Then the new speeds and where they lead. Each unit by
	// itself, from the ground, the blocking map and its own state, which nobody else
	// writes: workers share the units out.
	// (written down as Recoil does it: all of the first, then all of the second,
	// the newest unit first)
	SYNC_ONLY(for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		Unit& u = units_[size_t(groundMoveOrder_[i])];
		if (u.mover.headingEvent) ChangeHeading(u, u.mover.headingEventTarget);
		u.mover.headingEvent = false;
	})
	SYNC_ONLY(for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		Unit& u = units_[size_t(groundMoveOrder_[i])];
		if (u.mover.mainHeadingEvent) SetMainHeading(u);
		u.mover.mainHeadingEvent = false;
	})
	workers_.Run(groundMoveOrder_.size(), 16, 64, [this](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			Unit& u = units_[size_t(groundMoveOrder_[i])];
			if (u.moveDef == nullptr) continue;
			if (u.mover.headingEvent) {
				ChangeHeading(u, u.mover.headingEventTarget);
				u.mover.headingEvent = false;
			}
			if (u.mover.mainHeadingEvent) {
				SetMainHeading(u);
				u.mover.mainHeadingEvent = false;
			}
		}
	});
}

void Sim::SysUnitPositions() {
	workers_.Run(active_.size(), 16, 64, [this](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			Unit& u = units_[size_t(active_[i])];
			if (u.moveDef != nullptr) UpdateUnitPosition(u);
		}
	});
}

void Sim::SysPreCollisions() {
	// (newest first: see groundMoveOrder_)
	for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		if (i < groundMoveOrder_.size()) UpdatePreCollisions(units_[size_t(groundMoveOrder_[i])]);
	}
}

void Sim::SysCollisions() {
	// every unit works out its pushes from the same positions, then all move
	HandleAllObjectCollisions();
	ProcessFeatureCrushEvents();
	ProcessCollisionCallins();   // lane L: UnitUnitCollision, UnitFeatureCollision (nothing unless asked for)
	ProcessFeatureMoveEvents();
}

void Sim::SysMovers() {
	// (the push, the ground's height and whether it moved: each unit's own)
	if (SYNC_WRITES_ON) {
		for (size_t i = groundMoveOrder_.size(); i-- > 0;) UpdateMover(units_[size_t(groundMoveOrder_[i])]);
	} else
	workers_.Run(groundMoveOrder_.size(), 16, 64, [this](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) UpdateMover(units_[size_t(groundMoveOrder_[i])]);
	});
}

void Sim::SysAircraft() {
	// GeneralMoveSystem::Update: aircraft and script-moved units (Spring.MoveCtrl:
	// CScriptMoveType::Update) in one pass, in the system's storage order, as the
	// engine does; the order is all the sync checksum sees of it
	UpdateAirUnits();
}

void Sim::SysTrapChecks() {
	// UnitTrapCheckSystem::Update
	UpdateUnitTrapChecks();
}

void Sim::SysQueueDeletes() {
	// dead units are queued for deletion after the movement update; they
	// still get this frame's slow update if it is their turn
	QueueDeleteUnits();
}

void Sim::SysUnitLosStates() {
	// CUnitHandler::UpdateUnitLosStates: what every ally team knows of every unit
	UpdateUnitLosStates();
}

void Sim::SysSlowUpdates() {
	SlowUpdateUnits();
}

void Sim::SysUnits() {
	if (EngineAtLeast(kEngine2026_11_06)) { SysUnitsSplit(); return; }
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
}

// CUnitHandler::UpdateUnits from 2026.11.06 (UPSTREAM-SYNC 854eeec45, e66036579): unit->Update()
// is the builder's or factory's work and the self-destruct countdown, then the quad cells;
// CUnit::UpdateState (physical state, position error, recent damage, rest time) runs for every
// unit after that loop (Recoil: in the weapon vectors' parallel pass), and the physical-state
// call-ins follow in unit order once the weapon vectors are done (SendDeferredPhysicalStateEvents,
// at the start of SysWeapons: Recoil sends them after the parallel pass, before UpdateUnitWeapons).
void Sim::SysUnitsSplit() {
	const size_t n = active_.size();
	for (size_t i = 0; i < n && i < active_.size(); ++i) {
		Unit& u = units_[size_t(active_[i])];
		if (u.def->isBuilder && !u.def->isFactory) UpdateBuilder(u);
		if (u.def->isFactory) UpdateFactory(u);
		// CUnit::Update: a stunned unit's countdown waits
		if (u.cs.selfDTargetFrame > 0 && !u.isDead) {
			if (u.stunned) ++u.cs.selfDTargetFrame;
			else if (frame_ >= u.cs.selfDTargetFrame) FinishSelfD(u);
		}
		if (u.IsMobile()) UpdateCollisionMap(u);
	}
	std::vector<uint8_t> changed(std::min(n, active_.size()), 0);
	for (size_t i = 0; i < changed.size(); ++i) {
		Unit& u = units_[size_t(active_[i])];
		const bool wasInAir = u.inAir, wasInWater = u.inWater, wasUnderWater = u.underWater;
		UpdatePhysicalState(u, 0.1f, false);
		UpdatePosErrorParams(u, true, false);
		UpdateUnitCombat(u);
		changed[i] = uint8_t((wasInAir != u.inAir) | ((wasInWater != u.inWater) << 1) | ((wasUnderWater != u.underWater) << 2));
	}
	deferredStateEvents_.clear();
	for (size_t i = 0; i < changed.size() && i < active_.size(); ++i) {
		if (changed[i] != 0) deferredStateEvents_.push_back({active_[i], changed[i]});
	}
}

void Sim::SendDeferredPhysicalStateEvents() {
	// (the units as the weapon vectors left them; flipping the changed bits gives the previous state)
	for (const DeferredStateEvent& e : deferredStateEvents_) {
		Unit& u = units_[size_t(e.unit)];
		SendPhysicalStateEvents(u, u.inAir != bool(e.changed & 1), u.inWater != bool(e.changed & 2), u.underWater != bool(e.changed & 4));
	}
	deferredStateEvents_.clear();
}

void Sim::SysWeaponVectors() {
	// CUnitHandler::UpdateUnitWeapons: every weapon's vectors, then (not
	// ported yet) every weapon's Update
	// (from the unit's own pieces and the ground: workers share the units out)
	workers_.Run(active_.size(), 16, 64, [this](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) UpdateWeaponVectors(units_[size_t(active_[i])]);
	});
}

void Sim::SysWeapons() {
	if (!deferredStateEvents_.empty()) SendDeferredPhysicalStateEvents();
	// then every unit's weapons: target, aim, fire (CUnit::UpdateWeapons)
	for (size_t i = 0; i < active_.size(); ++i) UpdateWeapons(units_[size_t(active_[i])]);
}

void Sim::SysPaths() {
	// CGame::SimFrame: pathManager->Update() comes right after
	// unitHandler.Update(). Requests made by the units above get their
	// straight-line check here; searched routes reach their units at the
	// start of the next frame's call.
	pathManager_.Update(frame_);
}

void Sim::SysProjectiles() {
	// CGame::SimFrame: projectileHandler.Update()
	ProjectileHandlerUpdate();
}

void Sim::SysFeatures() {
	// CGame::SimFrame: featureHandler.Update() is next; features that were
	// reclaimed to nothing go here, falling ones fall
	UpdateFeatures();
}

void Sim::SysUnitScripts() {
	// CGame::SimFrame: unitScriptEngine->Tick(1000 / GAME_SPEED) comes after
	// the units, the path manager, projectiles and features.
	if (scripts_.HasLibrary()) {
		scripts_.Tick(1000 / GAME_SPEED);
		// (stand-in for Lua-scripted builders, see Sim::ScriptStartBuilding)
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.arm) LuaArmTick(u);
			if (u.def->isFactory && u.factory.luaOpenFrames > 0) LuaFactoryTick(u);
		}
	}
}

void Sim::SysPostAnimation() {
	// unitHandler.UpdatePostAnimation()
	for (size_t i = 0; i < active_.size(); ++i) {
		Unit& u = units_[size_t(active_[i])];
		if (!u.tr.transported.empty()) UpdateTransportees(u);
	}
}

void Sim::SysEnvironment() {
	// later in CGame::SimFrame: the wind, then the teams (every 30th frame
	// they close their interval and share or lose what is above storage)
	UpdateEnvResources();
}

void Sim::SysSight() {
	// losHandler->Update(): every unit's sight and sensors move to where it is
	LosUpdate();
}

void Sim::SysIntercepts() {
	// interceptHandler.Update(false)
	InterceptHandlerUpdate(false);
}

void Sim::SysTeams() {
	TeamHandlerGameFrame(frame_);
}

void Sim::SysGameFramePost() {
	// CGame::SimFrame: eventHandler.GameFramePost(gs->frameNum), last
	if (listener_ != nullptr) listener_->GameFramePost(frame_);
	if (gameHooks_ != nullptr) gameHooks_->GameFramePost(*this);
	SYNC_ONLY(sync_writes::FrameDone(frame_);)
}

void Sim::Step() {
	if (!ready_) return;
	BARSIM_FRAME_MARK();
	BARSIM_ZONE("Sim::Step");
#ifdef BARSIM_CHECK_SYSTEMS
	CheckSystemsBegin();
#endif
	// the frame's systems in order (kSystems below; barsim/systems.h)
	for (size_t i = 0; i < SYSTEM_COUNT; ++i) {
		{
			BARSIM_ZONE_TEXT(kSystems[i].info.name);
			(this->*kSystems[i].run)();
		}
		if (systemDone_ != nullptr) systemDone_(systemDoneData_, i);
#ifdef BARSIM_CHECK_SYSTEMS
		CheckSystem(i);
#endif
	}
}

// What each system reads and writes, by the state hash's sections: read from the code,
// then every section a check build (-DBARSIM_CHECK_SYSTEMS=ON) saw a system change over
// the 190 recordings, plain and with BAR's Lua, declared (NE-3). "scripts": the system
// calls COB or Lua (a unit script's callback, a call-in); a script may write anything.
namespace {
constexpr uint32_t SEC_UNITS = 1u << uint32_t(HashSection::Units), SEC_TERRAIN = 1u << uint32_t(HashSection::Terrain),
	SEC_RANDOM = 1u << uint32_t(HashSection::Random), SEC_FEATURES = 1u << uint32_t(HashSection::Features),
	SEC_PATHS = 1u << uint32_t(HashSection::Paths), SEC_ECONOMY = 1u << uint32_t(HashSection::Economy),
	SEC_SCRIPTS = 1u << uint32_t(HashSection::Scripts), SEC_COMBAT = 1u << uint32_t(HashSection::Combat),
	SEC_PROJECTILES = 1u << uint32_t(HashSection::Projectiles), SEC_SIGHT = 1u << uint32_t(HashSection::Sight),
	SEC_SMOOTH = 1u << uint32_t(HashSection::Smooth), SEC_LUA = 1u << uint32_t(HashSection::Lua);
constexpr SystemMode SERIAL = SystemMode::Serial, ROWS = SystemMode::Rows, GATHER = SystemMode::GatherCommit;
constexpr SystemRandom NO_RANDOM = SystemRandom::None, STREAM = SystemRandom::Stream;
}  // namespace

const Sim::SystemEntry Sim::kSystems[Sim::SYSTEM_COUNT] = {
	{&Sim::SysFrameStart, {"frame-start", ALL_SECTIONS, SEC_UNITS | SEC_PATHS, SERIAL, true, NO_RANDOM,
		"(between frames) ++gs->frameNum"}},
	{&Sim::SysGameFrame, {"game-frame", ALL_SECTIONS, SEC_UNITS | SEC_PROJECTILES | SEC_LUA, SERIAL, true, STREAM,
		"eventHandler.GameFrame"}},
	{&Sim::SysDyingFeatures, {"dying-features", SEC_TERRAIN | SEC_FEATURES | SEC_COMBAT | SEC_PROJECTILES, SEC_TERRAIN | SEC_FEATURES | SEC_COMBAT | SEC_PROJECTILES, SERIAL, false, NO_RANDOM,
		"(features scripts killed)"}},
	{&Sim::SysExplosions, {"explosions", ALL_SECTIONS, SEC_UNITS | SEC_FEATURES | SEC_SCRIPTS | SEC_COMBAT, SERIAL, true, STREAM,
		"helper->Update"}},
	{&Sim::SysHeightBounds, {"height-bounds", SEC_TERRAIN, SEC_TERRAIN, SERIAL, false, NO_RANDOM,
		"readMap->Update"}},
	{&Sim::SysSmoothMesh, {"smooth-mesh", SEC_TERRAIN | SEC_SMOOTH, SEC_SMOOTH, SERIAL, false, NO_RANDOM,
		"smoothGround.UpdateSmoothMesh"}},
	{&Sim::SysMapDamage, {"map-damage", SEC_UNITS | SEC_TERRAIN | SEC_FEATURES | SEC_PATHS | SEC_COMBAT | SEC_SIGHT | SEC_SMOOTH, SEC_UNITS | SEC_TERRAIN | SEC_FEATURES | SEC_PATHS | SEC_COMBAT | SEC_SIGHT | SEC_SMOOTH, SERIAL, false, NO_RANDOM,
		"mapDamage->Update"}},
	{&Sim::SysDeleteUnits, {"delete-units", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_FEATURES | SEC_PATHS | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT | SEC_PROJECTILES | SEC_SIGHT, SERIAL, true, NO_RANDOM,
		"unitHandler.Update: DeleteUnits"}},
	{&Sim::SysTraversalPlans, {"traversal-plans", SEC_UNITS | SEC_TERRAIN | SEC_PATHS, SEC_UNITS | SEC_PATHS, SERIAL, false, NO_RANDOM,
		"unitHandler.Update: GroundMoveSystem (plans)"}},
	{&Sim::SysHeadings, {"headings", SEC_UNITS | SEC_TERRAIN | SEC_COMBAT, SEC_UNITS | SEC_COMBAT, ROWS, false, NO_RANDOM,
		"GroundMoveSystem: ChangeHeading, ChangeMainHeading events"}},
	{&Sim::SysUnitPositions, {"unit-positions", SEC_UNITS | SEC_TERRAIN, SEC_UNITS | SEC_COMBAT, ROWS, false, NO_RANDOM,
		"GroundMoveSystem: UpdateUnitPosition"}},
	{&Sim::SysPreCollisions, {"pre-collisions", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_RANDOM | SEC_PATHS | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT | SEC_SIGHT | SEC_LUA, SERIAL, true, STREAM,
		"GroundMoveSystem: UpdatePreCollisions (newest first)"}},
	{&Sim::SysCollisions, {"collisions", ALL_SECTIONS, SEC_UNITS | SEC_FEATURES | SEC_COMBAT, GATHER, true, STREAM,
		"GroundMoveSystem: HandleObjectCollisions"}},
	{&Sim::SysMovers, {"movers", SEC_UNITS | SEC_TERRAIN, SEC_UNITS, ROWS, false, NO_RANDOM,
		"GroundMoveSystem: UpdateOwnerPos"}},
	{&Sim::SysAircraft, {"aircraft", ALL_SECTIONS, SEC_UNITS | SEC_RANDOM | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT | SEC_PROJECTILES | SEC_LUA, SERIAL, true, STREAM,
		"GeneralMoveSystem::Update"}},
	{&Sim::SysTrapChecks, {"trap-checks", SEC_UNITS | SEC_TERRAIN | SEC_ECONOMY, SEC_UNITS | SEC_ECONOMY, SERIAL, false, NO_RANDOM,
		"UnitTrapCheckSystem::Update"}},
	{&Sim::SysQueueDeletes, {"queue-deletes", SEC_UNITS | SEC_ECONOMY, SEC_UNITS | SEC_ECONOMY, SERIAL, false, NO_RANDOM,
		"unitHandler.Update: QueueDeleteUnits"}},
	{&Sim::SysUnitLosStates, {"unit-los-states", ALL_SECTIONS, SEC_SIGHT, SERIAL, true, NO_RANDOM,
		"unitHandler.UpdateUnitLosStates"}},
	{&Sim::SysSlowUpdates, {"slow-updates", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_RANDOM | SEC_FEATURES | SEC_PATHS | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT | SEC_PROJECTILES | SEC_SMOOTH, SERIAL, true, STREAM,
		"unitHandler.SlowUpdateUnits"}},
	{&Sim::SysUnits, {"units", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_RANDOM | SEC_FEATURES | SEC_PATHS | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT, SERIAL, true, STREAM,
		"unitHandler.UpdateUnits: unit->Update"}},
	{&Sim::SysWeaponVectors, {"weapon-vectors", SEC_UNITS | SEC_TERRAIN | SEC_SCRIPTS, SEC_UNITS, ROWS, false, NO_RANDOM,
		"unitHandler.UpdateUnitWeapons: UpdateWeaponVectors"}},
	{&Sim::SysWeapons, {"weapons", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_RANDOM | SEC_FEATURES | SEC_PATHS | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT | SEC_PROJECTILES, SERIAL, true, STREAM,
		"unitHandler.UpdateUnitWeapons: weapon->Update"}},
	{&Sim::SysPaths, {"paths", SEC_UNITS | SEC_TERRAIN | SEC_PATHS, SEC_PATHS | SEC_UNITS, SERIAL, false, NO_RANDOM,
		"pathManager->Update"}},
	{&Sim::SysProjectiles, {"projectiles", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_RANDOM | SEC_FEATURES | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT | SEC_PROJECTILES, SERIAL, true, STREAM,
		"projectileHandler.Update"}},
	{&Sim::SysFeatures, {"features", ALL_SECTIONS, SEC_UNITS | SEC_TERRAIN | SEC_RANDOM | SEC_FEATURES | SEC_PATHS | SEC_SCRIPTS | SEC_COMBAT | SEC_PROJECTILES | SEC_LUA, SERIAL, true, STREAM,
		"featureHandler.Update"}},
	{&Sim::SysUnitScripts, {"unit-scripts", ALL_SECTIONS, SEC_UNITS | SEC_RANDOM | SEC_PATHS | SEC_ECONOMY | SEC_SCRIPTS | SEC_COMBAT, SERIAL, true, STREAM,
		"unitScriptEngine->Tick"}},
	{&Sim::SysPostAnimation, {"post-animation", SEC_UNITS | SEC_SCRIPTS | SEC_COMBAT, SEC_UNITS | SEC_COMBAT, SERIAL, false, NO_RANDOM,
		"unitHandler.UpdatePostAnimation"}},
	{&Sim::SysEnvironment, {"environment", ALL_SECTIONS, SEC_RANDOM | SEC_ECONOMY | SEC_SCRIPTS, SERIAL, true, STREAM,
		"envResHandler.Update"}},
	{&Sim::SysSight, {"sight", SEC_UNITS | SEC_SIGHT, SEC_SIGHT, SERIAL, false, NO_RANDOM,
		"losHandler->Update"}},
	{&Sim::SysIntercepts, {"intercepts", SEC_UNITS | SEC_PROJECTILES, SEC_PROJECTILES | SEC_UNITS, SERIAL, false, NO_RANDOM,
		"interceptHandler.Update"}},
	{&Sim::SysTeams, {"teams", ALL_SECTIONS, SEC_ECONOMY, SERIAL, true, NO_RANDOM,
		"teamHandler.GameFrame"}},
	{&Sim::SysPlayers, {"players", ALL_SECTIONS, SEC_UNITS | SEC_SCRIPTS | SEC_COMBAT, SERIAL, true, NO_RANDOM,
		"playerHandler.GameFrame: FPSUnitController::Update"}},
	{&Sim::SysGameFramePost, {"game-frame-post", ALL_SECTIONS, SEC_UNITS | SEC_COMBAT | SEC_PROJECTILES | SEC_LUA, SERIAL, true, NO_RANDOM,
		"eventHandler.GameFramePost"}},
};

const SystemInfo& Sim::SystemAt(size_t index) { return kSystems[index].info; }

std::string Sim::SystemsText() {
	std::string out;
	for (size_t i = 0; i < SYSTEM_COUNT; ++i) {
		const SystemInfo& s = kSystems[i].info;
		std::string reads, writes;
		for (size_t k = 0; k < HASH_SECTIONS; ++k) {
			if (s.reads & (1u << k)) reads += std::string(reads.empty() ? "" : ",") + HASH_SECTION_NAMES[k];
			if (s.writes & (1u << k)) writes += std::string(writes.empty() ? "" : ",") + HASH_SECTION_NAMES[k];
		}
		if (s.reads == ALL_SECTIONS) reads = "all";
		char head[96];
		std::snprintf(head, sizeof head, "%2zu %-16s %-13s", i, s.name, SystemModeName(s.mode));
		out += head;
		out += " reads=" + reads + " writes=" + writes + (s.scripts ? " scripts" : "") +
		       (s.random == SystemRandom::Stream ? " random" : "") + " recoil=" + s.recoil + "\n";
	}
	return out;
}

HashSections Sim::SectionDigests() const {
	// (a full hash, then the ring and the fault count as they were: nothing of it is kept)
	HashSections ring[STATE_HASH_RING];
	std::copy(std::begin(hashRing_), std::end(hashRing_), ring);
	const size_t at = hashRingAt_;
	const int faults = hashFaults_;
	StateHash(STATE_HASH_VERSION, true);
	const HashSections out = hashRing_[hashRingAt_];
	std::copy(std::begin(ring), std::end(ring), hashRing_);
	hashRingAt_ = at;
	hashFaults_ = faults;
	return out;
}

bool Sim::CheckSystemsBegin() {
	// the first 30 frames, then every 16th
	const int next = frame_ + 1;
	sysCheckFrame_ = next <= 30 || next % 16 == 0;
	if (!sysCheckFrame_) return false;
	if (sysChanged_.empty()) sysChanged_.assign(SYSTEM_COUNT * HASH_SECTIONS, 0);
	sysCheckLast_ = SectionDigests();
	++sysCheckFrames_;
	return true;
}

void Sim::CheckSystem(size_t index) {
	if (!sysCheckFrame_) return;
	const HashSections now = SectionDigests();
	for (size_t k = 0; k < HASH_SECTIONS; ++k) {
		if (now.digests[k] != sysCheckLast_.digests[k]) ++sysChanged_[index * HASH_SECTIONS + k];
	}
	sysCheckLast_ = now;
}

int Sim::SystemsUndeclaredWrites() const {
	int n = 0;
	if (sysChanged_.empty()) return 0;
	for (size_t i = 0; i < SYSTEM_COUNT; ++i) {
		const SystemInfo& s = kSystems[i].info;
		if (s.scripts && listener_ != nullptr) continue;
		for (size_t k = 0; k < HASH_SECTIONS; ++k) {
			if (sysChanged_[i * HASH_SECTIONS + k] != 0 && !(s.writes & (1u << k))) n += int(sysChanged_[i * HASH_SECTIONS + k]);
		}
	}
	return n;
}

std::string Sim::SystemsCheckReport() const {
	std::string out;
	if (sysChanged_.empty()) return out;
	char line[160];
	for (size_t i = 0; i < SYSTEM_COUNT; ++i) {
		const SystemInfo& s = kSystems[i].info;
		for (size_t k = 0; k < HASH_SECTIONS; ++k) {
			const uint32_t n = sysChanged_[i * HASH_SECTIONS + k];
			if (n == 0) continue;
			const char* kind = (s.writes & (1u << k)) ? "declared" : (s.scripts && listener_ != nullptr) ? "script" : "UNDECLARED";
			std::snprintf(line, sizeof line, "BARSIM_SYSTEM_WRITE %s %s %u of %d %s\n", s.name, HASH_SECTION_NAMES[k], n, sysCheckFrames_, kind);
			out += line;
		}
	}
	return out;
}

// One unit's part of the units section, in the hash's order. With `parts`, the sink is
// cut after each part and its digest kept (UnitDigests): the hash itself never passes it.
void Sim::HashUnit(const Unit& u, StateSink& sink, std::vector<std::pair<const char*, uint64_t>>* parts) const {
	const auto mark = [&](const char* name) { if (parts != nullptr) parts->emplace_back(name, sink.Cut()); };
	const GroundMover& m = u.mover;
	sink.Put(u.id, u.team, u.def->id,
	         u.pos, u.speed, u.heading,
	         u.health, u.buildProgress);
	// capture, resurrect and restore (nothing while none is under way)
	if (u.captureProgress != 0.0f) sink.Put(u.captureProgress);
	if (u.builder.curResurrect >= 0 || u.builder.curCapture >= 0 || u.builder.restoring || u.builder.lastResurrected != 0) {
		sink.Put(u.builder.curResurrect, u.builder.curCapture, u.builder.lastResurrected, uint32_t(u.builder.restoring));
	}
	if (u.cs.experience != 0.0f && expGrade_ != 0.0f) sink.Put(expGrade_);
	if (u.scriptMoveCtrl) { sink.Put(1, u.scriptVel); }
	if (u.dc.active) { sink.Put(2, u.dc.player, uint32_t(u.dc.keys), u.dc.heading, u.dc.pitch, uint32_t(u.dc.weaponMask) | (uint32_t(u.dc.sprint) << 8)); }
	if (u.dc.jump.active || u.dc.jump.readyFrame > frame_ || u.dc.jump.sprintReady > frame_) { sink.Put(3, u.dc.jump.progress, u.dc.jump.readyFrame, u.dc.jump.sprintUntil, u.dc.jump.sprintReady); }
	HashScriptMove(u, sink);   // lane L: MoveCtrl settings, a MoveDef set by Lua (nothing without)
	mark("body");
	sink.Put(uint32_t(u.queue.size()));
	for (const Command& c : u.queue) {
		sink.Put(c.id, c.options);
		for (int i = 0; i < c.numParams; ++i) sink.Put(c.params[i]);
	}
	mark("orders");
	sink.Put(m.goalPos, m.currWayPoint, m.nextWayPoint,
	         m.currentSpeed, m.turnSpeed, m.wantedHeading,
	         m.earlyCurrWayPoint, m.earlyNextWayPoint,
	         m.pathID, m.nextPathId, m.deletePathId);
	if (EngineAtLeast(kEngine2026_09_03)) sink.Put(m.terrainSpeedMod);
	sink.Put(uint32_t(m.progress) | (uint32_t(m.atGoal) << 8) | (uint32_t(m.atEndOfPath) << 9) | (uint32_t(m.reversing) << 10)
	      | (uint32_t(u.moving) << 11) | (uint32_t(m.lastWaypoint) << 12) | (uint32_t(m.avoidingUnits) << 13)
	      | (uint32_t(m.positionStuck) << 14) | (uint32_t(m.pushResistanceBlockActive) << 15) | (uint32_t(u.blocksAsStructure) << 16) | (uint32_t(u.solidObjects) << 17));
	sink.Put(u.allyTeam, m.limitSpeedForTurning, int(m.forceStaticObjectCheck),
	         m.lastAvoidanceDir, m.waypointDir, u.frontdir,
	         uint32_t(u.quads.size()));
	for (int qi : u.quads) sink.Put(qi);

	mark("mover");
	// construction
	const BuilderState& b = u.builder;
	const CommandAIState& cai = u.cai;
	sink.Put(u.buildFacing, u.blockSx, u.blockSz);
	sink.Put(uint32_t(u.blockMask) | (uint32_t(u.yardOpen) << 8) | (uint32_t(u.groundLevelled) << 9) | (uint32_t(b.terraforming) << 10)
	      | (uint32_t(b.reclaimingUnit) << 11) | (uint32_t(cai.building) << 12));
	sink.Put(u.lastNanoAdd, u.terraformLeft, u.soloBuilder, u.repairAmount,
	         b.curBuild, b.curReclaimUnit, b.curReclaimFeature, b.helpTerraform,
	         b.terraformHelp, b.tx1, b.tx2, b.tz1, b.tz2,
	         b.terraformCenter, b.terraformRadius,
	         // (where three fields of an earlier stand-in were, always these values)
	         int(-1), 24.693159f, int(-1));
	if (b.arm) {
		const BuilderState::LuaArmScript& lua = b.lua;
		sink.Put(lua.clock, lua.seq, lua.animSpeed, lua.armCur, lua.armDest, lua.armSpeed,
		         uint32_t(lua.created) | (uint32_t(lua.bMoving) << 1) | (uint32_t(lua.armMoving) << 2) | (uint32_t(lua.armWaited) << 3),
		         uint32_t(lua.sleepers.size()));
		for (const BuilderState::LuaSleeper& sl : lua.sleepers) { sink.Put(sl.wake, sl.seq, uint32_t(sl.kind) | (uint32_t(sl.stage) << 8)); }
	}
	mark("construction");
	sink.Put(cai.inCommand, cai.targetLostTimer, cai.lastBuggerOffTime,
	         cai.buggerOffPos, cai.buggerOffRadius, cai.buggerOffAttempts, cai.lastUserGoal,
	         cai.buildDefId, cai.buildPos, cai.buildFacing, cai.buildRetries, cai.randomCounter,
	         uint32_t(cai.commandDeathDependences.size()));
	for (const int ref : cai.commandDeathDependences) sink.Put(ref);
	for (const Command& c : u.queue) { sink.Put(c.timeOut, c.tag); }
	sink.Put(u.queue.tagCounter, u.moveState, u.fireState,
	         uint32_t(cai.tempOrder) | (uint32_t(cai.slowGuard) << 1),
	         cai.commandPos1, cai.commandPos2,
	         cai.lastPC1, cai.lastPC2, cai.lastPC3, cai.lastCommandFrame,
	         m.maxWantedSpeed);
	mark("command ai");
	if (u.isAir) HashAir(u, sink);
	HashTransport(u, sink);
	mark("air and transport");
	// weapons, position error, nano pieces (weapon.cpp)
	HashWeapons(u, sink);

	mark("weapons");
	// factories, and where mobile units stand on the blocking map
	const FactoryState& f = u.factory;
	sink.Put(uint32_t(cai.repeatOrders) | (uint32_t(u.groundBlocking) << 1) | (uint32_t(u.blockOnFinished) << 2)
	      | (uint32_t(u.onGround) << 3) | (uint32_t(u.inWater) << 4) | (uint32_t(u.inAir) << 5) | (uint32_t(u.underWater) << 6));
	sink.Put(u.groundBlockSx, u.groundBlockSz, u.groundBlockPos, u.oldSlowUpdatePos, u.mapSquare);
	if (u.def->isFactory) {
		sink.Put(f.curBuild, f.curBuildDefId, f.lastBuildUpdateFrame,
		         f.luaOpenFrames, f.luaStanceFrame, f.luaCloseFrame, uint32_t(f.luaInBuildStance),
		         f.luaDoor.cur, f.luaDoor.dest, f.luaDoor.speed, f.luaCrane.cur, f.luaCrane.dest, f.luaCrane.speed,
		         uint32_t(f.luaDoor.moving) | (uint32_t(f.luaCrane.moving) << 1) | (uint32_t(f.luaOpenWait) << 2) | (uint32_t(f.luaCloseWait) << 4) | (uint32_t(f.luaWaitsOnMoves) << 6) | (uint32_t(f.luaMovesAtRest) << 7) | (uint32_t(f.luaCraneThread) << 8),
		         f.finishedBuildCommand.id, f.finishedBuildCommand.options,
		         uint32_t(f.newUnitCommands.size()),
		         f.newUnitCommands.tagCounter);
		for (const Command& c : f.newUnitCommands) {
			sink.Put(c.id, c.options, c.tag);
			for (int i = 0; i < c.numParams; ++i) sink.Put(c.params[i]);
		}
		for (const auto& option : f.buildOptions) { sink.Put(option.first, option.second); }
	}
	mark("factory and blocking");
}

uint64_t Sim::StateHash(uint32_t version, bool full) const {
	BARSIM_ZONE("Sim::StateHash");
#ifdef BARSIM_CHECK_CACHES
	full = true;                                               // (a build for tests: every kept digest against a new one)
#endif
	StateSink sink(version, full || frame_ % STATE_HASH_FULL_EVERY == 0);
	HashSections parts;
	sink.Put(frame_,
	         uint32_t(active_.size()));
	for (int id : active_) HashUnit(units_[size_t(id)], sink);
	sink.Count(groundMoveOrder_.size());
	for (const int id : groundMoveOrder_) sink.Put(id);
	sink.Put(uint32_t(factoryUnblocking_),
	         uint32_t(reclaimers_.size()));
	for (const int id : reclaimers_) sink.Put(id);
	sink.Put(uint32_t(featureReclaimers_.size()));
	for (const int id : featureReclaimers_) sink.Put(id);
	HashLuaObjects(sink);   // lane L: alliances and costs Lua set (nothing without)
	sink.End(HashSection::Units, parts);
	// terrain changes, the id pool, yardmap flags
	sink.U64(heightMapEdits_);
	sink.Put(uint32_t(heightMapUpdated_) | (uint32_t(processingHeightBounds_) << 1),
	         map_.currMinHeight, map_.currMaxHeight, tempMinHeight_, tempMaxHeight_);
	const uint64_t pool = unitIdPool_.Hash();
	sink.U64(pool);
	sink.Put(uint32_t(blockingCells_.size()));
	for (const auto& cell : blockingCells_) {
		sink.Put(cell.first);
		sink.Count(cell.second.size());
		for (const int ref : cell.second) sink.Put(ref);
		sink.Put(YardmapStatus(cell.first % map_.mapx, cell.first / map_.mapx));
	}
	sink.Put(uint32_t(features_.size()));
	sink.End(HashSection::Terrain, parts);
	// the synced random stream: where it is (seed and position fix its state)
	sink.U64(rng_.seed);
	sink.U64(rng_.steps);
	sink.U64(rng_.gen.val);
	sink.End(HashSection::Random, parts);
	for (const Feature& f : features_) {
		sink.Put(f.id, f.defIndex, f.team,
		         f.pos, f.heading,
		         f.health, f.crushResistance, f.removeFrame,
		         f.reclaimLeft, f.resources.metal, f.resources.energy, f.lastReclaimFrame, uint32_t(f.deleteMe));
		if (f.ownMetal >= 0.0f || f.ownEnergy >= 0.0f || f.ownReclaimTime > 0.0f) { sink.Put(f.ownMetal, f.ownEnergy, f.ownReclaimTime); }
		sink.Put(uint32_t(f.collidable) | (uint32_t(f.crushable) << 1) | (uint32_t(f.blocking) << 2) | (uint32_t(f.inUpdateQue) << 3)
		      | (uint32_t(f.onGround) << 4) | (uint32_t(f.inWater) << 5) | (uint32_t(f.inAir) << 6));
		sink.Put(f.speedY, f.groundBlockPos, f.creationFrame);
	}
	sink.Put(uint32_t(updateFeatures_.size()));
	for (const int id : updateFeatures_) sink.Put(id);
	sink.End(HashSection::Features, parts);
	// the pathfinder's queued quad-tree updates, per move class in queue order
	pathLayers_.HashQueuedUpdates(sink);
	// every path and queued search, in the path manager's storage order
	pathManager_.HashState(sink);
	// the group paths' fields (nothing when the option is off)
	if (GroupPaths()) sink.U64(pathManager_.GroupPathDigest());
	sink.End(HashSection::Paths, parts);
	// teams, unit resources, extraction claims, wind (economy.cpp)
	sink.Part([this](StateSink& part) { HashEconomy(part); });
	sink.End(HashSection::Economy, parts);
	// unit scripts: threads, static variables, piece transforms, animations
	// (nothing is added when no script library is loaded)
	if (scripts_.HasLibrary()) HashScripts(sink);
	sink.End(HashSection::Scripts, parts);
	// damage, death, wrecks, craters, projectiles (damage.cpp)
	HashCombat(sink, parts);               // (ends the section before the projectiles)
	sink.End(HashSection::Projectiles, parts);
	// line of sight: the sensor maps, instances, every unit's losStatus and
	// cloak state (nothing when it is off)
	HashLos(sink);
	sink.End(HashSection::Sight, parts);
	// the smoothed height field aircraft fly over
	smoothGround_.Hash(sink);
	sink.End(HashSection::Smooth, parts);
	// what a listener keeps that is synced (the Lua host: rules params and the like)
	if (listener_ != nullptr) listener_->HashState(sink);
	for (const ComputerPlayer* player : computerPlayers_) player->HashState(sink);
	sink.End(HashSection::Lua, parts);
	hashFaults_ += sink.Faults();
#ifdef BARSIM_CHECK_CACHES
	if (sink.Faults() != 0) {
		std::fprintf(stderr, "BARSIM_CHECK_CACHES state hash: %d kept digests, frame %d\n", sink.Faults(), frame_);
		std::abort();
	}
#endif
	if (!sink.Old()) {
		for (const uint64_t digest : parts.digests) sink.U64(digest);
	}
	const uint64_t hash = sink.Finish();
	if (!sink.Old()) {
		parts.frame = frame_;
		parts.hash = hash;
		// (a frame hashed again keeps its place)
		if (hashRing_[hashRingAt_].frame != frame_) hashRingAt_ = (hashRingAt_ + 1) % STATE_HASH_RING;
		hashRing_[hashRingAt_] = parts;
	}
	return hash;
}

std::vector<HashSections> Sim::StateHashHistory() const {
	std::vector<HashSections> out;
	for (size_t i = 0; i < STATE_HASH_RING; ++i) {
		const HashSections& row = hashRing_[(hashRingAt_ + STATE_HASH_RING - i) % STATE_HASH_RING];
		if (row.frame >= 0) out.push_back(row);
	}
	return out;
}

std::vector<Sim::UnitDigest> Sim::UnitDigests() const {
	std::vector<UnitDigest> out;
	out.reserve(active_.size());
	for (int id : active_) {
		const Unit& u = units_[size_t(id)];
		UnitDigest row;
		row.id = u.id;
		row.team = u.team;
		row.def = u.def != nullptr ? u.def->name : std::string();
		row.pos = u.pos;
		row.health = u.health;
		StateSink sink(STATE_HASH_VERSION, true);
		HashUnit(u, sink, &row.parts);
		StateSink whole(STATE_HASH_VERSION, true);
		for (const auto& part : row.parts) whole.Put(part.second);
		row.digest = whole.Finish();
		out.push_back(std::move(row));
	}
	return out;
}

std::string Sim::UnitReport() const {
	std::string out;
	char text[160];
	std::snprintf(text, sizeof text, "frame %d units %zu\n", frame_, active_.size());
	out += text;
	for (const UnitDigest& row : UnitDigests()) {
		std::snprintf(text, sizeof text, "unit %d team %d %s digest %016llx pos %.9g %.9g %.9g health %.9g", row.id, row.team,
		              row.def.empty() ? "-" : row.def.c_str(), static_cast<unsigned long long>(row.digest),
		              double(row.pos.x), double(row.pos.y), double(row.pos.z), double(row.health));
		out += text;
		for (const auto& part : row.parts) {
			std::snprintf(text, sizeof text, " | %s %016llx", part.first, static_cast<unsigned long long>(part.second));
			out += text;
		}
		out += "\n";
	}
	return out;
}

std::string Sim::StateHashReport() const {
	std::string out;
	char text[64];
	for (const HashSections& row : StateHashHistory()) {
		std::snprintf(text, sizeof text, "frame %d hash %016llx", row.frame, static_cast<unsigned long long>(row.hash));
		out += text;
		for (size_t i = 0; i < HASH_SECTIONS; ++i) {
			std::snprintf(text, sizeof text, " %s %016llx", HASH_SECTION_NAMES[i], static_cast<unsigned long long>(row.digests[i]));
			out += text;
		}
		out += "\n";
	}
	return out;
}

}  // namespace barsim
