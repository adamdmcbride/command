// BAR native simulation core (GPL v2 or later).
//
// Group orders measured: what they cost a step (instructions, not time) and how
// well the units get there, with the group paths of Sim::SetGroupPaths on or off.
//
//   path_lab DATA_DIR SCENE UNITS [group=0|1] [threads=N] [frames=N] [seed=N]
//            [mix=0|1] [same=0|1] [hashes=FILE] [ends=FILE]
//
// DATA_DIR is sim/data.nosync. SCENE: open, maze, choke (one gap), gaps (two gaps,
// one closed by buildings on the way and opened again), or a directory under
// DATA_DIR/maps; with ":spread" units start all over the map (a rally), ":spam" a new
// order to the same place every 20 frames for ten times, ":split" half of the group is sent elsewhere on the way,
// ":far" corner to corner. same=1: one goal for all (what one order on the wire says);
// same=0: a goal each, in a block (a formation). One JSON line on stdout.
#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/defs.h"
#include "barsim/json.h"
#include "barsim/map.h"
#include "barsim/sim.h"

#if defined(__APPLE__)
extern "C" int thread_selfcounts(int type, void* buf, size_t n);
static uint64_t Instructions() { uint64_t c[2] = {0, 0}; thread_selfcounts(1, c, sizeof c); return c[0]; }
#else
static uint64_t Instructions() { return 0; }
#endif

using namespace barsim;

namespace {

// (a build of an older core has no group paths: the base of a comparison)
template<typename S> bool SetGroup(S& sim, bool on) {
	if constexpr (requires { sim.SetGroupPaths(on); }) { sim.SetGroupPaths(on); return true; } else { return !on; }
}
template<typename S> std::string GroupStats(const S& sim) {
	if constexpr (requires { sim.GroupPathReport(); }) return sim.GroupPathReport(); else return "{}";
}

bool ReadFile(const std::string& path, std::string& out) {
	std::ifstream in(path, std::ios::binary);
	if (!in) return false;
	std::stringstream ss; ss << in.rdbuf(); out = ss.str();
	return true;
}

struct Rand {
	uint64_t s;
	uint32_t Next() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); }
	int Below(int n) { return int(Next() % uint32_t(n)); }
};

struct Lab {
	Sim sim;
	std::vector<int> ids;
	std::vector<const MoveDef*> classOf;

	// the open square nearest to (x, z) that `taken` does not hold, by rings
	bool Place(const MoveDef& md, int sx, int sz, std::vector<uint8_t>& taken, int step, int& outX, int& outZ) {
		const Map& map = sim.GetMap();
		for (int r = 0; r < 400; ++r) {
			for (int dz = -r; dz <= r; ++dz) {
				for (int dx = -r; dx <= r; dx += (std::abs(dz) == r ? 1 : std::max(1, 2 * r))) {
					const int x = sx + dx * step, z = sz + dz * step;
					if (x < 8 || z < 8 || x >= map.mapx - 8 || z >= map.mapy - 8) continue;
					if (taken[size_t(z / step) * size_t(map.mapx) + size_t(x / step)]) continue;
					if (!sim.Blocking().SquareOpen(md, x, z)) continue;
					taken[size_t(z / step) * size_t(map.mapx) + size_t(x / step)] = 1;
					outX = x; outZ = z;
					return true;
				}
			}
		}
		return false;
	}
};

int Usage(const char* what) { std::fprintf(stderr, "path_lab: %s\n", what); return 2; }

void Walls(const std::string& scene, int n, std::vector<float>& h) {
	const auto wall = [&](int x0, int z0, int x1, int z1) {
		for (int z = std::max(0, z0); z <= std::min(n, z1); ++z) for (int x = std::max(0, x0); x <= std::min(n, x1); ++x) h[size_t(z) * size_t(n + 1) + size_t(x)] = 600.0f;
	};
	if (scene == "maze") {
		// corridors of 120 squares, doors of 24 alternately left and right, and posts
		int k = 0;
		for (int z = 128; z < n - 32; z += 128, ++k) {
			const int door = (k % 2) ? 40 : n - 64;
			wall(0, z, door - 1, z + 8);
			wall(door + 24, z, n, z + 8);
			for (int x = 48 + (k % 3) * 16; x < n - 48; x += 72) wall(x, z - 72, x + 8, z - 40);
		}
	} else if (scene == "choke") {
		wall(0, n / 2 - 8, n / 2 - 7, n / 2 + 8);
		wall(n / 2 + 7, n / 2 - 8, n, n / 2 + 8);
	} else if (scene == "gaps") {
		wall(0, n / 2 - 8, n / 2 - 60, n / 2 + 8);
		wall(n / 2 - 40, n / 2 - 8, n / 2 + 70, n / 2 + 8);
		wall(n / 2 + 90, n / 2 - 8, n, n / 2 + 8);
	}
}

}  // namespace

int main(int argc, char** argv) {
	if (argc < 4) return Usage("DATA_DIR SCENE UNITS ...");
	const std::string data = argv[1];
	std::string scene = argv[2], variant;
	if (const size_t at = scene.find(':'); at != std::string::npos) { variant = scene.substr(at + 1); scene.resize(at); }
	const int count = std::atoi(argv[3]);
	int group = 0, threads = 1, frames = 2400, mix = 0, same = 0;
	uint64_t seed = 1;
	std::string hashPath, endsPath;
	for (int i = 4; i < argc; ++i) {
		const std::string a = argv[i];
		const auto value = [&](const char* key) { const size_t n = std::strlen(key); return a.compare(0, n, key) == 0 ? a.c_str() + n : nullptr; };
		if (const char* v = value("group=")) group = std::atoi(v);
		else if (const char* v = value("threads=")) threads = std::atoi(v);
		else if (const char* v = value("frames=")) frames = std::atoi(v);
		else if (const char* v = value("seed=")) seed = std::strtoull(v, nullptr, 10);
		else if (const char* v = value("mix=")) mix = std::atoi(v);
		else if (const char* v = value("same=")) same = std::atoi(v);
		else if (const char* v = value("hashes=")) hashPath = v;
		else if (const char* v = value("ends=")) endsPath = v;
		else return Usage(a.c_str());
	}

	std::string text, error;
	DefTable defs;
	if (!ReadFile(data + "/defs.json", text) || !defs.LoadJsonText(text, error)) return Usage(("defs " + error).c_str());
	Map map;
	float sx = 0.14f, sz = 0.14f, gx = 0.86f, gz = 0.86f;
	if (scene == "open" || scene == "maze" || scene == "choke" || scene == "gaps") {
		const int n = 512;
		std::vector<float> h(size_t(n + 1) * size_t(n + 1), 20.0f);
		Walls(scene, n, h);
		if (!Map::FromCorners(n, n, std::move(h), map, error)) return Usage(error.c_str());
		if (scene != "open") { sx = 0.5f; gx = 0.5f; if (scene == "maze") { sx = 0.3f; gx = 0.7f; } sz = 0.12f; gz = 0.88f; }
		if (scene == "maze") { sz = 0.04f; gz = 0.96f; }
	} else {
		const std::string dir = data + "/maps/" + scene;
		Json spec;
		if (!ReadFile(dir + "/map.json", text) || !Json::Parse(text, spec, error)) return Usage("map.json");
		const int mx = spec.Int("mapx", 0), my = spec.Int("mapy", 0);
		std::string bytes;
		if (!ReadFile(dir + "/heights.f32", bytes) || bytes.size() != size_t(mx + 1) * size_t(my + 1) * 4) return Usage("heights");
		std::vector<float> h(bytes.size() / 4);
		std::memcpy(h.data(), bytes.data(), bytes.size());
		if (!Map::FromCorners(mx, my, std::move(h), map, error)) return Usage(error.c_str());
		if (ReadFile(dir + "/types.u8", bytes) && bytes.size() == map.typeMap.size()) std::memcpy(map.typeMap.data(), bytes.data(), bytes.size());
		const std::vector<Json>& types = spec["terrainTypes"].array;
		for (size_t i = 0; i < types.size() && i < map.terrainTypes.size(); ++i) {
			map.terrainTypes[i].tankSpeed = types[i].Float("tank", 1.0f);
			map.terrainTypes[i].kbotSpeed = types[i].Float("kbot", 1.0f);
			map.terrainTypes[i].hoverSpeed = types[i].Float("hover", 1.0f);
			map.terrainTypes[i].shipSpeed = types[i].Float("ship", 1.0f);
		}
	}

	Lab lab;
	Sim& sim = lab.sim;
	sim.SetThreads(threads);
	if (!sim.Init(std::move(map), std::move(defs), error)) return Usage(error.c_str());
	if (!SetGroup(sim, group != 0)) return Usage("this build has no group paths");
	const Map& m = sim.GetMap();

	static const char* kinds[] = {"armpw", "armstump", "armham", "armflash", "corak", "corraid", "armbull", "armrock"};
	std::vector<const UnitDef*> use;
	for (const char* name : kinds) {
		for (const UnitDef& ud : sim.Defs().unitDefs) if (ud.name == name) use.push_back(&ud);
	}
	if (use.empty()) return Usage("no unit definitions");
	if (!mix) use.resize(1);
	const UnitDef* block = nullptr;
	for (const UnitDef& ud : sim.Defs().unitDefs) if (ud.name == "armsolar") block = &ud;

	const int width = std::max(1, int(std::ceil(std::sqrt(double(count)))));
	const int step = 6;
	std::vector<uint8_t> taken(size_t(m.mapx) * size_t(m.mapy), 0);
	Rand rand{seed * 7919 + 13};
	for (int i = 0; i < count; ++i) {
		const UnitDef* ud = use[size_t(i) % use.size()];
		const MoveDef& md = sim.Defs().moveDefs[size_t(ud->moveDef)];
		int cx = int(sx * float(m.mapx)) + (i % width - width / 2) * step, cz = int(sz * float(m.mapy)) + (i / width - width / 2) * step;
		if (variant == "spread") { cx = 16 + rand.Below(m.mapx - 32); cz = 16 + rand.Below(m.mapy - 32); }
		cx = std::clamp(cx, 8, m.mapx - 9); cz = std::clamp(cz, 8, m.mapy - 9);
		int x = 0, z = 0;
		if (!lab.Place(md, cx / step * step, cz / step * step, taken, step, x, z)) continue;
		const int id = sim.CreateUnit(ud->id, 0, float(x * SQUARE_SIZE + 4), float(z * SQUARE_SIZE + 4), 0, &error);
		if (id >= 0) { lab.ids.push_back(id); lab.classOf.push_back(&md); }
	}
	for (int f = 0; f < 45; ++f) sim.Step();

	const size_t n = lab.ids.size();
	std::vector<Vec3> goal(n), last(n);
	std::vector<double> length(n, 0.0);
	std::vector<int> arrived(n, -1);
	std::vector<float> offAt(n, 1e9f);
	const auto send = [&](float px, float pz, size_t from, size_t to) {
		std::fill(taken.begin(), taken.end(), uint8_t(0));
		for (size_t i = from; i < to; ++i) {
			int x = int(px * float(m.mapx)), z = int(pz * float(m.mapy));
			if (!same) { x += (int(i) % width - width / 2) * step; z += (int(i) / width - width / 2) * step; x = std::clamp(x, 8, m.mapx - 9); z = std::clamp(z, 8, m.mapy - 9); }
			else std::fill(taken.begin(), taken.end(), uint8_t(0));
			int ox = x, oz = z;
			lab.Place(*lab.classOf[i], x / step * step, z / step * step, taken, step, ox, oz);
			goal[i] = Vec3(float(ox * SQUARE_SIZE + 4), 0.0f, float(oz * SQUARE_SIZE + 4));
			sim.GiveOrder(lab.ids[i], Command::Move(goal[i].x, 0.0f, goal[i].z));
			arrived[i] = -1;
		}
	};
	for (size_t i = 0; i < n; ++i) { const Unit* u = sim.GetUnit(lab.ids[i]); last[i] = u ? u->pos : Vec3(); }

	std::FILE* hashes = hashPath.empty() ? nullptr : std::fopen(hashPath.c_str(), "w");
	uint64_t total = 0, worst = 0, orderPhase = 0, digest = 1469598103934665603ull;
	int worstFrame = -1, done = 0;
	std::vector<uint64_t> cost;
	double crowdSum = 0; int crowdMax = 0, crowdFrames = 0; uint64_t stallFrames = 0, movingFrames = 0;
	std::vector<int> blocks;
	const Vec3 gate(float(m.mapx * SQUARE_SIZE) * 0.5f, 0.0f, float(m.mapy * SQUARE_SIZE) * 0.5f);
	for (int f = 0; f < frames; ++f) {
		const uint64_t c0 = Instructions();
		if (f == 0) send(gx, gz, 0, n);
		if (variant == "spam" && f > 0 && f % 20 == 0 && f <= 200) send(gx, gz, 0, n);
		if (variant == "split" && f == 240) send(sx, gz, 0, n / 2);
		if (scene == "gaps" && block != nullptr) {
			if (f == 200) for (int x = -59; x < -40; x += 5) { const int id = sim.CreateUnit(block->id, 0, float((m.mapx / 2 + x + 2) * SQUARE_SIZE), gate.z, 0, &error); if (id >= 0) blocks.push_back(id); }
			if (f == 1200) for (int id : blocks) sim.DestroyUnit(id);
		}
		sim.Step();
		const uint64_t c = Instructions() - c0;
		cost.push_back(c);
		total += c;
		if (c > worst) { worst = c; worstFrame = f; }
		if (f < 300) orderPhase += c;
		const uint64_t h = sim.StateHash();
		digest = (digest ^ h) * 1099511628211ull;
		if (hashes) std::fprintf(hashes, "%d %016" PRIx64 "\n", f, h);
		int crowd = 0;
		for (size_t i = 0; i < n; ++i) {
			const Unit* u = sim.GetUnit(lab.ids[i]);
			if (u == nullptr) continue;
			const float moved = u->pos.Distance2D(last[i]);
			length[i] += moved;
			last[i] = u->pos;
			if (u->pos.SqDistance2D(gate) < Square(240.0f)) ++crowd;
			if (arrived[i] < 0) {
				if (u->queue.empty()) { arrived[i] = f; ++done; offAt[i] = u->pos.Distance2D(goal[i]); }
				else { ++movingFrames; if (moved < 0.2f * u->mover.maxSpeed) ++stallFrames; }
			}
		}
		if (crowd > 0) { crowdSum += crowd; ++crowdFrames; crowdMax = std::max(crowdMax, crowd); }
	}
	if (hashes) std::fclose(hashes);

	std::vector<int> times; std::vector<double> lengths; int stuck = 0; double off = 0, meanLength = 0, meanTime = 0;
	for (size_t i = 0; i < n; ++i) {
		const Unit* u = sim.GetUnit(lab.ids[i]);
		off += u ? double(u->pos.Distance2D(goal[i])) : 1e9;
		// (where its order ended: the crowd may push it on afterwards)
		if (offAt[i] > std::max(300.0, 14.0 * width * (same ? 1.0 : 0.5))) ++stuck;
		const int t = arrived[i] >= 0 ? arrived[i] : frames;
		times.push_back(t); meanTime += t; meanLength += length[i];
	}
	if (std::FILE* ends = endsPath.empty() ? nullptr : std::fopen(endsPath.c_str(), "w")) {
		for (size_t i = 0; i < n; ++i) {
			const Unit* u = sim.GetUnit(lab.ids[i]);
			if (u) std::fprintf(ends, "%d %s at %.0f %.0f goal %.0f %.0f arrived %d length %.0f\n", lab.ids[i], u->def->name.c_str(), u->pos.x, u->pos.z, goal[i].x, goal[i].z, arrived[i], length[i]);
		}
		std::fclose(ends);
	}
	std::sort(times.begin(), times.end());
	std::vector<uint64_t> sorted = cost; std::sort(sorted.begin(), sorted.end());
	const auto pick = [&](double q) { return times.empty() ? 0 : times[std::min(times.size() - 1, size_t(q * double(times.size())))]; };
	std::printf("{\"scene\":\"%s\",\"units\":%zu,\"group\":%d,\"threads\":%d,\"mix\":%d,\"same\":%d,"
		"\"mean_mi\":%.3f,\"order300_mi\":%.1f,\"worst_mi\":%.2f,\"worst_frame\":%d,\"p99_mi\":%.2f,"
		"\"time_mean\":%.1f,\"time_p50\":%d,\"time_p95\":%d,\"time_max\":%d,\"unfinished\":%d,\"stuck\":%d,\"off_mean\":%.1f,"
		"\"length_mean\":%.1f,\"crowd_mean\":%.1f,\"crowd_max\":%d,\"stall_share\":%.4f,\"digest\":\"%016" PRIx64 "\",\"final\":\"%016" PRIx64 "\",\"gp\":%s}\n",
		argv[2], n, group, threads, mix, same, double(total) / frames / 1e6, double(orderPhase) / 1e6, double(worst) / 1e6, worstFrame, double(sorted[size_t(double(sorted.size()) * 0.99)]) / 1e6,
		n ? meanTime / double(n) : 0, pick(0.5), pick(0.95), times.empty() ? 0 : times.back(), int(std::count(times.begin(), times.end(), frames)), stuck, n ? off / double(n) : 0,
		n ? meanLength / double(n) : 0, crowdFrames ? crowdSum / crowdFrames : 0, crowdMax, movingFrames ? double(stallFrames) / double(movingFrames) : 0, digest, sim.StateHash(), GroupStats(sim).c_str());
	return 0;
}
