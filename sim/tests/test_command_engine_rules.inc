// Single rules of Recoil's, each with its source (included by test_core.cpp).

void TestRecoilRules() {
	// EnvResourceHandler::LoadWind, as four recordings' widgets read it
	// (Spring.GetWind when the match had loaded; printed with nine digits)
	const auto wind = [](uint64_t seed, float lo, float hi, float x, float z) {
		const Vec3 w = WindStartFromSeed(seed, 396, lo, hi);
		CHECK(w.x == x && w.y == 0.0f && w.z == z);
	};
	wind(1, 2, 23, 7.859037876f, 9.720365524f);
	wind(2, 2, 23, 11.029493332f, 5.88219738f);
	wind(6, 2, 23, 3.417422533f, 12.023777962f);
	wind(1, 1, 4, 1.571807623f, 1.9440732f);
	wind(1, 5, 19, 7.544676304f, 9.331550598f);
	wind(1, 19, 5, 7.544676304f, 9.331550598f);

	// MoveDef::height: the footprint's width, half of it unless a bot
	const auto moveDef = [](const char* text) {
		Json j;
		std::string error;
		CHECK(Json::Parse(text, j, error));
		return MoveDef::FromRaw(j);
	};
	CHECK(moveDef(R"({"name": "HOVER3", "footprintx": 3, "footprintz": 3, "speedModClass": 2})").height == 20.0f);
	CHECK(moveDef(R"({"name": "BOT3", "footprintx": 3, "footprintz": 3, "speedModClass": 1})").height == 40.0f);
	CHECK(moveDef(R"({"name": "BOT3", "footprintx": 3, "footprintz": 3, "speedModClass": 1, "height": 7})").height == 7.0f);
	CHECK(moveDef(R"({"name": "BOT3", "footprintx": 3, "footprintz": 3, "speedModClass": 1, "height": -7})").height == 1.0f);

	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 100.0f), LoadTestDefs(), error));
	SimTestAccess t{sim};
	const int a = sim.CreateUnit(2, 0, 400.0f, 400.0f, 0);
	const int b = sim.CreateUnit(2, 0, 405.0f, 400.0f, 0);
	CHECK(a >= 0 && b >= 0);

	// GroundMoveType::HandleUnitCollisions asks the quad field in space
	// (GetUnitsExact, spherical): a unit far above or below pushes nobody, however
	// near in the plane.
	t.U(a).mover.pushResistant = t.U(b).mover.pushResistant = false;
	CHECK(t.UnitPush(a).x < 0.0f);
	t.U(b).pos.y += 150.0f;
	CHECK(t.UnitPush(a).x == 0.0f && t.UnitPush(a).z == 0.0f);
	t.U(b).pos.y -= 150.0f;
	CHECK(t.UnitPush(a).x < 0.0f);

	// features: in space for collisions and building sites, in the plane for a builder's areas
	const int rock = sim.CreateFeature(sim.Defs().FindFeatureDef("rock"), 600.0f, 600.0f);
	const Vec3 over = sim.GetFeature(rock)->pos + Vec3(10.0f, 200.0f, 0.0f);
	CHECK(t.FeaturesAround(over, 20.0f, false).size() == 1 && t.FeaturesAround(over, 20.0f, true).empty());
	CHECK(t.FeaturesAround(over - Vec3(0.0f, 190.0f, 0.0f), 20.0f, true).size() == 1);
	// (24 + 20: what is as far away as both radii is out)
	CHECK(t.FeaturesAround(sim.GetFeature(rock)->pos + Vec3(0.0f, 44.0f, 0.0f), 20.0f, true).empty());
	CHECK(t.FeaturesAround(sim.GetFeature(rock)->pos + Vec3(0.0f, 43.9f, 0.0f), 20.0f, true).size() == 1);

	// in water, heights known: a mobile unit is as high as its move class says
	t.U(a).pos.y = -60.0f;
	t.U(b).pos.y = -60.0f + t.U(a).moveDef->height;
	t.U(b).groundBlocking = t.U(a).groundBlocking = true;
	CHECK(!t.NonBlockingByHeight(b, a) && !t.NonBlockingByHeight(a, b));
	t.U(b).pos.y += 0.5f;
	CHECK(t.NonBlockingByHeight(b, a) && t.NonBlockingByHeight(a, b));
	t.U(b).pos.y = 0.5f;                       // (out of the water: everything blocks)
	CHECK(!t.NonBlockingByHeight(b, a));

	// CSolidObject::IsUnderWater is (midPos.y + radius) < 0, the bit of the last
	// UpdatePhysicalState: not pos.y + height
	t.U(a).pos.y = -17.0f;
	t.U(a).cs.height = 16.0f;
	t.U(a).underWater = false;
	CHECK(!t.UnderWater(a));
	t.U(a).underWater = true;
	t.U(a).cs.height = 100.0f;
	CHECK(t.UnderWater(a));
	// a feature's midpoint counts too: a rock under water whose top is not
	t.F(rock).pos.y = -30.0f;
	t.F(rock).height = 20.0f;
	t.F(rock).cs.relMidPos = Vec3(0.0f, 10.0f, 0.0f);
	t.F(rock).cs.frontdir = Vec3(0.0f, 0.0f, 1.0f);
	t.F(rock).cs.rightdir = Vec3(-1.0f, 0.0f, 0.0f);
	t.F(rock).cs.updir = Vec3(0.0f, 1.0f, 0.0f);
	t.F(rock).cs.midSyncPos = Vec3();
	t.Defs().moveDefs[0].followGround = t.Defs().moveDefs[1].followGround = false;
	CHECK(!t.FeatureNonBlocking(rock, a));      // -30 + 10 + 24 is above
	t.F(rock).pos.y = -40.0f;
	CHECK(t.FeatureNonBlocking(rock, a));       // -40 + 10 + 24 is not

	// CreateUnitAt: in the air where it was asked for; on water a floater's height
	const int high = sim.CreateUnitAt(2, 0, Vec3(800.0f, 300.0f, 800.0f), 0);
	CHECK(high >= 0 && sim.GetUnit(high)->pos.y == 300.0f);
	CHECK(sim.SetUnitBuildProgress(high, 1.25f) && sim.GetUnit(high)->buildProgress == 1.25f);

	// the unsynced question about a building site changes nothing; the synced one
	// brings the units around up to date on the blocking map
	const int walker = sim.CreateUnit(2, 0, 900.0f, 700.0f, 0);
	t.U(walker).groundBlocking = true;
	t.U(walker).pos.x += 64.0f;
	const uint64_t hash = sim.StateHash();
	(void)sim.TestUnitBuildSquare(2, Vec3(900.0f, 0.0f, 700.0f), 0, nullptr, false);
	CHECK(sim.StateHash() == hash);
	(void)sim.TestUnitBuildSquare(2, Vec3(900.0f, 0.0f, 700.0f), 0, nullptr, true);
	CHECK(sim.StateHash() != hash);

	// CMobileCAI::GiveCommandReal: a switch (nonQueingCommands) leaves a temporary
	// order alone, an order that queues cancels it
	struct Switches : Sim::Listener {
		bool isSwitch = true;
		int asked = 0;
		bool CommandFallback(int, const Command&) override { ++asked; return false; }
		bool CustomCommandIsState(int, int) override { return isSwitch; }
	} switches;
	sim.SetListener(&switches);
	Command own;
	own.id = 37382;
	own.PushParam(1.0f);
	t.U(walker).cai.tempOrder = true;
	CHECK(sim.GiveOrder(walker, own) && t.U(walker).cai.tempOrder && switches.asked == 1 && sim.GetUnit(walker)->queue.empty());
	switches.isSwitch = false;
	CHECK(sim.GiveOrder(walker, own) && !t.U(walker).cai.tempOrder && sim.GetUnit(walker)->queue.size() == 1);
	sim.SetListener(nullptr);

	// CGroundMoveType::GetGroundHeight: what floats rides at the definition's
	// waterline, at the move class's where that says overrideUnitWaterline
	{
		Sim sea;
		CHECK(sea.Init(Map::Flat(64, 64, -50.0f), LoadTestDefs(), error));
		SimTestAccess w{sea};
		const int floats = sea.CreateUnit(2, 0, 200.0f, 200.0f, 0), other = sea.CreateUnit(1, 0, 300.0f, 200.0f, 0);
		MoveDef& md = w.Defs().moveDefs[1];
		md.speedModClass = MoveDef::Hover;
		md.waterline = 5.0f;
		md.overrideUnitWaterline = false;
		const_cast<UnitDef*>(w.U(floats).def)->waterline = 9.0f;
		CHECK(w.GroundHeightAt(floats, Vec3(200.0f, 0.0f, 200.0f)) == -9.0f);
		md.overrideUnitWaterline = true;
		CHECK(w.GroundHeightAt(floats, Vec3(200.0f, 0.0f, 200.0f)) == -5.0f);

		// CGameHelper::TestBuildSquare: what a move class at the place would pass is
		// not in the way. At -50 a class 20 high passes under what begins above -30
		w.U(other).groundBlocking = true;
		w.U(other).inWater = true;
		md.waterline = 1000.0f;                // (the class goes on the ground: yLevel)
		md.height = 20.0f;
		w.U(other).pos.y = -29.0f;
		CHECK(w.Passes(other, md, Vec3(200.0f, 0.0f, 200.0f)));
		w.U(other).pos.y = -31.0f;
		CHECK(!w.Passes(other, md, Vec3(200.0f, 0.0f, 200.0f)));
		w.U(other).pos.y = -29.0f;
		w.U(other).inWater = false;            // (only what is in the water)
		CHECK(!w.Passes(other, md, Vec3(200.0f, 0.0f, 200.0f)));
		w.U(other).groundBlocking = false;     // (what is not on the blocking map is no obstacle)
		CHECK(w.Passes(other, md, Vec3(200.0f, 0.0f, 200.0f)));
	}

	// CGroundMoveType::AdjustPosToWaterLine moves by the difference: y + (h - y),
	// which is not always h
	{
		Sim flat;
		CHECK(flat.Init(Map::Flat(64, 64, 0.1f), LoadTestDefs(), error));
		SimTestAccess f{flat};
		const int id = flat.CreateUnit(2, 0, 200.0f, 200.0f, 0);
		const float h = f.GroundHeightAt(id, f.U(id).pos);
		float y = 0.0f;
		for (int i = 1; i < 1000; ++i) { y = 0.37f * float(i); if (y + (h - y) != h) break; }
		CHECK(y + (h - y) != h);
		f.U(id).pos.y = y;
		f.U(id).inAir = false;
		f.UpdateMover(id);
		CHECK(f.U(id).pos.y == y + (h - y));
	}

	// UnitDef.cpp: maxRepairSpeed is 1e20 unless set; the exported "maxRepairSpeed" is
	// repairSpeed (LuaUnitDefs.cpp answers ud.repairSpeed for both)
	{
		DefTable table;
		CHECK(table.LoadJsonText(R"({"schema":"barsim.defs.v1","moveDefs":[],"unitDefs":[{"id":1,"name":"x","repairSpeed":50,"maxRepairSpeed":50},
			{"id":2,"name":"y","rawMaxRepairSpeed":30}]})", error));
		CHECK(table.Find(1)->maxRepairSpeed == 1e20f && table.Find(2)->maxRepairSpeed == 30.0f);
	}

	// CBasicMapDamage::Explosion (quadField.GetUnitsExact) and the search for a vent
	// (GetFeaturesExact) are in space too
	{
		Sim land;
		CHECK(land.Init(Map::Flat(128, 128, 100.0f), LoadTestDefs(), error));
		SimTestAccess l{land};
		const int wall = land.CreateUnit(3, 0, 400.0f, 400.0f, 0);
		l.U(wall).cs.blockHeightChanges = true;
		CHECK(l.U(wall).blocksAsStructure);
		CHECK(l.BuildingsMovedBy(l.U(wall).pos, 3000.0f, 80.0f) == 1);
		l.U(wall).pos.y += 500.0f;
		CHECK(l.BuildingsMovedBy(l.U(wall).pos - Vec3(0.0f, 500.0f, 0.0f), 3000.0f, 80.0f) == 0);

		const_cast<UnitDef*>(land.Defs().Find(3))->needGeo = true;
		const Vec3 site = land.Pos2BuildPos(3, 800.0f, 800.0f, 0);
		const int vent = land.CreateFeature(land.Defs().FindFeatureDef("vent"), site.x, site.z);
		CHECK(vent >= 0 && land.TestUnitBuildSquare(3, site, 0) != BUILDSQUARE_BLOCKED);
		l.F(vent).pos.y += 500.0f;
		CHECK(land.TestUnitBuildSquare(3, site, 0) == BUILDSQUARE_BLOCKED);
	}

	// BetweenFrames: heard once a frame, while the frame before it is still the frame
	struct Between : Sim::Listener {
		Sim* sim = nullptr;
		std::vector<int> frames;
		void BetweenFrames() override { frames.push_back(sim->Frame()); }
	} between;
	between.sim = &sim;
	sim.SetListener(&between);
	const int start = sim.Frame();
	sim.Step(); sim.Step();
	CHECK(between.frames == (std::vector<int>{start, start + 1}));
	sim.SetListener(nullptr);
}
