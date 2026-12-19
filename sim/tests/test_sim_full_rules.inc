// Command Engine native simulation (GPL v2 or later).
// SIM-FULL lane R: Recoil rules that BAR's data never switches on (water damage,
// per-unit friction, slideTolerance, canSelfDestruct). Each is checked here in both
// directions: with Recoil's default (BAR's data) nothing changes, with the tag set
// the rule acts. Included by test_core.cpp (it uses kDamageDefs and friends).

namespace sim_full_rules {

// kDamageDefs with one unit definition's fields added (the JSON text after "id": N,)
std::string DefsWith(int id, const std::string& fields) {
	std::string text = kDamageDefs;
	const std::string key = "{\"id\": " + std::to_string(id) + ",";
	const size_t at = text.find(key);
	CHECK(at != std::string::npos);
	if (at != std::string::npos) text.insert(at + key.size(), " " + fields + ",");
	return text;
}

std::string CombatDefsWithUnit(int id, const std::string& fields) {
	std::string text = kDamageCombatDefs;
	const std::string key = "\"units\": [";
	const size_t at = text.find(key);
	CHECK(at != std::string::npos);
	if (at != std::string::npos) {
		// the unit's own entry when there is one, else a new one
		const std::string unitKey = "{\"id\": " + std::to_string(id) + ",";
		const size_t u = text.find(unitKey, at);
		if (u != std::string::npos) text.insert(u + unitKey.size(), " " + fields + ",");
		else text.insert(at + key.size(), "\n    {\"id\": " + std::to_string(id) + ", " + fields + "},");
	}
	return text;
}

bool InitWith(Sim& sim, Map map, const std::string& unitDefs, const std::string& combatDefs) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(unitDefs.c_str(), error);
	ok = ok && defs.LoadFeatureDefsJsonText(kDamageFeatureDefs, error);
	ok = ok && defs.LoadCombatDefsJsonText(combatDefs.c_str(), error);
	if (!ok) std::printf("sim-full defs: %s\n", error.c_str());
	ok = ok && sim.Init(std::move(map), std::move(defs), error);
	if (!ok) std::printf("sim-full init: %s\n", error.c_str());
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
	return ok;
}

}  // namespace sim_full_rules

void TestSimFullRules() {
	using namespace sim_full_rules;

	// ---- water damage: CUnit::DoWaterDamage every slow update, for a unit in water ----
	{
		Map wet = Map::Flat(128, 128, -10.0f);
		wet.waterDamage = 5.0f;
		Sim sim, dry;
		CHECK(InitWith(sim, std::move(wet), kDamageDefs, kDamageCombatDefs));
		CHECK(InitWith(dry, Map::Flat(128, 128, -10.0f), kDamageDefs, kDamageCombatDefs));
		const int a = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int b = dry.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		CHECK(a >= 0 && b >= 0);
		for (int i = 0; i < 61; ++i) { sim.Step(); dry.Step(); }
		CHECK(sim.GetUnit(a)->inWater);
		const float lost = dry.GetUnit(b)->health - sim.GetUnit(a)->health;
		// four slow updates in 61 frames (one every 15), 5 each
		CHECK(lost >= 15.0f && lost <= 25.0f);
		CHECK_NEAR(std::fmod(lost, 5.0f), 0.0f, 1e-3f);
		// a map whose water does no damage changes nothing (BAR's maps)
		Sim dry2;
		CHECK(InitWith(dry2, Map::Flat(128, 128, -10.0f), kDamageDefs, kDamageCombatDefs));
		const int c = dry2.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		for (int i = 0; i < 61; ++i) dry2.Step();
		CHECK(dry2.StateHash() == dry.StateHash() && c == b);
		// on land, no damage
		Map land = Map::Flat(128, 128, 10.0f);
		land.waterDamage = 5.0f;
		Sim onLand;
		CHECK(InitWith(onLand, std::move(land), kDamageDefs, kDamageCombatDefs));
		const int d = onLand.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		for (int i = 0; i < 61; ++i) onLand.Step();
		CHECK(onLand.GetUnit(d)->health == 400.0f);
	}

	// ---- per-unit ground friction: UnitDef::groundFrictionCoefficient in a skid ----
	{
		const auto wd = [](const Sim& sim, const char* name) { return sim.Defs().combat.FindWeaponDef(name); };
		Sim plain, rough, same;
		CHECK(InitWith(plain, Map::Flat(128, 128, 10.0f), kDamageDefs, kDamageCombatDefs));
		CHECK(InitWith(rough, Map::Flat(128, 128, 10.0f), DefsWith(1, "\"groundFrictionCoefficient\": 0.2"), kDamageCombatDefs));
		// Recoil's default written out gives the same run as leaving it out
		CHECK(InitWith(same, Map::Flat(128, 128, 10.0f), DefsWith(1, "\"groundFrictionCoefficient\": 0.01"), kDamageCombatDefs));
		Sim* sims[3] = {&plain, &rough, &same};
		int ids[3];
		for (int s = 0; s < 3; ++s) {
			ids[s] = sims[s]->CreateUnit(1, 0, 300.0f, 300.0f, 0);
			for (int i = 0; i < 5; ++i) sims[s]->Step();
			CHECK(sims[s]->SpawnExplosion(Vec3(260.0f, 10.0f, 300.0f), wd(*sims[s], "push")));
			for (int i = 0; i < 40; ++i) sims[s]->Step();
		}
		CHECK(same.StateHash() == plain.StateHash());
		CHECK(rough.GetUnit(ids[1])->pos.x < plain.GetUnit(ids[0])->pos.x);
		CHECK(rough.GetUnit(ids[1])->pos.x > 300.0f);
	}

	// ---- slideTolerance: a slope steeper than maxSlope * slideTolerance starts a skid ----
	{
		// a 60 degree ramp along x (slope 1 - cos 60 = 0.5); the bot's move class
		// allows 0.41 (36 degrees), so a tolerance of 1 slides (0.41 < 0.5) and one
		// of 1.5 does not (0.62)
		std::vector<float> corners(size_t(129) * 129);
		for (int z = 0; z <= 128; ++z) for (int x = 0; x <= 128; ++x) corners[size_t(z) * 129 + size_t(x)] = 100.0f + float(x) * 8.0f * 1.7320508f;
		Sim sims[3];
		const char* fields[3] = {nullptr, "\"slideTolerance\": 1", "\"slideTolerance\": 1.5"};
		bool skid[3] = {false, false, false};
		for (int s = 0; s < 3; ++s) {
			Map ramp;
			std::string error;
			CHECK(Map::FromCorners(128, 128, corners, ramp, error));
			CHECK(InitWith(sims[s], std::move(ramp), fields[s] ? DefsWith(1, fields[s]) : std::string(kDamageDefs), kDamageCombatDefs));
			const int id = sims[s].CreateUnit(1, 0, 500.0f, 500.0f, 0);
			CHECK_NEAR(sims[s].GetMap().slope[size_t(31) * 64 + 31], 0.5f, 1e-3f);
			for (int i = 0; i < 20; ++i) {
				sims[s].Step();
				skid[s] = skid[s] || sims[s].GetUnit(id)->cs.skidding;
			}
		}
		CHECK(!skid[0] && skid[1] && !skid[2]);
	}

	// ---- canSelfDestruct = false: CMD_SELFD does nothing ----
	{
		Sim sim;
		CHECK(InitWith(sim, Map::Flat(128, 128, 10.0f), kDamageDefs, CombatDefsWithUnit(3, "\"canSelfDestruct\": false")));
		const int sd = sim.CreateUnit(3, 0, 600.0f, 600.0f, 0);
		Command selfd;
		selfd.id = CMD_SELFD;
		sim.GiveOrder(sd, selfd);
		CHECK(sim.SelfDCountdown(sd) == 0);
		for (int i = 0; i < 60; ++i) sim.Step();
		CHECK(!sim.GetUnit(sd)->isDead);
	}

	// ---- a factory and CMD_SELFD (CFactoryCAI::GiveCommandReal): at once the
	// factory's own countdown; queued, an order for the units it builds ----
	{
		Sim sim;
		InitFactorySim(sim);
		const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
		Command selfd;
		selfd.id = CMD_SELFD;
		CHECK(sim.GiveOrder(fac, selfd) && sim.SelfDCountdown(fac) == 11);
		CHECK(sim.GiveOrder(fac, selfd) && sim.SelfDCountdown(fac) == 0);
		// queued: never the first of the orders handed on, and twice in a row cancels
		Command queued = selfd;
		queued.options = OPT_SHIFT;
		CHECK(sim.GiveOrder(fac, queued));
		CHECK(sim.GetUnit(fac)->factory.newUnitCommands.empty());
		CHECK(sim.GiveOrder(fac, Command::Move(256.0f, 0.0f, 400.0f)));
		CHECK(sim.GiveOrder(fac, queued));
		CHECK(sim.GetUnit(fac)->factory.newUnitCommands.size() == 2);
		CHECK(sim.GiveOrder(fac, queued));
		CHECK(sim.GetUnit(fac)->factory.newUnitCommands.size() == 1);
		CHECK(sim.GiveOrder(fac, queued));
		CHECK(sim.SelfDCountdown(fac) == 0);
		CHECK(sim.GiveOrder(fac, Command::Produce(1)));
		int bot = -1;
		for (int i = 0; i < 400 && bot < 0; ++i) {
			sim.Step();
			const int id = FirstCreated(sim, 1);
			if (id >= 0 && !sim.GetUnit(id)->beingBuilt) bot = id;
		}
		CHECK(bot >= 0);
		if (bot >= 0) {
			bool hasSelfD = false;
			for (const Command& c : sim.GetUnit(bot)->queue) hasSelfD = hasSelfD || (c.id == CMD_SELFD);
			CHECK(hasSelfD);
		}
	}

	// ---- Spring.DestroyUnit on a factory (ForcedKillUnit, past CFactory::KillUnit): the unit
	// it was building stays as a frame; a factory killed otherwise takes it along ----
	{
		for (int forced = 0; forced < 2; ++forced) {
			Sim sim;
			InitFactorySim(sim);
			const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
			CHECK(sim.GiveOrder(fac, Command::Produce(1)));
			StepFrames(sim, 64);
			const int bot = FirstCreated(sim, 1);
			CHECK(bot >= 0 && sim.GetUnit(bot)->beingBuilt);
			if (bot < 0) continue;
			CHECK(sim.KillUnitBy(fac, -1, false, false, -DAMAGE_KILLED_LUA, forced != 0));
			CHECK(sim.GetUnit(bot) != nullptr && sim.GetUnit(bot)->isDead == (forced == 0));
		}
	}
}
