// BAR native simulation tests (GPL v2 or later). UPSTREAM-SYNC: the engine-version
// switch and the native fixes found by the 2026-11 upstream survey
// (docs/UPSTREAM_SYNC_2026-11.md), each against Recoil's source.

void TestUpstreamSync() {
	// the switch: 2026.06.08 unless asked; names and numbers both
	CHECK(Sim::ParseEngineVersion("2026.06.08") == Sim::kEngine2026_06_08);
	CHECK(Sim::ParseEngineVersion("2026.09.03") == Sim::kEngine2026_09_03);
	CHECK(Sim::ParseEngineVersion("2026.11.06") == Sim::kEngine2026_11_06);
	CHECK(Sim::ParseEngineVersion("master") == Sim::kEngineMaster);
	CHECK(Sim::ParseEngineVersion("20260903") == Sim::kEngine2026_09_03);
	CHECK(Sim::ParseEngineVersion("2026.10.01") == 0 && Sim::ParseEngineVersion("") == 0 && Sim::ParseEngineVersion("x") == 0);
	{
		Sim sim;
		CHECK(sim.EngineVersion() == Sim::kEngine2026_06_08);
		CHECK(!sim.EngineAtLeast(Sim::kEngine2026_09_03));
		sim.SetEngineVersion(Sim::kEngineMaster);
		CHECK(sim.EngineAtLeast(Sim::kEngine2026_11_06) && sim.EngineAtLeast(Sim::kEngine2026_06_08));
	}

#if defined(BARSIM_COMPARE_SEPTEMBER_QUEUE) && BARSIM_COMPARE_SEPTEMBER_QUEUE
	constexpr int firstBudget = Sim::kEngine2026_09_03;
#else
	constexpr int firstBudget = Sim::kEngine2026_11_06;
#endif
	// Recoil 2026.09.03 already has the capped same-frame re-entry budget
	// (3015e32, 09bd4e2). One initial completion, one immediate next order,
	// then at most 64 more. Earlier engines only allow that first re-entry.
	for (int version : {Sim::kEngine2026_06_08, Sim::kEngine2026_09_03, Sim::kEngine2026_11_06, Sim::kEngineMaster}) {
		std::string error;
		Sim sim;
		sim.SetEngineVersion(version);
		CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
		const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
		auto& queue = SimTestAccess{sim}.U(id).queue;
		for (int i = 0; i < 70; ++i) queue.push_back(Command::Stop());
		CHECK(sim.UnitFinishCommand(id));
		CHECK(queue.size() == (version < firstBudget ? 68u : 4u));
	}

	// Guard-generated repairs are internal from the same tag, so repeat
	// cannot copy them back into the queue.
	for (int version : {Sim::kEngine2026_06_08, Sim::kEngine2026_09_03, Sim::kEngine2026_11_06}) {
		Sim sim;
		sim.SetEngineVersion(version);
		InitBuildSim(sim);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		const int nano = sim.CreateUnit(20, 0, 300.0f, 300.0f, 0);
		CHECK(sim.GiveOrder(nano, Command::Guard(con)));
		CHECK(sim.GiveOrder(con, Command::Build(12, 340.0f, 10.0f, 380.0f, 0)));
		for (int i = 0; i < 600 && sim.GetUnitIsBuilding(con) < 0; ++i) sim.Step();
		StepFrames(sim, 16);
		const auto& q = sim.GetUnit(nano)->queue;
		CHECK(!q.empty() && q.front().id == CMD_REPAIR);
		CHECK(!q.empty() && bool(q.front().options & OPT_INTERNAL) == (version >= firstBudget));
	}

	// SimObjectIDPool: an empty pool hands out no id (Recoil read past its map;
	// 2026.11.06 fb7bc3dde refuses the feature) and stays as it is
	{
		SimObjectIDPool pool;
		PCG32 rng;
		rng.seed(1);   // (an unseeded generator answers 0 for ever: bnext would not end)
		pool.Expand(4, rng);
		std::set<uint32_t> got;
		for (int i = 0; i < 4; ++i) got.insert(pool.ExtractID());
		CHECK(got.size() == 4 && *got.rbegin() < 4);
		CHECK(pool.IsEmpty());
		CHECK(pool.ExtractID() == SimObjectIDPool::kNoID);
		CHECK(pool.IsEmpty());
		pool.FreeID(2, false);
		CHECK(!pool.IsEmpty() && pool.ExtractID() == 2);
	}

	// CQuadField::GetQuadsOnRay with a negative length (issue 3018). 2026.06.08: the
	// ray's t is clamped as libc++'s std::clamp does with hi < lo (the oracle's);
	// from 2026.11.06 the length is 0, one quad
	{
		std::string error;
		Sim old, next;
		CHECK(old.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
		CHECK(next.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
		next.SetEngineVersion(Sim::kEngine2026_11_06);
		const Vec3 start(300.0f, 0.0f, 300.0f);   // (start and start + dir * -300 in different quads)
		const Vec3 dir = Vec3(0.6f, 0.0f, 0.8f);
		const std::vector<int> a = SimTestAccess{old}.QuadsOnRay(start, dir, -300.0f);
		const std::vector<int> b = SimTestAccess{next}.QuadsOnRay(start, dir, -300.0f);
		CHECK(b.size() == 1);
		// the same query with a hand-made libc++ clamp: the ray runs backwards from
		// `start` to start + dir * -300, so it covers more than one quad here
		CHECK(a.size() > 1);
		// and a positive length is the same for both
		CHECK(SimTestAccess{old}.QuadsOnRay(start, dir, 300.0f) == SimTestAccess{next}.QuadsOnRay(start, dir, 300.0f));
		// non-finite: nothing but the start's quad from 2026.11.06
		CHECK(SimTestAccess{next}.QuadsOnRay(start, dir, std::nanf("")).size() == 1);
	}

	// CHoverAirMoveType::UpdateMoveRate: CalcScriptMoveRate clamps floor(speed /
	// maxSpeed * 3) to [0, 2] in floats. An infinite ratio (maxSpeed 0, moving) is
	// 2; 0/0 is NaN: 0 in 2026.06.08 on arm64 (its float -> int), 1 from 2026.09.03
	{
		std::string error;
		Sim sim;
		CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
		const int id = sim.CreateUnit(1, 0, 100.0f, 100.0f, 0);
		SimTestAccess t{sim};
		Unit& u = t.U(id);
		u.air.aircraftState = AircraftState::Flying;
		u.mover.maxSpeed = 0.0f;
		u.speedLen = 5.0f;
		u.air.lastMoveRate = -1;
		t.HoverMoveRate(id);
		CHECK(u.air.lastMoveRate == 2);
		u.speedLen = 0.0f;
		t.HoverMoveRate(id);
		CHECK(u.air.lastMoveRate == 0);
		sim.SetEngineVersion(Sim::kEngine2026_09_03);
		t.HoverMoveRate(id);
		CHECK(u.air.lastMoveRate == 1);
		// ordinary ratios are as before: floor, clamped
		u.mover.maxSpeed = 3.0f;
		for (const auto& [speed, rate] : std::vector<std::pair<float, int>>{{0.0f, 0}, {1.0f, 1}, {1.99f, 1}, {2.0f, 2}, {30.0f, 2}}) {
			u.speedLen = speed;
			t.HoverMoveRate(id);
			CHECK(u.air.lastMoveRate == rate);
		}
	}

	// 3929fd229 (2026.11.06): QueuedBuildOverlap::Test. Rectangles that share a
	// square overlap; inside the cancellation rectangle they cancel; touching
	// edges do not overlap at all
	{
		std::string error;
		Sim sim;
		CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
		const UnitDef* wall = sim.Defs().FindByName("wall");   // 8 x 8 squares
		BuildInfo a, b;
		a.def = b.def = wall;
		a.pos = Vec3(200.0f, 0.0f, 200.0f);
		b.pos = a.pos;
		CHECK(sim.QueuedBuildOverlapTest(a, b) == Sim::QueuedOverlap::Cancel);
		b.pos = Vec3(200.0f + 40.0f, 0.0f, 200.0f);   // 5 squares over: 3 shared
		CHECK(sim.QueuedBuildOverlapTest(a, b) == Sim::QueuedOverlap::Overlap);
		b.pos = Vec3(200.0f + 64.0f, 0.0f, 200.0f);   // side by side
		CHECK(sim.QueuedBuildOverlapTest(a, b) == Sim::QueuedOverlap::None);
	}

	// 8eb1a8f50 (present in 2026.09.03): a unit's path request gets an id of the external
	// registry that stays pending (a temporary path) until the next path
	// update; the unit still gets where it is sent, and its path ids differ
	// from 2026.06.08's
	{
		std::string error;
		Sim old, next;
		next.SetEngineVersion(Sim::kEngine2026_09_03);
		CHECK(old.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		CHECK(next.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		int frames[2] = {0, 0};
		unsigned int firstPath[2] = {0, 0};
		Sim* sims[2] = {&old, &next};
		for (int k = 0; k < 2; ++k) {
			Sim& sim = *sims[k];
			const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
			CHECK(sim.GiveOrder(id, Command::Move(700.0f, 0.0f, 420.0f)));
			for (; frames[k] < 3000; ++frames[k]) {
				sim.Step();
				const Unit* u = sim.GetUnit(id);
				if (firstPath[k] == 0 && u->mover.pathID != 0) firstPath[k] = u->mover.pathID;
				if (u->queue.empty() && u->mover.currentSpeed == 0.0f) break;
			}
			CHECK(frames[k] < 3000);
			CHECK((sim.GetUnit(id)->pos - Vec3(700.0f, 5.0f, 420.0f)).Length2D() < 64.0f);
		}
		CHECK(firstPath[0] != 0 && firstPath[1] != 0);
		// straight to the manager: before the next update the request has no
		// internal path yet (2026.06.08: the path and its search at once)
		const qtpfs::PathOwner owner{0, 0};
		const Vec3 src(300.0f, 5.0f, 300.0f), dst(600.0f, 5.0f, 600.0f);
		const unsigned int a = old.Paths().RequestPath(&owner, 0, src, dst, 8.0f, true);
		const unsigned int b = next.Paths().RequestPath(&owner, 0, src, dst, 8.0f, true);
		CHECK(a != 0 && b != 0);
		CHECK(old.Paths().FindPath(a) != nullptr);
		CHECK(next.Paths().FindPath(b) == nullptr && next.Paths().PathIsTemp(b));
		next.Paths().DeletePath(b);
		CHECK(!next.Paths().PathIsTemp(b));
		old.Paths().DeletePath(a);
	}

	// CCommandAI::ExecuteInsert at the front of a queue: Recoil finishes the old front order
	// (UnitCmdDone, target and lock cleared); native does from 2026.11.06, 2026.06.08 as recorded
	{
		struct Done : Sim::Listener {
			std::vector<int> ids;
			void UnitCmdDone(int, const Command& c) override { ids.push_back(c.id); }
		};
		std::string error;
		Sim old, next;
		next.SetEngineVersion(Sim::kEngine2026_11_06);
		CHECK(old.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		CHECK(next.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		Done seen[2];
		Sim* sims[2] = {&old, &next};
		for (int k = 0; k < 2; ++k) {
			Sim& sim = *sims[k];
			sim.SetListener(&seen[k]);
			const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
			CHECK(sim.GiveOrder(id, Command::Move(900.0f, 0.0f, 900.0f)));
			for (int f = 0; f < 5; ++f) sim.Step();
			seen[k].ids.clear();
			CHECK(sim.GiveOrder(id, Command::InsertAt(0, Command::Move(300.0f, 0.0f, 900.0f))));
			CHECK(sim.GetUnit(id)->queue.size() == 2 && sim.GetUnit(id)->queue.front().params[0] == 300.0f);
			sim.SetListener(nullptr);
		}
		CHECK(seen[0].ids.empty());
		CHECK(seen[1].ids.size() == 1 && seen[1].ids[0] == CMD_MOVE);
	}

	// 854eeec45 (2026.11.06): the physical-state call-ins of the units pass come after the
	// weapon vectors, just before the weapons; 2026.06.08 sends them in the pass
	{
		struct Air : Sim::Listener {
			int events = 0;
			void UnitEnteredAir(int) override { ++events; }
			void UnitLeftAir(int) override { ++events; }
		};
		for (const bool next : {false, true}) {
			std::string error;
			Sim sim;
			if (next) sim.SetEngineVersion(Sim::kEngine2026_11_06);
			CHECK(sim.Init(Map::Flat(64, 64, 5.0f), LoadTestDefs(), error));
			const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
			for (int f = 0; f < 3; ++f) sim.Step();
			Air air;
			sim.SetListener(&air);
			SimTestAccess access{sim};
			size_t at = access.RunSystemsThrough(0, "slow-updates");
			access.U(id).ws.weaponsInited = true;   // (the call-ins wait for a unit's weapons)
			access.U(id).pos.y = 200.0f;   // lifted: the units pass finds it in the air
			at = access.RunSystemsThrough(at, "units");
			CHECK(air.events == (next ? 0 : 1));
			CHECK(access.DeferredStateEvents() == (next ? 1u : 0u));
			at = access.RunSystemsThrough(at, "weapon-vectors");
			CHECK(air.events == (next ? 0 : 1));
			at = access.RunSystemsThrough(at, "weapons");
			CHECK(air.events == 1 && access.DeferredStateEvents() == 0);
			access.RunSystemsThrough(at, "");
			sim.SetListener(nullptr);
		}
	}

	// d1353cc54 (2026.11.06): the heading division's offset belongs to each Sim,
	// not to the process (it was a global set by SetEngineVersion: a second Sim
	// of another version changed the first one's headings)
	{
		// dz = 1e-7: 2026.06.08 divides by dz - 1e-6 (about west), 2026.11.06 counts it as 0 (east)
		const int16_t west = HeadingFromVector(1.0f, 1e-7f, false);
		CHECK(west < -16000 && west > -16800);
		CHECK(HeadingFromVector(1.0f, 1e-7f, true) == 16384);
		CHECK(HeadingFromVectorF(1.0f, 1e-7f, false) < 0.0f && HeadingFromVectorF(1.0f, 1e-7f, true) > 0.0f);
		Sim old, next;
		next.SetEngineVersion(Sim::kEngine2026_11_06);
		Sim later;   // (made and set after `next`: the order does not matter)
		later.SetEngineVersion(Sim::kEngine2026_06_08);
		CHECK(!old.HeadingSignedOffset() && next.HeadingSignedOffset() && !later.HeadingSignedOffset());
		CHECK(old.HeadingFromVector(1.0f, 1e-7f) == west && next.HeadingFromVector(1.0f, 1e-7f) == 16384);
		CHECK(later.HeadingFromVector(1.0f, 1e-7f) == west && next.HeadingFromVectorF(1.0f, 1e-7f) > 0.0f);
	}
	// and two Sims of different versions stepped in turn in one process give, frame
	// by frame, the state hashes each gives alone
	{
		auto setUp = [](Sim& sim, int version) {
			std::string error;
			sim.SetEngineVersion(version);
			CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
			const float goals[][2] = {{460.0f, 90.0f}, {90.0f, 430.0f}, {300.0f, 300.0f}, {60.0f, 60.0f}};
			for (int i = 0; i < 4; ++i) {
				const int id = sim.CreateUnit(1, i % 2, 150.0f + 60.0f * float(i), 200.0f + 25.0f * float(i), int16_t(i * 9000), &error);
				CHECK(id >= 0 && sim.GiveOrder(id, Command::Move(goals[i][0], 0.0f, goals[i][1])));
			}
		};
		constexpr int kFrames = 120;
		auto alone = [&](int version) {
			Sim sim;
			setUp(sim, version);
			std::vector<uint64_t> hashes;
			for (int f = 0; f < kFrames; ++f) { sim.Step(); hashes.push_back(sim.StateHash()); }
			return hashes;
		};
		const std::vector<uint64_t> oldAlone = alone(Sim::kEngine2026_06_08), nextAlone = alone(Sim::kEngine2026_11_06);
		Sim old, next;
		setUp(old, Sim::kEngine2026_06_08);
		setUp(next, Sim::kEngine2026_11_06);   // (set last: the old global stayed on)
		bool same = true;
		for (int f = 0; f < kFrames; ++f) {
			old.Step();
			next.Step();
			same = same && old.StateHash() == oldAlone[size_t(f)] && next.StateHash() == nextAlone[size_t(f)];
		}
		CHECK(same);
		CHECK(oldAlone != nextAlone || oldAlone.empty());   // (the versions do differ here)
	}
}
