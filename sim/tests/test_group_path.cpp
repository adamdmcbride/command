// BAR native simulation: tests of the shared paths for groups (group_path.h, an option,
// off by default). Made-up units; no BAR data needed.
//   barsim_group_path_tests [fuzz seeds]
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "barsim/sim.h"

using namespace barsim;
using qtpfs::GroupPaths;

namespace {

int gChecks = 0, gFailures = 0;
#define CHECK(cond) do { ++gChecks; if (!(cond)) { if (++gFailures < 40) std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

const char* kDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "bot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true},
    {"name": "tank3", "footprintX": 3, "footprintZ": 3, "maxSlope": 18, "maxWaterDepth": 22, "crushStrength": 30}
  ],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "turnInPlace": true, "turnInPlaceSpeedLimit": 1.0, "turnInPlaceAngleLimit": 90, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "bot2", "canMove": true, "mass": 300},
    {"id": 2, "name": "tank", "health": 900, "speed": 75, "rSpeed": 40, "turnRate": 400, "maxAcc": 0.04, "maxDec": 0.1,
     "turnInPlace": false, "turnInPlaceSpeedLimit": 1.2, "xsize": 6, "zsize": 6, "moveDef": "tank3", "canMove": true, "mass": 900},
    {"id": 3, "name": "wall", "health": 2000, "xsize": 8, "zsize": 8}
  ]
})";

// A wall across the middle with two gaps, steps that slow, and pits nobody leaves.
bool Start(Sim& sim, int group, int threads = 1, uint32_t jitter = 0, bool island = false) {
	DefTable defs;
	std::string error;
	std::vector<float> corners(257 * 257);
	for (int z = 0; z <= 256; ++z) {
		for (int x = 0; x <= 256; ++x) {
			float h = 5.0f + 1.5f * float((x / 24 + z / 31) % 3 == 0);
			if (z >= 124 && z <= 132 && !(x >= 40 && x <= 64) && !(x >= 200 && x <= 216)) h = 300.0f;
			if (island && x >= 200 && z >= 200 && (x <= 206 || z <= 206)) h = 400.0f;
			corners[size_t(x) + size_t(z) * 257] = h;
		}
	}
	Map map;
	if (!defs.LoadJsonText(kDefs, error) || !Map::FromCorners(256, 256, std::move(corners), map, error)) return false;
	sim.SetThreads(threads);
	sim.SetThreadJitter(jitter);
	if (!sim.Init(std::move(map), std::move(defs), error)) return false;
	return group < 0 || sim.SetGroupPaths(group != 0);
}

std::vector<int> Army(Sim& sim, int count, float x, float z, bool mixed) {
	std::vector<int> ids;
	for (int i = 0; i < count; ++i) ids.push_back(sim.CreateUnit(mixed && i % 3 == 0 ? 2 : 1, 0, x + float(i % 10) * 34.0f, z + float(i / 10) * 34.0f, 0));
	return ids;
}

void Send(Sim& sim, const std::vector<int>& ids, float x, float z, float apart) {
	for (size_t i = 0; i < ids.size(); ++i) {
		if (sim.GetUnit(ids[i]) != nullptr) sim.GiveOrder(ids[i], Command::Move(x + float(i % 10) * apart, 0.0f, z + float(i / 10) * apart));
	}
}

// ---- off is off -------------------------------------------------------------------

void TestOff() {
	std::vector<uint64_t> hashes[2];
	for (int k = 0; k < 2; ++k) {
		Sim sim;
		CHECK(Start(sim, k == 0 ? -1 : 0));
		CHECK(!sim.GroupPaths() && sim.Paths().GetGroupPaths() == nullptr && sim.Paths().GroupPathDigest() == 0 && sim.GroupPathReport() == "{}");
		if (k == 1) { CHECK(sim.SetGroupPaths(true) && sim.GroupPaths() && sim.SetGroupPaths(false) && !sim.GroupPaths()); }
		const std::vector<int> ids = Army(sim, 40, 1300.0f, 300.0f, true);
		for (int f = 0; f < 200; ++f) {
			if (f == 20) Send(sim, ids, 1500.0f, 1700.0f, 34.0f);
			sim.Step();
			hashes[k].push_back(sim.StateHash());
		}
		// only before a match's first step
		CHECK(!sim.SetGroupPaths(true) && !sim.GroupPaths() && sim.SetGroupPaths(false));
	}
	CHECK(hashes[0] == hashes[1]);
}

// ---- what a route is --------------------------------------------------------------

// Every path's leaves follow one another, none twice, and the points lie on them.
void CheckRoutes(const Sim& sim, const std::vector<int>& ids, int& routes) {
	for (const int id : ids) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr || u->moveDef == nullptr || u->mover.pathID == 0) continue;
		const qtpfs::IPath* path = sim.Paths().FindPath(u->mover.pathID);
		if (path == nullptr || path->GetNodeList().empty() || !path->IsFullPath()) continue;
		++routes;
		std::set<uint32_t> seen;
		const auto& nodes = path->GetNodeList();
		for (size_t i = 0; i < nodes.size(); ++i) {
			CHECK(seen.insert(nodes[i].nodeId).second);
			CHECK(nodes[i].xmax > nodes[i].xmin && nodes[i].zmax > nodes[i].zmin);
			if (i == 0) continue;
			CHECK(nodes[i].xmin <= nodes[i - 1].xmax && nodes[i].xmax >= nodes[i - 1].xmin && nodes[i].zmin <= nodes[i - 1].zmax && nodes[i].zmax >= nodes[i - 1].zmin);
		}
		const Vec3 end = path->GetTargetPoint();
		// (its own goal: the unit may be waiting for its next path already)
		CHECK(end.SqDistance2D(path->GetGoalPosition()) < Square(64.0f));
	}
}

void TestRoutes() {
	for (const float apart : {0.0f, 34.0f}) {
		Sim sim;
		CHECK(Start(sim, 1));
		const std::vector<int> ids = Army(sim, 60, 1300.0f, 300.0f, true);
		for (int f = 0; f < 10; ++f) sim.Step();
		Send(sim, ids, 1400.0f, 1600.0f, apart);
		for (int f = 0; f < 12; ++f) sim.Step();
		const GroupPaths::Counts counts = sim.Paths().GetGroupPaths()->GetCounts();
		CHECK(counts.fields == 2);                     // a class each
		CHECK(counts.routes >= 40);
		CHECK(counts.peakExpansions <= uint64_t(GroupPaths::EXPANSIONS_PER_FRAME));
		int routes = 0;
		CheckRoutes(sim, ids, routes);
		CHECK(routes >= 40);
		for (int f = 0; f < 2200; ++f) sim.Step();
		int there = 0;
		for (const int id : ids) if (sim.GetUnit(id)->pos.z > 1200.0f) ++there;
		CHECK(there == 60);
		// nobody asked for a long time: the fields go when somebody does
		CHECK(sim.Paths().NumSearches() == 0);
	}
}

// A straight line that the leaves call free is free square by square (no change of the
// ground is waiting), and the other way round for a class whose ways in and out of a
// square cost the same.
void TestStraight() {
	Sim sim;
	CHECK(Start(sim, 1));
	for (int f = 0; f < 3; ++f) sim.Step();
	for (int i = 0; i < 8; ++i) sim.CreateUnit(3, 0, 300.0f + float(i) * 170.0f, 500.0f + float(i * 211 % 800), 0);
	for (int f = 0; f < 60; ++f) sim.Step();
	CHECK(!sim.PathLayers().HasPendingUpdates());
	std::mt19937 rng(11);
	int free = 0, differ = 0;
	for (int i = 0; i < 4000; ++i) {
		const auto at = [&] { return 24.0f + float(rng() % 2000000) * 0.001f; };
		const Vec3 a(at(), 0.0f, at()), b(at(), 0.0f, at());
		const int layer = int(i % 2);
		const bool leaves = GroupPaths::Straight(sim.PathLayers().GetLayer(layer), a, b);
		const bool squares = qtpfs::DoRawSearch(sim.Paths().GetSearchContext(), sim.PathLayers().GetLayer(layer), a, b, 0.0f, true, true, false, nullptr, nullptr, nullptr);
		free += leaves;
		differ += (leaves != squares);
	}
	CHECK(free > 200);
	CHECK(differ < 40);                                // corners crossed on one side or the other
}

// ---- one answer whoever computes it --------------------------------------------------

struct Run { std::vector<uint64_t> hashes; GroupPaths::Counts counts; size_t mostFields = 0; };

// Everything at once, from a seed: crowds, formations, orders over and over, walls that
// come and go (some on top of routes), units made and destroyed.
Run Fuzz(uint32_t seed, int group, int threads, uint32_t jitter, int frames) {
	Run run;
	Sim sim;
	std::mt19937 rng(seed);
	CHECK(Start(sim, group, threads, jitter, seed % 3 == 0));
	const int count = 12 + int(rng() % 120);
	std::vector<int> ids = Army(sim, count, 200.0f + float(rng() % 800), 200.0f + float(rng() % 300), rng() % 2 != 0);
	std::vector<int> walls;
	for (int f = 0; f < frames; ++f) {
		if (rng() % 24 == 0) {
			const float apart = (rng() % 3 == 0) ? 0.0f : float(rng() % 60);
			const float x = float(rng() % 2400) - 150.0f, z = float(rng() % 2400) - 150.0f;
			std::vector<int> some;
			for (const int id : ids) if (rng() % 4 != 0) some.push_back(id);
			Send(sim, some, x, z, apart);
		}
		if (rng() % 30 == 0) {
			walls.push_back(sim.CreateUnit(3, 0, 64.0f + float(rng() % 1900), 64.0f + float(rng() % 1900), 0));
			if (walls.size() > 12) { if (walls.front() >= 0) sim.KillUnit(walls.front(), false, true); walls.erase(walls.begin()); }
		}
		if (rng() % 90 == 0 && !ids.empty()) {
			const size_t k = rng() % ids.size();
			if (ids[k] >= 0 && sim.GetUnit(ids[k]) != nullptr) sim.KillUnit(ids[k], false, true);
			ids[k] = sim.CreateUnit(1 + int(rng() % 2), 0, 100.0f + float(rng() % 1800), 100.0f + float(rng() % 1800), 0);
		}
		sim.Step();
		run.hashes.push_back(sim.StateHash());
		if (group == 1) run.mostFields = std::max(run.mostFields, sim.Paths().GetGroupPaths()->NumFields());
		if (group == 1 && f % 40 == 0) { int routes = 0; CheckRoutes(sim, ids, routes); }
	}
	if (group == 1) run.counts = sim.Paths().GetGroupPaths()->GetCounts();
	return run;
}

void TestSameEverywhere(int seeds) {
	uint64_t fields = 0, routes = 0, dropped = 0;
	for (int seed = 1; seed <= seeds; ++seed) {
		const int frames = 500;
		const Run one = Fuzz(uint32_t(seed), 1, 1, 0, frames);
		fields += one.counts.fields; routes += one.counts.routes; dropped += one.counts.dropped;
		CHECK(one.mostFields <= GroupPaths::FIELDS);
		CHECK(one.counts.peakExpansions <= uint64_t(GroupPaths::EXPANSIONS_PER_FRAME));
		for (const int threads : {2, 4, 8}) {
			if (threads != 2 + (seed % 3) * (seed % 3 == 2 ? 3 : 2) && seed > 3) continue;
			CHECK(Fuzz(uint32_t(seed), 1, threads, seed % 2 ? 0u : 99u + uint32_t(seed), frames).hashes == one.hashes);
		}
		// a saved game, a replay: the same orders from the start, to where it was
		const Run part = Fuzz(uint32_t(seed), 1, 1, 0, 300);
		CHECK(std::equal(part.hashes.begin(), part.hashes.end(), one.hashes.begin()));
		// off: the same on any number of threads, and the walk through it survives too
		const Run off = Fuzz(uint32_t(seed), 0, 1, 0, 300);
		CHECK(Fuzz(uint32_t(seed), -1, 3, 0, 300).hashes == off.hashes);
	}
	CHECK(fields > 0 && routes > 0 && dropped > 0);
	std::printf("group path fuzz: %d seeds, %llu fields, %llu routes, %llu fields dropped\n", seeds, (unsigned long long)fields, (unsigned long long)routes, (unsigned long long)dropped);
}

// ---- changed ground, unreachable goals, many goals -----------------------------------

void TestChanges() {
	Sim sim;
	CHECK(Start(sim, 1));
	const std::vector<int> ids = Army(sim, 30, 1300.0f, 300.0f, false);
	for (int f = 0; f < 10; ++f) sim.Step();
	Send(sim, ids, 1500.0f, 1600.0f, 20.0f);
	for (int f = 0; f < 5; ++f) sim.Step();
	const GroupPaths* paths = sim.Paths().GetGroupPaths();
	CHECK(paths->NumFields() == 1);
	const uint64_t before = sim.Paths().GroupPathDigest();
	// a goal beside it: the field is there already
	Send(sim, ids, 1516.0f, 1600.0f, 20.0f);
	for (int f = 0; f < 3; ++f) sim.Step();
	CHECK(paths->GetCounts().fields == 1 && paths->GetCounts().reused > 0);
	CHECK(sim.Paths().GroupPathDigest() != before);
	// the near gap closes: the field ends, they go through the other one
	for (int x = 1630; x < 1730; x += 60) CHECK(sim.CreateUnit(3, 0, float(x), 1030.0f, 0) >= 0);
	for (int f = 0; f < 60; ++f) sim.Step();
	CHECK(paths->GetCounts().dropped >= 1 && paths->NumFields() == 0);
	for (int f = 0; f < 3500; ++f) sim.Step();
	int there = 0;
	for (const int id : ids) if (sim.GetUnit(id)->pos.z > 1200.0f) ++there;
	CHECK(there == 30);
}

void TestUnreachable() {
	Sim sim;
	CHECK(Start(sim, 1, 1, 0, true));
	const std::vector<int> ids = Army(sim, 100, 300.0f, 300.0f, false);
	for (int f = 0; f < 10; ++f) sim.Step();
	Send(sim, ids, 1900.0f, 1900.0f, 0.0f);
	for (int f = 0; f < 600; ++f) sim.Step();
	CHECK(sim.Paths().GetGroupPaths()->GetCounts().own > 0);
	for (int id : ids) CHECK(sim.GetUnit(id) != nullptr);
	// no request waits for ever
	CHECK(sim.Paths().NumSearches() < 100);
}

void TestManyGoals() {
	Sim sim;
	CHECK(Start(sim, 1));
	const std::vector<int> ids = Army(sim, 60, 300.0f, 300.0f, true);
	for (int f = 0; f < 10; ++f) sim.Step();
	for (int n = 0; n < 40; ++n) {
		Send(sim, ids, 100.0f + float(n * 467 % 1800), 1150.0f + float(n * 211 % 800), 0.0f);
		for (int f = 0; f < 4; ++f) sim.Step();
		CHECK(sim.Paths().GetGroupPaths()->NumFields() <= GroupPaths::FIELDS);
	}
	// unused for longer than they are kept: gone
	for (const int id : ids) sim.GiveOrder(id, Command::Stop());
	for (int f = 0; f < GroupPaths::KEEP_FRAMES + 5; ++f) sim.Step();
	CHECK(sim.Paths().GetGroupPaths()->NumFields() == 0);
}

// Ground that changes on every frame: nobody waits longer than LONGEST_WAIT.
void TestRestless() {
	Sim sim;
	CHECK(Start(sim, 1));
	const std::vector<int> ids = Army(sim, 60, 1300.0f, 300.0f, true);
	for (int f = 0; f < 10; ++f) sim.Step();
	int wall = -1, waited = 0, most = 0;
	for (int f = 0; f < 150; ++f) {
		if (f == 3) Send(sim, ids, 1400.0f, 1600.0f, 34.0f);
		if (wall >= 0) sim.DestroyUnit(wall);
		wall = sim.CreateUnit(3, 0, 1640.0f + float(f % 2) * 40.0f, 1100.0f + float(f % 3) * 90.0f, 0);
		sim.Step();
		if (f > 4) { waited = sim.Paths().NumSearches() > 0 ? waited + 1 : 0; most = std::max(most, waited); }
	}
	int routes = 0;
	CheckRoutes(sim, ids, routes);
	for (const int id : ids) CHECK(sim.GetUnit(id)->mover.pathID == 0 || !sim.Paths().PathIsTemp(sim.GetUnit(id)->mover.pathID));
	CHECK(most <= 120);
}

}  // namespace

int main(int argc, char** argv) {
	TestOff();
	TestRoutes();
	TestStraight();
	TestChanges();
	TestUnreachable();
	TestManyGoals();
	TestRestless();
	TestSameEverywhere(argc > 1 ? std::atoi(argv[1]) : 6);
	std::printf("BARSIM_GROUP_PATH_TESTS %s checks=%d failures=%d\n", gFailures == 0 ? "PASS" : "FAIL", gChecks, gFailures);
	return gFailures == 0 ? 0 : 1;
}
