// The planet rules on a real bundle: barsim_planet_tests DUMP.bin GOLDEN.bin [RESULT.json]
// (tools/mapbundle/test_planet.py makes the files; GOLDEN holds the Python twin's answers).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <tuple>
#include <vector>

#include "barsim/planet.h"

using namespace barsim;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static std::vector<uint8_t> Read(const char* path) {
	std::ifstream f(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

int main(int argc, char** argv) {
	if (argc < 3) return 2;
	const auto dump = Read(argv[1]);
	Planet planet;
	std::string error;
	if (!planet.LoadRaw(dump.data(), dump.size(), error)) { std::printf("load: %s\n", error.c_str()); return 1; }
	const int n = planet.n;

	// damaged dumps are refused
	{
		Planet bad;
		std::string why;
		CHECK(!bad.LoadRaw(dump.data(), dump.size() - 1, why));
		auto more = dump; more.push_back(0);
		CHECK(!bad.LoadRaw(more.data(), more.size(), why));
		auto seam = dump;
		seam[8 + 8 + 16 + 4 + 256 + 4 + 2] ^= 0x40;   // a height on face 0's edge
		CHECK(!bad.LoadRaw(seam.data(), seam.size(), why));
	}

	// the Python twin's answers, bit for bit
	const auto golden = Read(argv[2]);
	const size_t rows = golden.size() / 56;
	CHECK(rows >= 1000);
	size_t different = 0;
	for (size_t k = 0; k < rows; ++k) {
		double v[7];
		std::memcpy(v, golden.data() + 56 * k, 56);
		const DVec3 d{v[0], v[1], v[2]};
		const PlanetPlace p = planet.Locate(d);
		const double h = planet.HeightAt(d);
		const double face = p.face;
		different += std::memcmp(&face, v + 3, 8) != 0 || std::memcmp(&p.i, v + 4, 8) != 0 || std::memcmp(&p.j, v + 5, 8) != 0 || std::memcmp(&h, v + 6, 8) != 0;
	}
	CHECK(different == 0);

	// across every edge: one step out and back, and the two cells share exactly two corners
	{
		int crossings = 0;
		const int opposite[4] = {1, 0, 3, 2};
		for (int face = 0; face < 6; ++face)
			for (int k = 0; k < n; ++k)
				for (int dir = 0; dir < 4; ++dir) {
					const PlanetCell c{face, dir == 0 ? 0 : (dir == 1 ? n - 1 : k), dir == 2 ? 0 : (dir == 3 ? n - 1 : k)};
					const PlanetCell q = planet.Neighbor(c, dir);
					CHECK(q.face != face);
					bool back = false;
					for (int e = 0; e < 4; ++e) { const PlanetCell r = planet.Neighbor(q, e); back |= r.face == c.face && r.i == c.i && r.j == c.j; }
					CHECK(back);
					const auto corners = [&](const PlanetCell& x) {
						std::set<std::tuple<int, int, int>> s;
						std::array<PlanetCell, 3> all;
						for (int m = 0; m < 4; ++m) { planet.Copies(x.face, x.i + (m & 1), x.j + (m >> 1), all); s.insert({all[0].face, all[0].i, all[0].j}); }
						return s;
					};
					const auto a = corners(c), b = corners(q);
					int shared = 0;
					for (const auto& x : a) shared += int(b.count(x));
					CHECK(shared == 2);
					++crossings;
				}
		CHECK(crossings == 24 * n);
		(void)opposite;
	}
	CHECK(planet.SeamsAgree());

	// the demanding feature: a deposit beside a bridge that crosses a face boundary
	CHECK(planet.bridges.size() == 1);
	const PlanetBridge bridge = planet.bridges.front();
	CHECK(planet.Locate(bridge.points.front()).face != planet.Locate(bridge.points.back()).face);
	const DVec3 east{1.0, 0.09, 0.84}, west{0.84, -0.09, 1.0};
	const double metalEast = planet.MetalAround(east, 90.0), metalWest = planet.MetalAround(west, 90.0), metalSeam = planet.MetalAround({1.0, 0.33, 1.0}, 90.0);
	CHECK(metalEast > 0.0 && metalWest > 0.0 && metalSeam > 0.0);
	const PlanetMoveRules rules;
	const PlanetRoute over = planet.FindRoute(east, west, rules);
	CHECK(over.found && over.bridges.size() == 1 && over.bridges.front() == bridge.id);
	Planet without = planet;
	without.bridges.clear();
	const PlanetRoute around = without.FindRoute(east, west, rules);
	CHECK(around.found && around.cost > over.cost * 2);
	const PlanetRoute again = planet.FindRoute(east, west, rules);
	CHECK(again.hash == over.hash && again.cost == over.cost);
	// a long way round the world, over several faces
	const PlanetRoute far = planet.FindRoute(east, {-1.0, 0.1, 0.3}, rules);
	// building: level ground yes, the river no, the rock's class no
	CHECK(planet.CanBuild(east, 32.0, 0.1, 5.0).ok);
	CHECK(!planet.CanBuild({1.0, 0.0, 1.0}, 32.0, 0.1, 5.0).ok);
	CHECK(planet.CanBuild({1.0, 0.45, 0.5}, 32.0, 9.0, 99.0).blockedClass);

	// craters over a seam (under the bridge) and over a corner where three faces meet
	const uint64_t before = planet.StateHash();
	const DVec3 under{1.0, 0.02, 1.0}, corner{1.0, 1.0, 1.0};
	const double sq2 = 1.0 / std::sqrt(2.0);
	const auto probe = [&](double off) { return planet.HeightAt({sq2 + off, 0.02 * sq2, sq2 - off}); };
	const double seamBefore = probe(0.0), leftBefore = probe(-0.005), rightBefore = probe(0.005);
	const int changed = planet.Crater(under, 60.0, 25.0);
	CHECK(changed > 100 && planet.SeamsAgree());
	CHECK(seamBefore - probe(0.0) > 20.0 && leftBefore - probe(-0.005) > 10.0 && rightBefore - probe(0.005) > 10.0);
	CHECK(std::fabs((leftBefore - probe(-0.005)) - (rightBefore - probe(0.005))) < 0.5);   // both sides alike
	CHECK(std::fabs(probe(1e-12) - probe(-1e-12)) < 1e-6);                                  // continuous
	const int three = planet.Crater(corner, 60.0, 25.0);
	CHECK(three > 100 && planet.SeamsAgree());
	std::array<PlanetCell, 3> all;
	CHECK(planet.Copies(0, n, n, all) == 3);
	CHECK(planet.StateHash() != before);
	const PlanetRoute afterCrater = planet.FindRoute(east, west, rules);
	CHECK(afterCrater.found && afterCrater.hash == over.hash);                              // the deck is untouched
	CHECK(planet.MetalAround(east, 90.0) == metalEast);
	// a crater on the approach makes the way over the bridge impassable: traversal follows the ground
	Planet cut = planet;
	cut.Crater(bridge.points.front(), 70.0, 90.0);
	const PlanetRoute blocked = cut.FindRoute(east, west, rules);
	CHECK(blocked.hash != over.hash && (!blocked.found || blocked.bridges.empty()));

	// the two-step search: it finds a way exactly when the whole search does, little longer,
	// and forgets just what a crater has changed
	{
		Planet world = planet;
		PlanetPathCache cache;
		const PlanetMoveRules walk;
		uint64_t random = 12345;
		const auto any = [&] { random = random * 6364136223846793005ull + 1442695040888963407ull; return double(random >> 40) / double(1 << 23) - 1.0; };
		int both = 0, none = 0;
		int64_t longWay = 0, shortWay = 0;
		for (int k = 0; k < 60; ++k) {
			const DVec3 a{any(), any(), any() + 0.001}, b{any(), any(), any() + 0.001};
			if (k % 15 == 14) {
				world.Crater(a, 120.0, 60.0);
				world.Forget(cache, a, 120.0);
			}
			const PlanetRoute whole = world.FindRoute(a, b, walk), fast = world.FindRouteFast(a, b, walk, cache);
			CHECK(whole.found == fast.found);
			if (!whole.found) { ++none; continue; }
			++both;
			CHECK(fast.cost >= whole.cost);
			longWay += fast.cost / 1000;
			shortWay += whole.cost / 1000;
			PlanetPathCache clean;                          // (what was asked before does not matter)
			if (k % 10 == 0) CHECK(world.FindRouteFast(a, b, walk, clean).hash == fast.hash);
		}
		CHECK(both > 10 && longWay * 100 <= shortWay * 108);
		const PlanetRoute way = planet.FindRouteFast(east, west, rules, cache);
		(void)way;
		// under the deck a low thing passes, a tall one does not
		PlanetMoveRules low = rules, tall = rules;
		low.maxWaterDepth = tall.maxWaterDepth = 1e30;
		low.maxSlope = tall.maxSlope = 1e30;
		low.height = 1.0;
		tall.height = 1e6;
		const DVec3 mid = bridge.points[bridge.points.size() / 2];
		CHECK(planet.Passable(planet.CellAt(mid), low) && !planet.Passable(planet.CellAt(mid), tall));
		CHECK(planet.Passable(planet.CellAt(bridge.points.front()), tall));
		std::printf("two-step routes: %d found, %d none, %.2f %% longer\n", both, none, 100.0 * double(longWay - shortWay) / double(shortWay));
	}

	std::printf("{\"cells\":%d,\"golden\":%zu,\"metal\":[%.17g,%.17g,%.17g],\"route\":{\"cost\":%lld,\"points\":%zu,\"hash\":\"%016llx\"},\"around_cost\":%lld,\"far\":{\"found\":%d,\"cost\":%lld,\"hash\":\"%016llx\"},\"crater_corners\":[%d,%d],\"state\":[\"%016llx\",\"%016llx\"],\"failures\":%d}\n",
		n, rows, metalEast, metalWest, metalSeam, (long long)over.cost, over.points.size(), (unsigned long long)over.hash, (long long)around.cost, far.found, (long long)far.cost, (unsigned long long)far.hash,
		changed, three, (unsigned long long)before, (unsigned long long)planet.StateHash(), failures);
	if (argc > 3) {
		std::ofstream f(argv[3]);
		f << "{\"route\":[";
		for (size_t k = 0; k < over.points.size(); ++k) { char t[128]; std::snprintf(t, sizeof t, "%s[%.17g,%.17g,%.17g]", k ? "," : "", over.points[k].x, over.points[k].y, over.points[k].z); f << t; }
		f << "],\"bridges\":[\"" << over.bridges.front() << "\"],\"hash\":\"" << std::hex << over.hash << std::dec << "\",\"metal_east\":" << metalEast << ",\"craters\":[{\"center\":[1,0.02,1],\"reach\":60,\"depth\":25},{\"center\":[1,1,1],\"reach\":60,\"depth\":25}],\"state_after\":\"" << std::hex << planet.StateHash() << "\"}\n";
	}
	std::puts(failures ? "BARSIM_PLANET_TESTS_FAIL" : "BARSIM_PLANET_TESTS_PASS");
	return failures ? 1 : 0;
}
