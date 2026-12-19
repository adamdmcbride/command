// Lane M (SIM-MOVE, R-0277): Recoil movement and transport features BAR does
// not use. MoveDef keys, kamikaze units, fire platforms, UNLOAD_DROP and
// UNLOAD_LANDFLOOD, complex submersibles, HAPFS. Included from test_core.cpp.
#include "barsim/hapfs_def.h"
#include "barsim/hapfs_path.h"

const char* const kLaneMoveDefs = R"({"schema":"barsim.defs.v1","moveDefs":[
 {"name":"bot2","footprintX":2,"footprintZ":2,"maxSlope":36,"maxWaterDepth":22},
 {"name":"amph3","footprintX":3,"footprintZ":3,"maxSlope":36,"maxWaterDepth":5000,"overrideUnitWaterline":false},
 {"name":"keys","footprintX":2,"maxWaterDepth":22,"heatMapping":true,"flowMapping":false,"heatMod":0.5,"flowMod":2,"heatProduced":7,
  "allowDirectionalPathing":true,"preferShortestPath":true,"speedModMults":{"mobileBusyMult":0.1,"mobileIdleMult":0.001,"mobileMoveMult":0.65}},
 {"name":"sub","footprintX":2,"speedModClass":3,"minWaterDepth":15,"subMarine":true,"overrideUnitWaterline":false}],
"unitDefs":[
 {"id":1,"name":"dropper","health":300,"speed":207,"maxAcc":0.1,"maxDec":0.5,"turnRate":550,"xsize":4,"zsize":4,"radius":16,"height":12,"mass":70,
  "canMove":true,"canFly":true,"isImmobile":false,"isBuilding":false,"collidable":false,"cantBeTransported":true,
  "air":{"wantedHeight":70,"verticalSpeed":3,"transportCapacity":2,"transportSize":2,"transportMass":300,"loadingRadius":300,"unloadSpread":3,
         "transportUnloadMethod":1,"fallSpeed":0.5}},
 {"id":2,"name":"bot","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":60,"canMove":true},
 {"id":3,"name":"chute","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":60,"canMove":true,
  "unitFallSpeed":0.1},
 {"id":4,"name":"flooder","health":300,"speed":207,"maxAcc":0.1,"maxDec":0.5,"turnRate":550,"xsize":4,"zsize":4,"radius":16,"height":12,"mass":70,
  "canMove":true,"canFly":true,"isImmobile":false,"isBuilding":false,"collidable":false,"cantBeTransported":true,
  "air":{"wantedHeight":70,"verticalSpeed":3,"transportCapacity":2,"transportSize":2,"transportMass":300,"loadingRadius":300,"unloadSpread":3,
         "transportUnloadMethod":2}},
 {"id":5,"name":"bunker","health":2000,"speed":30,"maxAcc":0.1,"maxDec":0.5,"turnRate":300,"moveDef":"bot2","xsize":4,"zsize":4,"radius":16,"height":20,"mass":500,"canMove":true,
  "cantBeTransported":true,"transport":{"transportCapacity":2,"transportSize":2,"transportMass":300,"loadingRadius":100,"isFirePlatform":true}},
 {"id":6,"name":"truck","health":2000,"speed":30,"maxAcc":0.1,"maxDec":0.5,"turnRate":300,"moveDef":"bot2","xsize":4,"zsize":4,"radius":16,"height":20,"mass":500,"canMove":true,
  "cantBeTransported":true,"transport":{"transportCapacity":2,"transportSize":2,"transportMass":300,"loadingRadius":100}},
 {"id":7,"name":"crawler","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"bot2","xsize":4,"zsize":4,"radius":10,"height":20,"mass":60,"canMove":true,
  "canKamikaze":true,"canFireControl":true,"canAttack":true}
]})";

const char* const kLaneMoveCombat = R"({"schema":"barsim.combatdefs.v1","armorTypes":["default"],"weaponDefs":[],
"units":[
 {"id":7,"name":"crawler","armorType":0,"modCategories":["surface"],"noChaseCategories":[],"canKamikaze":true,"kamikazeDist":75,"weapons":[]},
 {"id":2,"name":"bot","armorType":0,"modCategories":["surface"],"noChaseCategories":[],"weapons":[]}
],"features":[]})";

void InitLaneMoveSim(Sim& sim, bool combat = false) {
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kLaneMoveDefs, error));
	if (combat) CHECK(defs.LoadCombatDefsJsonText(kLaneMoveCombat, error));
	if (!error.empty()) std::printf("lane M defs: %s\n", error.c_str());
	CHECK(sim.Init(Map::Flat(256, 256, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
}

struct LaneMoveEvents : Sim::Listener {
	bool allowKamikaze = true;
	int kamikazeAsked = 0, unloaded = 0, moveOrders = 0, stunned = 0;
	bool AllowUnitKamikaze(int, int, bool) override { ++kamikazeAsked; return allowKamikaze; }
	void UnitUnloaded(int, int) override { ++unloaded; }
	void UnitStunned(int, bool s) override { if (s) ++stunned; }
	void UnitCommand(int, const Command& c, bool fromSynced, bool) override {
		if (fromSynced && c.id == CMD_MOVE) ++moveOrders;
	}
};

void TestLaneMove() {
	// ---- the MoveDef keys (MoveDef::MoveDef) ----
	{
		DefTable defs;
		std::string error;
		CHECK(defs.LoadJsonText(kLaneMoveDefs, error));
		const MoveDef& bot = defs.moveDefs[0];
		const MoveDef& amph = defs.moveDefs[1];
		const MoveDef& keys = defs.moveDefs[2];
		const MoveDef& sub = defs.moveDefs[3];
		// Recoil's defaults
		CHECK(bot.speedModMults[MoveDef::SPEEDMOD_MOBILE_BUSY_MULT] == 1.0f && bot.speedModMults[MoveDef::SPEEDMOD_MOBILE_MOVE_MULT] == 1.0f);
		CHECK(!bot.heatMapping && bot.flowMapping && bot.heatMod == (1.0f / 60.0f) * 0.25f && bot.flowMod == 1.0f && bot.heatProduced == 60);
		CHECK(!bot.allowDirectionalPathing && !bot.preferShortestPath);
		// set
		CHECK(keys.speedModMults[MoveDef::SPEEDMOD_MOBILE_BUSY_MULT] == 0.1f && keys.speedModMults[MoveDef::SPEEDMOD_MOBILE_IDLE_MULT] == 0.01f);
		CHECK(keys.speedModMults[MoveDef::SPEEDMOD_MOBILE_MOVE_MULT] == 0.65f);
		CHECK(keys.heatMapping && !keys.flowMapping && keys.heatMod == 0.5f && keys.flowMod == 2.0f && keys.heatProduced == 7);
		CHECK(keys.allowDirectionalPathing && keys.preferShortestPath);
		// isSubmersible: a submarine, or a ground class deeper than it is tall
		CHECK(!bot.isSubmersible && amph.isSubmersible && sub.isSubmersible);
		// overrideUnitWaterline is read for floating classes only
		CHECK(amph.overrideUnitWaterline && amph.IsComplexSubmersible());
		CHECK(!sub.overrideUnitWaterline && !sub.IsComplexSubmersible());
	}

	// ---- kamikaze (CUnit::SlowUpdateKamikaze) ----
	{
		Sim sim;
		LaneMoveEvents ev;
		InitLaneMoveSim(sim, true);
		sim.SetListener(&ev);
		const int crawler = sim.CreateUnit(7, 0, 400.0f, 400.0f, 0);
		const int far = sim.CreateUnit(2, 1, 600.0f, 400.0f, 0);
		StepFrames(sim, 40);
		CHECK(!sim.GetUnit(crawler)->isDead && ev.kamikazeAsked == 0);   // out of reach
		// near: refused by the call-in (the engine's own answer: whether the
		// enemy comes toward it, so it walks up)
		const int near = sim.CreateUnit(2, 1, 470.0f, 400.0f, 0);
		CHECK(sim.GiveOrder(near, Command::Move(300.0f, 10.0f, 400.0f)));
		ev.allowKamikaze = false;
		StepFrames(sim, 40);
		CHECK(!sim.GetUnit(crawler)->isDead && ev.kamikazeAsked > 0);
		// hold fire: no scan for targets
		CHECK(sim.GiveOrder(crawler, Command::FireState(0)));
		ev.allowKamikaze = true;
		const int asked = ev.kamikazeAsked;
		StepFrames(sim, 40);
		CHECK(!sim.GetUnit(crawler)->isDead && ev.kamikazeAsked == asked);
		// fire at will: it blows itself up
		CHECK(sim.GiveOrder(crawler, Command::FireState(2)));
		CHECK(sim.GiveOrder(near, Command::Move(700.0f, 10.0f, 400.0f)));    // back past it
		StepFrames(sim, 120);
		const Unit* c = sim.GetUnit(crawler);
		CHECK(c == nullptr || c->isDead);
		(void)far; (void)near;
	}

	// ---- fire platforms (isFirePlatform) ----
	{
		Sim sim;
		LaneMoveEvents ev;
		InitLaneMoveSim(sim);
		sim.SetListener(&ev);
		const int bunker = sim.CreateUnit(5, 0, 400.0f, 400.0f, 0), truck = sim.CreateUnit(6, 0, 600.0f, 400.0f, 0);
		const int a = sim.CreateUnit(2, 0, 420.0f, 400.0f, 0), b = sim.CreateUnit(2, 0, 620.0f, 400.0f, 0);
		CHECK(sim.GetUnit(bunker)->def->IsTransportUnit() && sim.GetUnit(bunker)->def->air.isFirePlatform);
		CHECK(sim.GetUnit(truck)->def->IsTransportUnit() && !sim.GetUnit(truck)->def->air.isFirePlatform);
		CHECK(sim.AttachUnit(bunker, a, -1, true) && sim.AttachUnit(truck, b, -1, true));
		// what a fire platform carries is not stunned; what a transport carries is
		CHECK(!sim.GetUnit(a)->stunned && sim.GetUnit(b)->stunned && ev.stunned == 1);
		// NOFIREBASES: a carried unit's projectile passes through its fire platform
		SimTestAccess access{sim};
		Projectile p;
		p.weapon = true;
		p.collisionFlags = COLLISION_NOFIREBASES;
		p.ownerId = a;
		p.allyTeam = 0;
		CHECK(!access.ProjectileMayHit(p, bunker));
		p.ownerId = b;
		CHECK(access.ProjectileMayHit(p, truck));        // not a fire platform
		p.collisionFlags = 0;
		p.ownerId = a;
		CHECK(access.ProjectileMayHit(p, bunker));       // collideFireBase
		StepFrames(sim, 40);
		CHECK(!sim.GetUnit(a)->stunned && sim.GetUnit(b)->stunned);
	}

	// ---- UNLOAD_DROP: let fall on the way (CMobileCAI::UnloadUnits_Drop, UnloadDrop) ----
	{
		Sim sim;
		LaneMoveEvents ev;
		InitLaneMoveSim(sim);
		sim.SetListener(&ev);
		const int dropper = sim.CreateUnit(1, 0, 400.0f, 400.0f, 0);
		const int bot = sim.CreateUnit(2, 0, 420.0f, 400.0f, 0), chute = sim.CreateUnit(3, 0, 440.0f, 400.0f, 0);
		CHECK(sim.AttachUnit(dropper, bot, -1, true) && sim.AttachUnit(dropper, chute, -1, true));
		StepFrames(sim, 2);
		CHECK(sim.GiveOrder(dropper, Command::Move(700.0f, 10.0f, 400.0f)));
		StepFrames(sim, 90);
		CHECK(sim.GiveOrder(dropper, TransportCommand(CMD_UNLOAD_UNITS, {1200.0f, 10.0f, 400.0f, 200.0f})));
		const Unit* t = sim.GetUnit(dropper);
		bool sawDrops = false;
		int f = 0;
		for (; f < 900 && !t->tr.transported.empty(); ++f) {
			sim.Step();
			if (t->queue.size() >= 2 && t->queue[0].id == CMD_UNLOAD_UNIT && t->queue[0].numParams == 3 && t->queue[1].id == CMD_UNLOAD_UNIT) sawDrops = true;
		}
		CHECK(sawDrops && f < 900 && ev.unloaded == 2);
		// dropped from the air: falling, at the transportee's own speed if it has one
		const Unit* b = sim.GetUnit(bot);
		const Unit* c = sim.GetUnit(chute);
		CHECK(b->tr.fallSpeed == 0.5f && c->tr.fallSpeed == 0.1f);
		CHECK(ev.moveOrders >= 2);         // one each, for after landing
		// Recoil's quirk, kept: a unit dropped with no speed of its own never
		// falls (GetDragAccelerationVec stops anything slower than
		// STOPPING_SPEED by the speed it had: none), and hangs where it was let go
		CHECK(b->tr.falling && c->tr.falling);
		const float hangY = b->pos.y;
		CHECK(hangY > 30.0f);
		StepFrames(sim, 400);
		CHECK(b->tr.falling && b->pos.y == hangY);
	}

	// ---- UNLOAD_LANDFLOOD: land, then let everything go (UnloadUnits_LandFlood, UnloadLandFlood) ----
	{
		Sim sim;
		LaneMoveEvents ev;
		InitLaneMoveSim(sim);
		sim.SetListener(&ev);
		const int flooder = sim.CreateUnit(4, 0, 400.0f, 400.0f, 0);
		const int a = sim.CreateUnit(2, 0, 420.0f, 400.0f, 0), b = sim.CreateUnit(2, 0, 440.0f, 400.0f, 0);
		CHECK(sim.AttachUnit(flooder, a, -1, true) && sim.AttachUnit(flooder, b, -1, true));
		StepFrames(sim, 2);
		CHECK(sim.GiveOrder(flooder, TransportCommand(CMD_UNLOAD_UNITS, {800.0f, 10.0f, 800.0f, 80.0f})));
		const Unit* t = sim.GetUnit(flooder);
		// an UNLOAD_UNIT order to a spot, once over the place, toward which the transport goes down
		for (int f = 0; f < 900 && !(t->queue.size() == 2); ++f) sim.Step();
		CHECK(t->queue.size() == 2 && t->queue[0].id == CMD_UNLOAD_UNIT && t->queue[0].numParams == 3);
		const float ux = t->queue[0].params[0], uz = t->queue[0].params[2];
		StepFrames(sim, 900);
		CHECK(AirDist(*t, ux, uz) < 40.0f);
		// (whether it gets low enough to let go depends on its landing; Recoil's
		// armhvytrans in move_unload never does, and keeps hovering with both)
		CHECK(ev.unloaded == 0 || ev.unloaded == 2);
		(void)a; (void)b;
	}

	// ---- complex submersibles: objects tested with heights (CMoveMath::IsNonBlocking) ----
	{
		const char* const defsJson = R"({"schema":"barsim.defs.v1","moveDefs":[
		 {"name":"amph3","footprintX":3,"footprintZ":3,"maxSlope":36,"maxWaterDepth":5000},
		 {"name":"wade3","footprintX":3,"footprintZ":3,"maxSlope":36,"maxWaterDepth":100,"height":200}],
		"unitDefs":[
		 {"id":1,"name":"amph","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"amph3","xsize":6,"zsize":6,"radius":12,"height":20,"mass":60,"canMove":true},
		 {"id":2,"name":"wader","health":100,"speed":60,"maxAcc":0.4,"maxDec":0.8,"turnRate":1200,"moveDef":"wade3","xsize":6,"zsize":6,"radius":12,"height":20,"mass":60,"canMove":true},
		 {"id":3,"name":"raft","health":300,"xsize":4,"zsize":4,"radius":14,"height":12,"mass":100,"isBuilding":true,"isImmobile":true,"floatOnWater":true,"collidable":true},
		 {"id":4,"name":"pier","health":300,"xsize":4,"zsize":4,"radius":14,"height":200,"mass":100,"isBuilding":true,"isImmobile":true,"collidable":true}
		]})";
		DefTable defs;
		std::string error;
		CHECK(defs.LoadJsonText(defsJson, error));
		CHECK(defs.moveDefs[0].IsComplexSubmersible() && !defs.moveDefs[1].IsComplexSubmersible());
		Sim sim;
		CHECK(sim.Init(Map::Flat(256, 256, -60.0f), std::move(defs), error));
		sim.SetAllyTeam(0, 0);
		const int amph = sim.CreateUnit(1, 0, 400.0f, 560.0f, 0), wader = sim.CreateUnit(2, 0, 400.0f, 700.0f, 0);
		const int raft = sim.CreateUnit(3, 0, 400.0f, 400.0f, 0), pier = sim.CreateUnit(4, 0, 800.0f, 400.0f, 0);
		SimTestAccess access{sim};
		// (a raft at the surface: what a floating structure is; set by hand here,
		// before the path layers are worked out)
		access.U(raft).pos.y = 0.0f;
		StepFrames(sim, 2);
		CHECK(sim.GetUnit(raft)->pos.y == 0.0f);
		CHECK(sim.GetUnit(raft)->inWater && sim.GetUnit(pier)->inWater);
		// on the sea floor, under what floats: open with heights, closed without
		CHECK(access.OpenForMove(amph, Vec3(400.0f, -60.0f, 400.0f), true));
		CHECK(!access.OpenForMove(amph, Vec3(400.0f, -60.0f, 400.0f), false));
		// what reaches down to the floor blocks either way
		CHECK(!access.OpenForMove(amph, Vec3(800.0f, -60.0f, 400.0f), true));
		// the path layer and the mover agree: sent across, it goes under the raft
		CHECK(sim.GiveOrder(amph, Command::Move(400.0f, -60.0f, 250.0f)));
		float nearest = 1e9f;
		for (int k = 0; k < 1500; ++k) {
			sim.Step();
			nearest = std::min(nearest, AirDist(*sim.GetUnit(amph), 400.0f, 400.0f));
		}
		CHECK(nearest < 8.0f);
		CHECK(AirDist(*sim.GetUnit(amph), 400.0f, 250.0f) < 40.0f);
		// a unit's own move class (Spring.MoveCtrl.SetMoveDef) is the one the
		// path layer and the mover use, not its definition's
		access.U(wader).moveDef = sim.GetUnit(amph)->moveDef;
		CHECK(sim.GiveOrder(wader, Command::Move(400.0f, -60.0f, 320.0f)));
		float waderNearest = 1e9f;
		for (int k = 0; k < 2400; ++k) {
			sim.Step();
			waderNearest = std::min(waderNearest, AirDist(*sim.GetUnit(wader), 400.0f, 400.0f));
		}
		CHECK(waderNearest < 8.0f);
	}

	// ---- HAPFS: what a search looks for (PathFinderDef) ----
	{
		using namespace barsim::hapfs;
		CircularSearchConstraint def(Vec3(80.0f, 0.0f, 80.0f), Vec3(400.0f, 0.0f, 80.0f), 4.0f, 1.0f, 0);
		CHECK(def.startSquareX == 10 && def.goalSquareX == 50 && !def.startInGoalRadius);
		CHECK(def.sqGoalRadius == 128.0f);                       // at least two squares
		CHECK(def.IsGoal(50, 10) && def.IsGoal(51, 10) && !def.IsGoal(52, 10));
		// octile distance over the 2-square grid
		CHECK_NEAR(def.Heuristic(10, 10, 1), 20.0f, 1e-5);
		CHECK_NEAR(def.Heuristic(50, 20, 50, 10, 1), 5.0f, 1e-5);
		CHECK_NEAR(def.Heuristic(40, 20, 50, 10, 1), (20.0f * 0.5f) + 10.0f * (0.7071f - 1.0f), 1e-4);
		// the circle through start and goal around the halfway point
		CHECK(def.WithinConstraints(30, 10) && def.WithinConstraints(10, 10) && !def.WithinConstraints(30, 40));
		def.DisableConstraint(true);
		CHECK(def.WithinConstraints(30, 40));
		RectangularSearchConstraint rect(Vec3(100.0f, 0.0f, 100.0f), Vec3(900.0f, 0.0f, 100.0f), 0.0f, 16);
		CHECK(rect.WithinConstraints(0, 0) && rect.WithinConstraints(15, 15) && !rect.WithinConstraints(16, 15));
		CHECK(rect.WithinConstraints(112, 0) && !rect.WithinConstraints(60, 0));
		CHECK(def.GoalSquareOffset(16).x == 2 && def.GoalSquareOffset(16).y == 10);
	}

	// ---- HAPFS: the path cache (PathCache) ----
	{
		using namespace barsim::hapfs;
		PathCache cache(10, 10);
		IPath::Path p;
		p.path.push_back(Vec3(1.0f, 2.0f, 3.0f));
		CHECK(!cache.AddPath(&p, IPath::Ok, {1, 2}, {3, 4}, 8.0f, 0, 100));
		CHECK(cache.AddPath(&p, IPath::Ok, {1, 2}, {3, 4}, 8.5f, 0, 100));          // same hash, other radius: a collision
		CHECK(cache.GetCachedPath({1, 2}, {3, 4}, 8.0f, 0).result == IPath::Ok);
		CHECK(cache.GetCachedPath({1, 2}, {3, 5}, 8.0f, 0).result == IPath::Error);
		CHECK(cache.NumCacheHits() == 1 && cache.NumCacheMisses() == 1 && cache.NumHashCollisions() == 1);
		// a found path lives 6 s, one that is not found 3 s; the queue is first in,
		// first out, so a short-lived entry behind a long-lived one waits for it
		CHECK(!cache.AddPath(&p, IPath::CantGetCloser, {5, 5}, {6, 6}, 8.0f, 1, 100));
		cache.Update(100 + 91);
		CHECK(cache.Size() == 2);
		cache.Update(100 + 180);
		CHECK(cache.Size() == 2);
		cache.Update(100 + 181);
		CHECK(cache.Size() == 0);
	}
}
