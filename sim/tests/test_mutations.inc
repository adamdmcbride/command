// BAR native simulation tests (GPL v2 or later).
//
// What earlier mutation checks changed without a test noticing (sim/README.md,
// the "Mutation checks" of each section): the state hash of every projectile
// field, the draws of a D-gun shot, a script's answer to AimWeapon, the
// missile that climbs, aims and intercepts, sight under global LOS, a
// captured unit's flags; and what came since (team statistics, a waypoint's
// one square).

// a script that is told everything and answers only when the test says so
Command AttackUnitOrder(int target) { Command c; c.id = CMD_ATTACK; c.PushParam(float(target)); return c; }

struct AnsweringScript : NullUnitScript {
	using NullUnitScript::NullUnitScript;
	int aims = 0;
	int blockShots = 0, lastTarget = -7;
	bool block = false;
	void AimWeapon(int, float, float) override { ++aims; }
	bool HasBlockShot(int) const override { return true; }
	bool BlockShot(int, int targetUnitId, bool) override { ++blockShots; lastTarget = targetUnitId; return block; }
};

// The cheap tests in front of the ray tests (ray_cull.h) may only say "no"
// where the exact test does: random volumes, orientations and segments, most
// of them aimed to graze.
void TestRayCull() {
	uint32_t state = 12345u;
	const auto rnd = [&state](float lo, float hi) {
		state = state * 1664525u + 1013904223u;
		return lo + (hi - lo) * float(state >> 8) / 16777216.0f;
	};
	int hits = 0, culled = 0, wrong = 0, wrongReach = 0, culledReach = 0;
	for (int i = 0; i < 400000; ++i) {
		CollisionVolume v;
		const int type = i % 4;
		Vec3 scales(rnd(1.0f, 60.0f), rnd(1.0f, 60.0f), rnd(1.0f, 60.0f));
		if (type == CollisionVolume::TYPE_SPHERE) scales = Vec3(scales.x, scales.x, scales.x);
		const Vec3 offsets(rnd(-20.0f, 20.0f), rnd(-20.0f, 20.0f), rnd(-20.0f, 20.0f));
		v.InitShape(scales, offsets, type, 1, int(rnd(0.0f, 2.99f)));
		// an orthonormal basis
		Vec3 z = Vec3(rnd(-1.0f, 1.0f), rnd(-1.0f, 1.0f), rnd(-1.0f, 1.0f)).Normalized();
		Vec3 x = Vec3(0.0f, 1.0f, 0.1f).Cross(z).Normalized();
		const Vec3 y = z.Cross(x);
		const Vec3 pos(rnd(0.0f, 8000.0f), rnd(0.0f, 500.0f), rnd(0.0f, 8000.0f));
		const Vec3 mid(rnd(-10.0f, 10.0f), rnd(0.0f, 30.0f), rnd(-10.0f, 10.0f));
		Mat44 m(pos, x, y, z);
		m.Translate(mid);
		m.Translate(v.axisOffsets);
		const Vec3 c(m.m[12], m.m[13], m.m[14]);
		// through a point near the surface, or anywhere around
		const float spread = (i % 3 == 0) ? 120.0f : 35.0f;
		const Vec3 through = c + Vec3(rnd(-spread, spread), rnd(-spread, spread), rnd(-spread, spread));
		const Vec3 d = Vec3(rnd(-1.0f, 1.0f), rnd(-0.6f, 0.6f), rnd(-1.0f, 1.0f)).Normalized();
		const float before = rnd(-30.0f, 900.0f), length = rnd(1.0f, 1200.0f);
		const Vec3 p0 = through - d * before;
		const Vec3 p1 = p0 + d * length;
		const bool hit = ColVolIntersectExact(v, m, p0, p1, nullptr);
		const bool miss = RayMissesVolume(v, c, p0, p1);
		float reach = -1.0f, slack = 0.0f;
		UnitRayBounds(v, mid, reach, slack);
		const bool missReach = RayMissesReach(pos, reach, slack, p0, d, d.SqLength(), length);
		hits += int(hit);
		culled += int(miss);
		culledReach += int(missReach);
		wrong += int(hit && miss);
		wrongReach += int(hit && missReach);
	}
	CHECK(wrong == 0);
	CHECK(wrongReach == 0);
	CHECK(hits > 20000);                // (the test does look at hits ...)
	CHECK(culled > 100000);             // (... and the cheap test at misses)
	CHECK(culledReach > 100000);
}

// CCommandAI::AllowedCommand: no reclaim or repair order on a unit that has
// left the map; CLightningCannon: no lead on a moving target;
// CUnitHandler::CanBuildUnit: the team's limit
void TestTargetRules() {
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 3000.0f, 1000.0f);
		const int con = sim.CreateUnit(1, 0, 900.0f, 500.0f, 0);
		const int nano = sim.CreateUnit(20, 0, 800.0f, 500.0f, 0);
		const int other = sim.CreateUnit(1, 1, 1000.0f, 500.0f, 0);
		CHECK(sim.GiveOrder(con, Command::ReclaimUnit(other)));
		CHECK(sim.GiveOrder(con, Command::Stop()));
		CHECK(sim.SetUnitMoveCtrl(other, true) && sim.SetUnitMoveCtrlVelocity(other, Vec3(30.0f, 0.0f, 0.0f)));
		sim.Step(); sim.Step();
		CHECK(sim.GetUnit(other)->pos.x > 1024.0f);
		CHECK(!sim.GiveOrder(con, Command::ReclaimUnit(other)));
		CHECK(!sim.GiveOrder(con, Command::Repair(other)));
		CHECK(sim.GiveOrder(con, Command::Repair(nano)));
		// the limit
		CHECK(sim.CanBuildUnit(1, 0));
		CHECK(sim.SetTeamMaxUnits(0, 3) && sim.CanBuildUnit(1, 0));
		CHECK(sim.SetTeamMaxUnits(0, 2) && !sim.CanBuildUnit(1, 0));
	}
	{
		Sim sim;
		InitWeapon3Sim(sim);
		const int zap = sim.CreateUnit(4, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		CHECK(sim.UnitWeaponAttack(zap, 0, WeaponTarget::OfUnit(wall, true)));
		CHECK(sim.SetUnitMoveCtrl(wall, true) && sim.SetUnitMoveCtrlVelocity(wall, Vec3(4.0f, 0.0f, 0.0f)));
		for (int f = 0; f < 10; ++f) {
			sim.Step();
			const float ahead = sim.GetUnit(zap)->weapons[0].currentTargetPos.x - sim.GetUnit(wall)->pos.x;
			CHECK(std::fabs(ahead) < 0.01f);
		}
	}
}

// What lines of fire ask (Sim::TraceRayBlocked) against Recoil's TraceRay, over
// a crowd of both sides, neutrals, wrecks and things rays pass through
void TestTraceRayBlocked() {
	Sim sim;
	InitHitSim(sim);
	std::vector<int> ids;
	for (int i = 0; i < 80; ++i) {
		const int id = sim.CreateUnit((i % 3 == 0) ? 2 : 1, i % 2, 200.0f + float((i * 73) % 500), 200.0f + float((i * 41) % 500), 0);
		ids.push_back(id);
		if (i % 11 == 0) sim.SetUnitNeutral(id, true);
		if (i % 7 == 0) sim.SetUnitCollidable(id, true, false);
	}
	for (int i = 0; i < 12; ++i) {
		const int f = sim.CreateFeature(i % 5, 220.0f + float((i * 97) % 460), 240.0f + float((i * 59) % 460));
		if (i % 4 == 0) sim.SetFeatureCollidable(f, true, false);
	}
	uint32_t state = 99u;
	const auto rnd = [&state](float lo, float hi) {
		state = state * 1664525u + 1013904223u;
		return lo + (hi - lo) * float(state >> 8) / 16777216.0f;
	};
	int wrong = 0, blocked = 0;
	for (int i = 0; i < 60000; ++i) {
		const int owner = ids[size_t(i / 40) % ids.size()];
		const Vec3 pos = sim.GetUnit(owner)->pos + Vec3(0.0f, rnd(2.0f, 30.0f), 0.0f);
		const Vec3 dir = Vec3(rnd(-1.0f, 1.0f), rnd(-0.08f, 0.02f), rnd(-1.0f, 1.0f)).Normalized();
		const float length = rnd(20.0f, 500.0f);
		unsigned flags = COLLISION_NOGROUND;
		for (const unsigned bit : {unsigned(COLLISION_NOENEMIES), unsigned(COLLISION_NOFRIENDLIES), unsigned(COLLISION_NOFEATURES), unsigned(COLLISION_NONEUTRALS)})
			if (rnd(0.0f, 1.0f) < 0.4f) flags |= bit;
		const bool full = sim.TraceRayFrom(owner, pos, dir, length, int(flags)) < length;
		const bool quick = sim.TraceRayBlockedFrom(owner, pos, dir, length, int(flags));
		wrong += int(full != quick);
		blocked += int(full);
	}
	CHECK(wrong == 0);
	CHECK(blocked > 10000 && blocked < 50000);
}

void TestUncaughtMutations() {
	TestRayCull();
	TestTraceRayBlocked();
	TestTargetRules();
	// ---- the state hash: a D-gun's ball, a starburst missile ----
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		const int silo = sim.CreateUnit(6, 0, 600.0f, 300.0f, 0);
		StepFrames(sim, 5);
		CHECK(sim.GiveOrder(com, ManualFireUnit(wall)));
		CHECK(sim.GiveOrder(silo, AttackGroundOrder(600.0f, 10.0f, 700.0f)));
		const Projectile* ball = nullptr;
		const Projectile* rocket = nullptr;
		for (int f = 0; f < 90 && (ball == nullptr || rocket == nullptr); ++f) {
			sim.Step();
			ball = rocket = nullptr;
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type == ProjectileType::FireBall && p.numSparks > 1) ball = &p;
				if (p.type == ProjectileType::Starburst) rocket = &p;
			}
			if (rocket != nullptr && ball == nullptr) {   // (the rocket may be there first)
				continue;
			}
		}
		CHECK(rocket != nullptr);
		const auto hashed = [&sim](const Projectile* p, const std::function<void(Projectile&)>& change) {
			Projectile& q = const_cast<Projectile&>(*p);
			const uint64_t before = sim.StateHash();
			const Projectile kept = q;
			change(q);
			const bool differs = (sim.StateHash() != before);
			q = kept;
			return differs && sim.StateHash() == before;
		};
		if (ball != nullptr) {
			CHECK(hashed(ball, [](Projectile& p) { ++p.numSparks; }));
			CHECK(hashed(ball, [](Projectile& p) { ++p.sparkTtl[0]; }));
		}
		CHECK(ball != nullptr);
		if (rocket != nullptr) {
			CHECK(hashed(rocket, [](Projectile& p) { ++p.uptime; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.turnToTarget = !p.turnToTarget; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.aimError.x += 1.0f; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.tracking += 1.0f; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.maxGoodDif += 1.0f; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.distanceToTravel += 1.0f; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.maxSpeed += 1.0f; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.ttl += 1; }));
			CHECK(hashed(rocket, [](Projectile& p) { p.targetPos.x += 1.0f; }));
		}
	}

	// ---- a D-gun shot's draws: the salvo's vector, the spray's, the ball's id ----
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		StepFrames(sim, 5);
		CHECK(sim.GiveOrder(com, ManualFireUnit(wall)));
		uint64_t before = 0, after = 0;
		for (int f = 0; f < 90 && CountFireBalls(sim) == 0; ++f) {
			before = sim.SyncedRandomPosition();
			sim.Step();
			after = sim.SyncedRandomPosition();
		}
		CHECK(CountFireBalls(sim) == 1);
		SyncedRNG rng;
		rng.SetSeed(sim.SyncedRandomSeed());
		while (rng.steps < before) rng.NextFloat();
		rng.NextVector();
		rng.NextVector();
		rng.NextInt(16384);
		CHECK(after == rng.steps);
	}

	// ---- AimWeapon: no shot until the script answers; BlockShot's target ----
	{
		Sim sim;
		InitWeaponSim(sim);
		sim.SetScriptLibrary(HitModelLibrary());
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		StepFrames(sim, 2);
		auto made = std::make_unique<AnsweringScript>(&sim.Scripts(), tower);
		AnsweringScript* script = made.get();
		sim.ReplaceUnitScript(tower, std::move(made));
		CHECK(sim.GiveOrder(tower, AttackUnitOrder(wall)));
		for (int f = 0; f < 120; ++f) sim.Step();
		CHECK(script->aims > 0 && !sim.GetUnit(tower)->weapons[0].angleGood);
		CHECK(CountWeaponEvents(sim).fired == 0 && sim.GetUnit(wall)->health == 1000.0f);
	}

	// ---- a starburst missile: capped while it climbs; a tracked target's aim error ----
	{
		Sim sim;
		InitDgunSim(sim);
		Sim::SpawnProjectileParams params;
		params.pos = Vec3(300.0f, 30.0f, 300.0f);
		params.end = Vec3(300.0f, 10.0f, 800.0f);
		params.speed = Vec3(0.0f, 1.0f, 0.0f);
		params.upTime = 60;
		params.maxRange = 600.0f;
		const int id = sim.SpawnProjectile(34, params);
		CHECK(id >= 0);
		float fastest = 0.0f;
		for (int f = 0; f < 50; ++f) {
			sim.Step();
			if (const Projectile* p = FindProjectile(sim, id)) fastest = std::max(fastest, p->speedLen);
		}
		CHECK(fastest == 12.0f);
	}
	{
		Sim sim;
		InitDgunSim(sim);
		const int seeker = sim.CreateUnit(7, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 600.0f, 0);
		StepFrames(sim, 2);
		CHECK(sim.GiveOrder(seeker, AttackUnitOrder(wall)));
		const Projectile* p = nullptr;
		for (int f = 0; f < 120 && p == nullptr; ++f) {
			sim.Step();
			for (const Projectile& q : sim.Projectiles()) if (q.type == ProjectileType::Starburst) p = &q;
		}
		CHECK(p != nullptr && p->targetUnitId == wall);
		if (p != nullptr) {
			const int id = p->id;
			const_cast<Projectile*>(p)->aimError = Vec3(40.0f, 0.0f, 0.0f);
			sim.Step();
			const Projectile* q = FindProjectile(sim, id);
			CHECK(q != nullptr && q->targetPos.x == sim.GetUnitAimPos(wall).x + 40.0f);
		}
	}

	// ---- sight is not updated under global LOS: what it was comes back with it off ----
	{
		Sim sim;
		InitLosSim(sim, Map::Flat(256, 256, 10.0f));
		const int bot = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0);
		StepFrames(sim, 5);
		CHECK(sim.IsPosInLos(Vec3(400.0f, 10.0f, 400.0f), 0) && !sim.IsPosInLos(Vec3(1600.0f, 10.0f, 1600.0f), 0));
		sim.SetGlobalLos(0, true);
		StepFrames(sim, 2);
		const size_t instances = sim.Los().types[ILosType::LOS_TYPE_LOS].NumInstances();
		CHECK(sim.GiveOrder(bot, Command::Move(900.0f, 10.0f, 400.0f)));
		StepFrames(sim, 250);
		CHECK(sim.Los().types[ILosType::LOS_TYPE_LOS].NumInstances() == instances);
	}

	// ---- team statistics ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		StepFrames(sim, 2);
		CHECK(sim.GetTeam(0)->CurrentStats().unitsProduced == 1 && sim.GetTeam(1)->CurrentStats().unitsProduced == 1);
		CHECK(sim.GiveOrder(tower, AttackUnitOrder(wall)));
		uint64_t last = sim.StateHash();
		for (int f = 0; f < 1500 && sim.GetUnit(wall) != nullptr; ++f) sim.Step();
		CHECK(sim.GetUnit(wall) == nullptr && sim.StateHash() != last);
		const TeamStatistics& a = sim.GetTeam(0)->CurrentStats();
		const TeamStatistics& b = sim.GetTeam(1)->CurrentStats();
		CHECK(a.unitsKilled == 1 && a.unitsDied == 0 && b.unitsDied == 1 && b.unitsKilled == 0);
		CHECK(a.damageDealt > 0.0f && a.damageDealt == b.damageReceived && a.damageReceived == 0.0f && b.damageDealt == 0.0f);
		CHECK(a.energyUsed > 0.0f);
		// an entry on frame 0, then one every 450 frames; the last one runs on
		StepFrames(sim, 451);
		const Team& t = *sim.GetTeam(0);
		CHECK(t.statHistory.size() == size_t(sim.Frame() / 450 + 2));
		CHECK(t.statHistory[0].frame == 0 && t.statHistory[1].frame == 450 && t.CurrentStats().frame == t.nextHistoryEntry && t.nextHistoryEntry % 450 == 0);
		// given and shared
		const int store = sim.CreateUnit(3, 0, 600.0f, 600.0f, 0);
		CHECK(sim.ChangeUnitTeam(store, 1, false) && sim.GetTeam(0)->CurrentStats().unitsSent == 1 && sim.GetTeam(1)->CurrentStats().unitsReceived == 1);
		CHECK(sim.ChangeUnitTeam(store, 0, true) && sim.GetTeam(1)->CurrentStats().unitsOutCaptured == 1 && sim.GetTeam(0)->CurrentStats().unitsCaptured == 1);
		CHECK(sim.ShareTeamResource(0, 1, 'e', 50.0f) && sim.GetTeam(0)->CurrentStats().energySent == 50.0f && sim.GetTeam(1)->CurrentStats().energyReceived == 50.0f);
	}

	// ---- a unit that changes hands is not neutral any more ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int wall = sim.CreateUnit(3, 0, 300.0f, 300.0f, 0);
		sim.Step();
		CHECK(sim.SetUnitNeutral(wall, true) && sim.GetUnit(wall)->cs.neutral);
		CHECK(sim.ChangeUnitTeam(wall, 1, false) && !sim.GetUnit(wall)->cs.neutral);
	}

	// ---- SpawnProjectile: a laser's bolt and a missile ----
	{
		Sim sim;
		InitWeaponSim(sim);
		Sim::SpawnProjectileParams params;
		params.pos = Vec3(300.0f, 30.0f, 300.0f);
		params.end = Vec3(300.0f, 30.0f, 400.0f);
		params.speed = Vec3(0.0f, 0.0f, 6.0f);
		params.ttl = 30;
		CHECK(sim.SpawnProjectile(23, params) >= 0);
		CHECK(sim.Projectiles().back().type == ProjectileType::Laser && sim.Projectiles().back().speedf == 6.0f && sim.Projectiles().back().maxLength == 0.05f * 180.0f);
		CHECK(sim.SpawnProjectile(24, params) >= 0);
		CHECK(sim.Projectiles().back().type == ProjectileType::Missile && sim.Projectiles().back().maxSpeed == 6.0f && sim.Projectiles().back().danceTime == 1);
	}

	// ---- a waypoint is tested on its own square, not under the whole footprint ----
	{
		Sim sim;
		InitWeaponSim(sim);
		sim.CreateUnit(3, 1, 400.0f, 400.0f, 0);   // 4 x 4 squares: 48 to 51
		sim.Step();
		const MoveDef* md = sim.Defs().Find(7)->moveDef >= 0 ? &sim.Defs().moveDefs[size_t(sim.Defs().Find(7)->moveDef)] : nullptr;
		CHECK(md != nullptr && md->xsizeh > 0);
		if (md != nullptr) {
			const PathFinder& path = sim.Blocking();
			CHECK(!path.SquareStructureFree(*md, 48, 50) && path.SquareStructureFree(*md, 47, 50));
			CHECK(!path.StructureFree(*md, 47, 50));
			CHECK(!path.SquareStructureFree(*md, -1, 50));
		}
	}

	// ---- streflop's cube root is not the nearest float ----
	{
		CHECK(Cbrt(0.0f) == 0.0f && Cbrt(-8.0f) == -Cbrt(8.0f) && std::fabs(Cbrt(8.0f) - 2.0f) < 1e-6f);
		int off = 0;
		for (int i = 1; i < 2000; ++i) {
			const float v = float(i) * 0.37f;
			const float exact = float(std::cbrt(double(v)));
			CHECK(std::fabs(Cbrt(v) - exact) <= exact * 2.5e-7f);
			off += (Cbrt(v) != exact);
		}
		CHECK(off > 0);
	}
}
