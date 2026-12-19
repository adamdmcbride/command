// BAR native simulation: tests of what makes it cheap (worker_pool.h, small_stack.h,
// lazy piece transforms, the script threads' table, the quad field's counts) and of
// the view a client draws from (view.h, view_stream.h). No BAR data needed.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "barsim/cob.h"
#include "barsim/fnv.h"
#include "barsim/model_pieces.h"
#include "barsim/sim.h"
#include "barsim/small_stack.h"
#include "barsim/view.h"
#include "barsim/view_stream.h"
#include "barsim/worker_pool.h"
#include "lockstep/session.h"

using namespace barsim;

namespace barsim {
struct SimTestAccess {
	static constexpr int ANY = Sim::QUAD_ANY;
	Sim& sim;
	bool MayHave(int list, int qi) const { return (list == Sim::QUAD_ANY) ? !sim.quadUnits_[size_t(qi)].empty() : sim.QuadMayHave(qi, list); }
	std::vector<int> Quads(const Vec3& pos, float radius) const { std::vector<int> out; sim.GetQuads(pos, radius, out); return out; }
	std::vector<int> QuadsWith(int list, const Vec3& pos, float radius) const { std::vector<int> out; sim.ForQuadsWith(list, pos, radius, [&](int qi) { out.push_back(qi); }); return out; }
	// the snapshot of the quad field says what the field does
	bool SnapshotSame() const {
		sim.SnapshotQuads(true);
		for (size_t qi = 0; qi < sim.quadUnits_.size(); ++qi) {
			const std::vector<int>& cell = sim.quadUnits_[qi];
			const uint32_t first = sim.quadStarts_[qi];
			if (sim.quadStarts_[qi + 1] - first != cell.size()) return false;
			for (size_t k = 0; k < cell.size(); ++k) if (sim.quadEntries_[first + k].id != cell[k]) return false;
		}
		return true;
	}
};
}  // namespace barsim

namespace {

int gChecks = 0, gFailures = 0;
#define CHECK(cond) do { ++gChecks; if (!(cond)) { if (++gFailures < 40) std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

// ---- the pool ---------------------------------------------------------------

void TestPool() {
	for (const int threads : {1, 2, 3, 4, 8}) {
		WorkerPool pool;
		pool.SetThreads(threads);
		CHECK(pool.Threads() == threads);
		for (const uint32_t jitter : {0u, 12345u}) {
			pool.SetJitter(jitter);
			for (int round = 0; round < (jitter ? 20 : 400); ++round) {
				const size_t count = size_t(round % 300);
				std::vector<int> times(count, 0);
				std::vector<std::atomic<int>> busy(static_cast<size_t>(threads));
				std::atomic<bool> overlap{false};
				pool.Run(count, 7, 4, [&](int worker, size_t begin, size_t end) {
					if (worker < 0 || worker >= threads || busy[size_t(worker)].fetch_add(1) != 0) overlap = true;
					for (size_t i = begin; i < end; ++i) times[i]++;
					busy[size_t(worker)].fetch_sub(1);
				});
				CHECK(std::all_of(times.begin(), times.end(), [](int t) { return t == 1; }));
				CHECK(!overlap);
			}
		}
		// a Run inside a Run: the caller does all of it
		pool.SetJitter(0);
		std::atomic<int> inner{0};
		pool.Run(64, 1, 0, [&](int worker, size_t, size_t) {
			if (worker == 0) pool.Run(10, 1, 0, [&](int w, size_t b, size_t e) { if (w == 0) inner += int(e - b); });
		});
		CHECK(inner % 10 == 0);
		// more and fewer threads between two Runs
		pool.SetThreads(1 + threads % 3);
		int sum = 0;
		std::vector<int> part(size_t(pool.Threads()), 0);
		pool.Run(1000, 16, 0, [&](int worker, size_t b, size_t e) { for (size_t i = b; i < e; ++i) part[size_t(worker)] += int(i); });
		for (const int p : part) sum += p;
		CHECK(sum == 499500);
	}
}

// ---- script threads' stacks and table ------------------------------------------

void TestSmallStack() {
	std::mt19937 rng(7);
	for (int round = 0; round < 300; ++round) {
		SmallStack<int, 4> a;
		std::vector<int> b;
		for (int i = 0; i < 60; ++i) {
			switch (rng() % 6) {
				case 0: case 1: case 2: { const int v = int(rng()); a.push_back(v); b.push_back(v); } break;
				case 3: if (!b.empty()) { a.pop_back(); b.pop_back(); } break;
				case 4: { const size_t n = b.empty() ? 0 : rng() % (b.size() + 1); a.shrink(n); b.resize(n); } break;
				default: {
					SmallStack<int, 4> c;
					c.push_back(1);
					c = std::move(a);
					CHECK(a.empty());
					a = std::move(c);
					if (rng() % 9 == 0) { a.clear(); b.clear(); }
				}
			}
			CHECK(a.size() == b.size() && std::equal(b.begin(), b.end(), a.begin()));
			if (!b.empty()) CHECK(a.back() == b.back());
		}
	}
	SmallStack<int, 4> s;
	s.push_back(1); s.push_back(2); s.push_back(3); s.push_back(4);
	s.push_back(s[0]);                          // (an element of its own, as it grows)
	CHECK(s[4] == 1);
}

void TestThreadTable() {
	std::mt19937 rng(11);
	CobThreadTable table;
	std::map<int, CobThread*> truth;
	for (int round = 0; round < 20000; ++round) {
		const int id = int(rng() % 400) * ((rng() & 1) ? 1 : 65);
		if (rng() % 3 != 0) {
			CobThread& t = table.Get(id);
			t.SetID(id);
			const auto it = truth.find(id);
			CHECK(it == truth.end() || it->second == &t);      // keeps its address
			truth[id] = &t;
		} else {
			table.Erase(id);
			truth.erase(id);
		}
		CHECK(table.Size() == truth.size());
		const int probe = int(rng() % 26000);
		const auto it = truth.find(probe);
		CHECK(table.Find(probe) == (it == truth.end() ? nullptr : it->second));
	}
	const std::vector<const CobThread*> order = table.InOrder();
	CHECK(order.size() == truth.size());
	size_t i = 0;
	for (const auto& kv : truth) CHECK(order[i++] == kv.second);
	table.Clear();
	CHECK(table.Size() == 0 && table.Find(3) == nullptr);
}

// ---- piece transforms ---------------------------------------------------------

void TestSinCos() {
	std::mt19937 rng(3);
	for (int i = 0; i < 400000; ++i) {
		uint32_t bits = uint32_t(rng());
		if (i & 1) { const float f = (float(int32_t(bits)) / 2147483648.0f) * 20.0f; bits = FloatBits(f); }
		float x, s, c;
		std::memcpy(&x, &bits, 4);
		if (Fabs(x) > 30000.0f) continue;        // (no angle is; RemPio2 is not for those)
		SinCos(x, s, c);
		const float s0 = Sin(x), c0 = Cos(x);
		CHECK((FloatBits(s) == FloatBits(s0) || (s != s && s0 != s0)) && (FloatBits(c) == FloatBits(c0) || (c != c && c0 != c0)));
	}
}

// What LocalModel did before it left the transforms to whoever asks: every dirty
// piece computed at the end of a tick, Recoil's two ways to compute a root.
struct EagerModel {
	const ModelDef* def;
	std::vector<LocalModelPiece> p;
	std::vector<char> dirty;        // (LocalModelPiece's own flag before it became LocalModel's bits)
	explicit EagerModel(const ModelDef* d) : def(d), p(d->pieces.size()), dirty(d->pieces.size(), 1) {
		for (size_t i = 0; i < p.size(); ++i) { p[i].pos = d->pieces[i].offset; p[i].scale = d->pieces[i].scale; Compute(int(i), false); }
	}
	static Transform Compose(const Vec3& t, const Vec3& r, float s) {
		Transform tra;
		tra.t = t;
		Transform rs;
		const Vec3 a = -(-r);
		const float sp = Sin(a.x * 0.5f), cp = Cos(a.x * 0.5f), sy = Sin(a.y * 0.5f), cy = Cos(a.y * 0.5f), sr = Sin(a.z * 0.5f), cr = Cos(a.z * 0.5f);
		rs.r.x = cr * cy * sp + cp * sr * sy;
		rs.r.y = cp * cr * sy - cy * sp * sr;
		rs.r.z = cp * cy * sr - cr * sp * sy;
		rs.r.r = cp * cr * cy + sp * sr * sy;
		rs.s = s;
		return tra * rs;
	}
	void Compute(int i, bool tick) {
		dirty[size_t(i)] = false;
		const Transform own = Compose(p[size_t(i)].pos, p[size_t(i)].rot, p[size_t(i)].scale);
		const int parent = def->pieces[size_t(i)].parent;
		if (parent >= 0) p[size_t(i)].modelSpaceTra = p[size_t(parent)].modelSpaceTra * own;
		else p[size_t(i)].modelSpaceTra = tick ? Transform() * own : own;
	}
	void Dirty(int i) {
		dirty[size_t(i)] = true;
		for (const int c : def->pieces[size_t(i)].children) if (!dirty[size_t(c)]) Dirty(c);
	}
	void Rot(int i, const Vec3& r) { if (!dirty[size_t(i)] && !p[size_t(i)].rot.Same(r)) Dirty(i); p[size_t(i)].rot = r; }
	void Pos(int i, const Vec3& r) { if (!dirty[size_t(i)] && !p[size_t(i)].pos.Same(r)) Dirty(i); p[size_t(i)].pos = r; }
	void Tick() { for (size_t i = 0; i < p.size(); ++i) if (dirty[i]) Compute(int(i), true); }
	void Up(int i) {
		const int parent = def->pieces[size_t(i)].parent;
		if (parent >= 0 && dirty[size_t(parent)]) Up(parent);
		Compute(i, false);
	}
	const Transform& Get(int i) { if (dirty[size_t(i)]) Up(i); return p[size_t(i)].modelSpaceTra; }
};

void TestLazyTransforms() {
	std::mt19937 rng(5);
	const auto value = [&rng]() -> float {
		static const float special[] = {0.0f, 1.0f, -1.0f, 3.14159265f, 0.5f};
		return (rng() % 3 == 0) ? special[rng() % 5] : float(int32_t(rng())) / 400000000.0f;
	};
	for (int round = 0; round < 400; ++round) {
		ModelDef def;
		// (a fifth of the models have up to 200 pieces; every other one is in
		// pre-order, where a subtree is marked dirty as a range)
		const int n = 1 + int(rng() % ((round % 5 == 4) ? 200u : 12u));
		const bool preOrder = round % 2 == 1;
		std::vector<int> path;          // (pre-order: the last piece and its ancestors)
		for (int i = 0; i < n; ++i) {
			ModelPieceDef d;
			if (i == 0) {
				d.parent = -1;
			} else if (preOrder) {
				path.resize(1 + rng() % path.size());
				d.parent = path.back();
			} else {
				d.parent = int(rng() % unsigned(i));
			}
			path.push_back(i);
			d.offset = Vec3(value(), value(), value());
			def.pieces.push_back(d);
		}
		std::string error;
		CHECK(def.Finish(error));
		if (preOrder) CHECK(def.subtreeEnd.size() == size_t(n));
		LocalModel lazy;
		lazy.SetModel(&def);
		EagerModel eager(&def);
		for (int step = 0; step < 150; ++step) {
			const int piece = int(rng() % unsigned(n));
			switch (rng() % 6) {
				case 0: case 1: {
					Vec3 r = lazy.pieces[size_t(piece)].rot;
					(rng() % 2 ? r.x : r.y) = (rng() % 4 == 0) ? r.z : Fabs(value());      // (angles are never -0: ClampRad)
					lazy.SetRotation(piece, r); eager.Rot(piece, r);
				} break;
				case 2: { const Vec3 v(value(), value(), value()); lazy.SetPosition(piece, v); eager.Pos(piece, v); } break;
				case 3: lazy.UpdateDirtyTransforms(); eager.Tick(); break;
				default: {
					// (what marking a subtree as a range rests on: below a dirty piece all are dirty)
					for (int k = 1; k < n; ++k) CHECK(!lazy.Dirty(def.pieces[size_t(k)].parent) || lazy.Dirty(k));
					const Transform& a = lazy.GetModelSpaceTransform(piece);
					const Transform& b = eager.Get(piece);
					const float x[] = {a.r.x, a.r.y, a.r.z, a.r.r, a.t.x, a.t.y, a.t.z, a.s}, y[] = {b.r.x, b.r.y, b.r.z, b.r.r, b.t.x, b.t.y, b.t.z, b.s};
					bool same = true;
					for (int k = 0; k < 8; ++k) same = same && FloatBits(x[k]) == FloatBits(y[k]);
					CHECK(same);
					float m[16];
					b.ToMatrix(m);
					CHECK(std::memcmp(m, lazy.GetModelSpaceMatrix(piece), sizeof m) == 0);
				}
			}
		}
	}
}

// ---- the state hash ---------------------------------------------------------

void TestFnv() {
	std::mt19937 rng(23);
	for (int round = 0; round < 60000; ++round) {
		uint8_t b[64];
		const size_t n = rng() % 65;
		const unsigned kind = rng() % 4;
		for (uint8_t& x : b) x = (kind == 0 || rng() % 4 < kind) ? 0 : uint8_t(rng());
		const uint64_t start = (uint64_t(rng()) << 32) | rng();
		uint64_t h = start;
		for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
		CHECK(FnvBytes(start, b, n) == h);
		if (n == 4) { uint32_t v; std::memcpy(&v, b, 4); CHECK(FnvWord(start, v) == h); }
	}
}

struct CountingSim : lockstep::Simulation {
	int32_t frame = -1;
	int hashed = 0;
	int32_t wrongFrom = 1 << 30;
	void ApplyOrder(int, const uint8_t*, size_t) override {}
	void Step() override { ++frame; }
	uint64_t StateHash() const override { ++const_cast<CountingSim*>(this)->hashed; return uint64_t(frame) * 7 + (frame >= wrongFrom ? 1 : 0); }
};

// every n-th frame's hash: as many are made, and a difference is found on the
// first of them
void TestHashEvery() {
	for (const int every : {1, 5, 15}) {
		for (const int32_t wrongFrom : {1 << 30, 22}) {
			lockstep::Sequencer::Config config;
			config.players = 2;
			config.hashEvery = every;
			lockstep::Sequencer sequencer(config);
			CountingSim sims[2];
			sims[1].wrongFrom = wrongFrom;
			lockstep::Peer a(sims[0], 0, 0), b(sims[1], 1, 0);
			lockstep::Peer* peers[2] = {&a, &b};
			int connections[2];
			for (int i = 0; i < 2; ++i) { peers[i]->SetHashEvery(every); connections[i] = sequencer.Connect(); }
			for (int round = 0; round < 120; ++round) {
				for (int i = 0; i < 2; ++i) {
					CHECK(sequencer.Receive(connections[i], peers[i]->TakeOutgoing()));
					CHECK(peers[i]->Receive(sequencer.TakeOutgoing(connections[i])));
					peers[i]->Advance();
				}
			}
			CHECK(a.NextFrame() > 60);
			CHECK(sims[0].hashed == (a.NextFrame() + every - 1) / every);
			CHECK(sequencer.HasDesync() == (wrongFrom == 22));
			if (wrongFrom == 22) CHECK(sequencer.FirstDesync().frame == (22 + every - 1) / every * every);
		}
	}
}

// ---- threads in a match ---------------------------------------------------------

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
const char* kFeatureDefs = R"({"schema": "barsim.feature_defs.v1", "featureDefs": [
    {"id": 10, "name": "tree", "mass": 20, "health": 0.1, "crushResistance": 20, "xsize": 2, "zsize": 2, "blocking": true, "metal": 0, "energy": 250, "radius": 20, "height": 150, "upright": true},
    {"id": 11, "name": "rock", "mass": 500, "health": 400, "xsize": 4, "zsize": 4, "blocking": true, "metal": 12, "energy": 0, "radius": 24, "height": 20}]})";

// Two crowds sent through each other, trees to crush, rocks and walls in the way,
// walls that come and go (the pathfinder's layers follow).
void Crowd(int threads, uint32_t jitter, int frames, std::vector<uint64_t>& hashes, void (*each)(Sim&, int) = nullptr) {
	Sim sim;
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kDefs, error) && defs.LoadFeatureDefsJsonText(kFeatureDefs, error));
	sim.SetThreads(threads);
	sim.SetThreadJitter(jitter);
	std::vector<float> corners(257 * 257);
	for (int z = 0; z <= 256; ++z) for (int x = 0; x <= 256; ++x) corners[size_t(x) + size_t(z) * 257] = 5.0f + 12.0f * float((x / 24 + z / 31) % 3 == 0);
	Map map;
	CHECK(Map::FromCorners(256, 256, std::move(corners), map, error));
	CHECK(sim.Init(std::move(map), std::move(defs), error));
	std::vector<int> units;
	for (int i = 0; i < 140; ++i) {
		const bool left = i < 70;
		const int k = i % 70;
		units.push_back(sim.CreateUnit(1 + (i % 3 == 0), left ? 0 : 1, (left ? 260.0f : 1500.0f) + float(k % 7) * 34.0f, 500.0f + float(k / 7) * 34.0f, left ? 16384 : -16384));
	}
	for (int i = 0; i < 60; ++i) sim.CreateFeature(i % 4 == 0 ? 1 : 0, 640.0f + float((i * 37) % 700), 420.0f + float((i * 53) % 500), 0, &error, -1, -1);
	std::vector<int> walls;
	for (int f = 0; f < frames; ++f) {
		if (f % 40 == 5) {
			for (size_t i = 0; i < units.size(); ++i) {
				if (sim.GetUnit(units[i]) == nullptr) continue;
				const bool left = (i < 70) != ((f / 40) % 4 >= 2);
				sim.GiveOrder(units[i], Command::Move((left ? 1560.0f : 320.0f) + float(i % 7) * 30.0f, 520.0f + float(i % 11) * 33.0f, (i % 5 == 0) ? OPT_SHIFT : 0));
			}
		}
		if (f % 25 == 12) {
			walls.push_back(sim.CreateUnit(3, 0, 800.0f + float((f * 7) % 300), 450.0f + float((f * 11) % 480), 0));
			if (walls.size() > 4) { sim.KillUnit(walls.front(), false, true); walls.erase(walls.begin()); }
		}
		sim.Step();
		if (each != nullptr) each(sim, f);
		hashes.push_back(sim.StateHash());
	}
}

void TestThreadRule() {
	const int want[] = {1, 1, 1, 1, 2, 3, 4, 4, 4};
	for (int cores = 0; cores <= 8; ++cores) CHECK(StepThreadsFor(cores) == want[cores]);
	CHECK(StepThreadsFor(64) == 4);
	CHECK(FastCores() >= 1 && FastCores() <= std::max(1, int(std::thread::hardware_concurrency())));
}

void TestThreadCounts() {
	std::vector<uint64_t> one;
	Crowd(1, 0, 400, one);
	CHECK(one.size() == 400 && one[100] != one[101]);
	for (const int threads : {2, 3, 4, 8, 64}) {
		std::vector<uint64_t> more;
		Crowd(threads, 0, 400, more);
		CHECK(more == one);
	}
	std::vector<uint64_t> shaken;
	Crowd(4, 99, 60, shaken);
	CHECK(std::equal(shaken.begin(), shaken.end(), one.begin()));
	shaken.clear();
	Crowd(3, 4711, 60, shaken);
	CHECK(std::equal(shaken.begin(), shaken.end(), one.begin()));
}

// ---- the quad field's bits -------------------------------------------------------

std::mt19937 gQuadRng(5);
void FollowQuads(Sim& sim, int f) {
	if (f % 3 != 0) return;
	const SimTestAccess x{sim};
	CHECK(x.SnapshotSame());
	for (int k = 0; k < 12; ++k) {
		const Vec3 pos(float(gQuadRng() % 2400) - 150.0f, 0.0f, float(gQuadRng() % 2400) - 150.0f);
		const float radius = float(gQuadRng() % 900);
		const std::vector<int> all = x.Quads(pos, radius);
		CHECK(std::is_sorted(all.begin(), all.end()));
		for (const int list : {0, 1, 5, SimTestAccess::ANY}) {
			std::vector<int> want;
			for (const int qi : all) if (x.MayHave(list, qi)) want.push_back(qi);
			CHECK(x.QuadsWith(list, pos, radius) == want);
		}
	}
}

void TestQuadBits() {
	std::vector<uint64_t> hashes;
	Crowd(1, 0, 200, hashes, FollowQuads);
	// a map wider than 64 cells, so that a row is more than one word
	Sim sim;
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kDefs, error));
	Map map;
	CHECK(Map::FromCorners(1152, 64, std::vector<float>(1153 * 65, 10.0f), map, error));
	CHECK(sim.Init(std::move(map), std::move(defs), error));
	for (int i = 0; i < 40; ++i) sim.CreateUnit(1, i % 3, 60.0f + float((i * 733) % 9100), 60.0f + float((i * 91) % 400), 0);
	const SimTestAccess x{sim};
	CHECK(x.SnapshotSame());
	for (int k = 0; k < 2000; ++k) {
		const Vec3 pos(float(gQuadRng() % 9400) - 100.0f, 0.0f, float(gQuadRng() % 500));
		const float radius = float(gQuadRng() % 9300);
		std::vector<int> want;
		const int list = int(gQuadRng() % 9);
		for (const int qi : x.Quads(pos, radius)) if (x.MayHave(list, qi)) want.push_back(qi);
		CHECK(x.QuadsWith(list, pos, radius) == want);
	}
}

// ---- the pathfinder's blocks ------------------------------------------------------

// What a layer keeps of every square after a change is what the plain computation,
// square by square, says: for every kind of move class, land, shore and water.
void TestLayerBlocks() {
	const char* text = R"({"schema": "barsim.defs.v1", "moveDefs": [
	  {"name": "bot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10},
	  {"name": "tank5", "footprintX": 5, "footprintZ": 5, "maxSlope": 18, "maxWaterDepth": 20, "slopeMod": 25, "crushStrength": 30, "depthModParams": {"minHeight": 4, "linearCoeff": 0.03, "maxValue": 0.7}},
	  {"name": "deep3", "footprintX": 3, "footprintZ": 3, "maxSlope": 36, "maxWaterDepth": 5000, "slopeMod": 4, "depthModParams": {"constantCoeff": 1.5, "linearCoeff": 0}},
	  {"name": "dry3", "footprintX": 3, "footprintZ": 3, "maxSlope": 24, "maxWaterDepth": 0},
	  {"name": "hover4", "footprintX": 4, "footprintZ": 4, "maxSlope": 22, "maxWaterSlope": 90, "slopeMod": 25, "speedModClass": 2},
	  {"name": "boat4", "footprintX": 4, "footprintZ": 4, "minWaterDepth": 8, "speedModClass": 3},
	  {"name": "sub3", "footprintX": 3, "footprintZ": 3, "minWaterDepth": 15, "speedModClass": 3, "subMarine": true}], "unitDefs": []})";
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(text, error));
	std::mt19937 rng(3);
	const int size = 128;
	std::vector<float> corners(size_t((size + 1) * (size + 1)));
	const auto shape = [&](int round) {
		for (int z = 0; z <= size; ++z) for (int x = 0; x <= size; ++x) {
			float& h = corners[size_t(x + z * (size + 1))];
			h = float((x * (3 + round) + z * 5) % 90) * 0.9f - 30.0f + float(rng() % 100) * ((x / 32 + z / 32 + round) % 3 == 0 ? 0.2f : 0.02f);
			if (rng() % 11 == 0) h = 0.0f;
		}
	};
	shape(0);
	Map map;
	CHECK(Map::FromCorners(size, size, corners, map, error));
	const GameRules rules = RulesForMap(map);
	PathFinder blocking;
	blocking.Init(&map, &rules);
	qtpfs::NodeLayers layers;
	layers.Init(&map, &defs, &rules, &blocking);
	long blockedSeen = 0;
	for (int round = 1; round < 4; ++round) {
		if (round > 1) {
			for (int k = 0; k < 3; ++k) blocking.BlockSquares(int(rng() % 120), int(rng() % 120), 1 + int(rng() % 8), 1 + int(rng() % 8), 1, rng() % 2 == 0);
			for (int k = 0; k < 40; ++k) blocking.SetFeatureCrush(int(rng() % 128), int(rng() % 128), float(10 * (rng() % 5)));
		}
		shape(round);
		Map next;
		CHECK(Map::FromCorners(size, size, corners, next, error));
		map = std::move(next);
		layers.TerrainChange(0, 0, size - 1, size - 1);
		for (int f = 0; f < 4000 && layers.HasPendingUpdates(); ++f) layers.Update(f);
		CHECK(!layers.HasPendingUpdates());
		for (size_t l = 0; l < defs.moveDefs.size(); ++l) {
			const MoveDef& md = defs.moveDefs[l];
			const qtpfs::NodeLayer& layer = layers.GetLayer(int(l));
			bool same = true;
			for (int z = 0; z < size; ++z) for (int x = 0; x < size; ++x) {
				const int cx = std::clamp(x, md.xsizeh, size - 1 - md.xsizeh), cz = std::clamp(z, md.zsizeh, size - 1 - md.zsizeh);
				bool structure = false;
				for (int oz = cz - md.zsizeh; oz <= cz + md.zsizeh; oz += 2) for (int ox = cx - md.xsizeh; ox <= cx + md.xsizeh; ox += 2)
					structure = structure || blocking.BlockCount(md, ox, oz) > 0 || blocking.FeatureBlocks(md, ox, oz);
				blockedSeen += structure;
				const float abs = structure ? 0.0f : Clamp(SquareSpeedMod(md, map, rules, x, z), 0.0f, 2.0f);
				same = same && layer.GetNodeSpeedBinCache(x, z)[size_t((z % 16) * 16 + x % 16)].GetBinValue() == layer.GetSpeedModBin(abs, Clamp(abs / 2.0f, 0.0f, 1.0f));
			}
			CHECK(same);
		}
	}
	CHECK(blockedSeen > 100);
}

// ---- the view ------------------------------------------------------------------

ViewPublisher* gPublisher = nullptr;
std::map<int32_t, ViewUnit>* gShown = nullptr;
int gEvery = 1;

// Whatever is taken, and however seldom: what has been shown is what is there.
void FollowView(Sim& sim, int f) {
	gPublisher->Publish(sim);
	if (f % gEvery != 0) return;
	const ViewFrame* v = gPublisher->Take();
	CHECK(v != nullptr);
	if (v == nullptr) return;
	CHECK(v->frame == sim.Frame() && v->units.size() == v->look.size());
	for (const int32_t id : v->gone) CHECK(gShown->erase(id) == 1);
	for (size_t i = 0; i < v->units.size(); ++i) {
		CHECK(gShown->count(v->units[i].id) == 1 || v->look[i] == 1);
		(*gShown)[v->units[i].id] = v->units[i];
	}
	CHECK(int(gShown->size()) == v->seen);
	const ViewFocus focus;
	for (const auto& kv : *gShown) {
		ViewUnit now;
		CHECK(ViewOfUnit(sim, kv.first, -1, now));
		CHECK(kv.second.def == now.def && kv.second.health == now.health);
		if (gEvery == 1) CHECK(kv.second.x == now.x && kv.second.z == now.z && kv.second.heading == now.heading);
	}
	CHECK(gPublisher->Take() == nullptr);
}

void TestPublisher() {
	for (const int every : {1, 2, 5}) {
		ViewPublisher publisher;
		std::map<int32_t, ViewUnit> shown;
		gPublisher = &publisher;
		gShown = &shown;
		gEvery = every;
		std::vector<uint64_t> hashes, plain;
		Crowd(1, 0, 160, hashes, FollowView);
		Crowd(1, 0, 160, plain);
		CHECK(hashes == plain);                  // looking changes nothing
		CHECK(shown.size() > 130);
	}
}

ViewServer* gServer = nullptr;
ViewClient* gClient = nullptr;
std::vector<lockstep::Bytes>* gBodies = nullptr;
size_t gLargest = 0;

void FollowStream(Sim& sim, int) {
	lockstep::Bytes body;
	if (!gServer->Frame(sim, body)) return;
	gBodies->push_back(body);
	gLargest = std::max(gLargest, body.size());
	CHECK(gClient->Apply(body.data(), body.size()));
	CHECK(gClient->Units() == size_t(sim.UnitCount()));
	ViewFrame v;
	gClient->Draw(sim.Frame(), v);
	for (const ViewUnit& u : v.units) {
		const int id = gServer->HandleToUnit(uint32_t(u.id));
		const Unit* truth = sim.GetUnit(id);
		CHECK(truth != nullptr);
		if (truth == nullptr) continue;
		CHECK(u.def == truth->def->id && u.team == truth->team);
		if (gServer->Waiting() == 0) CHECK(std::fabs(u.x - truth->pos.x) < 2.5f && std::fabs(u.z - truth->pos.z) < 2.5f);
	}
}

void TestStream() {
	ViewServer server;
	ViewClient client;
	std::vector<lockstep::Bytes> bodies;
	gServer = &server;
	gClient = &client;
	gBodies = &bodies;
	ViewStreamConfig config;
	server.Reset(-1, config);
	std::vector<uint64_t> hashes;
	Crowd(1, 0, 240, hashes, FollowStream);
	CHECK(bodies.size() == 80);
	size_t later = 0;
	for (size_t i = 1; i < bodies.size(); ++i) later = std::max(later, bodies[i].size());
	CHECK(later <= config.bytesPerMessage + 400);      // (what cannot wait: a wall that came)

	// bytes that ran out: the worst first, and nothing lost once there is room
	config.bytesPerMessage = 300;
	server.Reset(-1, config);
	client.Reset();
	std::vector<lockstep::Bytes> tight;
	gBodies = &tight;
	Crowd(1, 0, 120, hashes, FollowStream);
	for (size_t i = 1; i < tight.size(); ++i) CHECK(tight[i].size() <= 300 + 400);

	// handles are never used twice, and a stranger's means nothing
	CHECK(server.HandleToUnit(0) == -1 && server.HandleToUnit(0x7ffffff0u) == -1);

	// damaged and made-up bodies: refused or taken, never a crash, and what is
	// taken stays in bounds
	std::mt19937 rng(17);
	int refused = 0, taken = 0;
	for (int round = 0; round < 4000; ++round) {
		ViewClient c;
		const size_t upto = 1 + rng() % 6;
		bool ok = true;
		for (size_t i = 0; i < upto && ok; ++i) {
			lockstep::Bytes b = bodies[i];
			if (i + 1 == upto) {
				const int changes = 1 + int(rng() % 4);
				for (int k = 0; k < changes; ++k) {
					switch (rng() % 4) {
						case 0: if (!b.empty()) b[rng() % b.size()] ^= uint8_t(1u << (rng() % 8)); break;
						case 1: if (!b.empty()) b[rng() % b.size()] = uint8_t(rng()); break;
						case 2: if (!b.empty()) b.resize(rng() % b.size()); break;
						default: b.insert(b.begin() + long(rng() % (b.size() + 1)), uint8_t(rng())); break;
					}
				}
			}
			ok = c.Apply(b.data(), b.size());
		}
		(ok ? taken : refused)++;
		ViewFrame v;
		c.Draw(c.Frame() + int(rng() % 100), v);
		CHECK(v.units.size() <= 32768);
		for (const ViewUnit& u : v.units) CHECK(u.sight >= VIEW_LOS && u.sight <= VIEW_RADAR_TYPED && u.x == u.x);
		if (!ok) CHECK(!c.Apply(bodies[0].data(), bodies[0].size()));    // a stream that failed stays failed
	}
	CHECK(refused > 1500);
	for (int round = 0; round < 60000; ++round) {
		lockstep::Bytes b(rng() % 60);
		for (uint8_t& x : b) x = uint8_t(rng());
		if (!b.empty()) b[0] = 1;
		ViewClient c;
		if (c.Apply(b.data(), b.size())) taken++;
	}
	CHECK(taken > 0);
}

}  // namespace

// Closed right after a job, as at a match's end: a helper that has just seen the job
// must not miss that it is to quit (it would be waited for without end).
static void TestPoolCloses() {
	for (int i = 0; i < 20000; ++i) {
		WorkerPool pool;
		pool.SetThreads(4);
		std::atomic<int> done{0};
		pool.Run(8, 1, 1, [&](int, size_t begin, size_t end) { done += int(end - begin); });
		pool.SetThreads(1);
		if (done.load() != 8) CHECK(done.load() == 8);
	}
	CHECK(true);
}

// A helper long at its block: the caller, done long before, sleeps and is woken, again and
// again, and nothing is taken to be done that is not.
static void TestPoolWaitsAsleep() {
	WorkerPool pool;
	pool.SetThreads(4);
	for (int round = 0; round < 300; ++round) {
		std::vector<int> times(4, 0);
		std::atomic<int> helpers{0};
		pool.Run(4, 1, 1, [&](int worker, size_t begin, size_t end) {
			if (worker == 0) {
				// (until a helper has begun one, a while at most)
				for (int i = 0; i < 2000 && helpers.load() == 0; ++i) std::this_thread::yield();
			} else {
				helpers.fetch_add(1);
				std::this_thread::sleep_for(std::chrono::microseconds((round % 4) * 400));
			}
			for (size_t i = begin; i < end; ++i) times[i]++;
		});
		CHECK(times == std::vector<int>(4, 1));
	}
}

int main() {
	TestPool();
	TestPoolCloses();
	TestPoolWaitsAsleep();
	TestSmallStack();
	TestThreadTable();
	TestFnv();
	TestHashEvery();
	TestSinCos();
	TestLazyTransforms();
	TestThreadRule();
	TestThreadCounts();
	TestQuadBits();
	TestLayerBlocks();
	TestPublisher();
	TestStream();
	std::printf("BARSIM_LOWEND_TESTS %s checks=%d failures=%d\n", gFailures == 0 ? "PASS" : "FAIL", gChecks, gFailures);
	return gFailures == 0 ? 0 : 1;
}
