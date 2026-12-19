// BAR native simulation tests (GPL v2 or later).
//
// The rest of what earlier mutation checks changed without a unit test
// noticing (sim/README.md). Expected values are worked out here from Recoil's
// rules, not taken from this sim's output.

void TestMutationsSight() {
	// CLosHandler::InLos / InAirLos: global LOS answers for every place and unit
	Sim sim;
	InitLosSim(sim, Map::Flat(256, 256, 10.0f));
	sim.CreateUnit(1, 0, 400.0f, 400.0f, 0);
	const int foe = sim.CreateUnit(1, 1, 1800.0f, 1800.0f, 0);
	StepFrames(sim, 5);
	const Vec3 far(1600.0f, 10.0f, 300.0f);
	const Unit& f = *sim.GetUnit(foe);
	CHECK(!sim.IsPosInLos(far, 0) && !sim.IsPosInAirLos(far, 0) && !sim.IsUnitInLos(f, 0) && !sim.IsUnitInAirLos(f, 0));
	sim.SetGlobalLos(0, true);
	CHECK(sim.IsPosInLos(far, 0));
	CHECK(sim.IsPosInAirLos(far, 0));
	CHECK(sim.IsUnitInLos(f, 0));
	CHECK(sim.IsUnitInAirLos(f, 0));
	// ("isCloaked always overrides globalLOS")
	SimTestAccess{sim}.U(foe).los.isCloaked = true;
	CHECK(!sim.IsUnitInLos(f, 0) && !sim.IsUnitInAirLos(f, 0) && sim.IsUnitInLos(f, 1));
}

void TestMutationsGround() {
	// CMoveMath::IsNonBlocking: no CSTATE_BIT_SOLIDOBJECTS, no obstacle
	{
		Sim sim;
		InitWeaponSim(sim);
		const int a = sim.CreateUnit(7, 0, 300.0f, 300.0f, 0), b = sim.CreateUnit(7, 0, 360.0f, 300.0f, 0);
		StepFrames(sim, 20);
		SimTestAccess x{sim};
		CHECK(x.U(b).groundBlocking && !x.IsNonBlocking(b, a));
		x.U(b).solidObjects = false;
		CHECK(x.U(b).groundBlocking && x.IsNonBlocking(b, a));
	}
	// LuaSyncedCtrl::SetUnitMidAndAimPos: quadField.RemoveUnit, then MovedUnit: last of its cell (spring::VectorErase
	// puts the last in its place: a b c, c b, c b a)
	{
		Sim sim;
		InitWeaponSim(sim);
		const int a = sim.CreateUnit(3, 0, 60.0f, 60.0f, 0), b = sim.CreateUnit(3, 0, 60.0f, 100.0f, 0), c = sim.CreateUnit(3, 0, 60.0f, 20.0f, 0);
		sim.Step();
		std::vector<int> out;
		sim.GetUnitsInRectangle(Vec3(0.0f, 0.0f, 0.0f), Vec3(120.0f, 0.0f, 120.0f), out);
		CHECK((out == std::vector<int>{a, b, c}));
		CHECK(sim.SetUnitMidAndAimPos(a, Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f)));
		out.clear();
		sim.GetUnitsInRectangle(Vec3(0.0f, 0.0f, 0.0f), Vec3(120.0f, 0.0f, 120.0f), out);
		CHECK((out == std::vector<int>{c, b, a}));
	}
	// HandleFeatureCollisions: a wreck that moves is pushed, and pushes
	for (const bool moving : {true, false}) {
		Sim sim;
		InitHitSim(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wreck = sim.CreateFeature(4, 310.0f, 304.0f, 0);     // 2 x 2 squares: radius 8
		CHECK(wreck >= 0);
		SimTestAccess x{sim};
		Unit& u = x.U(bot);
		Feature& f = x.F(wreck);
		f.cs.speedX = moving ? 0.5f : 0.0f;
		u.speed = Vec3(0.0f, 0.0f, 2.0f);
		u.speedLen = 2.0f;
		u.mover.forceFromMovingCollidees = Vec3();
		const Vec3 before = f.pos, mid = sim.GetFeatureMidPos(wreck);
		x.MoveOrder() = {bot};
		x.FeatureCollisions(bot);
		x.FeatureMoves();
		if (!moving) {
			CHECK(u.mover.forceFromMovingCollidees.SqLength() == 0.0f && f.pos.x == before.x && f.pos.z == before.z);
			continue;
		}
		// (GroundMoveType.cpp, HandleFeatureCollisions)
		const float sx = u.pos.x - before.x, sz = u.pos.z - before.z;
		const float dist = std::sqrt(sx * sx + sz * sz) + 0.1f;
		const float pen = std::max((11.0f + float(std::max(f.xsize, f.zsize)) * 4.0f) - dist, 1.0f);
		const float response = std::min(16.0f, pen * 0.5f);
		const float dx = sx / dist, dz = sz / dist;
		const float m1 = u.mass, m2 = f.mass * 10000.0f;
		const float c = (1.0f - std::fabs(u.frontdir.x * -dx + u.frontdir.z * -dz)) * 5.0f;
		const float s1 = m1 * 2.0f * c, s2 = m2 * 1.0f * c;
		const float r1 = s1 / (s1 + s2 + 1.0f), r2 = s2 / (s1 + s2 + 1.0f);
		const float own = std::clamp(1.0f - r1, 0.01f, 0.99f), its = std::clamp(1.0f - r2, 0.01f, 0.99f);
		CHECK_NEAR(u.mover.forceFromMovingCollidees.x, dx * response * own, 1e-4);
		CHECK_NEAR(u.mover.forceFromMovingCollidees.z, dz * response * own, 1e-4);
		CHECK_NEAR(f.pos.x, before.x - dx * response * its, 1e-4);
		CHECK_NEAR(f.pos.z, before.z - dz * response * its, 1e-4);
		CHECK_NEAR(sim.GetFeatureMidPos(wreck).x - f.pos.x, mid.x - before.x, 1e-4);
		CHECK(f.pos.x != before.x);
	}
	// CGroundMoveType::SetNextWayPoint: the waypoint's own square (SquareIsBlocked), not the footprint around it
	{
		Sim sim;
		InitWeaponSim(sim);
		sim.CreateUnit(3, 1, 400.0f, 400.0f, 0);    // squares 48 to 51
		const int runner = sim.CreateUnit(7, 0, 300.0f, 400.0f, 0);
		sim.Step();
		SimTestAccess x{sim};
		GroundMover& m = x.U(runner).mover;
		for (const int square : {47, 48}) {
			m.wantRepath = false;
			m.earlyCurrWayPoint = m.earlyNextWayPoint = Vec3(float(square) * 8.0f + 4.0f, 10.0f, 404.0f);
			x.SetNextWayPoint(runner);
			CHECK(m.wantRepath == (square == 48));
			m.wantRepath = false;
			m.earlyCurrWayPoint = Vec3(304.0f, 10.0f, 404.0f);
			x.SetNextWayPoint(runner);
			CHECK(m.wantRepath == (square == 48));
		}
	}
	// CGround::LineGroundCol: each triangle of a square has its own normal
	{
		std::vector<float> corners(size_t(65 * 65), 10.0f);
		corners[size_t(20 * 65 + 21)] = 18.0f;      // the square (20, 20): its top right corner
		corners[size_t(50 * 65 + 50)] = 58.0f;      // (the line is cut off at the map's highest ground, and a start below its square's corner is a hit)
		Map map;
		std::string error;
		CHECK(Map::FromCorners(64, 64, std::move(corners), map, error));
		DefTable defs;
		CHECK(defs.LoadJsonText(kTestDefs, error));
		Sim sim;
		CHECK(sim.Init(std::move(map), std::move(defs), error));
		SimTestAccess x{sim};
		// top left triangle: 10 + dx; bottom right: 10 + (8 - dz); straight down, a little aslant
		CHECK_NEAR(x.GroundCol(Vec3(162.0f, 60.0f, 161.0f), Vec3(162.0f, 0.0f, 161.0f)), 60.0f - 12.0f, 1e-3);
		CHECK_NEAR(x.GroundCol(Vec3(166.0f, 60.0f, 165.0f), Vec3(166.0f, 0.0f, 165.0f)), 60.0f - 13.0f, 1e-3);
		// the neighbour on the right, (21, 20): top left 18 - dx - ... : its own two planes
		CHECK_NEAR(x.GroundCol(Vec3(170.0f, 60.0f, 161.0f), Vec3(170.0f, 0.0f, 161.0f)), 60.0f - (18.0f - 2.0f - 1.0f), 1e-3);
		CHECK_NEAR(x.GroundCol(Vec3(174.0f, 60.0f, 166.0f), Vec3(174.0f, 0.0f, 166.0f)), 60.0f - 10.0f, 1e-3);
	}
}

struct StartBuildingScript : NullUnitScript {
	using NullUnitScript::NullUnitScript;
	void Announce() { hasStartBuilding_ = true; }
	float heading = -9.0f, pitch = -9.0f;
	int calls = 0;
	using NullUnitScript::StartBuilding;
	void StartBuilding(float h, float p) override { heading = h; pitch = p; ++calls; }
};

void TestMutationsBuilder() {
	// CBuilder::ScriptStartBuilding: from midPos, wherever Lua put it
	Sim sim;
	InitBuildSim(sim, Map::Flat(128, 128, 10.0f));
	sim.SetScriptLibrary(HitModelLibrary());
	const int con = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0);
	const int prey = sim.CreateUnit(3, 1, 430.0f, 400.0f, 0);
	SimTestAccess x{sim};
	CHECK(sim.SetUnitMidAndAimPos(con, Vec3(0.0f, 25.0f, 10.0f), Vec3(0.0f, 5.0f, 0.0f)));
	auto made = std::make_unique<StartBuildingScript>(&sim.Scripts(), con);
	StartBuildingScript* script = made.get();
	script->Announce();
	sim.ReplaceUnitScript(con, std::move(made));
	const Unit& u = *sim.GetUnit(con);
	x.StartBuilding(con, u.pos + Vec3(0.0f, 25.0f, 60.0f));       // straight ahead of the midpoint
	CHECK(script->calls == 1);
	CHECK_NEAR(script->heading, 0.0f, 1e-3);
	CHECK_NEAR(script->pitch, 0.0f, 1e-3);
	x.StartBuilding(con, u.pos + Vec3(30.0f, 25.0f, 10.0f));      // a quarter turn beside it
	CHECK_NEAR(script->heading, 1.5707963f, 1e-2);
	x.StartBuilding(con, u.pos + Vec3(0.0f, 65.0f, 50.0f));       // 45 degrees up from it
	CHECK_NEAR(script->pitch, 0.7853982f, 1e-3);

	// CBuilder::StopBuild: curCapture too
	x.Capture(con, prey);
	CHECK(x.U(con).builder.curCapture == prey);
	x.StopBuild(con);
	CHECK(x.U(con).builder.curCapture == -1);

	// CCommandAI::AllowedCommand: no order outside the map ("if (!aiOrder) ... IsInBounds" for these)
	for (const int id : {CMD_MOVE, CMD_FIGHT, CMD_PATROL}) {
		Command c;
		c.id = id;
		c.PushParam(400.0f); c.PushParam(10.0f); c.PushParam(1030.0f);
		CHECK(!sim.GiveOrder(con, c));
		c.params[2] = 1000.0f;
		CHECK(sim.GiveOrder(con, c));
	}
	CHECK(sim.GiveOrder(con, Command::Stop()));

	// CSolidObject::Block (BlockMapPosChanged): a structure that was moved is put back on its new squares
	const int solar = sim.CreateUnit(12, 0, 608.0f, 608.0f, 0);
	Unit& s = x.U(solar);
	const int z0 = s.blockSz;
	CHECK(s.blocksAsStructure);
	x.Block(solar);
	CHECK(s.blockSz == z0);
	s.pos.z += 16.0f;
	x.Block(solar);
	CHECK(s.blocksAsStructure && s.blockSz == z0 + 2 && s.groundBlockPos.Equals(s.pos));
}

void TestMutationsWeapons() {
	// CWeapon::UpdateFire -> script->BlockShot(weaponNum, unit target or none, user target)
	for (const bool ground : {false, true}) {
		Sim sim;
		InitWeaponSim(sim);
		sim.SetScriptLibrary(HitModelLibrary());
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0), other = sim.CreateUnit(3, 0, 800.0f, 800.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		(void)other;
		StepFrames(sim, 2);
		auto made = std::make_unique<AnsweringScript>(&sim.Scripts(), tower);
		AnsweringScript* script = made.get();
		sim.ReplaceUnitScript(tower, std::move(made));
		SimTestAccess x{sim};
		x.W(tower).hasBlockShot = true;
		script->block = true;
		CHECK(sim.GiveOrder(tower, ground ? AttackGroundOrder(300.0f, 10.0f, 420.0f) : AttackUnitOrder(wall)));
		for (int f = 0; f < 90; ++f) { x.W(tower).angleGood = true; sim.Step(); }
		CHECK(script->blockShots > 0 && script->lastTarget == (ground ? -1 : wall));
		CHECK(sim.GetUnit(wall)->health == 1000.0f);
	}

	// CCannon::HaveFreeLineOfFire: where a shell that gains its gravity once a
	// frame really flies: y(t) = t v + g t (t + 1) / 2
	{
		Sim sim;
		InitWeaponSim(sim);
		const int gun = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0), ally = sim.CreateUnit(3, 0, 300.0f, 440.0f, 0);
		StepFrames(sim, 2);
		SimTestAccess x{sim};
		CHECK(sim.SetUnitCollisionVolumeData(ally, Vec3(16.0f, 16.0f, 16.0f), Vec3(), CollisionVolume::TYPE_SPHERE, 1, 1));
		const Weapon& w = x.W(gun);
		const Vec3 from(300.0f, 30.0f, 300.0f), to(300.0f, 30.0f, 540.0f);
		const Vec3 dir = x.CannonDir(w, to - from);
		const float vh = w.projectileSpeed * dir.Length2D(), vy = w.projectileSpeed * dir.y, g = w.gravity;
		const auto height = [&](float d) { const float t = d / vh; return from.y + t * vy + g * t * (t + 1.0f) * 0.5f; };
		CHECK(g < 0.0f && height(120.0f) > 33.0f);
		// the ally's middle 170 away (the shell falls): the chord to the target's place passes at its distance
		const float d = 170.0f;
		const Vec3 a(300.0f, height(d), 300.0f + d), b(300.0f, height(240.0f), 540.0f);
		const Vec3 along = (b - a).Normalized();
		bool last = true;
		float edge = -1.0f;
		for (float below = 0.0f; below < 14.0f; below += 0.05f) {
			const Vec3 middle(300.0f, a.y + below, 300.0f + d);
			x.U(ally).pos = middle;
			x.U(ally).cs.relMidPos = Vec3();
			x.U(ally).cs.midPos = middle;
			x.U(ally).cs.midAimSyncPos = x.U(ally).pos;
			const bool hit = !x.CannonFree(gun, from, to);
			if (last && !hit) edge = below;
			last = hit;
		}
		// (above the chord's start the nearest point of the chord is its start, or further along it)
		(void)along;
		CHECK_NEAR(edge, 8.0f, 0.15f);
	}

	// CWeaponProjectile::Collision(CFeature*): one draw, then StartFire's
	for (const float starter : {1.0f, 0.0f}) {
		Sim sim;
		DefTable defs;
		std::string error, combat = kHitCombatDefs;
		const std::string tree = "\"name\": \"tree\", \"maxHealth\": 50,";
		combat.replace(combat.find(tree), tree.size(), tree + " \"burnable\": true,");
		CHECK(defs.LoadJsonText(kHitDefs, error) && defs.LoadFeatureDefsJsonText(kHitFeatureDefs, error) && defs.LoadCombatDefsJsonText(combat, error));
		CHECK(sim.Init(Map::Flat(128, 128, 10.0f), std::move(defs), error));
		SimTestAccess x{sim};
		x.Defs().combat.weaponDefs[0].fireStarter = starter;
		x.Defs().combat.weaponDefs[0].damages = {0.0f};
		const int wood = sim.CreateFeature(2, 600.0f, 600.0f, 0), stone = sim.CreateFeature(4, 700.0f, 600.0f, 0);
		for (const int target : {wood, stone}) {
			Sim::SpawnProjectileParams params;
			params.pos = sim.GetFeature(target)->pos + Vec3(0.0f, 60.0f, 0.0f);
			params.speed = Vec3(0.0f, -1.0f, 0.0f);
			params.ttl = 100;
			const int shell = sim.SpawnProjectile(3, params);
			CHECK(shell >= 0);
			SyncedRNG rng = x.Rng();
			x.HitFeature(shell, target);
			const bool burns = rng.NextFloat() < starter;
			CHECK(burns == (starter == 1.0f));
			const int fireTime = (burns && target == wood) ? 200 + int(rng.NextInt(30)) : 0;
			CHECK(sim.GetFeature(target) != nullptr && x.F(target).cs.fireTime == fireTime);
			// (a blast that does no damage draws nothing else)
			CHECK(x.Rng().steps >= rng.steps);
			if (burns) CHECK(x.Rng().steps > 0);
		}
	}

	// MANUALFIRE: ExecuteAttack marks the target manual at once, ExecuteObjectAttack in range again;
	// weapons without manualFire do not ask for a turn of the unit
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0), wall = sim.CreateUnit(3, 1, 300.0f, 900.0f, 0);
		StepFrames(sim, 2);
		SimTestAccess x{sim};
		Unit& u = x.U(com);
		CHECK(sim.GiveOrder(com, ManualFireUnit(wall)));
		u.cai.inCommand = CMD_STOP;
		u.ws.curTarget = WeaponTarget();
		x.MobileAttack(com);
		CHECK(u.ws.curTarget.type == WeaponTarget::Unit && u.ws.curTarget.unitId == wall && u.ws.curTarget.isManualFire);

		const int close = sim.CreateUnit(3, 1, 300.0f, 440.0f, 0);
		sim.Step();
		CHECK(sim.GiveOrder(com, ManualFireUnit(close)));
		u.cai.orderTarget = close;
		u.ws.curTarget = WeaponTarget();
		x.MobileObjectAttack(com);
		CHECK(u.ws.curTarget.type == WeaponTarget::Unit && u.ws.curTarget.unitId == close && u.ws.curTarget.isManualFire);

		// 260 away: out of the D-gun's 250, within 0.9 of the longest range (300)
		const int mid = sim.CreateUnit(3, 1, 560.0f, 300.0f, 0);
		sim.Step();
		CHECK(sim.GiveOrder(com, ManualFireUnit(mid)));
		for (const bool laser : {true, false}) {
			u.weapons[0].onlyForward = laser;
			u.weapons[1].onlyForward = !laser;
			u.cai.orderTarget = mid;
			u.mover.useMainHeading = false;
			x.MobileObjectAttack(com);
			// ("tryOwnerRotation" of the D-gun alone stops it to turn)
			CHECK(u.mover.useMainHeading == !laser);
		}
	}

	// CCommandAI::AllowedCommand: MANUALFIRE is among the orders that have to be in the map whatever their
	// 4th parameter (ATTACK's own rule lets an area, 4th parameter not 0, pass)
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		Command c = ManualFireGround(300.0f, 10.0f, 1100.0f);
		c.PushParam(50.0f);
		CHECK(!sim.GiveOrder(com, c));
		c.params[2] = 500.0f;
		CHECK(sim.GiveOrder(com, c));
	}

	// unit_dgun_behaviour.lua, UnitPreDamaged: isCommander[attackerDefID]
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0), foe = sim.CreateUnit(2, 1, 400.0f, 300.0f, 0), bot = sim.CreateUnit(4, 0, 500.0f, 300.0f, 0),
		          decoy = sim.CreateUnit(5, 1, 600.0f, 300.0f, 0);
		BarFrameGadgets dgun;
		dgun.Enable("unit_dgun_behaviour");
		const auto preDamaged = [&](int unit, int attacker, int weaponDef) {
			float damage = 7.0f;
			dgun.UnitPreDamaged(sim, *sim.GetUnit(unit), sim.GetUnit(attacker), weaponDef, -1, &damage);
			return damage;
		};
		CHECK(preDamaged(foe, bot, 32) == 7.0f);
		CHECK(preDamaged(decoy, bot, 32) == 7.0f);
		CHECK(preDamaged(foe, com, 33) == 7.0f);
		CHECK(preDamaged(decoy, com, 32) == 99999.0f);
		CHECK(preDamaged(foe, com, 32) == 1000.0f);
	}
}

// ---- stockpiles, interceptors, torpedoes, the move order, wrecks, ACTIVATION ----
void TestMutationsWeapons3() {
	// CWeapon::UpdateStockpile: buildPercent = 0, whatever is left over
	{
		Sim sim;
		InitWeapon3Sim(sim);
		const int silo = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		SimTestAccess x{sim};
		x.W(silo).numStockpileQued = 2;
		x.W(silo).buildPercent = 0.99f;
		CHECK(x.UpdateStockpile(silo));
		CHECK(x.W(silo).numStockpiled == 1 && x.W(silo).numStockpileQued == 1 && x.W(silo).buildPercent == 0.0f);
	}
	// CWeapon::Update: "if (!UpdateStockpile()) return": no aiming without a missile
	{
		Sim sim;
		InitWeapon3Sim(sim);
		sim.SetScriptLibrary(HitModelLibrary());
		const int silo = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		StepFrames(sim, 2);
		auto made = std::make_unique<AnsweringScript>(&sim.Scripts(), silo);
		AnsweringScript* script = made.get();
		sim.ReplaceUnitScript(silo, std::move(made));
		CHECK(sim.GiveOrder(silo, AttackGroundOrder(900.0f, 10.0f, 300.0f)));
		StepFrames(sim, 60);
		CHECK(script->aims == 0);
		CHECK(sim.SetUnitStockpile(silo, 1, 0.0f));
		StepFrames(sim, 60);
		CHECK(script->aims > 0);
	}
	// CInterceptHandler, CWeapon::UpdateInterceptTarget, CWeaponProjectile::UpdateInterception
	{
		Sim sim;
		InitWeapon3Sim(sim);
		const int anti = sim.CreateUnit(2, 1, 300.0f, 1300.0f, 0);
		SimTestAccess x{sim};
		sim.Step();
		Sim::SpawnProjectileParams params;
		params.pos = Vec3(300.0f, 400.0f, 900.0f);
		params.speed = Vec3(0.0f, -2.0f, 4.0f);
		params.end = Vec3(300.0f, 10.0f, 1250.0f);
		params.team = 0;
		params.ttl = 400;
		std::vector<int>& incoming = x.W(anti).incomingProjectileIDs;
		// "(weaponDef->targetable & wd->interceptor) != 0"
		WeaponDef& nuke = x.Defs().combat.weaponDefs[0];
		CHECK(nuke.name == "nuke");
		nuke.targetable = 2;
		sim.SpawnProjectile(31, params);
		x.InterceptUpdate();
		CHECK(incoming.empty());
		nuke.targetable = 3;
		const int first = sim.SpawnProjectile(31, params);
		x.InterceptUpdate();
		CHECK(std::find(incoming.begin(), incoming.end(), first) != incoming.end());
		// interceptSolo: not one that another interceptor flies at already
		incoming = {first};
		x.W(anti).currentTarget = WeaponTarget();
		x.P(first).targeted = true;
		x.Defs().combat.weaponDefs[1].interceptSolo = true;
		x.InterceptTarget(anti);
		CHECK(x.W(anti).currentTarget.type == WeaponTarget::None);
		x.Defs().combat.weaponDefs[1].interceptSolo = false;
		x.InterceptTarget(anti);
		CHECK(x.W(anti).currentTarget.type == WeaponTarget::Intercept && x.W(anti).currentTarget.interceptId == first);
		// within its area of effect (60): both go off; the interceptor is gone with it
		const int killer = sim.SpawnProjectile(32, params);
		x.P(killer).interceptTargetId = first;
		x.P(killer).pos = x.P(first).pos + Vec3(50.0f, 0.0f, 0.0f);
		sim.TakeCombatEvents();
		x.Intercept(killer);
		int blasts = 0;
		for (const CombatEvent& ev : sim.TakeCombatEvents()) blasts += (ev.type == CombatEvent::Explosion) ? ((ev.weaponDef == 31) ? 1 : (ev.weaponDef == 32) ? 10 : 0) : 0;
		CHECK(blasts == 11);
		CHECK(x.P(killer).deleteMe && x.P(first).deleteMe);
		// CWeaponProjectile::DependentDied: the target is gone
		const int second = sim.SpawnProjectile(31, params), chaser = sim.SpawnProjectile(32, params);
		params.pos = Vec3(300.0f, 900.0f, 300.0f);
		x.P(chaser).interceptTargetId = second;
		x.P(chaser).pos = Vec3(1500.0f, 900.0f, 300.0f);
		CHECK(sim.DeleteProjectile(second));
		sim.Step();
		CHECK(FindProjectile(sim, second) == nullptr && FindProjectile(sim, chaser) != nullptr && x.P(chaser).interceptTargetId == -1);
	}
	// CTorpedoProjectile::Update: at the aim point, with the lead, turning by <tracking> at most
	{
		Sim sim;
		InitWeapon3Sim(sim, 100000.0f, -300.0f);
		const int sub = sim.CreateUnit(9, 1, 600.0f, 900.0f, 0);
		sim.Step();
		SimTestAccess x{sim};
		CHECK(sim.SetUnitMidAndAimPos(sub, Vec3(0.0f, 8.0f, 0.0f), Vec3(40.0f, 8.0f, 0.0f)));
		x.U(sub).speed = Vec3(3.0f, 0.0f, 0.0f);
		const Vec3 aim = sim.GetUnitAimPos(sub);
		CHECK_NEAR(std::fabs(aim.x - x.U(sub).pos.x), 40.0f, 1e-3);
		for (const float tracking : {0.1f, 1.9f}) {
			Projectile p;
			p.type = ProjectileType::Torpedo;
			for (size_t i = 0; i < x.Defs().combat.weaponDefs.size(); ++i) if (x.Defs().combat.weaponDefs[i].name == "torpedo") p.weaponDefIndex = int(i);
			p.pos = Vec3(600.0f, -100.0f, 600.0f);
			p.dir = Vec3(1.0f, 0.0f, 0.0f);
			p.speedLen = 4.0f;
			p.speed = p.dir * 4.0f;
			p.maxSpeed = 8.0f;
			p.tracking = tracking;
			p.ttl = 100;
			p.targetUnitId = sub;
			p.allyTeam = 0;
			p.nextBubble = 4;
			const Vec3 from = p.pos, d0 = p.dir;
			x.Torpedo(p);
			const float away = (from - aim).Length();
			const Vec3 want = (aim + Vec3(3.0f, 0.0f, 0.0f) * (away / 8.0f) * 0.7f - from).Normalized();
			Vec3 dif = want - d0, expected = want;
			if (!(dif.Length() < tracking)) {
				dif = (dif - d0 * dif.Dot(d0)).Normalized();
				expected = (d0 + dif * tracking).Normalized();
			}
			CHECK(p.targetPos.Equals(aim));
			CHECK_NEAR((p.dir - expected).Length(), 0.0f, 1e-4);
			// faster by max(0.2, tracking) while below its top speed
			CHECK_NEAR(p.speedLen, 4.0f + std::max(0.2f, tracking), 1e-5);
			CHECK_NEAR((p.pos - (from + expected * p.speedLen)).Length(), 0.0f, 1e-3);
		}
	}
	// the ground units move newest first (a view over an entt pool): three that hit a wall on one frame are hurt in that order
	{
		struct Hurt : Sim::Listener {
			std::vector<int> ids;
			void UnitDamaged(int id, int, float, int, int, bool) override { ids.push_back(id); }
		} hurt;
		Sim sim;
		InitWeaponSim(sim);
		const int one = sim.CreateUnit(7, 0, 300.0f, 300.0f, 0), two = sim.CreateUnit(7, 0, 600.0f, 600.0f, 0), three = sim.CreateUnit(7, 0, 800.0f, 600.0f, 0);
		StepFrames(sim, 40);
		SimTestAccess x{sim};
		sim.SetListener(&hurt);
		x.AllowCollisionDamage();
		for (const int id : {one, two, three}) {
			Unit& u = x.U(id);
			sim.CreateUnit(3, 1, u.pos.x + 40.0f, u.pos.z, 0);
			u.cs.flying = u.cs.skidding = true;
			CHECK(sim.SetUnitVelocity(id, Vec3(9.0f, 0.5f, 0.0f)));
		}
		StepFrames(sim, 4);
		// (each: itself, then the wall it ran into)
		CHECK(hurt.ids.size() >= 6);
		if (hurt.ids.size() >= 6) CHECK(hurt.ids[0] == three && hurt.ids[2] == two && hurt.ids[4] == one);
		sim.SetListener(nullptr);
	}
	// CFeature::Update: a wreck smokes 300 frames and stays in the update queue for them
	{
		Sim sim;
		InitHitSim(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		sim.Step();
		SimTestAccess x{sim};
		x.Wreck(bot, 0, 1);
		int wreck = -1;
		for (const int id : sim.FeatureIds()) wreck = id;
		CHECK(wreck >= 0);
		if (wreck >= 0) {
			CHECK(x.F(wreck).cs.smokeTime == 300);
			StepFrames(sim, 100);
			CHECK(x.F(wreck).cs.smokeTime == 200 && x.F(wreck).inUpdateQue);
			StepFrames(sim, 220);
			CHECK(x.F(wreck).cs.smokeTime == 0 && !x.F(wreck).inUpdateQue);
		}
	}
	// CUnitScript::SetUnitVal(ACTIVATION): Activate / Deactivate, or an order for a unit that can be switched
	{
		Sim sim;
		InitEcoSim(sim);
		int plain = -1, onoff = -1;
		for (const UnitDef& d : sim.Defs().unitDefs) (d.onoffable ? onoff : plain) = d.id;
		CHECK(plain >= 0 && onoff >= 0);
		const int a = sim.CreateUnit(plain, 0, 100.0f, 100.0f, 0), b = sim.CreateUnit(onoff, 0, 300.0f, 300.0f, 0);
		sim.Step();
		SimTestAccess x{sim};
		for (const int id : {a, b}) {
			for (const int on : {0, 1, 0}) {
				CHECK(x.ScriptSet(id, 1 /* ACTIVATION */, on) && x.U(id).activated == (on != 0));
			}
		}
	}
}

void TestMutationsAir() {
	// CBuilding::ForcedMove in DetachUnitCore: a tower faces its build facing again
	{
		Sim sim;
		InitTransportSim(sim);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), tower = sim.CreateUnit(8, 0, 504.0f, 504.0f, 0);
		SimTestAccess x{sim};
		CHECK(sim.AttachUnit(lifter, tower, -1, true));
		x.U(tower).buildFacing = 3;
		x.U(tower).heading = 1234;
		CHECK(sim.DetachUnit(tower));
		CHECK(x.U(tower).heading == -16384);
		CHECK_NEAR(x.U(tower).frontdir.x, -1.0f, 1e-3);
	}
	// CMobileCAI::FinishCommand: an air transport without orders lands
	{
		Sim sim;
		InitTransportSim(sim);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), bot = sim.CreateUnit(2, 0, 900.0f, 400.0f, 0);
		SimTestAccess x{sim};
		CHECK(sim.GiveOrder(lifter, Command::Move(1500.0f, 10.0f, 400.0f)));
		StepFrames(sim, 40);
		x.U(lifter).air.wantToStop = false;
		x.FinishOrders(lifter);
		CHECK(!x.U(lifter).air.wantToStop);     // (an order is left)
		x.U(lifter).queue.clear();
		x.FinishOrders(lifter);
		CHECK(x.U(lifter).air.wantToStop);
		(void)bot;
	}
	// CCollisionHandler::DetectHit: nothing meets what is in the void, even with a fresh volume
	{
		Sim sim;
		InitTransportSim(sim);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), bot = sim.CreateUnit(2, 0, 430.0f, 400.0f, 0);
		SimTestAccess x{sim};
		const Unit& u = x.U(bot);
		CHECK(sim.TestRayUnit(bot, u.pos - Vec3(60.0f, 0.0f, 0.0f), u.pos + Vec3(60.0f, 0.0f, 0.0f)));
		CHECK(sim.AttachUnit(lifter, bot, -1, true));
		CHECK(sim.SetUnitCollisionVolumeData(bot, Vec3(20.0f, 20.0f, 20.0f), Vec3(), CollisionVolume::TYPE_SPHERE, 1, 1));
		x.U(bot).cs.colVol.ignoreHits = false;
		CHECK(u.tr.inVoid && !sim.TestRayUnit(bot, u.pos - Vec3(60.0f, 0.0f, 0.0f), u.pos + Vec3(60.0f, 0.0f, 0.0f)));
		// CSolidObject::Block: not while it is not solid (UpdateVoidState took the bit)
		CHECK(!u.solidObjects && !u.groundBlocking);
		CHECK(sim.SetUnitPhysics(bot, Vec3(700.0f, 10.0f, 700.0f), Vec3(), Vec3(1.0f, 1.0f, 1.0f)));
		CHECK(!u.groundBlocking);
	}
	// CGroundMoveType: carried, it does not steer (ChangeHeading, UpdateTraversalPlan), and is nobody's target
	{
		Sim sim;
		InitTransportSim(sim);
		const int lifter = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0), bot = sim.CreateUnit(2, 0, 430.0f, 400.0f, 0), free = sim.CreateUnit(2, 0, 700.0f, 700.0f, 0);
		sim.Step();
		SimTestAccess x{sim};
		CHECK(sim.AttachUnit(lifter, bot, 0, true));
		CHECK(!x.U(bot).tr.inVoid);
		for (const int id : {bot, free}) {
			Unit& u = x.U(id);
			const int16_t before = u.heading;
			x.ChangeHeading(id, 8000);
			CHECK((u.heading != before) == (id == free));
			u.stunned = false;
			u.mover.setHeading = 0;
			u.mover.wantedSpeed = 1.0f;
			u.mover.atGoal = false;
			u.mover.progress = MoveProgress::Active;
			u.mover.headingEvent = false;
			x.TraversalPlan(id);
			CHECK((u.mover.setHeading != 0 || u.mover.headingEvent) == (id == free));
		}
	}
	{
		Sim sim;
		InitWeaponSim(sim);
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0), bot = sim.CreateUnit(7, 1, 300.0f, 450.0f, 0), gun = sim.CreateUnit(2, 0, 350.0f, 300.0f, 0);
		const int other = sim.CreateUnit(3, 1, 700.0f, 700.0f, 0);
		StepFrames(sim, 2);
		SimTestAccess x{sim};
		const Vec3 at = x.U(bot).pos;
		CHECK(x.TestTarget(tower, at, WeaponTarget::OfUnit(bot, true)));
		x.U(bot).tr.transporterId = other;          // (in a piece of it, not in the void)
		CHECK(!x.TestTarget(tower, at, WeaponTarget::OfUnit(bot, true)));
		for (const int id : {tower, gun}) {
			x.U(id).queue.clear();
			x.U(id).queue.push_back(AttackUnitOrder(bot));
			x.U(id).cai.inCommand = CMD_STOP;
			StepFrames(sim, 16);
			CHECK(x.U(id).queue.empty());
		}
		x.U(bot).tr.transporterId = -1;
	}
	{
		// strafing aircraft too (CAirCAI::ExecuteAttack)
		Sim sim;
		DefTable defs;
		std::string error, units = kWeaponDefs;
		const std::string bot = "\"name\": \"rocketbot\"";
		size_t at = units.find("\"speed\": 60", units.find(bot));
		units.replace(at, 11, "\"speed\": 150, \"canFly\": true, \"isImmobile\": false, \"air\": {\"wantedHeight\": 60, \"turnRadius\": 64}");
		at = units.find("\"moveDef\": \"testbot2\",", units.find(bot));
		units.replace(at, 22, "");
		CHECK(defs.LoadJsonText(units, error) && defs.LoadCombatDefsJsonText(kWeaponCombatDefs, error));
		CHECK(sim.Init(Map::Flat(256, 256, 10.0f), std::move(defs), error));
		for (const int t : {0, 1}) { sim.SetAllyTeam(t, t); sim.AddTeam(t); }
		const int plane = sim.CreateUnit(5, 0, 500.0f, 300.0f, 0), prey = sim.CreateUnit(7, 1, 500.0f, 900.0f, 0), carrier = sim.CreateUnit(3, 1, 1500.0f, 1500.0f, 0);
		StepFrames(sim, 2);
		SimTestAccess x{sim};
		x.U(prey).tr.transporterId = carrier;
		x.U(plane).queue.push_back(AttackUnitOrder(prey));
		x.U(plane).cai.inCommand = CMD_STOP;
		StepFrames(sim, 16);
		CHECK(x.U(plane).queue.empty());
		x.U(prey).tr.transporterId = -1;
	}
	// CBombDropper with torpedoes: TestTarget (nothing on dry land), and 5 elmos a frame along wantedDir when hovering
	{
		for (const bool hover : {false, true}) {
			Sim sim;
			DefTable defs;
			std::string error, units = kWeaponDefs, combat = kWeaponCombatDefs;
			const std::string bot = "\"name\": \"rocketbot\"";
			size_t at = units.find("\"speed\": 60", units.find(bot));
			units.replace(at, 11, std::string("\"speed\": 150, \"canFly\": true, \"isImmobile\": false, \"air\": {\"wantedHeight\": 60, \"turnRadius\": 64") + (hover ? ", \"hoverAttack\": true}" : "}"));
			at = units.find("\"moveDef\": \"testbot2\",", units.find(bot));
			units.replace(at, 22, "");
			at = combat.find("\"MissileLauncher\"", combat.find("\"id\": 24"));
			combat.replace(at, 17, "\"TorpedoLauncher\", \"waterWeapon\": true");
			CHECK(defs.LoadJsonText(units, error) && defs.LoadCombatDefsJsonText(combat, error));
			std::vector<float> corners(size_t(257 * 257), 10.0f);
			for (int z = 128; z < 257; ++z) for (int i = 0; i < 257; ++i) corners[size_t(z * 257 + i)] = -60.0f;
			Map map;
			CHECK(Map::FromCorners(256, 256, std::move(corners), map, error));
			CHECK(sim.Init(std::move(map), std::move(defs), error));
			for (const int t : {0, 1}) { sim.SetAllyTeam(t, t); sim.AddTeam(t); }
			const int plane = sim.CreateUnit(5, 0, 500.0f, 700.0f, 0);
			const int dry = sim.CreateUnit(3, 1, 500.0f, 800.0f, 0), wet = sim.CreateUnit(3, 1, 500.0f, 1500.0f, 0);
			StepFrames(sim, 2);
			SimTestAccess x{sim};
			Weapon& w = x.W(plane);
			CHECK(w.dropTorpedoes);
			w.weaponMuzzlePos = Vec3(500.0f, 60.0f, 700.0f);
			x.U(wet).inWater = true;
			CHECK(x.TestTarget(plane, x.U(wet).pos, WeaponTarget::OfUnit(wet, true)));
			CHECK(!x.TestTarget(plane, x.U(dry).pos, WeaponTarget::OfUnit(dry, true)));
			// (CTorpedoLauncher's own rule is not a bomb dropper's: only this one refuses)
			x.U(plane).speed = Vec3(1.0f, 0.5f, 2.0f);
			w.wantedDir = Vec3(0.6f, 0.0f, -0.8f);
			w.currentTargetPos = Vec3(500.0f, 0.0f, 1500.0f);
			x.BombFire(plane);
			CHECK(!sim.Projectiles().empty());
			const Vec3 v = sim.Projectiles().back().speed;
			const Vec3 expected = hover ? Vec3(3.0f, 0.0f, -4.0f) : Vec3(1.0f, 0.5f, 2.0f);
			CHECK_NEAR((v - expected).Length(), 0.0f, 1e-5);
		}
	}
	// CMobileCAI::ExecuteGuard: beside a unit that stands (within 50 of the place) it stops; a moving one within 200 is led
	{
		Sim sim;
		InitAirSim(sim, Map::Flat(256, 256, 10.0f));
		const int guard = sim.CreateUnit(5, 0, 600.0f, 600.0f, 0), bot = sim.CreateUnit(4, 0, 900.0f, 600.0f, 0);
		StepFrames(sim, 2);
		SimTestAccess x{sim};
		Unit& g = x.U(guard);
		Unit& b = x.U(bot);
		CHECK(sim.GiveOrder(guard, Command::Guard(bot)));
		const float beside = b.radius + g.radius + 100.0f;
		for (const bool near : {true, false}) {
			sim.SetUnitMoveCtrl(guard, false);
			g.pos = Vec3(b.pos.x - beside - (near ? 45.0f : 60.0f), g.pos.y, b.pos.z);
			g.mover.goalPos = g.pos + Vec3(5.0f, 0.0f, 0.0f);
			g.mover.progress = MoveProgress::Active;
			b.speed = Vec3();
			b.speedLen = 0.0f;
			x.Guard(guard);
			if (!near) CHECK_NEAR(g.mover.goalPos.x, b.pos.x - beside, 1e-2);
			else CHECK(std::fabs(g.mover.goalPos.x - (b.pos.x - beside)) > 30.0f);
		}
		b.speed = Vec3(0.0f, 0.0f, 2.0f);
		b.speedLen = 2.0f;
		g.pos = Vec3(b.pos.x - 150.0f, g.pos.y, b.pos.z);
		g.mover.goalPos = Vec3();
		x.Guard(guard);
		// GUARD_MOVING_INTERVAL_MULTIPLIER (2.13) seconds ahead of itself, at the guardee's speed
		CHECK_NEAR(g.mover.goalPos.x, g.pos.x, 1e-2);
		CHECK_NEAR(g.mover.goalPos.z, g.pos.z + 2.0f * 2.13f * 30.0f, 1e-2);
	}
	// UpdateDirVectors(!upright && IsOnGround(), ...): the state bit, not the height; a feature's axes
	{
		std::vector<float> corners(size_t(129 * 129));
		for (int z = 0; z <= 128; ++z) for (int i = 0; i <= 128; ++i) corners[size_t(z * 129 + i)] = 100.0f + float(i) * 8.0f * 0.3f - ((z > 64) ? 600.0f : 0.0f);
		Map map;
		std::string error;
		CHECK(Map::FromCorners(128, 128, std::move(corners), map, error));
		DefTable defs;
		CHECK(defs.LoadJsonText(kTestDefs, error) && defs.LoadFeatureDefsJsonText(kTestFeatureDefs, error));
		Sim sim;
		CHECK(sim.Init(std::move(map), std::move(defs), error));
		SimTestAccess x{sim};
		const Vec3 normal = Vec3(-0.3f, 1.0f, 0.0f).Normalized();
		const int tank = sim.CreateUnit(2, 0, 400.0f, 300.0f, 0);
		sim.Step();
		Unit& u = x.U(tank);
		u.onGround = true;
		x.ChangeHeading(tank, u.heading);
		CHECK_NEAR((u.updir - normal).Length(), 0.0f, 1e-2);
		u.updir = Vec3(0.0f, 1.0f, 0.0f);
		u.onGround = false;
		x.ChangeHeading(tank, u.heading);
		CHECK_NEAR((u.updir - Vec3(0.0f, 1.0f, 0.0f)).Length(), 0.0f, 1e-3);
		// a rock on the slope leans with it; an upright tree does not
		const int rock = sim.CreateFeature(1, 400.0f, 200.0f, 0), tree = sim.CreateFeature(0, 500.0f, 200.0f, 0);
		CHECK_NEAR((x.F(rock).cs.updir - normal).Length(), 0.0f, 1e-2);
		CHECK_NEAR(x.F(tree).cs.updir.y, 1.0f, 1e-4);
		// under water too: a new object's state is PSTATE_BIT_ONGROUND until it is first worked out
		const int sunk = sim.CreateFeature(1, 400.0f, 800.0f, 0);
		CHECK(x.F(sunk).pos.y < -100.0f);
		CHECK_NEAR((x.F(sunk).cs.updir - normal).Length(), 0.0f, 1e-2);
		StepFrames(sim, 5);
		// a wreck that slides leans with every step (CFeature::UpdateVelocity's branch for what moves in all dimensions)
		x.F(rock).cs.moveXZ = x.F(rock).cs.velXZ = true;
		x.F(rock).cs.updir = Vec3(0.0f, 1.0f, 0.0f);
		CHECK(sim.SetFeatureVelocity(rock, Vec3(2.0f, 0.0f, 0.0f)));
		sim.Step();
		CHECK(x.F(rock).pos.x > 400.5f);
		CHECK_NEAR((x.F(rock).cs.updir - normal).Length(), 0.0f, 1e-2);
		x.F(rock).cs.moveXZ = x.F(rock).cs.velXZ = false;
		// turned by hand, it leans again when it has settled
		x.F(rock).cs.updir = Vec3(0.0f, 1.0f, 0.0f);
		x.F(rock).onGround = true;
		x.F(rock).pos.y += 3.0f;
		CHECK(sim.SetFeatureVelocity(rock, Vec3(0.0f, -0.1f, 0.0f)));
		StepFrames(sim, 120);
		CHECK_NEAR((x.F(rock).cs.updir - normal).Length(), 0.0f, 1e-2);
	}
}

// ---- what the Legion recordings taught ----
void TestLegionRules() {
	// CUnitScript::EmitAbsSFX, SFX_FIRE_WEAPON: the weapon fires from the piece, one elmo ahead; then it
	// aims where it did before
	{
		Sim sim;
		InitWeaponSim(sim);
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0), wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0), other = sim.CreateUnit(3, 1, 420.0f, 300.0f, 0);
		StepFrames(sim, 2);
		SimTestAccess x{sim};
		Weapon& w = x.W(tower);
		CHECK(sim.UnitWeaponAttack(tower, 0, WeaponTarget::OfUnit(wall, true)));
		const Vec3 muzzle = w.weaponMuzzlePos, at = x.U(tower).pos + Vec3(0.0f, 20.0f, 0.0f);
		sim.TakeCombatEvents();
		// the tower faces +Z, its right is -X: unit space (-1, 0, 0) is world +X
		x.EmitSfx(tower, 2048, at, Vec3(-1.0f, 0.0f, 0.0f));
		int beams = 0;
		for (const CombatEvent& ev : sim.TakeCombatEvents()) {
			if (ev.type != CombatEvent::BeamFired) continue;
			++beams;
			CHECK(ev.a == tower && ev.c == other);
			CHECK(ev.pos.Equals(at));
			CHECK_NEAR(ev.dir.x, 1.0f, 1e-3);
		}
		CHECK(beams == 1 && sim.GetUnit(other)->health < 1000.0f && sim.GetUnit(wall)->health == 1000.0f);
		CHECK(w.weaponMuzzlePos.Equals(muzzle) && w.currentTarget.type == WeaponTarget::Unit && w.currentTarget.unitId == wall);
		// a target that cannot be attacked any more is dropped, not replaced by the place in front of the piece
		x.U(wall).isDead = true;
		x.EmitSfx(tower, 2048, at, Vec3(-1.0f, 0.0f, 0.0f));
		CHECK(w.currentTarget.type == WeaponTarget::None);
		x.U(wall).isDead = false;
		// no such weapon; an explosion generator (1024 + n); a global one (16384)
		sim.TakeCombatEvents();
		const uint64_t steps = x.Rng().steps;
		for (const int type : {2049, 1024, 1024 + 5, 16384 + 2048, 257, 4097}) x.EmitSfx(tower, type, at, Vec3(0.0f, 0.0f, 1.0f));
		CHECK(sim.TakeCombatEvents().empty() && x.Rng().steps == steps);
		// SFX_DETONATE_WEAPON: its explosion, there
		x.EmitSfx(tower, 4096, sim.GetUnit(other)->pos, Vec3(0.0f, 0.0f, 1.0f));
		int blasts = 0;
		for (const CombatEvent& ev : sim.TakeCombatEvents()) blasts += (ev.type == CombatEvent::Explosion && ev.weaponDef == 21 && ev.pos.Equals(sim.GetUnit(other)->pos));
		CHECK(blasts == 1);
	}
	// (and a script's event reaches it)
	{
		Sim sim;
		InitWeaponSim(sim);
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0), other = sim.CreateUnit(3, 1, 420.0f, 300.0f, 0);
		StepFrames(sim, 2);
		ScriptEvent e;
		e.type = ScriptEvent::EmitSfx;
		e.unitId = tower;
		e.a = 2048;
		e.pos = Vec3(0.0f, 20.0f, 0.0f);
		e.dir = Vec3(-2.0f, 0.0f, 0.0f);
		sim.Scripts().ReportEvent(e);
		CHECK(sim.GetUnit(other)->health < 1000.0f);
	}
	// MoveDefHandler's path types: the numbers in the definitions, not their order
	{
		std::string text = kTestDefs, error;
		DefTable plain, numbered;
		CHECK(plain.LoadJsonText(text, error) && plain.moveDefs[0].name == "testbot2");
		const auto with = [&](const std::string& name, int t) {
			const std::string key = "{\"name\": \"" + name + "\",";
			text.replace(text.find(key), key.size(), key + " \"pathType\": " + std::to_string(t) + ",");
		};
		with("testbot2", 1);
		CHECK(!numbered.LoadJsonText(text, error));
		with("testtank3", 0);
		CHECK(numbered.LoadJsonText(text, error) && numbered.moveDefs[0].name == "testtank3" && numbered.moveDefs[1].name == "testbot2");
		CHECK(numbered.Find(1)->moveDef == 1 && numbered.Find(2)->moveDef == 0);
		std::string twice = text;
		const std::string one = "\"pathType\": 1";
		twice.replace(twice.find(one), one.size(), "\"pathType\": 0");
		CHECK(!numbered.LoadJsonText(twice, error));
	}
	// CUnitScript::SetUnitVal(ARMORED): the multiple counts at once (target priorities read it), not from the next hit on
	{
		Sim sim;
		InitWeaponSim(sim);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		SimTestAccess x{sim};
		x.U(wall).cs.armoredMultiple = 0.5f;
		CHECK(x.U(wall).cs.curArmorMultiple == 1.0f);
		CHECK(x.ScriptSet(wall, 20 /* ARMORED */, 1) && x.U(wall).cs.curArmorMultiple == 0.5f && x.U(wall).cs.armoredState);
		CHECK(x.ScriptSet(wall, 20, 0) && x.U(wall).cs.curArmorMultiple == 1.0f && !x.U(wall).cs.armoredState);
		// LuaSyncedCtrl::SetUnitArmored(unit, armored, multiple)
		const bool on = true;
		const float quarter = 0.25f;
		CHECK(sim.SetUnitArmored(wall, &on, &quarter) && x.U(wall).cs.curArmorMultiple == 0.25f);
	}
	// ~CBuilding before ~CUnit: a structure is off the blocking map when its wreck appears
	{
		Sim sim;
		InitHitSim(sim);
		SimTestAccess x{sim};
		for (UnitDef& d : x.Defs().unitDefs) if (d.name == "wall") d.isBuilding = true;
		const int wall = sim.CreateUnit(2, 0, 400.0f, 400.0f, 0);
		sim.Step();
		int seen = 0;
		bool blocking = true;
		Sim::CombatCallins callins;
		callins.featureCreated = [&](int) { ++seen; blocking = x.U(wall).blocksAsStructure; };
		sim.SetCombatCallins(callins);
		CHECK(x.U(wall).blocksAsStructure);
		for (size_t i = 0; i < x.Defs().featureDefs.size(); ++i) if (x.Defs().featureDefs[i].name == "bot_dead") x.U(wall).cs.featureDef = int(i);
		CHECK(sim.KillUnitBy(wall, -1, false, false));
		for (int i = 0; i < 10 && sim.GetUnit(wall) != nullptr; ++i) sim.Step();
		CHECK(sim.GetUnit(wall) == nullptr && seen == 1 && !blocking);
	}
	// CBuilderCAI::ExecuteFight with OPT_ALT: resurrect what it passes before reclaiming the rest
	for (const bool able : {true, false}) {
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f));
		SimTestAccess x{sim};
		for (UnitDef& d : x.Defs().unitDefs) if (d.name == "con") { d.canResurrect = able; d.canReclaim = false; d.canRepair = d.canAssist = false; }
		const int con = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wreck = sim.CreateFeature(3, 340.0f, 300.0f, 0);
		sim.Step();
		x.F(wreck).cs.udef = sim.Defs().Find(3);
		Command fight;
		fight.id = CMD_FIGHT;
		fight.options = OPT_ALT;
		fight.PushParam(700.0f); fight.PushParam(10.0f); fight.PushParam(300.0f);
		CHECK(sim.GiveOrder(con, fight));
		bool resurrecting = false;
		for (int f = 0; f < 40; ++f) {
			sim.Step();
			resurrecting = resurrecting || (!x.U(con).queue.empty() && x.U(con).queue.front().id == CMD_RESURRECT);
		}
		CHECK(resurrecting == able);
	}
}

void TestUncaughtMutations2() {
	TestLegionRules();
	TestMutationsSight();
	TestMutationsGround();
	TestMutationsBuilder();
	TestMutationsWeapons();
	TestMutationsWeapons3();
	TestMutationsAir();
}
