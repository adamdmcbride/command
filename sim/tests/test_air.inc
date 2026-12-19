// Aircraft (included by test_core.cpp): the smoothed height mesh, hovering and
// strafing movers, their orders, crashing, air plants.

const char* const kAirDefs = R"({"schema":"barsim.defs.v1","moveDefs":[{"name":"bot2","footprintx":1,"footprintz":1,"maxslope":36}],
"unitDefs":[
 {"id":1,"name":"con","health":150,"speed":208.2,"maxAcc":0.07,"maxDec":0.4275,"turnRate":240,"xsize":4,"zsize":4,"radius":16,"height":8,"mass":110,
  "canMove":true,"canFly":true,"isBuilder":true,"isMobileBuilder":true,"isImmobile":false,"isBuilding":false,"collidable":false,"buildSpeed":60,"buildDistance":136,
  "buildOptions":["pad"],"metalCost":110,"energyCost":3000,"buildTime":600,
  "air":{"wantedHeight":70,"verticalSpeed":3,"hoverAttack":true}},
 {"id":2,"name":"fighter","health":150,"speed":289.2,"maxAcc":0.1825,"maxDec":0.075,"turnRate":0,"xsize":4,"zsize":4,"radius":18,"height":8,"mass":73,
  "canMove":true,"canFly":true,"isImmobile":false,"isBuilding":false,"collidable":false,"metalCost":70,"energyCost":1000,"buildTime":600,
  "air":{"wantedHeight":140,"wingAngle":0.06,"speedToFront":0.063,"crashDrag":0.01,"maxPitch":0.625,"turnRadius":64}},
 {"id":3,"name":"pad","health":500,"xsize":4,"zsize":4,"radius":20,"height":10,"isBuilding":true,"isImmobile":true,"metalCost":10,"energyCost":10,"buildTime":400},
 {"id":4,"name":"bot","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":2,"zsize":2,"radius":10,"height":20,"mass":60,"canMove":true},
 {"id":5,"name":"keeper","health":150,"speed":208.2,"maxAcc":0.07,"maxDec":0.4275,"turnRate":240,"xsize":4,"zsize":4,"radius":16,"height":8,"mass":110,
  "canMove":true,"canFly":true,"canGuard":true,"isImmobile":false,"isBuilding":false,"collidable":false,
  "air":{"wantedHeight":70,"hoverAttack":true,"dlHoverFactor":0.4}}
]})";


void InitAirSim(Sim& sim, Map map) {
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kAirDefs, error));
	CHECK(sim.Init(std::move(map), std::move(defs), error));
	CHECK(sim.SetTeamResource(0, "ms", 5000.0f) && sim.SetTeamResource(0, "es", 5000.0f));
	CHECK(sim.SetTeamResource(0, "m", 4000.0f) && sim.SetTeamResource(0, "e", 4000.0f));
}

Map RidgeMap() {
	Map map;
	std::string error;
	std::vector<float> corners(size_t(257 * 257), 10.0f);
	for (int z = 0; z <= 256; ++z) for (int x = 120; x <= 136; ++x) corners[size_t(z * 257 + x)] = 200.0f;
	CHECK(Map::FromCorners(256, 256, std::move(corners), map, error));
	return map;
}

void TestSmoothMesh() {
	Map map = RidgeMap();
	SmoothHeightMesh mesh;
	mesh.Init(&map, 2, 40, true);
	CHECK(mesh.GetMaxX() == 128 && mesh.GetMaxY() == 128 && mesh.GetResolution() == 16.0f);
	// far from the ridge the plain, on it the ridge, in between a ramp that never dips below the ground
	CHECK_NEAR(mesh.GetHeight(100.0f, 1000.0f), 10.0f, 1e-3);
	CHECK_NEAR(mesh.GetHeight(1024.0f, 1000.0f), 200.0f, 1e-2);
	float last = -1.0f;
	bool rising = true, above = true;
	for (float x = 0.0f; x <= 1024.0f; x += 8.0f) {
		const float h = mesh.GetHeight(x, 1000.0f);
		rising = rising && h >= last - 1e-3f;
		last = h;
	}
	for (int z = 0; z < 128; z += 7) for (int x = 0; x < 128; ++x) above = above && mesh.GetMeshData()[size_t(z * 128 + x)] >= map.corner[size_t(z * 2 * 257 + x * 2)];
	CHECK(rising && above);
	// maximum over 20 samples, blur over 10 each way: the ramp starts 30 samples (480 elmos) before the ridge
	CHECK_NEAR(mesh.GetHeight(960.0f - 31.0f * 16.0f, 1000.0f), 10.0f, 1e-3);
	CHECK(mesh.GetHeight(960.0f - 28.0f * 16.0f, 1000.0f) > 11.0f);

	// a change: nothing for a second, then a quad a frame through three stages
	for (int z = 40; z <= 60; ++z) for (int x = 40; x <= 60; ++x) map.corner[size_t(z * 257 + x)] = 300.0f;
	const uint32_t before = FloatBits(mesh.GetHeight(400.0f, 400.0f));
	mesh.MapChanged(40, 40, 60, 60, 100);
	CHECK(mesh.Busy());
	int changedAt = -1;
	for (int f = 100; f < 300 && changedAt < 0; ++f) {
		mesh.UpdateSmoothMesh(f);
		if (FloatBits(mesh.GetHeight(400.0f, 400.0f)) != before) changedAt = f;
	}
	// released on frame 130 (the buffers swap), then maxima, horizontal and vertical blur of its 2 x 2 quads
	CHECK(changedAt == 130 + 1 + 4 + 4);
	for (int f = changedAt + 1; f < 320; ++f) mesh.UpdateSmoothMesh(f);
	CHECK(!mesh.Busy());
	CHECK_NEAR(mesh.GetHeight(400.0f, 400.0f), 300.0f, 1e-2);
}

// 2D distance and whether the direction vectors are a right-handed orthonormal frame
float AirDist(const Unit& u, float x, float z) { return std::sqrt((u.pos.x - x) * (u.pos.x - x) + (u.pos.z - z) * (u.pos.z - z)); }
bool AirFrameSound(const Unit& u) {
	const Vec3 c = u.frontdir.Cross(u.updir);
	return std::fabs(u.frontdir.Dot(u.updir)) < 2e-3f && std::fabs(c.x - u.rightdir.x) < 2e-2f && std::fabs(c.y - u.rightdir.y) < 2e-2f && std::fabs(c.z - u.rightdir.z) < 2e-2f;
}

void TestHoverAir() {
	Sim sim;
	InitAirSim(sim, RidgeMap());
	const int id = sim.CreateUnit(1, 0, 300.0f, 1000.0f, 0);
	const Unit* u = sim.GetUnit(id);
	CHECK(u->isAir && u->moveDef == nullptr && u->IsMobile() && !u->immobile && !u->blocksAsStructure);
	CHECK(u->air.aircraftState == AircraftState::Landed && u->onTempHoldFire && !u->useAirLos);
	// cruise height: the definition's plus up to 5, drawn at creation
	CHECK(u->air.wantedHeight >= 70.0f && u->air.wantedHeight < 75.0f);
	StepFrames(sim, 3);
	CHECK_NEAR(u->pos.y, 10.0, 1e-3);

	CHECK(sim.GiveOrder(id, Command::Move(1800.0f, 10.0f, 1000.0f)));
	StepFrames(sim, 16);
	CHECK(u->air.aircraftState == AircraftState::Takeoff && u->cs.flying && u->moving && u->useAirLos && !u->onTempHoldFire);
	bool sound = true, clear = true, banked = false;
	float top = 0.0f, fastest = 0.0f, before = 0.0f;
	int landed = -1;
	for (int f = 0; f < 900; ++f) {
		sim.Step();
		sound = sound && AirFrameSound(*u);
		// (the frame it lands on keeps the last step of its descent: at most altitudeRate below)
		clear = clear && u->pos.y - sim.GetMap().HeightReal(u->pos.x, u->pos.z) > -3.0f;
		banked = banked || std::fabs(u->air.currentBank) > 0.01f;
		top = std::max(top, u->pos.y);
		if (u->pos.x > 700.0f && u->pos.x < 720.0f) before = u->pos.y;
		fastest = std::max(fastest, u->speed.Length2D());
		if (landed < 0 && u->air.aircraftState == AircraftState::Landed) landed = f;
	}
	// over the ridge at its height, at full speed, down again at the goal
	CHECK(sound);
	CHECK(clear);
	CHECK(banked);
	CHECK(top > 265.0f && top < 290.0f);
	// already up 240 elmos before the ridge: the ground is at 10 there, the smoothed mesh above 130
	CHECK(before > 170.0f);
	CHECK_NEAR(fastest, 208.2 / 30.0, 0.3);
	CHECK(landed > 100 && AirDist(*u, 1800.0f, 1000.0f) < 70.0f);
	CHECK(u->queue.empty() && !u->cs.flying && !u->useAirLos && u->speedLen < 1e-3f);
	CHECK_NEAR(u->pos.y, 10.0, 0.5);

	// keep flying when idle (CMD_IDLEMODE 0): hovers; land (1): comes down
	Command idle;
	idle.id = CMD_IDLEMODE;
	idle.PushParam(0.0f);
	CHECK(sim.GiveOrder(id, idle) && u->queue.empty());
	StepFrames(sim, 250);
	CHECK(u->air.aircraftState == AircraftState::Hovering);
	CHECK_NEAR(u->pos.y, 10.0f + u->air.wantedHeight, 6.0);
	idle.params[0] = 1.0f;
	CHECK(sim.GiveOrder(id, idle));
	StepFrames(sim, 300);
	CHECK(u->air.aircraftState == AircraftState::Landed);
	// the order is for aircraft only
	const int bot = sim.CreateUnit(4, 0, 100.0f, 100.0f, 0);
	CHECK(!sim.GiveOrder(bot, idle));

	// a unit that does not land (dlHoverFactor) hovers for ever, buffeted by the synced stream
	const int keeper = sim.CreateUnit(5, 0, 600.0f, 600.0f, 0);
	CHECK(sim.GiveOrder(keeper, Command::Move(700.0f, 10.0f, 600.0f)));
	StepFrames(sim, 400);
	CHECK(sim.GetUnit(keeper)->air.aircraftState == AircraftState::Hovering);
	const uint64_t at = sim.SyncedRandomPosition();
	sim.Step();
	CHECK(sim.SyncedRandomPosition() >= at + 2);

	// a construction aircraft builds from the air, turned to the site
	CHECK(sim.GiveOrder(id, Command::Build(3, 1600.0f, 10.0f, 800.0f, 0)));
	int built = -1;
	float highest = 0.0f;
	for (int f = 0; f < 600 && built < 0; ++f) {
		sim.Step();
		for (const int uid : sim.UnitIds()) {
			const Unit* p = sim.GetUnit(uid);
			if (p->def->id == 3 && !p->beingBuilt) built = uid;
			if (p->def->id == 3 && p->beingBuilt && sim.GetUnitIsBuilding(id) == uid) highest = std::max(highest, u->pos.y);
		}
	}
	CHECK(built >= 0 && highest > 60.0f);
	if (built >= 0) {
		const Unit* p = sim.GetUnit(built);
		CHECK(AirDist(*u, p->pos.x, p->pos.z) < 136.0f + p->radius + 1.0f);
	}
	// a site in reach but behind it: it takes off and turns to it (KeepPointingTo)
	StepFrames(sim, 400);
	CHECK(u->air.aircraftState == AircraftState::Landed);
	const Vec3 behind = u->pos - Vec3(u->frontdir.x, 0.0f, u->frontdir.z) * 90.0f;
	CHECK(sim.GiveOrder(id, Command::Build(3, behind.x, 10.0f, behind.z, 0)));
	bool turned = false;
	for (int f = 0; f < 300; ++f) {
		sim.Step();
		if (sim.GetUnitIsBuilding(id) >= 0 && u->frontdir.Dot((behind - u->pos).Normalized2D()) > 0.9f) turned = true;
	}
	CHECK(turned);
}

void TestAirCollisionAndCrash() {
	// two aircraft head-on: one passes over, the other under, neither is hurt
	Sim sim;
	InitAirSim(sim, Map::Flat(256, 256, 10.0f));
	const int a = sim.CreateUnit(5, 0, 300.0f, 300.0f, 0), b = sim.CreateUnit(5, 0, 300.0f, 1500.0f, 0);
	CHECK(sim.GiveOrder(a, Command::Move(300.0f, 10.0f, 1500.0f)) && sim.GiveOrder(b, Command::Move(300.0f, 10.0f, 300.0f)));
	// (the same cruise height for both, so that only the avoidance parts them)
	CHECK(sim.SetAirMoveTypeNumber(a, "wantedHeight", 70.0f) && sim.SetAirMoveTypeNumber(b, "wantedHeight", 70.0f));
	bool warned = false;
	float apart = 0.0f;
	for (int f = 0; f < 500; ++f) {
		sim.Step();
		const Unit *ua = sim.GetUnit(a), *ub = sim.GetUnit(b);
		if (ua->air.collisionState == AirCollisionState::Direct && ua->air.lastCollidee == b) warned = true;
		if (std::fabs(ua->pos.z - ub->pos.z) < 60.0f) apart = std::max(apart, std::fabs(ua->pos.y - ub->pos.y));
	}
	CHECK(warned);
	CHECK(apart > 60.0f);
	CHECK(sim.GetUnit(a)->health == 150.0f && sim.GetUnit(b)->health == 150.0f);

	// the warning goes with the unit it was about
	CHECK(sim.GiveOrder(a, Command::Move(300.0f, 10.0f, 300.0f)) && sim.GiveOrder(b, Command::Move(300.0f, 10.0f, 1500.0f)));
	for (int f = 0; f < 400 && sim.GetUnit(a)->air.lastCollidee != b; ++f) sim.Step();
	CHECK(sim.GetUnit(a)->air.lastCollidee == b && sim.DestroyUnit(b));
	CHECK(sim.GetUnit(a)->air.lastCollidee == -1 && sim.GetUnit(a)->air.collisionState == AirCollisionState::NoUnit);
	StepFrames(sim, 3);

	// Spring.SetUnitCrashing: not on the ground; in the air it falls, spins,
	// takes no damage and no orders out of it, and dies when it hits the ground
	const int c = sim.CreateUnit(1, 0, 900.0f, 900.0f, 0);
	CHECK(!sim.SetUnitCrashing(c, true));
	CHECK(sim.GiveOrder(c, Command::Move(1500.0f, 10.0f, 900.0f)));
	StepFrames(sim, 90);
	CHECK(sim.SetUnitCrashing(c, true));
	const Unit* uc = sim.GetUnit(c);
	CHECK(uc->crashing && uc->air.aircraftState == AircraftState::Crashing);
	CHECK(!sim.SetUnitCrashing(c, false) && uc->crashing);   // never back
	sim.AddUnitDamage(c, 1000.0f);
	CHECK(uc->health == 150.0f && !uc->isDead);
	const float from = uc->pos.y;
	int died = -1;
	for (int f = 0; f < 200 && died < 0; ++f) {
		sim.Step();
		if (sim.GetUnit(c) == nullptr || sim.GetUnit(c)->isDead) died = f;
	}
	CHECK(from > 60.0f && died > 5);

	// BAR's gadget sets it from within UnitPreDamaged: that damage still
	// counts, but neither it nor the slow update's check of a negative health
	// kills what is falling
	const int d = sim.CreateUnit(1, 0, 900.0f, 900.0f, 0);
	CHECK(sim.GiveOrder(d, Command::Move(1500.0f, 10.0f, 900.0f)));
	StepFrames(sim, 120);
	Sim::CombatCallins callins;
	callins.unitPreDamaged = [&](int unitId, int, float, int, int, bool, float*, float*) { sim.SetUnitCrashing(unitId, true); return false; };
	sim.SetCombatCallins(callins);
	CHECK(sim.AddUnitDamage(d, 151.0f));
	const Unit* ud = sim.GetUnit(d);
	CHECK(ud->health < 0.0f && ud->crashing && !ud->isDead);
	// (a slow update comes every 15 frames)
	StepFrames(sim, 17);
	CHECK(sim.GetUnit(d) != nullptr && !sim.GetUnit(d)->isDead && sim.GetUnit(d)->pos.y > 20.0f);
	StepFrames(sim, 200);
	CHECK(sim.GetUnit(d) == nullptr);
}

void TestStrafeAir() {
	Sim sim;
	InitAirSim(sim, Map::Flat(512, 512, 10.0f));
	const int id = sim.CreateUnit(2, 0, 400.0f, 400.0f, 0);
	const Unit* u = sim.GetUnit(id);
	CHECK(u->isAir && u->def->IsStrafingAirUnit() && !u->def->IsHoveringAirUnit());
	CHECK(u->air.invDrag < 1.0f && u->air.invDrag > 0.9f && u->air.accRate > 0.18f && u->air.accRate < 0.186f);
	CHECK(sim.GiveOrder(id, Command::Move(3500.0f, 10.0f, 2500.0f)));
	bool sound = true, reached = false, flew = false;
	float fastest = 0.0f;
	for (int f = 0; f < 900; ++f) {
		sim.Step();
		sound = sound && (u->air.aircraftState != AircraftState::Flying || AirFrameSound(*u));
		flew = flew || u->air.aircraftState == AircraftState::Flying;
		fastest = std::max(fastest, u->speedLen);
		if (u->queue.empty() && !reached) {
			reached = true;
			CHECK(AirDist(*u, 3500.0f, 2500.0f) < 260.0f);
		}
	}
	CHECK(sound && flew && reached);
	CHECK(fastest > 10.0f && fastest < 10.7f);
	// then it lands by itself
	StepFrames(sim, 600);
	CHECK(u->air.aircraftState == AircraftState::Landed);
	CHECK_NEAR(u->pos.y, 10.0, 0.5);

	// off the map is refused; patrol flies between its points for ever
	CHECK(!sim.GiveOrder(id, Command::Move(-50.0f, 10.0f, 500.0f)));
	CHECK(sim.GiveOrder(id, Command::Patrol(1000.0f, 10.0f, 1000.0f)));
	float nearStart = 1e9f, nearEnd = 1e9f, slow = 99.0f;
	const float sx = u->pos.x, sz = u->pos.z;
	for (int f = 0; f < 2400; ++f) {
		sim.Step();
		if (f > 400) slow = std::min(slow, u->speedLen);
		nearEnd = std::min(nearEnd, AirDist(*u, 1000.0f, 1000.0f));
		if (nearEnd < 200.0f) nearStart = std::min(nearStart, AirDist(*u, sx, sz));
	}
	// the turns cost speed: wing drag and the controls (measured 8.12; 7.48 without wing drag)
	CHECK(slow > 7.9f && slow < 8.4f);
	CHECK(nearEnd < 200.0f && nearStart < 260.0f && !u->queue.empty());

	// Spring.MoveCtrl.SetAirMoveTypeData: names of the strafing mover only
	CHECK(sim.SetAirMoveTypeNumber(id, "turnRadius", 777.0f) && u->air.turnRadius == 777.0f);
	CHECK(!sim.SetAirMoveTypeNumber(id, "turnRate", 10.0f) && !sim.SetAirMoveTypeBool(id, "airStrafe", true));
}

// The landing test of a strafing aircraft looks at the squares under the
// aircraft, not at the spot (CSolidObject::GetMapPos(position) uses pos).
void TestStrafeLandingSpot() {
	struct Run { int frame = -1; Vec3 at, spot; };
	auto run = [](float padX, float padZ) {
		Sim sim;
		InitAirSim(sim, RidgeMap());
		const int id = sim.CreateUnit(2, 0, 300.0f, 1500.0f, 0);
		sim.CreateUnit(3, 0, padX, padZ, 0);
		CHECK(sim.GiveOrder(id, Command::Move(300.0f, 10.0f, 700.0f)));
		Run r;
		const Unit* u = sim.GetUnit(id);
		for (int f = 0; f < 900 && r.frame < 0; ++f) {
			const Vec3 at = u->pos;
			sim.Step();
			if (u->air.aircraftState == AircraftState::Landing && u->air.reservedLandingPos.x != -1.0f) {
				r.frame = f;
				r.at = at;
				r.spot = u->air.reservedLandingPos;
			}
		}
		return r;
	};
	const Run open = run(1800.0f, 1800.0f);
	CHECK(open.frame > 0);
	CHECK(std::fabs(open.at.x - open.spot.x) + std::fabs(open.at.z - open.spot.z) > 150.0f);
	const Run padAtSpot = run(open.spot.x, open.spot.z);
	const Run padBelow = run(open.at.x, open.at.z);
	CHECK(padAtSpot.frame == open.frame);
	CHECK(padBelow.frame > open.frame);
}

// A strafing aircraft's forward missile starts with the aircraft's own speed
// added; a target that becomes neutral is let go at once.
void TestStrafeAttack() {
	// (the first `from` after `anchor`)
	auto with = [](std::string text, const std::string& anchor, const std::string& from, const std::string& to) {
		const size_t at = text.find(from, text.find(anchor));
		CHECK(at != std::string::npos);
		return text.replace(at, from.size(), to);
	};
	DefTable defs;
	std::string error;
	const std::string bot = "\"name\": \"rocketbot\"";
	std::string units = with(kWeaponDefs, bot, "\"speed\": 60", "\"speed\": 150, \"canFly\": true, \"isImmobile\": false, \"air\": {\"wantedHeight\": 100, \"turnRadius\": 64}");
	units = with(units, bot, "\"moveDef\": \"testbot2\",", "");
	CHECK(defs.LoadJsonText(units, error));
	CHECK(defs.LoadCombatDefsJsonText(with(kWeaponCombatDefs, "\"id\": 24", "\"name\": \"rocket\",", "\"name\": \"rocket\", \"onlyForward\": true, \"maxAngle\": 0.6,"), error));
	Sim sim;
	CHECK(sim.Init(Map::Flat(256, 256, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
	sim.AddTeam(0);
	sim.AddTeam(1);
	const int id = sim.CreateUnit(5, 0, 500.0f, 300.0f, 0);
	const int wall = sim.CreateUnit(3, 1, 500.0f, 1400.0f, 0);
	CHECK(sim.GetUnit(id)->isAir && sim.GetUnit(id)->def->IsStrafingAirUnit());
	Command c;
	c.id = CMD_ATTACK;
	c.PushParam(float(wall));
	CHECK(sim.GiveOrder(id, c));
	bool fired = false;
	for (int f = 0; f < 900 && !fired; ++f) {
		sim.TakeCombatEvents();
		const size_t before = sim.Projectiles().size();
		sim.Step();
		if (sim.Projectiles().size() <= before) continue;
		fired = true;
		const Projectile& p = sim.Projectiles().back();
		const Unit* u = sim.GetUnit(id);
		// slower than the missile's own start, so what it has of it comes from the aircraft
		CHECK(u->speedLen > 1.0f);
		CHECK(p.speed.Dot(u->frontdir) > u->speedLen + 0.9f * sim.Defs().combat.weaponDefs[size_t(p.weaponDefIndex)].startVelocity);
	}
	CHECK(fired);
	CHECK(!sim.GetUnit(id)->queue.empty());
	CHECK(sim.SetUnitNeutral(wall, true));
	CHECK(sim.GetUnit(id)->queue.empty() && sim.GetUnit(id)->ws.curTarget.type == WeaponTarget::None);
}

// ---- transports (transport.cpp) ----

const char* const kTransportDefs = R"({"schema":"barsim.defs.v1","moveDefs":[{"name":"bot2","footprintX":2,"footprintZ":2,"maxSlope":36,"maxWaterDepth":22},{"name":"bot3","footprintX":3,"footprintZ":3,"maxSlope":36,"maxWaterDepth":22}],
"unitDefs":[
 {"id":1,"name":"lifter","health":300,"speed":207,"maxAcc":0.1,"maxDec":0.5,"turnRate":550,"xsize":4,"zsize":4,"radius":16,"height":12,"mass":70,
  "canMove":true,"canFly":true,"isImmobile":false,"isBuilding":false,"collidable":false,"cantBeTransported":true,
  "air":{"wantedHeight":70,"verticalSpeed":3,"transportCapacity":1,"transportSize":2,"transportMass":150,"loadingRadius":300,"releaseHeld":true,"unloadSpread":1}},
 {"id":2,"name":"bot","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":60,"canMove":true},
 {"id":3,"name":"wide","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot3","xsize":6,"zsize":6,"radius":10,"height":20,"mass":60,"canMove":true},
 {"id":4,"name":"heavy","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":200,"canMove":true},
 {"id":5,"name":"shy","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":60,"canMove":true,"cantBeTransported":true},
 {"id":6,"name":"own","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":60,"canMove":true,"transportByEnemy":false},
 {"id":7,"name":"tomb","health":300,"speed":207,"maxAcc":0.1,"maxDec":0.5,"turnRate":550,"xsize":4,"zsize":4,"radius":16,"height":12,"mass":70,
  "canMove":true,"canFly":true,"isImmobile":false,"isBuilding":false,"collidable":false,
  "air":{"wantedHeight":70,"verticalSpeed":3,"transportCapacity":4,"transportSize":2,"transportMass":150,"loadingRadius":300}},
 {"id":8,"name":"tower","health":300,"xsize":4,"zsize":4,"radius":14,"height":30,"mass":100,"isBuilding":true,"isImmobile":true,"collidable":true,"cantBeTransported":false,"levelGround":true}
]})";

void InitTransportSim(Sim& sim) {
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kTransportDefs, error));
	CHECK(sim.Init(Map::Flat(256, 256, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
}

Command TransportCommand(int id, std::initializer_list<float> params, uint8_t options = 0) {
	Command c;
	c.id = id;
	c.options = options;
	for (const float p : params) c.PushParam(p);
	return c;
}

struct TransportEvents : Sim::Listener {
	bool allowEver = true, allowLoad = true, allowUnload = true, engineAnswer = false;
	int asked = 0, loaded = 0, unloaded = 0, stunned = 0, unstunned = 0, stopOrders = 0, moveOrders = 0;
	bool AllowUnitTransport(int, int) override { ++asked; return allowEver; }
	bool AllowUnitTransportLoad(int, int, const Vec3&, bool allowed) override { return engineAnswer ? allowed : (allowLoad && allowed); }
	bool AllowUnitTransportUnload(int, int, const Vec3&, bool allowed) override { return allowUnload && allowed; }
	void UnitLoaded(int, int) override { ++loaded; }
	void UnitUnloaded(int, int) override { ++unloaded; }
	void UnitStunned(int, bool s) override { if (s) ++stunned; else ++unstunned; }
	void UnitCommand(int, const Command& c, bool fromSynced, bool) override {
		if (fromSynced && c.id == CMD_STOP) ++stopOrders;
		if (fromSynced && c.id == CMD_MOVE) ++moveOrders;
	}
};

void TestTransports() {
	// ---- who may be carried (CUnit::CanTransport) ----
	{
		Sim sim;
		TransportEvents ev;
		InitTransportSim(sim);
		sim.SetListener(&ev);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0);
		const int bot = sim.CreateUnit(2, 0, 500.0f, 400.0f, 0), enemy = sim.CreateUnit(2, 1, 560.0f, 400.0f, 0);
		const int wide = sim.CreateUnit(3, 0, 620.0f, 400.0f, 0), heavy = sim.CreateUnit(4, 0, 680.0f, 400.0f, 0);
		const int shy = sim.CreateUnit(5, 0, 740.0f, 400.0f, 0), own = sim.CreateUnit(6, 1, 800.0f, 400.0f, 0), ownAlly = sim.CreateUnit(6, 0, 860.0f, 400.0f, 0);
		const int other = sim.CreateUnit(1, 0, 920.0f, 400.0f, 0);
		CHECK(sim.CanTransportUnit(lifter, bot) && sim.CanTransportUnit(lifter, enemy) && sim.CanTransportUnit(lifter, ownAlly));
		CHECK(!sim.CanTransportUnit(lifter, wide));     // footprint 3 > transportSize 2
		CHECK(!sim.CanTransportUnit(lifter, heavy));    // 200 > transportMass 150
		CHECK(!sim.CanTransportUnit(lifter, shy) && !sim.CanTransportUnit(lifter, other) && !sim.CanTransportUnit(lifter, own));
		CHECK(!sim.CanTransportUnit(bot, enemy) && !sim.CanTransportUnit(lifter, lifter));
		ev.allowEver = false;
		CHECK(!sim.CanTransportUnit(lifter, bot));
		ev.allowEver = true;
		CHECK(sim.AttachUnit(lifter, bot, -1, false));
		CHECK(!sim.CanTransportUnit(lifter, enemy) && !sim.CanTransportUnit(other, bot));      // full; carried already
		CHECK(!sim.AttachUnit(lifter, bot, 3, false) && sim.GetUnit(lifter)->tr.transported[0].piece == 3);   // only another piece
		CHECK(!sim.GetUnit(bot)->tr.inVoid && sim.GetUnit(lifter)->tr.transported.size() == 1);
		CHECK(!sim.AttachUnit(lifter, enemy, -1, false) && sim.AttachUnit(lifter, enemy, -1, true));            // by force
		CHECK(sim.GetUnit(lifter)->tr.capacityUsed == 2 && sim.GetUnit(lifter)->tr.massUsed == 120.0f && sim.GetUnit(lifter)->mass == 190.0f);
		CHECK(sim.SetUnitMass(bot, 80.0f) && sim.GetUnit(lifter)->mass == 210.0f);
		CHECK(sim.DetachUnit(enemy) && !sim.DetachUnit(enemy));
		CHECK(sim.GetUnit(lifter)->tr.capacityUsed == 1 && sim.GetUnit(lifter)->mass == 150.0f);
		// a carried unit that goes: its place and mass come back
		CHECK(sim.DestroyUnit(bot) && sim.GetUnit(lifter)->tr.transported.empty() && sim.GetUnit(lifter)->tr.capacityUsed == 0);
	}

	// ---- load, fly, set down ----
	{
		Sim sim;
		TransportEvents ev;
		InitTransportSim(sim);
		sim.SetListener(&ev);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), bot = sim.CreateUnit(2, 0, 600.0f, 600.0f, 0);
		const Unit* t = sim.GetUnit(lifter);
		const Unit* b = sim.GetUnit(bot);
		StepFrames(sim, 2);
		CHECK(sim.GiveOrder(lifter, TransportCommand(CMD_LOAD_UNITS, {float(bot)})));
		CHECK(b->tr.loadingTransportId == lifter && t->cai.orderTarget == bot);
		int f = 0;
		for (; f < 400 && b->tr.transporterId < 0; ++f) sim.Step();
		CHECK(f < 400 && b->tr.transporterId == lifter && t->tr.transported.size() == 1 && ev.loaded == 1 && ev.stunned == 1);
		CHECK(b->stunned && b->tr.inVoid && !b->groundBlocking && b->tr.loadingTransportId == -1 && t->mass == 130.0f);
		CHECK(t->queue.empty() && t->air.dontLand);
		// taken up from above: the point of contact is the unit's own height over its feet
		CHECK(t->pos.y > 10.0f + 20.0f - 16.0f);
		// nothing reaches what is inside: no damage, no hit, no impulse of its own
		CHECK(sim.AddUnitDamage(bot, 50.0f, 0, -1, -1, Vec3()) && b->health == 100.0f);
		CollisionQuery cq;
		CHECK(!sim.TestRayUnit(bot, b->pos - Vec3(50.0f, 0.0f, 0.0f), b->pos + Vec3(50.0f, 0.0f, 0.0f), &cq));
		// orders wait while it is carried
		CHECK(sim.GiveOrder(bot, Command::Move(100.0f, 10.0f, 100.0f)));
		CHECK(sim.GiveOrder(lifter, Command::Move(1200.0f, 10.0f, 1200.0f)));
		bool with = true, still = true;
		for (f = 0; f < 200; ++f) {
			sim.Step();
			with = with && b->pos.x == t->pos.x && b->pos.y == t->pos.y && b->pos.z == t->pos.z && b->heading == t->heading;
			still = still && b->speed.x == 0.0f && b->speed.z == 0.0f && !b->groundBlocking && b->stunned;
		}
		CHECK(with && still);
		CHECK(AirDist(*t, 1200.0f, 1200.0f) < 60.0f);
		CHECK(t->air.aircraftState == AircraftState::Hovering);   // not to land on its cargo
		// two draws when the order is checked, two when it runs (and as many again per spot that will not do)
		const uint64_t before = sim.SyncedRandomPosition();
		CHECK(sim.GiveOrder(lifter, TransportCommand(CMD_UNLOAD_UNITS, {1000.0f, 10.0f, 1000.0f, 40.0f})));
		CHECK(sim.SyncedRandomPosition() >= before + 4 && (sim.SyncedRandomPosition() - before) % 2 == 0);
		CHECK(t->queue.size() == 2 && t->queue[0].id == CMD_UNLOAD_UNIT && t->queue[0].numParams == 4 && int(t->queue[0].params[3]) == bot);
		CHECK(AirDist(*t, t->queue[0].params[0], t->queue[0].params[2]) > 100.0f);
		const float ux = t->queue[0].params[0], uz = t->queue[0].params[2];
		CHECK(std::sqrt((ux - 1000.0f) * (ux - 1000.0f) + (uz - 1000.0f) * (uz - 1000.0f)) <= 40.0f);
		for (f = 0; f < 500 && b->tr.transporterId >= 0; ++f) sim.Step();
		CHECK(f < 500 && ev.unloaded == 1 && ev.unstunned == 1 && !b->stunned && !b->tr.inVoid && b->tr.unloadingTransportId == lifter);
		CHECK(t->tr.transported.empty() && t->tr.capacityUsed == 0 && t->tr.massUsed == 0.0f && t->mass == 70.0f && !t->air.dontLand);
		// CUnit::DetachUnit: the order it had is gone
		CHECK(ev.stopOrders == 1 && b->queue.empty());
		StepFrames(sim, 120);
		CHECK(AirDist(*b, ux, uz) < 24.0f);
		CHECK_NEAR(b->pos.y, 10.0f, 1e-3);
		// (set down in the square it was last seen over, it goes back on the blocking map with its first slow update in another)
		CHECK(b->health == 100.0f);
		StepFrames(sim, 300);
		CHECK(t->air.aircraftState == AircraftState::Landed);
		CHECK(sim.GiveOrder(bot, Command::Move(700.0f, 10.0f, 900.0f)));
		StepFrames(sim, 60);
		CHECK(AirDist(*b, ux, uz) > 20.0f);
	}

	// ---- area load, LOAD_ONTO, a gadget's no, an empty transport's unload order ----
	{
		Sim sim;
		TransportEvents ev;
		InitTransportSim(sim);
		sim.SetListener(&ev);
		const int a = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), b = sim.CreateUnit(1, 0, 460.0f, 400.0f, 0);
		const int near = sim.CreateUnit(2, 0, 420.0f, 600.0f, 0), far = sim.CreateUnit(2, 0, 480.0f, 640.0f, 0);
		const int late = sim.CreateUnit(2, 0, 900.0f, 900.0f, 0), c = sim.CreateUnit(1, 0, 1000.0f, 900.0f, 0);
		StepFrames(sim, 2);
		CHECK(sim.GiveOrder(a, TransportCommand(CMD_LOAD_UNITS, {450.0f, 10.0f, 620.0f, 150.0f})));
		CHECK(sim.GiveOrder(b, TransportCommand(CMD_LOAD_UNITS, {450.0f, 10.0f, 620.0f, 150.0f})));
		// each takes the nearest nobody else on its side is after
		CHECK(sim.GetUnit(near)->tr.loadingTransportId == a && sim.GetUnit(far)->tr.loadingTransportId == b);
		CHECK(sim.GetUnit(a)->queue.size() == 2 && sim.GetUnit(a)->queue[0].IsInternalOrder());
		CHECK(sim.GiveOrder(late, TransportCommand(CMD_LOAD_ONTO, {float(c)})));
		CHECK(sim.GetUnit(c)->queue.size() == 1 && sim.GetUnit(c)->queue[0].id == CMD_LOAD_UNITS);
		StepFrames(sim, 300);
		CHECK(sim.GetUnit(near)->tr.transporterId == a && sim.GetUnit(far)->tr.transporterId == b && sim.GetUnit(late)->tr.transporterId == c);
		// (the area order ends when nothing more can be taken)
		CHECK(sim.GetUnit(a)->queue.empty() && sim.GetUnit(late)->tr.inVoid);
		// no place in the sea of one's own cargo... and none outside the map
		CHECK(!sim.GiveOrder(a, TransportCommand(CMD_UNLOAD_UNITS, {-500.0f, 10.0f, 900.0f, 50.0f})));
		// a gadget keeps it from setting down
		ev.allowUnload = false;
		CHECK(sim.GiveOrder(a, TransportCommand(CMD_UNLOAD_UNITS, {500.0f, 10.0f, 900.0f, 30.0f})));
		StepFrames(sim, 300);
		CHECK(sim.GetUnit(near)->tr.transporterId == a && !sim.GetUnit(a)->queue.empty());
		ev.allowUnload = true;
		StepFrames(sim, 120);
		CHECK(sim.GetUnit(near)->tr.transporterId == -1);
		CHECK(sim.GiveOrder(a, TransportCommand(CMD_UNLOAD_UNITS, {500.0f, 10.0f, 900.0f, 30.0f})));   // empty: taken, and over at once
		StepFrames(sim, 20);
		CHECK(sim.GetUnit(a)->queue.empty());
	}

	// ---- the transport dies ----
	{
		Sim sim, other;
		TransportEvents ev;
		InitTransportSim(sim);
		InitTransportSim(other);
		sim.SetListener(&ev);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), bot = sim.CreateUnit(2, 0, 430.0f, 400.0f, 0);
		CHECK(sim.AttachUnit(lifter, bot, -1, false));
		CHECK(sim.GiveOrder(lifter, Command::Move(1200.0f, 10.0f, 1200.0f)));
		StepFrames(sim, 120);
		const Unit* b = sim.GetUnit(bot);
		const float up = b->pos.y;
		CHECK(up > 60.0f);
		const uint64_t at = sim.SyncedRandomPosition();
		const Vec3 speed = sim.GetUnit(lifter)->speed;
		CHECK(sim.KillUnit(lifter, false, true));
		// released: in the air, skidding, with a move order to where it is and a share of the speed (one draw)
		CHECK(!b->isDead && b->tr.transporterId == -1 && !b->tr.inVoid && !b->stunned && b->cs.flying && b->cs.skidding && ev.unloaded == 1 && ev.moveOrders == 1);
		CHECK(sim.SyncedRandomPosition() >= at + 1);
		const float share = b->speed.Length() / speed.Length();
		CHECK(share >= 0.499f && share < 1.001f);
		CHECK(b->queue.size() == 1 && b->queue[0].id == CMD_MOVE);
		StepFrames(sim, 120);
		CHECK(b->pos.y < 12.0f && !b->cs.skidding);

		// without releaseHeld the cargo dies with it
		const int tomb = other.CreateUnit(7, 0, 400.0f, 400.0f, 0), inside = other.CreateUnit(2, 0, 430.0f, 400.0f, 0);
		CHECK(other.AttachUnit(tomb, inside, -1, false));
		CHECK(other.KillUnit(tomb, false, true));
		CHECK(other.GetUnit(inside) == nullptr || other.GetUnit(inside)->isDead);
		StepFrames(other, 5);
		CHECK(other.GetUnit(inside) == nullptr && other.GetUnit(tomb) == nullptr);
	}

	// ---- a tower is taken off the blocking map, set down on the build grid, facing as ordered ----
	{
		Sim sim;
		InitTransportSim(sim);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), tower = sim.CreateUnit(8, 0, 504.0f, 504.0f, 0);
		const Unit* w = sim.GetUnit(tower);
		CHECK(w->blocksAsStructure);
		CHECK(sim.GiveOrder(lifter, TransportCommand(CMD_LOAD_UNITS, {float(tower)})));
		StepFrames(sim, 250);
		CHECK(w->tr.transporterId == lifter && !w->blocksAsStructure && w->pos.y > 40.0f);
		CHECK(sim.GiveOrder(lifter, TransportCommand(CMD_UNLOAD_UNITS, {1000.0f, 10.0f, 1000.0f, 60.0f, 1.0f})));
		CHECK(w->buildFacing == 1);
		StepFrames(sim, 600);
		CHECK(w->tr.transporterId == -1 && w->blocksAsStructure && w->heading == 16384 && w->pos.y == 10.0f);
		CHECK(std::fmod(w->pos.x, 16.0f) == 0.0f && std::fmod(w->pos.z, 16.0f) == 0.0f);
	}

	// ---- dropped (Spring.UnitDetachFromAir), physics by hand, synced state ----
	{
		Sim sim, twin;
		InitTransportSim(sim);
		InitTransportSim(twin);
		int ids[2][2];
		Sim* both[2] = {&sim, &twin};
		for (int i = 0; i < 2; ++i) {
			ids[i][0] = both[i]->CreateUnit(1, 0, 400.0f, 400.0f, 0);
			ids[i][1] = both[i]->CreateUnit(2, 0, 430.0f, 400.0f, 0);
			CHECK(both[i]->AttachUnit(ids[i][0], ids[i][1], -1, false));
			CHECK(both[i]->GiveOrder(ids[i][0], Command::Move(1000.0f, 10.0f, 400.0f)));
		}
		bool equal = true;
		for (int f = 0; f < 150; ++f) { sim.Step(); twin.Step(); equal = equal && sim.StateHash() == twin.StateHash(); }
		CHECK(equal);
		const Unit* b = sim.GetUnit(ids[0][1]);
		const float from = b->pos.y;
		CHECK(sim.DetachUnitFromAir(ids[0][1], Vec3(900.0f, 10.0f, 700.0f)));
		CHECK(b->tr.falling && b->queue.size() == 1 && sim.StateHash() != twin.StateHash());
		CHECK_NEAR(b->pos.y, sim.GetUnit(ids[0][0])->pos.y - 20.0f, 1e-3);
		// (the engine's quirk: a unit dropped at rest counts as stopped, whatever
		// pulls at it, and hangs there until something gives it a speed)
		StepFrames(sim, 10);
		CHECK(b->tr.falling && b->pos.y < from && b->speed.y == 0.0f);
		CHECK(sim.SetUnitPhysics(ids[0][1], Vec3(900.0f, 12.0f, 400.0f), Vec3(0.0f, -0.5f, 0.0f), Vec3(1.0f, 1.0f, 1.0f)));
		StepFrames(sim, 1);
		CHECK(b->tr.falling && b->pos.y <= 12.0f && b->pos.y > 10.0f);
		CHECK(AirDist(*b, 900.0f, 400.0f) < 3.0f);
		StepFrames(sim, 200);
		CHECK(!b->tr.falling);
		CHECK_NEAR(b->pos.y, 10.0f, 1e-2);
		CHECK(sim.SetUnitPhysics(ids[0][1], Vec3(700.0f, 60.0f, 700.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)));
		CHECK_NEAR(b->pos.x, 700.0f, 1e-3);
		CHECK(b->speedLen == 1.0f && b->dragScales.x == 0.0f);
		CHECK(sim.SetUnitDirVectors(ids[0][1], Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), Vec3(0.0f, 1.0f, 0.0f), true));
		CHECK(std::abs(int(b->heading) - 16384) < 4 && b->buildFacing == 1);
		const uint64_t h = twin.StateHash();
		CHECK(twin.SetUnitLoadingTransport(ids[1][1], 5) && twin.StateHash() != h);
	}

	// ---- an explosion on a unit a piece of which was hit (DoExplosionDamage) ----
	{
		Sim sim;
		InitHitSim(sim, true);
		const int tank = sim.CreateUnit(3, 0, 500.0f, 500.0f, 0);
		const Unit* u = sim.GetUnit(tank);
		const Vec3 at = u->pos + Vec3(30.0f, 14.0f, 0.0f);     // 26 from the turret (4 wide each way), further from the hull's top edge
		const auto blast = [&](int piece) {
			const float before = u->health;
			if (piece >= 0) CHECK(sim.SetUnitLastHitPiece(tank, piece));
			ExplosionParams params;
			params.pos = at;
			params.damages = DamageArray(10.0f);
			params.damageAreaOfEffect = 40.0f;
			params.explosionSpeed = 1000.0f;
			params.damageGround = false;
			sim.Explosion(params);
			sim.Step();
			return before - u->health;
		};
		// linear falloff from the surface: (r + 0.001 - d) / (r + 0.001); hull: box 10 each way up to 10 high
		const float turret = blast(1), hull = blast(0), own = blast(-1);
		CHECK_NEAR(turret, 10.0f * (40.001f - 26.0f) / 40.001f, 0.15f);
		CHECK_NEAR(hull, 10.0f * (40.001f - std::sqrt(400.0f + 16.0f)) / 40.001f, 0.15f);
		CHECK(std::fabs(own - turret) > 0.05f || std::fabs(own - hull) > 0.05f);
		// the mark counts on its own frame only
		CHECK(sim.SetUnitLastHitPiece(tank, 1));
		sim.Step();
		const float later = blast(-1);
		CHECK_NEAR(later, own, 0.15f);
	}

	// ---- the map's highest ground follows a change (CReadMap::UpdateHeightBounds) ----
	{
		DefTable defs;
		std::string error;
		CHECK(defs.LoadJsonText(kTransportDefs, error));
		std::vector<float> corners(size_t(257 * 257), 10.0f);
		corners[size_t(100 * 257 + 100)] = 250.0f;
		Map map;
		CHECK(Map::FromCorners(256, 256, std::move(corners), map, error));
		Sim sim;
		CHECK(sim.Init(std::move(map), std::move(defs), error));
		const int tower = sim.CreateUnit(8, 0, 800.0f, 800.0f, 0);
		StepFrames(sim, 35);
		CHECK(sim.GetMap().currMaxHeight == 250.0f);
		CHECK(sim.FlattenGround(tower));
		CHECK(sim.GetMap().corner[size_t(100 * 257 + 100)] < 250.0f);
		int f = 0;
		for (; f < 200 && sim.GetMap().currMaxHeight == 250.0f; ++f) sim.Step();
		// noticed on the next frame divisible by 30, there 30 frames after it
		CHECK(sim.Frame() == 90);
		CHECK(sim.GetMap().currMaxHeight >= 10.0f && sim.GetMap().currMaxHeight < 250.0f);
	}
}

// CBombDropper with torpedoes: what a torpedo launcher on an aircraft is
void TestAirTorpedo() {
	auto with = [](std::string text, const std::string& anchor, const std::string& from, const std::string& to) {
		const size_t at = text.find(from, text.find(anchor));
		CHECK(at != std::string::npos);
		return text.replace(at, from.size(), to);
	};
	const std::string bot = "\"name\": \"rocketbot\"";
	const auto make = [&](Sim& sim, float ground, const std::string& air) {
		DefTable defs;
		std::string error;
		std::string units = with(kWeaponDefs, bot, "\"speed\": 60", "\"speed\": 150, \"canFly\": true, \"isImmobile\": false, \"air\": {\"wantedHeight\": 60, \"turnRadius\": 64" + air + "}");
		units = with(units, bot, "\"moveDef\": \"testbot2\",", "");
		CHECK(defs.LoadJsonText(units, error));
		CHECK(defs.LoadCombatDefsJsonText(with(with(kWeaponCombatDefs, "\"id\": 24", "\"MissileLauncher\"", "\"TorpedoLauncher\""), "\"id\": 24", "\"name\": \"rocket\",", "\"name\": \"rocket\", \"waterWeapon\": true, \"range\": 300,"), error));
		CHECK(sim.Init(Map::Flat(256, 256, ground), std::move(defs), error));
		for (const int t : {0, 1}) { sim.SetAllyTeam(t, t); sim.AddTeam(t); }
	};
	// dropped with the aircraft's own speed, over water, some way before the target
	Sim sim;
	make(sim, -30.0f, "");
	const int id = sim.CreateUnit(5, 0, 500.0f, 300.0f, 0);
	const int wall = sim.CreateUnit(3, 1, 500.0f, 1400.0f, 0);
	CHECK(sim.GetUnit(id)->weapons[0].dropTorpedoes && sim.GetUnit(id)->weapons[0].IsBombDropper() && sim.GetUnit(id)->weapons[0].noAutoTarget);
	Command c;
	c.id = CMD_ATTACK;
	c.PushParam(float(wall));
	CHECK(sim.GiveOrder(id, c));
	bool fired = false;
	for (int f = 0; f < 900 && !fired; ++f) {
		const size_t before = sim.Projectiles().size();
		sim.Step();
		if (sim.Projectiles().size() <= before) continue;
		fired = true;
		const Projectile& p = sim.Projectiles().back();
		const Unit* u = sim.GetUnit(id);
		CHECK(p.type == ProjectileType::Torpedo && p.targetUnitId == wall);
		CHECK(std::fabs(p.speed.x - u->speed.x) < 0.2f && std::fabs(p.speed.z - u->speed.z) < 0.2f);
		const float away = AirDist(*u, 500.0f, 1400.0f);
		CHECK(away > 60.0f && away < 700.0f && u->frontdir.z > 0.0f);
	}
	CHECK(fired);

	// not at what stands on dry land
	Sim dry;
	make(dry, 10.0f, "");
	const int d = dry.CreateUnit(5, 0, 500.0f, 300.0f, 0), w2 = dry.CreateUnit(3, 1, 500.0f, 1400.0f, 0);
	c.params[0] = float(w2);
	dry.GiveOrder(d, c);
	StepFrames(dry, 400);
	CHECK(dry.Projectiles().empty());

	// a hovering aircraft throws it 5 elmos a frame the way it aims
	Sim hover;
	make(hover, -30.0f, ", \"hoverAttack\": true");
	const int h = hover.CreateUnit(5, 0, 500.0f, 300.0f, 0), w3 = hover.CreateUnit(3, 1, 500.0f, 1400.0f, 0);
	c.params[0] = float(w3);
	CHECK(hover.GiveOrder(h, c));
	fired = false;
	for (int f = 0; f < 900 && !fired; ++f) {
		const size_t before = hover.Projectiles().size();
		hover.Step();
		if (hover.Projectiles().size() <= before) continue;
		fired = true;
		CHECK_NEAR(hover.Projectiles().back().speed.Length(), 5.0f, 0.5f);
		// (downwards, where the target is; the aircraft itself flies level)
		CHECK(hover.Projectiles().back().speed.y < hover.GetUnit(h)->speed.y - 0.1f);
	}
	CHECK(fired);
}

// CUnit::TempHoldFire: a builder's weapons rest while it works, if nobody objects
void TestBuilderHoldFire() {
	struct Holds : Sim::Listener {
		bool hold = true;
		int asked = 0, cmd = 0;
		bool AllowBuilderHoldFire(int, int cmdId) override { ++asked; cmd = cmdId; return hold; }
	};
	for (const bool hold : {true, false}) {
		DefTable defs;
		std::string error, units = kWeaponDefs;
		const std::string from = "\"speed\": 60";
		const size_t at = units.find(from, units.find("\"name\": \"rocketbot\""));
		CHECK(at != std::string::npos);
		units.replace(at, from.size(), "\"speed\": 60, \"isBuilder\": true, \"isMobileBuilder\": true, \"canRepair\": true, \"canAssist\": true, \"buildSpeed\": 1, \"repairSpeed\": 1, \"buildDistance\": 200");
		CHECK(defs.LoadJsonText(units, error) && defs.LoadCombatDefsJsonText(kWeaponCombatDefs, error));
		Sim sim;
		Holds ev;
		ev.hold = hold;
		CHECK(sim.Init(Map::Flat(128, 128, 10.0f), std::move(defs), error));
		for (const int t : {0, 1}) { sim.SetAllyTeam(t, t); sim.AddTeam(t); }
		CHECK(sim.SetTeamResource(0, "es", 5000.0f) && sim.SetTeamResource(0, "e", 4000.0f));
		sim.SetListener(&ev);
		const int id = sim.CreateUnit(5, 0, 500.0f, 500.0f, 0), wall = sim.CreateUnit(3, 0, 560.0f, 500.0f, 0);
		CHECK(sim.AddUnitDamage(wall, 50.0f, 0, -1, -1, Vec3()));
		CHECK(sim.GiveOrder(id, Command::Repair(wall)));
		bool held = false;
		for (int f = 0; f < 60; ++f) { sim.Step(); held = held || sim.GetUnit(id)->onTempHoldFire; }
		CHECK(ev.asked > 0 && ev.cmd == CMD_REPAIR);
		CHECK(held == hold);
		CHECK(sim.GiveOrder(id, Command::Stop()));
		StepFrames(sim, 2);
		CHECK(!sim.GetUnit(id)->onTempHoldFire);
	}
}

// CMobileCAI::ExecuteGuard (mobile_guard_cai.cpp)
void TestMobileGuard() {
	Sim sim;
	InitAirSim(sim, Map::Flat(256, 256, 10.0f));
	const int guard = sim.CreateUnit(5, 0, 300.0f, 300.0f, 0), bot = sim.CreateUnit(4, 0, 900.0f, 900.0f, 0);
	const Unit* g = sim.GetUnit(guard);
	const Unit* b = sim.GetUnit(bot);
	StepFrames(sim, 2);
	CHECK(sim.GiveOrder(guard, Command::Guard(bot)));
	StepFrames(sim, 400);
	// beside a unit that stands: its radius, its own and 100 away, and within 50 of that
	const float beside = AirDist(*g, b->pos.x, b->pos.z);
	CHECK(beside > 70.0f && beside < 180.0f && g->queue.size() == 1 && g->mover.maxWantedSpeed == g->mover.maxSpeed);
	CHECK(sim.GiveOrder(bot, Command::Move(1800.0f, 10.0f, 900.0f)));
	bool near = true;
	int slow = 0;
	for (int f = 0; f < 350; ++f) {
		sim.Step();
		if (f > 60) near = near && AirDist(*g, b->pos.x, b->pos.z) < 320.0f;
		slow += (g->mover.maxWantedSpeed < 3.0f);
	}
	CHECK(near);
	CHECK(slow > 100);     // it flies at the speed of what it guards
	CHECK(b->pos.x > 1300.0f);
	CHECK(sim.KillUnit(bot, false, true));
	StepFrames(sim, 60);
	CHECK(g->queue.empty() && g->mover.maxWantedSpeed == g->mover.maxSpeed);
}

void TestAircraft() {
	TestSmoothMesh();
	TestHoverAir();
	TestAirCollisionAndCrash();
	TestStrafeAir();
	TestStrafeLandingSpot();
	TestStrafeAttack();
	TestTransports();
	TestAirTorpedo();
	TestBuilderHoldFire();
	TestMobileGuard();

	// an air plant: the aircraft leaves by taking off, to the rally point
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(sim.GiveOrder(fac, Command::Move(400.0f, 10.0f, 420.0f)));
	CHECK(sim.GiveOrder(fac, Command::Produce(4)));
	int air = -1;
	for (int f = 0; f < 400 && air < 0; ++f) {
		sim.Step();
		if (FirstCreated(sim, 4) >= 0 && !sim.GetUnit(FirstCreated(sim, 4))->beingBuilt) air = FirstCreated(sim, 4);
	}
	CHECK(air >= 0);
	if (air >= 0) {
		const Unit* u = sim.GetUnit(air);
		CHECK(u->isAir);
		StepFrames(sim, 2);
		// "dummy rallypoint": a move to where it stands, then the rally point (jittered)
		CHECK(u->queue.size() >= 1 && u->queue.back().id == CMD_MOVE);
		StepFrames(sim, 60);
		CHECK(u->cs.flying && u->pos.y > 30.0f);
		StepFrames(sim, 200);
		// the jitter adds up to 2 pi elmos to each coordinate of the rally point
		CHECK(AirDist(*u, 403.0f, 423.0f) < 70.0f);
	}

	// CUnit::buildProgress is 0 until FinishedBuilding, also for a unit created finished
	struct SeesCreation : Sim::Listener {
		Sim* sim = nullptr;
		float progress = -1.0f;
		void OnUnitEvent(const Sim::UnitEvent& ev) override { if (ev.type == Sim::UnitEvent::Created) progress = sim->GetUnit(ev.id)->buildProgress; }
	} sees;
	Sim created;
	InitAirSim(created, Map::Flat(64, 64, 10.0f));
	sees.sim = &created;
	created.SetListener(&sees);
	const int made = created.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(sees.progress == 0.0f && created.GetUnit(made)->buildProgress == 1.0f);

	// the same match twice, aircraft and all: equal hashes every frame
	Sim one, two;
	InitAirSim(one, RidgeMap());
	InitAirSim(two, RidgeMap());
	bool equal = true;
	for (Sim* s : {&one, &two}) {
		const int p = s->CreateUnit(1, 0, 300.0f, 900.0f, 0), q = s->CreateUnit(2, 0, 600.0f, 900.0f, 0);
		CHECK(s->GiveOrder(p, Command::Move(1700.0f, 10.0f, 1100.0f)) && s->GiveOrder(q, Command::Move(1700.0f, 10.0f, 600.0f)));
	}
	for (int f = 0; f < 300; ++f) {
		one.Step();
		two.Step();
		equal = equal && one.StateHash() == two.StateHash();
	}
	CHECK(equal);
	// and the hash sees an aircraft's mover
	const uint64_t h = one.StateHash();
	const std::vector<int> ids = one.UnitIds();
	CHECK(one.SetAirMoveTypeNumber(ids[0], "wantedHeight", 99.0f) && one.StateHash() != h);
}
