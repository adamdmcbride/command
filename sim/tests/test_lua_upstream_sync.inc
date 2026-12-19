// BAR native simulation tests (GPL v2 or later). UPSTREAM-SYNC: the Lua host's access
// (CallAsTeam, Script.Get*), the allegiance constants, the Spring.* names per engine
// version and the API Recoil added after 2026.06.08 (docs/UPSTREAM_SYNC_2026-11.md).

static void TestLuaUpstreamSync(const std::string& dataDir) {
	{
		World w;
		if (!MakeWorld(w, dataDir, {}, false)) { CHECK(w.error.empty()); return; }
		barsim::Sim& sim = w.sim;
		barsim::lua::LuaHost& h = w.host;
		barsim::LosConfig los;
		los.numAllyTeams = 2;
		CHECK(sim.EnableLos(los));
		// LuaSyncedRead::PushEntries' allegiance constants
		CHECK_EQ(Run(h, "return Spring.ALL_UNITS, Spring.MY_UNITS, Spring.ALLY_UNITS, Spring.ENEMY_UNITS"), "-1\t-2\t-3\t-4");
		// a synced handle: full access, AllAccessTeam (-2) everywhere
		CHECK_EQ(Run(h, "return Script.GetFullRead(), Script.GetFullCtrl(), Script.GetReadTeam(), Script.GetReadAllyTeam(), Script.GetCtrlTeam(), Script.GetSelectTeam()"),
		         "true\ttrue\t-2\t-2\t-2\t-2");
		// CallAsTeam(team): ctrl, read and select narrowed while it runs, back afterwards
		CHECK_EQ(Run(h, "return CallAsTeam(0, function() return Script.GetFullRead(), Script.GetFullCtrl(), Script.GetReadAllyTeam(), Script.GetCtrlTeam() end)"),
		         "false\tfalse\t0\t0");
		CHECK_EQ(Run(h, "return Script.GetFullRead(), Script.GetReadAllyTeam()"), "true\t-2");
		// {read = } only; the others stay
		CHECK_EQ(Run(h, "return CallAsTeam({read = 1}, function() return Script.GetFullRead(), Script.GetFullCtrl(), Script.GetReadTeam(), Script.GetReadAllyTeam() end)"),
		         "false\ttrue\t1\t1");
		// an error inside: the access is put back and the error goes on
		CHECK(Run(h, "return pcall(CallAsTeam, 0, function() error('inside') end)").find("inside") != std::string::npos);
		CHECK_EQ(Run(h, "return Script.GetFullRead(), Script.GetCtrlTeam()"), "true\t-2");
		// a team that is not there
		CHECK(Run(h, "return CallAsTeam(7, function() end)").find("bad teamID 7") != std::string::npos);
		CHECK(Run(h, "return CallAsTeam(-3, function() end)").find("bad teamID -3") != std::string::npos);
		// results and arguments pass through
		CHECK_EQ(Run(h, "return CallAsTeam(-2, function(a, b) return a + b, 'x' end, 2, 3)"), "5\tx");

		// read access: team 0's unit near the start, team 1's far away, out of its sight
		CHECK_EQ(Run(h, "A = Spring.CreateUnit('armpw', 200, 100, 200, 0, 0) B = Spring.CreateUnit('armpw', 1800, 100, 1800, 0, 1) return 1"), "1");
		for (int i = 0; i < 40; ++i) sim.Step();
		CHECK_EQ(Run(h, "return (Spring.GetUnitPosition(B)) ~= nil, (CallAsTeam(0, Spring.GetUnitPosition, B)) == nil, (CallAsTeam(0, Spring.GetUnitPosition, A)) ~= nil"),
		         "true\ttrue\ttrue");
		CHECK_EQ(Run(h, "return CallAsTeam(1, Spring.GetUnitDefID, A) == nil, CallAsTeam(1, Spring.GetUnitDefID, B) ~= nil"), "true\ttrue");
		// spatial queries (GetFilteredUnits): full read sees all, a team only what it sees
		CHECK_EQ(Run(h, "return #Spring.GetUnitsInCylinder(1000, 1000, 3000), #Spring.GetUnitsInCylinder(1000, 1000, 3000, Spring.ENEMY_UNITS)"), "2\t2");
		CHECK_EQ(Run(h, "return #CallAsTeam(0, Spring.GetUnitsInCylinder, 1000, 1000, 3000, Spring.ENEMY_UNITS), "
		                "#CallAsTeam(0, Spring.GetUnitsInCylinder, 1000, 1000, 3000, Spring.MY_UNITS), "
		                "#CallAsTeam(0, Spring.GetUnitsInRectangle, 0, 0, 2048, 2048), "
		                "#CallAsTeam(0, Spring.GetUnitsInRectangle, 0, 0, 2048, 2048, 1)"), "0\t1\t1\t0");
		CHECK(Run(h, "return CallAsTeam(0, Spring.GetUnitsInSphere, 0, 0, 0, 10, -5)").find("Bad teamID") != std::string::npos);
		// control access: team 0 cannot change team 1's unit, nor read its health
		CHECK_EQ(Run(h, "CallAsTeam(0, Spring.SetUnitHealth, B, 5) return (Spring.GetUnitHealth(B)) > 5"), "true");
		CHECK_EQ(Run(h, "CallAsTeam(1, Spring.SetUnitHealth, B, 5) return (Spring.GetUnitHealth(B))"), "5");
		// the default engine (2026.06.08) has none of the later names, and says so
		CHECK_EQ(Run(h, "return Spring.TraceRayBetweenPositions == nil, Spring.GetClosestEnemyUnit == nil, Spring.GetUnitMaxWantedSpeed == nil, Spring.SetUnitSelfDTime == nil"),
		         "true\ttrue\ttrue\ttrue");
		CHECK_EQ(Run(h, "return Script.IsEngineMinVersion(2026, 6), Script.IsEngineMinVersion(2026, 6, 1), Script.IsEngineMinVersion(2026, 9), Script.IsEngineMinVersion(105, 0, 2032)"),
		         "true\tfalse\tfalse\ttrue");
	}
	{
		// master (07086f19b): the later names are there; implemented ones answer
		World w;
		w.sim.SetEngineVersion(barsim::Sim::kEngineMaster);
		if (!MakeWorld(w, dataDir, {}, false)) { CHECK(w.error.empty()); return; }
		barsim::Sim& sim = w.sim;
		barsim::lua::LuaHost& h = w.host;
		CHECK(sim.EngineVersion() == barsim::Sim::kEngineMaster);
		CHECK_EQ(Run(h, "return type(Spring.TraceRayBetweenPositions), type(Spring.GetClosestEnemyUnit), type(Spring.SetUnitSelfDTime), type(Spring.StopSoundByFilename)"),
		         "function\tfunction\tfunction\tfunction");
		CHECK_EQ(Run(h, "return Script.IsEngineMinVersion(2026, 11, 3), Script.IsEngineMinVersion(2026, 11, 4), Script.IsEngineMinVersion(2026, 12)"),
		         "true\tfalse\tfalse");
		CHECK_EQ(Run(h, "A = Spring.CreateUnit('armpw', 500, 100, 500, 0, 0) B = Spring.CreateUnit('armpw', 700, 100, 500, 0, 1) return 1"), "1");
		sim.Step();
		// the nearest enemy of ally team 0 from a point
		CHECK_EQ(Run(h, "return Spring.GetClosestEnemyUnit(500, 100, 500, 1e9, 0) == B, Spring.GetClosestEnemyUnit(500, 100, 500, 100, 0) == nil"), "true\ttrue");
		// a ray through both units: A first, then B, nearest first; none for features
		const std::string ray = Run(h, "local hits = Spring.TraceRayBetweenPositions(300, 108, 500, 900, 108, 500, 'unit') "
		                               "local f = Spring.TraceRayBetweenPositions(300, 108, 500, 900, 108, 500, 'feature') "
		                               "return #hits, hits[1] and hits[1][2] == A, hits[2] and hits[2][2] == B, hits[1] and hits[1][3], #f, hits[1][1] < hits[2][1]");
		CHECK_EQ(ray, "2\ttrue\ttrue\tunit\t0\ttrue");
		CHECK(Run(h, "return Spring.TraceRayInDirection(0, 0, 0, 1, 0, 0, 10, 'tree')").find("invalid type 'tree'") != std::string::npos);
		CHECK_EQ(Run(h, "return #Spring.TraceRayInDirection(300, 108, 500, 1, 0, 0, 150, 'both')"), "0");
		// GetUnitMaxWantedSpeed: the move type's, in elmos a second
		CHECK_EQ(Run(h, "return Spring.GetUnitMaxWantedSpeed(A) == Spring.GetUnitMoveTypeData(A).maxWantedSpeed"), "true");
	}
}
