// Units changing hands, capture, what Lua sets by hand, features deleted with
// delay, face normals (included by test_core.cpp).

const char* const kTransferDefs = R"({"schema":"barsim.defs.v1","moveDefs":[{"name":"bot2","footprintx":2,"footprintz":2,"maxslope":36}],
"unitDefs":[
 {"id":1,"name":"con","health":500,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":14,"height":20,
  "canMove":true,"isBuilder":true,"isMobileBuilder":true,"buildSpeed":300,"buildDistance":130,"canCapture":true,"captureSpeed":1800,"canRestore":true,
  "terraformSpeed":300,"canReclaim":true,"metalCost":100,"energyCost":300,"buildTime":300},
 {"id":2,"name":"store","health":200,"xsize":4,"zsize":4,"radius":20,"height":20,"isBuilding":true,"isImmobile":true,"metalStorage":500,"energyStorage":700,
  "onOffable":true,"activateWhenBuilt":true,"metalCost":60,"energyCost":600,"buildTime":600,"maxThisUnit":2},
 {"id":3,"name":"bot","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,
  "canMove":true,"metalCost":60,"energyCost":600,"buildTime":600}
]})";

struct TransferListener : Sim::Listener {
	std::vector<std::string> log;
	bool allow = true;
	Sim* sim = nullptr;
	bool AllowUnitTransfer(int, int, bool capture) override { log.push_back(capture ? "allow-capture" : "allow"); return allow; }
	void UnitTaken(int id, int, int) override { log.push_back("taken" + std::to_string(sim->GetUnit(id)->team)); }
	void UnitGiven(int id, int, int) override { log.push_back("given" + std::to_string(sim->GetUnit(id)->team)); }
	void UnitExperience(int, float oldXp) override { log.push_back(oldXp < 0.01f ? "xp0" : "xp"); }
};

void TestTransfer() {
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kTransferDefs, error));
	CHECK(defs.LoadFeatureDefsJsonText(kTestFeatureDefs, error));
	Map map;
	CHECK(Map::FromCorners(128, 128, std::vector<float>(size_t(129 * 129), 50.0f), map, error));
	Sim sim;
	CHECK(sim.Init(std::move(map), std::move(defs), error));
	CHECK(sim.SetTeamResource(0, "ms", 1000.0f) && sim.SetTeamResource(1, "ms", 1000.0f));
	CHECK(sim.SetTeamResource(0, "es", 1000.0f) && sim.SetTeamResource(1, "es", 1000.0f));
	CHECK(sim.SetTeamResource(0, "m", 500.0f) && sim.SetTeamResource(0, "e", 900.0f));
	TransferListener listener;
	listener.sim = &sim;
	sim.SetListener(&listener);

	const int store = sim.CreateUnit(2, 1, 400.0f, 400.0f, 0, &error);
	const int bot = sim.CreateUnit(3, 1, 520.0f, 400.0f, 0, &error);
	CHECK(store >= 0 && bot >= 0);
	sim.Step();
	const float storage0 = sim.GetTeam(0)->resStorage.metal, storage1 = sim.GetTeam(1)->resStorage.metal;

	// refused by the listener: nothing happens
	listener.allow = false;
	CHECK(!sim.ChangeUnitTeam(store, 0, false) && sim.GetUnit(store)->team == 1);
	CHECK(listener.log == std::vector<std::string>{"allow"});
	listener.allow = true;
	listener.log.clear();

	// given: taken while still the old team's, given when the new one's; the
	// storage goes along, orders are dropped and the unit switched off
	CHECK(sim.GiveOrder(bot, Command::Move(900.0f, 50.0f, 900.0f)));
	CHECK(sim.GetUnit(store)->activated);
	CHECK(sim.ChangeUnitTeam(store, 0, false));
	CHECK((listener.log == std::vector<std::string>{"allow", "taken1", "given0"}));
	CHECK(sim.GetUnit(store)->team == 0 && sim.GetUnit(store)->allyTeam == sim.AllyTeamOf(0));
	CHECK(sim.GetTeam(0)->resStorage.metal == storage0 + 500.0f && sim.GetTeam(1)->resStorage.metal == storage1 - 500.0f);
	CHECK(!sim.GetUnit(store)->activated);
	CHECK(sim.ChangeUnitTeam(bot, 0, false) && sim.GetUnit(bot)->queue.empty());

	// the definition's limit per team holds for transfers
	const int store2 = sim.CreateUnit(2, 0, 400.0f, 520.0f, 0, &error);
	const int store3 = sim.CreateUnit(2, 1, 400.0f, 640.0f, 0, &error);
	CHECK(store2 >= 0 && store3 >= 0 && !sim.ChangeUnitTeam(store3, 0, false));

	// resources by hand
	const float m0 = sim.GetTeam(0)->res.metal, m1 = sim.GetTeam(1)->res.metal;
	CHECK(sim.ShareTeamResource(0, 1, 'm', 100.0f));
	CHECK(sim.GetTeam(0)->res.metal == m0 - 100.0f && sim.GetTeam(1)->res.metal == m1 + 100.0f);
	CHECK(sim.GetTeam(0)->resSent.metal == 100.0f && sim.GetTeam(1)->resReceived.metal == 100.0f);
	CHECK(sim.ShareTeamResource(0, 1, 'e', 1e9f) && sim.GetTeam(0)->res.energy == 0.0f);

	// capture: 1 / (150 + buildTime / captureSpeed * 2 * 0.4) a frame
	listener.log.clear();
	const int con = sim.CreateUnit(1, 0, 560.0f, 640.0f, 0, &error);
	const int prey = sim.CreateUnit(3, 1, 640.0f, 640.0f, 0, &error);
	Command capture;
	capture.id = CMD_CAPTURE;
	capture.PushParam(float(prey));
	CHECK(sim.GiveOrder(con, capture));
	int frames = 0;
	while (sim.GetUnit(prey)->team == 1 && frames < 400) { sim.Step(); ++frames; }
	CHECK(sim.GetUnit(prey)->team == 0 && frames > 150 && frames < 190);
	CHECK(sim.GetUnit(prey)->captureProgress == 0.0f);
	CHECK(!listener.log.empty() && listener.log.front() == "allow-capture");

	// experience: the call-in each time a multiple of the grade is passed
	listener.log.clear();
	sim.SetExperienceGrade(0.1f);
	CHECK(sim.SetUnitExperience(bot, 0.05f, false) && listener.log.empty());
	CHECK(sim.SetUnitExperience(bot, 0.15f, false) && listener.log.size() == 1);
	CHECK(sim.SetUnitExperience(bot, -5.0f, true) && sim.GetUnit(bot)->cs.experience == 0.0f);

	// build speeds, per second; null keeps
	const float reclaimBefore = sim.GetUnit(con)->builder.reclaimSpeed, build = 600.0f;
	const float* speeds[6] = {&build, nullptr, nullptr, nullptr, nullptr, nullptr};
	CHECK(sim.SetUnitBuildSpeed(con, speeds) && sim.GetUnit(con)->builder.buildSpeed == (1.0f / 30.0f) * 600.0f);
	CHECK(sim.GetUnit(con)->builder.reclaimSpeed == reclaimBefore);

	// may a bot stand there: not on a building
	CHECK(sim.TestMoveOrder(3, Vec3(800.0f, 50.0f, 800.0f), Vec3(), true, true, false));
	CHECK(!sim.TestMoveOrder(3, Vec3(400.0f, 50.0f, 400.0f), Vec3(), true, true, false));
	CHECK(!sim.TestMoveOrder(2, Vec3(800.0f, 50.0f, 800.0f), Vec3(), true, true, false));

	// a feature reaches into a circle with its own radius; deleted later, it
	// is there until the next feature update
	const int feature = sim.CreateFeature(0, 900.0f, 300.0f, 0, &error);
	CHECK(feature >= 0);
	const float radius = sim.GetFeature(feature)->radius;
	std::vector<int> found;
	sim.GetFeaturesInRadius(Vec3(900.0f + 40.0f + radius * 0.5f, 50.0f, 300.0f), 40.0f, false, found);
	CHECK(found == std::vector<int>{feature});
	sim.GetFeaturesInRadius(Vec3(900.0f + 40.0f + radius * 1.5f, 50.0f, 300.0f), 40.0f, false, found);
	CHECK(found.empty());
	CHECK(sim.DeleteFeatureLater(feature) && sim.GetFeature(feature) != nullptr);
	sim.Step();
	CHECK(sim.GetFeature(feature) == nullptr);

	// the whole team
	CHECK(sim.GiveEverythingTo(1, 0) == true);
	CHECK(sim.GetUnit(store3)->team == 1 && sim.GetTeam(1)->res.metal == 0.0f && sim.GetTeam(1)->maxUnits == 1);
	sim.SetListener(nullptr);
}
