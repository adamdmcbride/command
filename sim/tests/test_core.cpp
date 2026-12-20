// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Headless tests for the core. No framework: each CHECK records a failure and
// the process exits non-zero if any failed. Run: build/barsim_tests
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <set>
#include <string>
#include <vector>

#include <limits>
#include <map>
#include <queue>

#include "barsim/ray_cull.h"
#include "barsim/qtpfs_manager.h"
#include "barsim/qtpfs_nodes.h"
#include "barsim/qtpfs_search.h"
#include "barsim/command_gadgets.h"
#include "barsim/command_frame_gadgets.h"
#include "barsim/sim.h"
#include "barsim/data_file.h"
#include "barsim/cob.h"
#include "barsim/net_orders.h"
#include "lockstep/session.h"
#include "lockstep/datagrams.h"

using namespace barsim;

namespace barsim {
// the private functions a test asks directly
struct SimTestAccess {
	Sim& s;
	Unit& U(int id) { return *s.Find(id); }
	Weapon& W(int id, size_t n = 0) { return s.Find(id)->weapons[n]; }
	Feature& F(int id) { return *s.FindFeature(id); }
	Projectile& P(int id) { for (Projectile& p : s.projectiles_) if (p.id == id) return p; return s.projectiles_.front(); }
	SyncedRNG& Rng() { return s.rng_; }
	bool IsNonBlocking(int collidee, int collider) { return s.IsNonBlocking(U(collidee), U(collider), false); }
	void FeatureCollisions(int id) { Unit& u = U(id); s.HandleFeatureCollisions(u, u.speedLen, 11.0f); }
	void FeatureMoves() { s.ProcessFeatureMoveEvents(); }
	std::vector<Team>& Teams() { return s.teams_; }
	EnvResourceState& Wind() { return s.env_; }
	std::vector<WaitingDamage>& Waiting() { return s.waitingDamages_[3]; }
	std::vector<MapDamageExplo>& Explosions() { return s.explosionUpdateQueue_; }
	std::vector<int>& Active() { return s.active_; }
	auto& AllProjectiles() { return s.projectiles_; }
	SmoothHeightMesh& Smooth() { return s.smoothGround_; }
	std::vector<int>& MoveOrder() { return s.groundMoveOrder_; }
	void SetNextWayPoint(int id) { s.SetNextWayPoint(U(id)); }
	void StartBuilding(int id, const Vec3& pos) { s.ScriptStartBuilding(U(id), pos, false); }
	void Capture(int id, int target) { s.SetCaptureTarget(U(id), U(target)); }
	void StopBuild(int id) { s.StopBuild(U(id), false); }
	Vec3 CannonDir(const Weapon& w, const Vec3& v) { return s.CannonCalcWantedDir(w, v); }
	bool CannonFree(int id, const Vec3& from, const Vec3& to) { return s.CannonHaveFreeLineOfFire(U(id), W(id), from, to, WeaponTarget::OfPos(to, true)); }
	void HitFeature(int projectile, int feature) { s.WeaponProjectileCollision(P(projectile), -1, feature); }
	void MobileAttack(int id) { s.MobileCAIExecuteAttack(U(id)); }
	void MobileObjectAttack(int id) { s.MobileCAIExecuteObjectAttack(U(id)); }
	// UPSTREAM-SYNC (test_upstream_sync.inc)
	void HoverMoveRate(int id) { s.HoverAirUpdateMoveRate(U(id)); }
	std::vector<int> QuadsOnRay(const Vec3& start, const Vec3& dir, float length) const { std::vector<int> q; s.GetQuadsOnRay(start, dir, length, q); return q; }
	// one frame's systems one at a time (Sim::Step without the checks): from `from` up to `name`
	size_t RunSystemsThrough(size_t from, const char* name) {
		for (size_t i = from; i < Sim::SYSTEM_COUNT; ++i) {
			(s.*Sim::kSystems[i].run)();
			if (std::string(Sim::kSystems[i].info.name) == name) return i + 1;
		}
		return Sim::SYSTEM_COUNT;
	}
	size_t DeferredStateEvents() const { return s.deferredStateEvents_.size(); }
	bool UpdateStockpile(int id) { return s.WeaponUpdateStockpile(U(id), W(id)); }
	void InterceptTarget(int id) { s.WeaponUpdateInterceptTarget(U(id), W(id)); }
	void InterceptUpdate() { s.InterceptHandlerUpdate(true); }
	void Intercept(int projectile) { s.WeaponProjectileUpdateInterception(projectile); }
	void Torpedo(Projectile& p) { s.UpdateTorpedoProjectile(p); }
	void BombFire(int id) { s.BombFireImpl(U(id), W(id)); }
	bool TestTarget(int id, const Vec3& at, const WeaponTarget& t) { return s.WeaponTestTarget(U(id), W(id), at, t); }
	void ChangeHeading(int id, int16_t h) { s.ChangeHeading(U(id), h); }
	void TraversalPlan(int id) { s.UpdateTraversalPlan(U(id)); }
	void Guard(int id) { s.MobileCAIExecuteGuard(U(id)); }
	void FinishOrders(int id) { s.TransportFinishCommand(U(id)); }
	void Wreck(int id, int level, int smoke) { s.UnitCreateWreck(U(id), level, smoke); }
	bool ScriptSet(int id, int val, int param) { return s.ScriptSetUnitValue(id, val, param); }
	float GroundCol(const Vec3& a, const Vec3& b) { return s.LineGroundCol(a, b); }
	void FeatureInit(int id) { s.InitFeatureCombat(F(id)); }
	DefTable& Defs() { return s.defs_; }
	void AllowCollisionDamage() { s.combatRules_.allowUnitCollisionDamage = true; }
	void EmitSfx(int id, int type, const Vec3& at, const Vec3& dir) { s.ScriptEmitWeaponSfx(U(id), type, at, dir); }
	void Block(int id) { s.BlockStructure(U(id), +1); }
	// what the units around push a unit with, as if it stood still
	Vec3 UnitPush(int id) {
		Unit& u = U(id);
		u.mover.forceFromMovingCollidees = Vec3();
		s.SnapshotQuads();
		Sim::CollisionScratch scratch;
		s.HandleUnitCollisions(u, 0.0f, u.moveDef->FootprintMaxInteriorRadius(), 0.0f, scratch);
		return u.mover.forceFromMovingCollidees;
	}
	std::vector<int> FeaturesAround(const Vec3& pos, float radius, bool spherical) { std::vector<int> out; s.QuadFeaturesExact(pos, radius, out, spherical); return out; }
	bool NonBlockingByHeight(int collidee, int collider) { return s.IsNonBlocking(U(collidee), U(collider), true); }
	bool FeatureNonBlocking(int feature, int collider) { return s.FeatureIsNonBlocking(F(feature), U(collider), false); }
	float GroundHeightAt(int id, const Vec3& p) { return s.GroundHeight(U(id), p); }
	void UpdateMover(int id) { s.UpdateMover(U(id)); }
	bool Passes(int so, const MoveDef& md, const Vec3& pos) { return s.MoveClassPasses(so, md, pos); }
	Map& GetMap() { return s.map_; }
	size_t BuildingsMovedBy(const Vec3& pos, float strength, float radius) {
		float most = 0.0f;
		s.MapDamageExplosion(pos, strength, radius, most);
		return s.explosionUpdateQueue_.empty() ? 0 : s.explosionUpdateQueue_.back().buildings.size();
	}
	bool UnderWater(int id) { return s.UnitIsUnderWater(U(id)); }
	// lane M (test_lane_move.inc)
	bool ProjectileMayHit(const Projectile& p, int unit) { return s.CheckProjectileCollisionFlags(p, U(unit)); }
	bool OpenForMove(int id, const Vec3& pos, bool heights) { SubmersibleCollider c; return s.SquareOpenForMove(U(id), pos, heights ? &c : nullptr); }
};
}  // namespace barsim

namespace {

int gChecks = 0;
int gFailures = 0;

#define CHECK(cond) \
	do { \
		++gChecks; \
		if (!(cond)) { ++gFailures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
	} while (0)

#define CHECK_NEAR(a, b, tol) \
	do { \
		++gChecks; \
		const double _a = double(a), _b = double(b); \
		if (!(std::fabs(_a - _b) <= double(tol))) { \
			++gFailures; \
			std::printf("FAIL %s:%d  %s = %.6f, expected %.6f +- %g\n", __FILE__, __LINE__, #a, _a, _b, double(tol)); \
		} \
	} while (0)

// Two made-up units for tests. Real matches load BAR's exported definitions.
const char* kTestDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true},
    {"name": "testtank3", "footprintX": 3, "footprintZ": 3, "maxSlope": 18, "maxWaterDepth": 22, "crushStrength": 30}
  ],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "turnInPlace": true, "turnInPlaceSpeedLimit": 1.0, "turnInPlaceAngleLimit": 90, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300},
    {"id": 2, "name": "tank", "health": 900, "speed": 75, "rSpeed": 40, "turnRate": 400, "maxAcc": 0.04, "maxDec": 0.1,
     "turnInPlace": false, "turnInPlaceSpeedLimit": 1.2, "xsize": 6, "zsize": 6, "moveDef": "testtank3", "canMove": true, "mass": 900},
    {"id": 3, "name": "wall", "health": 2000, "xsize": 8, "zsize": 8}
  ]
})";

// Made-up features. The tree has BAR's fir tree numbers (mass and crush
// resistance 20, worth energy only); the bot above cannot crush it, the tank can.
const char* kTestFeatureDefs = R"({
  "schema": "barsim.feature_defs.v1",
  "featureDefs": [
    {"id": 10, "name": "tree", "mass": 20, "health": 0.1, "crushResistance": 20, "xsize": 2, "zsize": 2,
     "blocking": true, "metal": 0, "energy": 250, "radius": 20, "height": 150, "upright": true},
    {"id": 11, "name": "rock", "mass": 500, "health": 400, "xsize": 4, "zsize": 4, "blocking": true,
     "metal": 12, "energy": 0, "radius": 24, "height": 20},
    {"id": 12, "name": "crate", "mass": 5, "health": 20, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 5, "energy": 0, "radius": 10, "height": 10, "deathFeature": "rubble"},
    {"id": 13, "name": "rubble", "mass": 1, "health": 5, "xsize": 2, "zsize": 2, "blocking": false,
     "metal": 2, "energy": 0, "radius": 10, "height": 2},
    {"id": 14, "name": "vent", "mass": 100000, "health": 0, "xsize": 0, "zsize": 0, "blocking": false,
     "destructable": false, "geoThermal": true},
    {"id": 15, "name": "slab", "mass": 50, "health": 50, "xsize": 8, "zsize": 2, "blocking": true,
     "metal": 1, "energy": 0, "radius": 4, "height": 4}
  ]
})";

DefTable LoadTestDefs() {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kTestDefs, error);
	ok = ok && defs.LoadFeatureDefsJsonText(kTestFeatureDefs, error);
	if (!ok) std::printf("test defs failed to load: %s\n", error.c_str());
	CHECK(ok);
	return defs;
}

// Steps until the unit's order queue is empty and it has stopped, or the
// frame budget runs out. Returns the number of frames stepped.
int RunUntilIdle(Sim& sim, int unitId, int maxFrames) {
	int frames = 0;
	for (; frames < maxFrames; ++frames) {
		sim.Step();
		const Unit* u = sim.GetUnit(unitId);
		if (u->queue.empty() && u->mover.currentSpeed == 0.0f && u->mover.progress != MoveProgress::Active) return frames + 1;
	}
	return frames;
}

void TestMath() {
	// Bit-exact agreement with Recoil's synced heading table.
	CHECK(HeadingTableChecksum() == 0x3d51b476u);

	CHECK(HeadingFromVector(0.0f, 1.0f, false) == 0);
	CHECK(HeadingFromVector(1.0f, 0.0f, false) == 16384);
	CHECK(HeadingFromVector(-1.0f, 0.0f, false) == -16384);
	CHECK(std::abs(int(HeadingFromVector(0.0f, -1.0f, false))) >= 32760);

	const Vec3 east = VectorFromHeading(16384);
	CHECK_NEAR(east.x, 1.0f, 1e-6f);
	CHECK_NEAR(east.z, 0.0f, 1e-6f);
	const Vec3 south = VectorFromHeading(0);
	CHECK_NEAR(south.z, 1.0f, 1e-6f);

	for (int i = -200; i <= 200; ++i) {
		const float x = float(i) * 0.05f;
		CHECK_NEAR(Sin(x), std::sin(double(x)), 2e-7);
		CHECK_NEAR(Cos(x), std::cos(double(x)), 2e-7);
	}
	for (int i = -20; i <= 20; ++i) {
		const float x = float(i) * 0.05f;
		CHECK_NEAR(Acos(x), std::acos(double(x)), 5e-7);
	}
	for (float x : {1e-6f, 0.004f, 0.5f, 1.0f, 27.0f, 12345.678f, 1e9f}) {
		CHECK_NEAR(Cbrt(x) / float(std::cbrt(double(x))), 1.0, 2e-7);
	}
	CHECK(Cbrt(0.0f) == 0.0f);

	// far outside the medium range the reduction is streflop's (it used to call
	// itself without end from 2^63 * 2 pi on): the values are
	// worked out with 120 digits
	const struct { float x, sine, cosine; } far_[] = {
		{1e3f, 0.826879541f, 0.562379076f}, {-1e5f, -0.0357487981f, -0.999360807f}, {1e10f, -0.487506025f, 0.873119623f},
		{1e22f, -0.734081535f, 0.679061337f}, {3.4028235e38f, -0.521876523f, 0.85302104f}};
	for (const auto& f : far_) {
		CHECK_NEAR(Sin(f.x), f.sine, 1.3e-7);
		CHECK_NEAR(Cos(f.x), f.cosine, 1.3e-7);
		float sine = 0.0f, cosine = 0.0f;
		SinCos(f.x, sine, cosine);
		CHECK(sine == Sin(f.x) && cosine == Cos(f.x));
	}
	const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(Sin(inf) != Sin(inf) && Cos(nan) != Cos(nan));

	// float to int: x86-64's answers on every machine (arm64 saturates, and NaN is 0)
	CHECK(ToInt(1.9f) == 1 && ToInt(-1.9f) == -1 && ToInt(-2147483648.0f) == INT32_MIN && ToInt(2147483520.0f) == 2147483520);
	CHECK(ToInt(2147483648.0f) == INT32_MIN && ToInt(1e30f) == INT32_MIN && ToInt(-1e30f) == INT32_MIN && ToInt(inf) == INT32_MIN && ToInt(nan) == INT32_MIN);
	CHECK(ToInt(2147483647.5) == 2147483647 && ToInt(-2147483648.5) == INT32_MIN && ToInt(1e10) == INT32_MIN);
	CHECK(ToInt64(1e18) == 1000000000000000000 && ToInt64(1e19) == INT64_MIN && ToInt64(-1e19) == INT64_MIN && ToInt64(double(nan)) == INT64_MIN);
	CHECK(ToSquare(-1.9f) == -1 && ToSquare(nan) == ToSquare(1e30f) && ToSquare(inf) == -1073741824);
	// what an unsigned cast of a negative float is there: it wraps, 2^32 - 8 (arm64: 0)
	CHECK(uint32_t(ToInt64(-8.0f)) == 4294967288u && uint8_t(ToInt(-1.0f)) == 255);
	// every NaN hashes alike, and nothing else does
	float negative = nan;
	{ uint32_t b = 0xffc00000u; std::memcpy(&negative, &b, sizeof b); }
	CHECK(HashBits(nan) == HashBits(negative) && HashBits(nan) != HashBits(inf) && HashBits(-0.0f) == 0x80000000u && HashBits(1.5f) == FloatBits(1.5f));
	// a place that is no number is on the map, and nothing is read outside it
	const Map hill = Map::Flat(16, 16, 7.0f);
	CHECK(hill.HeightReal(nan, nan) == 7.0f && hill.HeightReal(inf, -inf) == 7.0f && hill.HeightReal(1e30f, nan) == 7.0f);
	(void)hill.SmoothNormal(nan, inf);
}

void TestJson() {
	Json j;
	std::string error;
	CHECK(Json::Parse(R"({"a": [1, 2.5, -3e2], "s": "x\ny", "t": true, "n": null, "o": {"k": 7}})", j, error));
	CHECK(j["a"].array.size() == 3);
	CHECK_NEAR(j["a"].array[2].number, -300.0, 0);
	CHECK(j.Str("s", "") == "x\ny");
	CHECK(j.Bool("t", false));
	CHECK(j["n"].IsNull());
	CHECK(j["o"].Int("k", 0) == 7);
	CHECK(j.Int("missing", 42) == 42);
	CHECK(!Json::Parse("{\"a\": }", j, error));
	CHECK(!Json::Parse("[1, 2", j, error));
	CHECK(!Json::Parse("{} extra", j, error));

	// NE-4: damaged text (seeded): refused or parsed, never read outside it, the
	// same answer twice; nesting deeper than 64 is refused, not a stack overflow
	CHECK(!Json::Parse(std::string(100000, '[') + std::string(100000, ']'), j, error));
	const std::string sample = R"({"teams": [{"team": 0, "x": 1.5e3, "name": "a\u00e9\"b"}, {"team": 1, "list": [true, false, null, -0.0, 1e-9]}],
	                               "deep": [[[[{"k": [1, [2, [3]]]}]]]], "s": "\\\/\b\f\n\r\t"})";
	CHECK(Json::Parse(sample, j, error));
	uint64_t rng = 7;
	auto next = [&rng] { rng = rng * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(rng >> 33); };
	static const char kChars[] = "{}[]\":,.-+eE0123456789tfnul\\ \n\x01\xff";
	int parsed = 0;
	for (int i = 0; i < 20000; ++i) {
		std::string t = sample;
		for (int k = 1 + int(next() % 6); k > 0; --k) {
			const size_t at = next() % t.size();
			switch (next() % 4) {
				case 0: t[at] = kChars[next() % (sizeof(kChars) - 1)]; break;
				case 1: t.erase(at, 1 + next() % 8); break;
				case 2: t.insert(at, 1 + next() % 4, kChars[next() % (sizeof(kChars) - 1)]); break;
				default: t.resize(at); break;
			}
			if (t.empty()) t = "{";
		}
		Json a, b;
		std::string ea, eb;
		const bool okA = Json::Parse(t, a, ea), okB = Json::Parse(t, b, eb);
		CHECK(okA == okB && ea == eb);
		parsed += okA;
	}
	CHECK(parsed > 0 && parsed < 20000);
}

void TestMap() {
	Map flat = Map::Flat(64, 64, 10.0f);
	CHECK(flat.hmapx == 32);
	CHECK_NEAR(flat.HeightReal(100.0f, 200.0f), 10.0f, 0);
	// Recoil normalises with an approximate inverse square root, so a flat
	// map's normals are 0.9999956 long and its slope is 4.35e-6, not 0.
	CHECK_NEAR(flat.slope[0], 4.35e-6f, 2e-7f);
	CHECK_NEAR(flat.SmoothNormal(100.0f, 100.0f).y, 0.999996f, 2e-6f);
	CHECK_NEAR(ISqrt(1.0f), 0.9999956488609314f, 0);
	CHECK_NEAR(ISqrt(64.0f) * 8.0f, 0.9999956488609314f, 1e-7f);

	// A plane rising 4 elmos per square along +X: slope is constant.
	const int n = 32;
	std::vector<float> corners(size_t(n + 1) * size_t(n + 1));
	for (int z = 0; z <= n; ++z) {
		for (int x = 0; x <= n; ++x) corners[size_t(z) * (n + 1) + x] = float(x) * 4.0f;
	}
	Map ramp;
	std::string error;
	CHECK(Map::FromCorners(n, n, corners, ramp, error));
	CHECK_NEAR(ramp.HeightReal(12.0f, 40.0f), 6.0f, 1e-5f);
	CHECK_NEAR(ramp.HeightReal(20.0f, 3.0f), 10.0f, 1e-5f);
	// normal.y of a plane with gradient 0.5 is 1/sqrt(1.25); slope = 1 - that
	CHECK_NEAR(ramp.slope[5], 1.0 - 1.0 / std::sqrt(1.25), 1e-6);
	CHECK_NEAR(ramp.normal2Dx[10], -1.0f, 1e-6f);   // normal leans downhill, toward -X
	CHECK_NEAR(ramp.maxHeight[0], 4.0f, 0);

	CHECK(!Map::FromCorners(3, 4, corners, ramp, error));
}

void TestSmf() {
	// Smallest legal file image: header, then a 4x4 map's heights and types.
	const int mapx = 4, mapy = 4;
	std::vector<uint8_t> file(80, 0);
	std::memcpy(file.data(), "spring map file", 16);
	auto putI32 = [&](size_t off, int32_t v) { std::memcpy(file.data() + off, &v, 4); };
	auto putF32 = [&](size_t off, float v) { std::memcpy(file.data() + off, &v, 4); };
	putI32(16, 1); putI32(24, mapx); putI32(28, mapy); putI32(32, 8); putI32(36, 8); putI32(40, 32);
	putF32(44, -100.0f); putF32(48, 924.0f);
	const int heightPtr = 80;
	const int typePtr = heightPtr + (mapx + 1) * (mapy + 1) * 2;
	putI32(52, heightPtr); putI32(56, typePtr);
	file.resize(size_t(typePtr) + size_t(mapx / 2) * size_t(mapy / 2), 0);
	for (int i = 0; i < (mapx + 1) * (mapy + 1); ++i) {
		const uint16_t word = uint16_t(i * 2560);
		std::memcpy(file.data() + heightPtr + i * 2, &word, 2);
	}
	file[size_t(typePtr) + 3] = 7;

	Map map;
	std::string error;
	CHECK(Map::FromSMF(file.data(), file.size(), nullptr, nullptr, map, error));
	CHECK(map.mapx == 4 && map.mapy == 4);
	// height = min + word * (max - min) / 65536
	CHECK_NEAR(map.corner[0], -100.0f, 0);
	CHECK_NEAR(map.corner[1], -100.0f + 2560.0f * 1024.0f / 65536.0f, 1e-4f);
	CHECK(map.typeMap[3] == 7);

	const float lo = 0.0f, hi = 65536.0f;
	CHECK(Map::FromSMF(file.data(), file.size(), &lo, &hi, map, error));
	CHECK_NEAR(map.corner[2], 5120.0f, 1e-3f);

	file[0] = 'X';
	CHECK(!Map::FromSMF(file.data(), file.size(), nullptr, nullptr, map, error));
	CHECK(!Map::FromSMF(file.data(), 20, nullptr, nullptr, map, error));
}

void TestDefs() {
	const DefTable defs = LoadTestDefs();
	CHECK(defs.moveDefs.size() == 2);
	const MoveDef& bot = defs.moveDefs[0];
	// footprint 2 -> 4 squares -> forced odd -> 3
	CHECK(bot.xsize == 3 && bot.zsize == 3 && bot.xsizeh == 1);
	CHECK(bot.speedModClass == MoveDef::KBot);
	CHECK(defs.moveDefs[1].speedModClass == MoveDef::Tank);
	CHECK(defs.moveDefs[1].xsize == 5);
	// maxSlope 36 degrees -> 1 - cos(54 degrees)
	CHECK_NEAR(bot.maxSlope, 1.0 - std::cos(54.0 * 3.14159265358979 / 180.0), 1e-6);
	CHECK_NEAR(bot.slopeMod, 4.0 / (double(bot.maxSlope) + 0.001), 1e-4);
	CHECK_NEAR(bot.depth, 22.0f, 0);
	CHECK_NEAR(bot.GetDepthMod(5.0f), 1.0f, 0);
	CHECK_NEAR(bot.GetDepthMod(-10.0f), 1.0f / (0.1f * 10.0f + 1.0f), 1e-6f);

	// BAR's own table spells keys in lower and mixed case; the engine matches
	// them case-insensitively, and so must the loader (values from BAR's BOT2).
	Json rawBot;
	std::string parseError;
	CHECK(Json::Parse(R"({"allowRawMovement": true, "crushstrength": 15, "depthModParams": {"linearCoeff": 0.03, "minHeight": 4},
		"footprintx": 2, "footprintz": 2, "maxslope": 36, "maxwaterdepth": 20, "name": "BOT2", "slopeMod": 4})", rawBot, parseError));
	const MoveDef bot2 = MoveDef::FromRaw(rawBot);
	CHECK(bot2.name == "bot2" && bot2.xsize == 3 && bot2.zsize == 3 && bot2.allowRawMovement);
	CHECK_NEAR(bot2.maxSlope, 0.412214696, 1e-6);   // the value the engine reports for bot2
	CHECK_NEAR(bot2.slopeMod, 4.0f, 0);
	CHECK_NEAR(bot2.depth, 20.0f, 0);
	CHECK_NEAR(bot2.crushStrength, 15.0f, 0);
	CHECK_NEAR(bot2.depthModLinCoeff, 0.03f, 1e-7f);
	CHECK_NEAR(bot2.depthModMinHeight, 4.0f, 0);

	const UnitDef* tank = defs.FindByName("tank");
	CHECK(tank != nullptr && tank->id == 2 && tank->moveDef == 1);
	CHECK(defs.Find(3) != nullptr && defs.Find(3)->moveDef == -1);
	CHECK(defs.Find(99) == nullptr);

	DefTable bad;
	std::string error;
	CHECK(!bad.LoadJsonText(R"({"schema":"barsim.defs.v1","moveDefs":[],"unitDefs":[{"id":1,"name":"x","moveDef":"nope"}]})", error));
	CHECK(!bad.LoadJsonText(R"({"schema":"other"})", error));

	// terrain speed: flat ground is 1, too steep or too deep is 0
	Map flat = Map::Flat(16, 16, 5.0f);
	const GameRules rules = RulesForMap(flat);
	// the tiny flat-ground slope shows in the undirected rule, not the directed one
	CHECK_NEAR(SquareSpeedMod(bot, flat, rules, 4, 4), 1.0f, 1e-4f);
	CHECK_NEAR(SquareSpeedMod(bot, flat, rules, 4, 4, Vec3(1.0f, 0.0f, 0.0f)), 1.0f, 0);
	Map deep = Map::Flat(16, 16, -50.0f);
	CHECK_NEAR(SquareSpeedMod(bot, deep, rules, 4, 4), 0.0f, 0);
	Map shallow = Map::Flat(16, 16, -10.0f);
	CHECK_NEAR(SquareSpeedMod(bot, shallow, rules, 4, 4), 0.5f, 1e-4f);
	CHECK_NEAR(SquareSpeedMod(bot, flat, rules, -1, 4), 0.0f, 0);
}

// The blocking map (structures and features per square). Routes themselves
// are tested in TestQtpfsSearch and TestQtpfsManager.
void TestPathFinder() {
	const DefTable defs = LoadTestDefs();
	const MoveDef& bot = defs.moveDefs[0];
	const MoveDef& tank = defs.moveDefs[1];
	Map map = Map::Flat(128, 128, 5.0f);
	const GameRules rules = RulesForMap(map);
	PathFinder pf;
	pf.Init(&map, &rules);

	CHECK(pf.SquareOpen(bot, 20, 20));
	CHECK(pf.StructureFree(tank, 20, 20));
	CHECK(pf.BlockCount(20, 20) == 0);

	// A wall across the map at x = 60..63 squares with one gap at z = 100..107.
	for (int z = 0; z < 128; ++z) {
		if (z >= 100 && z < 108) continue;
		pf.BlockSquares(60, z, 4, 1, +1);
	}
	CHECK(pf.BlockCount(61, 50) == 1);
	CHECK(!pf.SquareOpen(bot, 61, 50));
	// a footprint reaches xsizeh squares to either side of the center
	CHECK(!pf.SquareOpen(bot, 60 - bot.xsizeh, 50));
	CHECK(pf.SquareOpen(bot, 60 - bot.xsizeh - 1, 50));
	CHECK(!pf.StructureFree(tank, 60 - tank.xsizeh, 50));
	CHECK(pf.StructureFree(tank, 60 - tank.xsizeh - 1, 50));
	CHECK(tank.xsizeh > bot.xsizeh);
	CHECK(pf.SquareOpen(bot, 62, 103));          // the gap
	CHECK(pf.BlockCount(-1, 5) == 0 && pf.BlockCount(200, 5) == 0);

	// Close the gap and reopen it: the revision changes with every edit.
	const uint32_t rev = pf.BlockRevision();
	pf.BlockSquares(60, 100, 4, 8, +1);
	CHECK(!pf.SquareOpen(bot, 62, 103));
	CHECK(pf.BlockRevision() != rev);
	pf.BlockSquares(60, 100, 4, 8, -1);
	CHECK(pf.SquareOpen(bot, 62, 103));
	CHECK(pf.BlockRevision() != rev + 1);

	// features: a square holds the strongest feature on it
	pf.SetFeatureCrush(30, 30, 20.0f);
	CHECK(pf.FeatureBlocks(bot, 30, 30));        // crush strength 10
	CHECK(!pf.FeatureBlocks(tank, 30, 30));      // crush strength 30
	CHECK(!pf.SquareOpen(bot, 30, 30) && pf.SquareOpen(tank, 30, 30));
	pf.SetFeatureCrush(30, 30, PathFinder::NO_FEATURE);
	CHECK(pf.SquareOpen(bot, 30, 30));
}

void TestMoveArrives() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
	const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
	CHECK(id == 0);
	CHECK_NEAR(sim.GetUnit(id)->pos.y, 5.0f, 0);
	CHECK(sim.Frame() == -1);

	CHECK(sim.GiveOrder(id, Command::Move(700.0f, 0.0f, 420.0f)));
	CHECK(!sim.GiveOrder(99, Command::Move(1.0f, 0.0f, 1.0f)));

	const float maxSpeed = 60.0f / 30.0f;
	float prevSpeed = 0.0f, topSpeed = 0.0f, maxAccel = 0.0f;
	bool leftGround = false;
	int frames = 0;
	for (; frames < 3000; ++frames) {
		sim.Step();
		const Unit* u = sim.GetUnit(id);
		const float s = u->mover.currentSpeed;
		topSpeed = std::max(topSpeed, s);
		maxAccel = std::max(maxAccel, s - prevSpeed);
		prevSpeed = s;
		if (u->pos.y != 5.0f) leftGround = true;
		if (u->queue.empty() && s == 0.0f) break;
	}
	const Unit* u = sim.GetUnit(id);
	CHECK(frames < 3000);
	CHECK(u->queue.empty());
	CHECK(u->mover.progress == MoveProgress::Done);
	CHECK(!leftGround);
	// stops within the goal radius plus what braking needs
	CHECK(u->pos.Distance2D(Vec3(700.0f, 0.0f, 420.0f)) < 8.0f + 6.0f);
	CHECK(topSpeed <= maxSpeed + 1e-4f);
	CHECK(topSpeed > maxSpeed * 0.95f);
	CHECK(maxAccel <= 0.12f + 1e-5f);
	// straight-line distance 546 elmos at 2 elmos/frame: a sane travel time
	CHECK(frames > 273 && frames < 420);
	CHECK(sim.Frame() == frames);
}

// The sim keeps the sign of the zero that Recoil's "v * XZVector" leaves in a
// move goal's y.
void TestRecoilExactZeroSign() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
	const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
	CHECK(sim.GiveOrder(id, Command::Move(700.0f, -5.0f, 420.0f)));
	sim.Step();
	const Unit* u = sim.GetUnit(id);
	CHECK(u->mover.goalPos.y == 0.0f && std::signbit(u->mover.goalPos.y));
	CHECK(Vec3(1.0f, -3.0f, 2.0f).TimesXZ().y == 0.0f && std::signbit(Vec3(1.0f, -3.0f, 2.0f).TimesXZ().y));
	CHECK(!std::signbit(Vec3(1.0f, 3.0f, 2.0f).TimesXZ().y) && !std::signbit(Vec3(1.0f, -3.0f, 2.0f).Flat().y));
}

// Recoil's data for BAR's scavenger copies (DefTable::UseRecoilExactData):
// "<name>_scav" without the unit file's tags takes those of "<name>"; off, the
// data stays as loaded.
void TestRecoilExactScavData() {
	const char* defsJson = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10}],
  "unitDefs": [
    {"id": 1, "name": "boss", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "xsize": 4, "zsize": 4,
     "moveDef": "testbot2", "canMove": true, "mass": 300, "maxSlope": 20, "pushResistant": true},
    {"id": 2, "name": "boss_scav", "health": 500, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "xsize": 4, "zsize": 4,
     "moveDef": "testbot2", "canMove": true, "mass": 300},
    {"id": 3, "name": "other_scav", "health": 300, "xsize": 4, "zsize": 4}
  ]
})";
	const char* combatJson = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default"],
  "weaponDefs": [{"id": 1, "name": "boss_gun", "type": "Cannon", "damages": [10], "range": 300}],
  "units": [
    {"id": 1, "name": "boss", "modCategories": ["surface"],
     "collisionVolume": {"type": "cylinder", "scaleX": 111, "scaleY": 207, "scaleZ": 111, "offsetY": 12, "boundingRadius": 117},
     "raw": {"collisionvolumetype": "CylY", "holdsteady": true, "usepiececollisionvolumes": true, "decloakonfire": false,
             "weaponmounts": [{"index": 1, "weaponaimadjustpriority": 2.5, "fastautoretargeting": true}]},
     "weapons": [{"def": "boss_gun", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 2, "name": "boss_scav", "modCategories": ["surface"],
     "collisionVolume": {"type": "cylinder", "scaleX": 111, "scaleY": 207, "scaleZ": 111, "offsetY": 12, "boundingRadius": 117},
     "weapons": [{"def": "boss_gun", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 3, "name": "other_scav", "modCategories": ["surface"]},
    {"id": 4, "name": "made_x", "modCategories": ["surface"],
     "collisionVolume": {"type": "cylinder", "scaleX": 207, "scaleY": 111, "scaleZ": 111}},
    {"id": 5, "name": "made_round", "modCategories": ["surface"],
     "collisionVolume": {"type": "cylinder", "scaleX": 90, "scaleY": 90, "scaleZ": 90}, "raw": {"holdsteady": true}},
    {"id": 6, "name": "made_z", "modCategories": ["surface"],
     "collisionVolume": {"type": "cylinder", "scaleX": 50, "scaleY": 50, "scaleZ": 80}}
  ]
})";
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(defsJson, error) && defs.LoadCombatDefsJsonText(combatJson, error));
	const CombatUnitDef* scav = defs.combat.FindUnit("boss_scav");
	CHECK(scav != nullptr);
	const UnitDef* scavDef = defs.FindByName("boss_scav");
	CHECK(scavDef != nullptr);
	for (int round = 0; round < 3; ++round) {
		const bool on = (round == 1);
		defs.UseRecoilExactData(on);
		// the cylinder's axis (Z without the tag), and with it the volume's scales
		CHECK(scav->collisionVolume.primaryAxis == (on ? 1 : 2));
		CHECK(scav->holdSteady == on && scav->usePieceCollisionVolumes == on && scav->decloakOnFire);
		CHECK(scav->weapons.size() == 1 && scav->weapons[0].weaponAimAdjustPriority == (on ? 2.5f : 1.0f) && scav->weapons[0].fastAutoRetargeting == on);
		CHECK(scavDef->pushResistant == on && scavDef->maxSlopeDeg == (on ? 20.0f : 0.0f));
		CollisionVolume vol;
		vol.InitFromDef(scav->collisionVolume);
		CHECK(vol.fullAxisScales.Same(on ? Vec3(111.0f, 207.0f, 111.0f) : Vec3(207.0f, 207.0f, 111.0f)));
		// the original and a copy without an original are left alone
		CHECK(defs.combat.FindUnit("boss")->collisionVolume.primaryAxis == 1 && !defs.combat.FindUnit("boss")->decloakOnFire);
		CHECK(!defs.combat.FindUnit("other_scav")->holdSteady);
		// a cylinder without a unit-file axis or an original (a unit made by
		// Lua): the exact profile reads the axis from its resolved scales, which
		// Recoil's FixTypeAndScale left with equal cross-sections (from Codex's
		// 3ec8f7933); all three equal, any axis fits and Z stays
		const CombatUnitDef* madeX = defs.combat.FindUnit("made_x");
		CHECK(madeX != nullptr && madeX->collisionVolume.primaryAxis == (on ? 0 : 2));
		CollisionVolume madeVol;
		madeVol.InitFromDef(madeX->collisionVolume);
		CHECK(madeVol.fullAxisScales.Same(on ? Vec3(207.0f, 111.0f, 111.0f) : Vec3(207.0f, 207.0f, 111.0f)));
		CHECK(defs.combat.FindUnit("made_round")->collisionVolume.primaryAxis == 2);
		CHECK(defs.combat.FindUnit("made_z")->collisionVolume.primaryAxis == 2);
	}
	// a sim takes Recoil's data
	Sim sim;
	DefTable copy = defs;
	CHECK(sim.Init(Map::Flat(64, 64, 5.0f), std::move(copy), error));
	CHECK(sim.Defs().combat.FindUnit("boss_scav")->holdSteady);
}

void TestStopOrder() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 0.0f), LoadTestDefs(), error));
	// z = 496 is a path lattice line, so a searched (non-raw) path runs along it
	const int id = sim.CreateUnit(2, 0, 96.0f, 496.0f, 16384, &error);    // tank facing +X
	CHECK(sim.GiveOrder(id, Command::Move(896.0f, 0.0f, 496.0f)));
	for (int i = 0; i < 150; ++i) sim.Step();
	const Unit* u = sim.GetUnit(id);
	CHECK(u->mover.currentSpeed > 1.0f);
	const float xAtStop = u->pos.x;
	const float speedAtStop = u->mover.currentSpeed;

	CHECK(sim.GiveOrder(id, Command::Stop()));
	const int frames = RunUntilIdle(sim, id, 600);
	u = sim.GetUnit(id);
	CHECK(frames < 600);
	CHECK(u->mover.currentSpeed == 0.0f);
	// rolls on by roughly v^2 / (2 * dec), never far beyond it
	const float braking = 0.5f * speedAtStop * speedAtStop / 0.1f;
	CHECK(u->pos.x > xAtStop);
	CHECK(u->pos.x - xAtStop < braking + 2.0f * speedAtStop + 1.0f);
	CHECK_NEAR(u->pos.z, 496.0f, 1.0f);
}

void TestQueuedMoves() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 0.0f), LoadTestDefs(), error));
	const int id = sim.CreateUnit(1, 0, 100.0f, 100.0f, 0, &error);
	const Vec3 a(400.0f, 0.0f, 100.0f), b(400.0f, 0.0f, 400.0f), c(100.0f, 0.0f, 400.0f);
	CHECK(sim.GiveOrder(id, Command::Move(a.x, 0.0f, a.z)));
	CHECK(sim.GiveOrder(id, Command::Move(b.x, 0.0f, b.z, OPT_SHIFT)));
	CHECK(sim.GiveOrder(id, Command::Move(c.x, 0.0f, c.z, OPT_SHIFT)));
	CHECK(sim.GetUnit(id)->queue.size() == 3);

	float nearA = 1e9f, nearB = 1e9f;
	int frameA = -1, frameB = -1, frames = 0;
	for (; frames < 4000; ++frames) {
		sim.Step();
		const Unit* u = sim.GetUnit(id);
		const float da = u->pos.Distance2D(a), db = u->pos.Distance2D(b);
		if (da < nearA) { nearA = da; frameA = frames; }
		if (db < nearB) { nearB = db; frameB = frames; }
		if (u->queue.empty() && u->mover.currentSpeed == 0.0f) break;
	}
	const Unit* u = sim.GetUnit(id);
	CHECK(frames < 4000);
	// passes each intermediate point (within the hand-over distance) in order
	CHECK(nearA < 50.0f && nearB < 50.0f);
	CHECK(frameA < frameB);
	CHECK(u->pos.Distance2D(c) < 14.0f);

	// a plain (non-shift) order replaces the queue
	CHECK(sim.GiveOrder(id, Command::Move(a.x, 0.0f, a.z)));
	CHECK(sim.GiveOrder(id, Command::Move(b.x, 0.0f, b.z, OPT_SHIFT)));
	CHECK(sim.GiveOrder(id, Command::Move(500.0f, 0.0f, 500.0f)));
	CHECK(sim.GetUnit(id)->queue.size() == 1);
}

void TestStructureDetour() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 0.0f), LoadTestDefs(), error));
	// a row of walls (8x8 squares = 64 elmos each) across the direct route
	std::vector<int> walls;
	for (int i = 0; i < 6; ++i) walls.push_back(sim.CreateUnit(3, 0, 480.0f, 232.0f + 64.0f * float(i), 0, &error));
	const int id = sim.CreateUnit(1, 0, 200.0f, 400.0f, 16384, &error);
	CHECK(id >= 0);
	CHECK(!sim.GiveOrder(walls[0], Command::Move(10.0f, 0.0f, 10.0f)));   // structures cannot move

	const Vec3 goal(800.0f, 0.0f, 400.0f);
	CHECK(sim.GiveOrder(id, Command::Move(goal.x, 0.0f, goal.z)));
	bool insideWall = false;
	float maxDeviation = 0.0f;
	int frames = 0;
	for (; frames < 4000; ++frames) {
		sim.Step();
		const Unit* u = sim.GetUnit(id);
		// wall footprint: x in [448, 512), z in [200, 584)
		if (u->pos.x >= 448.0f && u->pos.x < 512.0f && u->pos.z >= 200.0f && u->pos.z < 584.0f) insideWall = true;
		maxDeviation = std::max(maxDeviation, std::fabs(u->pos.z - 400.0f));
		if (u->queue.empty() && u->mover.currentSpeed == 0.0f) break;
	}
	const Unit* u = sim.GetUnit(id);
	CHECK(frames < 4000);
	CHECK(!insideWall);
	CHECK(maxDeviation > 180.0f);              // it had to go around an end
	CHECK(u->pos.Distance2D(goal) < 14.0f);

	// removing a wall opens the direct route again
	CHECK(sim.DestroyUnit(walls[2]));
	CHECK(sim.DestroyUnit(walls[3]));
	CHECK(sim.GetUnit(walls[2]) == nullptr);
	CHECK(sim.GiveOrder(id, Command::Move(200.0f, 0.0f, 400.0f)));
	maxDeviation = 0.0f;
	for (frames = 0; frames < 4000; ++frames) {
		sim.Step();
		const Unit* v = sim.GetUnit(id);
		maxDeviation = std::max(maxDeviation, std::fabs(v->pos.z - 400.0f));
		if (v->queue.empty() && v->mover.currentSpeed == 0.0f) break;
	}
	CHECK(frames < 4000);
	CHECK(maxDeviation < 60.0f);
}

void TestCliffDetour() {
	// Flat ground with a tall ridge across the middle, except a pass. The
	// ridge sides are far steeper than either test unit can climb.
	const int n = 128;
	std::vector<float> corners(size_t(n + 1) * size_t(n + 1), 0.0f);
	for (int z = 0; z <= n; ++z) {
		for (int x = 56; x <= 72; ++x) {
			if (z >= 20 && z <= 36) continue;   // the pass
			corners[size_t(z) * (n + 1) + x] = 200.0f;
		}
	}
	Map map;
	std::string error;
	CHECK(Map::FromCorners(n, n, corners, map, error));
	Sim sim;
	CHECK(sim.Init(std::move(map), LoadTestDefs(), error));
	const int id = sim.CreateUnit(1, 0, 200.0f, 800.0f, 16384, &error);
	const Vec3 goal(840.0f, 0.0f, 800.0f);
	CHECK(sim.GiveOrder(id, Command::Move(goal.x, 0.0f, goal.z)));

	float maxHeight = 0.0f, minZ = 1e9f;
	int frames = 0;
	for (; frames < 6000; ++frames) {
		sim.Step();
		const Unit* u = sim.GetUnit(id);
		maxHeight = std::max(maxHeight, u->pos.y);
		minZ = std::min(minZ, u->pos.z);
		if (u->queue.empty() && u->mover.currentSpeed == 0.0f) break;
	}
	const Unit* u = sim.GetUnit(id);
	CHECK(frames < 6000);
	CHECK(maxHeight < 1.0f);                   // never climbed the ridge
	CHECK(minZ < 300.0f);                      // went through the pass
	CHECK(u->pos.Distance2D(goal) < 14.0f);

	// A goal on top of the ridge cannot be reached: the order ends without
	// the unit ever standing on the ridge.
	CHECK(sim.GiveOrder(id, Command::Move(512.0f, 0.0f, 800.0f)));
	maxHeight = 0.0f;
	for (frames = 0; frames < 6000; ++frames) {
		sim.Step();
		const Unit* v = sim.GetUnit(id);
		maxHeight = std::max(maxHeight, v->pos.y);
		if (v->queue.empty() && v->mover.currentSpeed == 0.0f) break;
	}
	CHECK(frames < 6000);
	CHECK(maxHeight < 1.0f);
}

std::vector<uint64_t> RunScenario(bool swapOrder, int frames) {
	Sim sim;
	std::string error;
	sim.Init(Map::Flat(128, 128, 3.0f), LoadTestDefs(), error);
	for (int i = 0; i < 12; ++i) sim.CreateUnit(1 + (i % 2), i % 2, 120.0f + 40.0f * float(i), 150.0f + 25.0f * float(i % 3), int16_t(i * 5000), &error);
	sim.CreateUnit(3, 0, 500.0f, 500.0f, 0, &error);
	std::vector<uint64_t> hashes;
	for (int f = 0; f < frames; ++f) {
		if (f == 5) {
			for (int i = 0; i < 12; ++i) sim.GiveOrder(i, Command::Move(900.0f - 30.0f * float(i), 0.0f, 850.0f));
		}
		if (f == 200) {
			// the same two orders, issued in either order within the frame
			auto orderA = [&] { sim.GiveOrder(3, Command::Move(150.0f, 0.0f, 900.0f)); };
			auto orderB = [&] { sim.GiveOrder(4, Command::Move(160.0f, 0.0f, 120.0f, OPT_SHIFT)); };
			if (swapOrder) { orderB(); orderA(); } else { orderA(); orderB(); }
		}
		if (f == 260) sim.GiveOrder(7, Command::Stop());
		sim.Step();
		hashes.push_back(sim.StateHash());
	}
	return hashes;
}

// Steps until every mobile unit has an empty queue and stands still.
// Returns the number of frames stepped, or -1 if that did not happen in time.
int RunUntilRest(Sim& sim, int maxFrames, float* minPairDistance = nullptr) {
	for (int frames = 1; frames <= maxFrames; ++frames) {
		sim.Step();
		const std::vector<int> ids = sim.UnitIds();
		bool rest = true;
		for (size_t i = 0; i < ids.size(); ++i) {
			const Unit* a = sim.GetUnit(ids[i]);
			if (a->moveDef != nullptr && (!a->queue.empty() || a->mover.currentSpeed != 0.0f || a->speedLen != 0.0f)) rest = false;
			if (minPairDistance == nullptr) continue;
			for (size_t j = i + 1; j < ids.size(); ++j) {
				*minPairDistance = std::min(*minPairDistance, a->pos.Distance2D(sim.GetUnit(ids[j])->pos));
			}
		}
		if (rest) return frames;
	}
	return -1;
}

void TestUnitCollisions() {
	std::string error;
	// bot footprint: 3 squares, so two bots touch at 24 elmos between centers
	const float touching = 24.0f;

	{	// two allied bots walking straight at each other steer apart and both arrive
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int a = sim.CreateUnit(1, 0, 200.0f, 300.0f, 16384, &error);
		const int b = sim.CreateUnit(1, 0, 600.0f, 300.0f, -16384, &error);
		CHECK(sim.GiveOrder(a, Command::Move(600.0f, 0.0f, 300.0f)));
		CHECK(sim.GiveOrder(b, Command::Move(200.0f, 0.0f, 300.0f)));
		float minDist = 1e9f;
		float maxSideways = 0.0f;
		int frames = 0;
		for (; frames < 2000; ++frames) {
			sim.Step();
			const Unit* ua = sim.GetUnit(a);
			const Unit* ub = sim.GetUnit(b);
			minDist = std::min(minDist, ua->pos.Distance2D(ub->pos));
			maxSideways = std::max(maxSideways, Fabs(ua->pos.z - 300.0f));
			if (ua->queue.empty() && ub->queue.empty() && ua->speedLen == 0.0f && ub->speedLen == 0.0f) break;
		}
		CHECK(frames < 2000);
		CHECK(maxSideways > 4.0f);                 // it did leave its straight line
		CHECK(minDist > touching * 0.75f);         // and they never ran through each other
		CHECK(sim.GetUnit(a)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 20.0f);
		CHECK(sim.GetUnit(b)->pos.Distance2D(Vec3(200.0f, 0.0f, 300.0f)) < 20.0f);
	}

	{	// an idle ally in the way is pushed aside, not driven through
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int a = sim.CreateUnit(1, 0, 200.0f, 300.0f, 16384, &error);
		const int idle = sim.CreateUnit(1, 0, 400.0f, 303.0f, 0, &error);
		CHECK(sim.GiveOrder(a, Command::Move(600.0f, 0.0f, 300.0f)));
		float minDist = 1e9f;
		const int frames = RunUntilRest(sim, 2000, &minDist);
		CHECK(frames > 0);
		CHECK(sim.GetUnit(idle)->pos.Distance2D(Vec3(400.0f, 0.0f, 303.0f)) > 2.0f);
		CHECK(minDist > touching * 0.75f);
		CHECK(sim.GetUnit(a)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 20.0f);
		CHECK(sim.GetUnit(idle)->mover.progress == MoveProgress::Done);
	}

	{	// an enemy in the way is not pushed: the mover slides around it
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int a = sim.CreateUnit(1, 0, 200.0f, 300.0f, 16384, &error);
		const int enemy = sim.CreateUnit(2, 1, 400.0f, 303.0f, 0, &error);
		CHECK(sim.GetUnit(a)->allyTeam != sim.GetUnit(enemy)->allyTeam);
		const Vec3 enemyStart = sim.GetUnit(enemy)->pos;
		CHECK(sim.GiveOrder(a, Command::Move(600.0f, 0.0f, 300.0f)));
		const int frames = RunUntilRest(sim, 3000);
		CHECK(frames > 0);
		CHECK(sim.GetUnit(enemy)->pos.Same(enemyStart));
		CHECK(sim.GetUnit(a)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 20.0f);
	}

	{	// a goal someone already stands on counts as reached from next to it
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int a = sim.CreateUnit(1, 0, 200.0f, 300.0f, 16384, &error);
		const int sitter = sim.CreateUnit(2, 0, 600.0f, 300.0f, 0, &error);
		CHECK(sim.GiveOrder(a, Command::Move(600.0f, 0.0f, 300.0f)));
		const int frames = RunUntilRest(sim, 2000);
		CHECK(frames > 0 && frames < 600);         // it gives up promptly instead of shoving forever
		const float gap = sim.GetUnit(a)->pos.Distance2D(sim.GetUnit(sitter)->pos);
		CHECK(gap > 16.0f && gap < 80.0f);
		CHECK(sim.GetUnit(a)->queue.empty());
	}

	{	// a crowd sent to one spot ends spread around it, and the same way every time
		uint64_t hashes[2] = {0, 0};
		for (int run = 0; run < 2; ++run) {
			Sim sim;
			CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
			std::vector<int> ids;
			for (int i = 0; i < 8; ++i) {
				ids.push_back(sim.CreateUnit(i % 3 == 2 ? 2 : 1, 0, 200.0f + 40.0f * float(i % 4), 200.0f + 50.0f * float(i / 4), 0, &error));
			}
			for (int id : ids) CHECK(sim.GiveOrder(id, Command::Move(500.0f, 0.0f, 600.0f)));
			const int frames = RunUntilRest(sim, 4000);
			CHECK(frames > 0);
			float minDist = 1e9f, maxFromGoal = 0.0f;
			for (size_t i = 0; i < ids.size(); ++i) {
				maxFromGoal = std::max(maxFromGoal, sim.GetUnit(ids[i])->pos.Distance2D(Vec3(500.0f, 0.0f, 600.0f)));
				for (size_t j = i + 1; j < ids.size(); ++j) {
					minDist = std::min(minDist, sim.GetUnit(ids[i])->pos.Distance2D(sim.GetUnit(ids[j])->pos));
				}
			}
			CHECK(minDist > touching * 0.6f);      // nobody ends stacked on anybody
			CHECK(maxFromGoal < 150.0f);           // and nobody wandered off
			hashes[run] = sim.StateHash();
		}
		CHECK(hashes[0] == hashes[1]);
	}

	{	// replay controls: explicit ids and a start frame, only while they are valid
		Sim sim;
		CHECK(sim.Init(Map::Flat(64, 64, 5.0f), LoadTestDefs(), error));
		CHECK(sim.SetStartFrame(107));
		CHECK(sim.SetAllyTeam(3, 0));
		const int a = sim.CreateUnit(1, 0, 100.0f, 100.0f, 0, &error, 25947);
		CHECK(a == 25947);
		CHECK(sim.CreateUnit(1, 0, 150.0f, 100.0f, 0, &error, 25947) == -1);
		CHECK(sim.CreateUnit(1, 0, 150.0f, 100.0f, 0, &error, MAX_UNITS) == -1);
		const int b = sim.CreateUnit(1, 3, 200.0f, 100.0f, 0, &error);
		CHECK(b == 0);                             // lowest free id
		CHECK(sim.GetUnit(b)->allyTeam == 0);
		CHECK(!sim.SetAllyTeam(3, 1));             // team 3 already has a unit
		sim.Step();
		CHECK(sim.Frame() == 107);
		CHECK(!sim.SetStartFrame(5));
		CHECK(sim.DestroyUnit(a));
		CHECK(sim.UnitCount() == 1);
	}
}

void TestFeatures() {
	std::string error;
	const DefTable defs = LoadTestDefs();
	const int kTree = defs.FindFeatureDef("tree"), kRock = defs.FindFeatureDef("rock");
	const int kCrate = defs.FindFeatureDef("crate"), kRubble = defs.FindFeatureDef("rubble"), kVent = defs.FindFeatureDef("vent");
	const MoveDef& botMD = defs.moveDefs[size_t(defs.FindMoveDef("testbot2"))];     // crushStrength 10
	const MoveDef& tankMD = defs.moveDefs[size_t(defs.FindMoveDef("testtank3"))];   // crushStrength 30

	{	// definitions
		CHECK(defs.featureDefs.size() == 6);
		CHECK(kTree == 0 && kRock == 1 && kCrate == 2 && kRubble == 3 && kVent == 4);
		CHECK(defs.FindFeatureDef("nope") == -1);
		CHECK(defs.featureDefs[size_t(kTree)].IsTree());
		CHECK(!defs.featureDefs[size_t(kRock)].IsTree());
		CHECK_NEAR(defs.featureDefs[size_t(kRock)].crushResistance, 500.0f, 0.0f);   // defaults to the mass
		CHECK(defs.featureDefs[size_t(kCrate)].deathFeature == kRubble);
		CHECK(defs.featureDefs[size_t(kTree)].deathFeature == -1);
		DefTable bad;
		CHECK(!bad.LoadFeatureDefsJsonText(R"({"schema":"other"})", error));
	}

	{	// placing, ids, and what lands on the blocking map
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		CHECK(sim.FeatureCount() == 0);
		const uint32_t rev0 = sim.FeatureRevision();
		const int tree = sim.CreateFeature(kTree, 400.0f, 300.0f, 0, &error, 777);
		CHECK(tree == 777);
		CHECK(sim.FeatureRevision() != rev0);
		CHECK(sim.CreateFeature(kTree, 100.0f, 100.0f, 0, &error, 777) == -1);      // id in use
		CHECK(sim.CreateFeature(99, 100.0f, 100.0f, 0, &error) == -1);              // no such definition
		const Feature* f = sim.GetFeature(tree);
		CHECK(f != nullptr && f->blocking && f->collidable && !f->Dying());
		CHECK_NEAR(f->pos.y, 5.0f, 1e-4f);                                          // on the ground
		// a 2x2 footprint around square (50, 37): squares 49..50 by 36..37
		CHECK(f->blockSx == 49 && f->blockSz == 36);
		const Sim& csim = sim;
		(void)csim;
		// tested through movement below; here through the sim's own queries
		const int next = sim.CreateFeature(kRock, 800.0f, 800.0f);
		CHECK(next == 778);                                                         // ids continue after the highest
		const int vent = sim.CreateFeature(kVent, 600.0f, 600.0f);
		CHECK(vent >= 0 && !sim.GetFeature(vent)->blocking);                        // not collidable, so never on the map
		CHECK((sim.FeatureIds() == std::vector<int>{777, 778, 779}));
		CHECK(sim.DestroyFeature(tree));
		CHECK(!sim.DestroyFeature(tree));
		CHECK(sim.GetFeature(tree) == nullptr);
		CHECK(sim.GetFeature(next) != nullptr && sim.GetFeature(next)->id == next); // lookups survive a removal
		CHECK(sim.FeatureCount() == 2);
	}

	{	// the blocking map holds the hardest feature on each square
		Map map = Map::Flat(128, 128, 5.0f);
		GameRules rules = RulesForMap(map);
		PathFinder pf;
		pf.Init(&map, &rules);
		CHECK(pf.FeatureCrush(50, 37) == PathFinder::NO_FEATURE);
		CHECK(!pf.FeatureBlocks(botMD, 50, 37));
		pf.SetFeatureCrush(50, 37, 20.0f);
		CHECK(pf.FeatureBlocks(botMD, 50, 37));         // 20 > 10
		CHECK(!pf.FeatureBlocks(tankMD, 50, 37));       // 20 <= 30
		CHECK(!pf.SquareOpen(botMD, 50, 37));
		CHECK(!pf.SquareOpen(botMD, 51, 38));           // the bot's footprint would overlap it
		CHECK(pf.SquareOpen(botMD, 53, 37));
		CHECK(pf.SquareOpen(tankMD, 50, 37));
		pf.SetFeatureCrush(50, 37, 0.0f);               // crush resistance 0 blocks nobody
		CHECK(!pf.FeatureBlocks(botMD, 50, 37));
		CHECK(!pf.FeatureBlocks(botMD, -1, 37));        // off the map
	}

	{	// a tank drives straight through a tree; the tree stops blocking at
		// once and is removed a few seconds later
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int tree = sim.CreateFeature(kTree, 400.0f, 300.0f);
		const int tank = sim.CreateUnit(2, 0, 200.0f, 300.0f, 16384, &error);
		CHECK(sim.GiveOrder(tank, Command::Move(600.0f, 0.0f, 300.0f)));
		int crushedAt = -1, removedAt = -1;
		float maxSideways = 0.0f, tankXAtCrush = 0.0f, minDist = 1e9f;
		for (int frame = 0; frame < 1200; ++frame) {
			sim.Step();
			const Unit* u = sim.GetUnit(tank);
			maxSideways = std::max(maxSideways, Fabs(u->pos.z - 300.0f));
			minDist = std::min(minDist, u->pos.Distance2D(Vec3(400.0f, 0.0f, 300.0f)));
			const Feature* f = sim.GetFeature(tree);
			if (crushedAt < 0 && f != nullptr && f->Dying()) {
				crushedAt = frame;
				tankXAtCrush = u->pos.x;
				CHECK(!f->blocking && !f->collidable);
			}
			if (removedAt < 0 && f == nullptr) { removedAt = frame; }
		}
		CHECK(crushedAt > 0);
		// the tank's move class is 5 squares wide (radius 20) and the tree's
		// footprint radius is 8, so they touch 28 elmos apart
		CHECK(tankXAtCrush > 368.0f && tankXAtCrush < 380.0f);
		// BAR's tree feller: 155 frames to fall and lie, then 48 elmos of sinking at
		// 3 * (0.15 + 150 / 3700..4700) per frame, i.e. 84 to 88 frames
		CHECK(removedAt - crushedAt >= 239 && removedAt - crushedAt <= 243);
		CHECK(maxSideways < 8.0f);                      // it did not go around
		CHECK(minDist < 8.0f);                          // it drove over the spot
		CHECK(sim.GetUnit(tank)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 20.0f);
		CHECK(sim.FeatureCount() == 0);
	}

	{	// a bot cannot crush the tree: it goes around and the tree stays
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int tree = sim.CreateFeature(kTree, 400.0f, 300.0f);
		const int bot = sim.CreateUnit(1, 0, 200.0f, 300.0f, 16384, &error);
		CHECK(sim.GiveOrder(bot, Command::Move(600.0f, 0.0f, 300.0f)));
		float maxSideways = 0.0f, minDist = 1e9f;
		int frames = 0;
		for (; frames < 2000; ++frames) {
			sim.Step();
			const Unit* u = sim.GetUnit(bot);
			maxSideways = std::max(maxSideways, Fabs(u->pos.z - 300.0f));
			minDist = std::min(minDist, u->pos.Distance2D(Vec3(400.0f, 0.0f, 300.0f)));
			if (u->queue.empty() && u->speedLen == 0.0f) break;
		}
		CHECK(frames < 2000);
		CHECK(maxSideways > 8.0f);
		CHECK(minDist > 12.0f);                         // footprints (8 + 8) never overlapped by much
		CHECK(sim.GetUnit(bot)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 20.0f);
		const Feature* f = sim.GetFeature(tree);
		CHECK(f != nullptr && f->blocking && !f->Dying());
		CHECK_NEAR(f->health, 0.1f, 1e-6f);
	}

	{	// a rock is too hard even for the tank
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int rock = sim.CreateFeature(kRock, 400.0f, 300.0f);
		const int tank = sim.CreateUnit(2, 0, 200.0f, 300.0f, 16384, &error);
		CHECK(sim.GiveOrder(tank, Command::Move(600.0f, 0.0f, 300.0f)));
		float maxSideways = 0.0f;
		int frames = 0;
		for (; frames < 2500; ++frames) {
			sim.Step();
			const Unit* u = sim.GetUnit(tank);
			maxSideways = std::max(maxSideways, Fabs(u->pos.z - 300.0f));
			if (u->queue.empty() && u->speedLen == 0.0f) break;
		}
		CHECK(frames < 2500);
		CHECK(maxSideways > 12.0f);
		CHECK(sim.GetUnit(tank)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 24.0f);
		CHECK(sim.GetFeature(rock) != nullptr && sim.GetFeature(rock)->blocking);
	}

	{	// a crushed crate is gone at once and leaves its death feature
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int crate = sim.CreateFeature(kCrate, 400.0f, 300.0f, 1234);
		const int tank = sim.CreateUnit(2, 0, 200.0f, 300.0f, 16384, &error);
		CHECK(sim.GiveOrder(tank, Command::Move(600.0f, 0.0f, 300.0f)));
		CHECK(RunUntilRest(sim, 2000) > 0);
		CHECK(sim.GetFeature(crate) == nullptr);
		CHECK(sim.FeatureCount() == 1);
		const Feature* rubble = sim.GetFeature(sim.FeatureIds()[0]);
		CHECK(rubble->defIndex == kRubble && !rubble->blocking && rubble->heading == 1234);
		CHECK_NEAR(rubble->pos.x, 400.0f, 1e-4f);
		CHECK_NEAR(rubble->pos.z, 300.0f, 1e-4f);
		CHECK(sim.GetUnit(tank)->pos.Distance2D(Vec3(600.0f, 0.0f, 300.0f)) < 20.0f);
	}

	{	// a feature a script switched off neither blocks nor gets crushed, and
		// two features on one square: removing the hard one leaves the soft one
		Sim sim;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int tree = sim.CreateFeature(kTree, 400.0f, 300.0f);
		CHECK(sim.SetFeatureBlocking(tree, false, false));
		CHECK(!sim.SetFeatureBlocking(4242, false, false));
		const int bot = sim.CreateUnit(1, 0, 200.0f, 300.0f, 16384, &error);
		CHECK(sim.GiveOrder(bot, Command::Move(600.0f, 0.0f, 300.0f)));
		float maxSideways = 0.0f;
		for (int frame = 0; frame < 600; ++frame) {
			sim.Step();
			maxSideways = std::max(maxSideways, Fabs(sim.GetUnit(bot)->pos.z - 300.0f));
		}
		CHECK(maxSideways < 0.5f);                      // walked straight through where it stands
		CHECK(sim.GetFeature(tree) != nullptr && !sim.GetFeature(tree)->Dying());

		const int rock = sim.CreateFeature(kRock, 800.0f, 800.0f);
		const int tree2 = sim.CreateFeature(kTree, 800.0f, 800.0f);
		const int tank = sim.CreateUnit(2, 0, 700.0f, 800.0f, 16384, &error);
		CHECK(sim.DestroyFeature(rock));
		CHECK(sim.GiveOrder(tank, Command::Move(900.0f, 0.0f, 800.0f)));
		CHECK(RunUntilRest(sim, 2000) > 0);
		// only the tree was left there, and a tank crushes trees
		CHECK(sim.GetFeature(tree2) == nullptr || sim.GetFeature(tree2)->Dying());
	}

	{	// same inputs, same hashes; and features are part of the state
		auto run = [&](bool withTree) {
			Sim sim;
			std::string err;
			sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), err);
			if (withTree) sim.CreateFeature(kTree, 400.0f, 300.0f);
			sim.CreateFeature(kRock, 400.0f, 500.0f);
			const int tank = sim.CreateUnit(2, 0, 200.0f, 300.0f, 16384, &err);
			const int bot = sim.CreateUnit(1, 0, 200.0f, 500.0f, 16384, &err);
			sim.GiveOrder(tank, Command::Move(600.0f, 0.0f, 300.0f));
			sim.GiveOrder(bot, Command::Move(600.0f, 0.0f, 500.0f));
			std::vector<uint64_t> hashes;
			for (int frame = 0; frame < 500; ++frame) { sim.Step(); hashes.push_back(sim.StateHash()); }
			return hashes;
		};
		const std::vector<uint64_t> a = run(true), b = run(true), c = run(false);
		CHECK(a == b);
		CHECK(a.front() != c.front());
	}
}

// SIZE-5 E: a packed data file reads as its loose original; loose files read as they are;
// a damaged packed file is refused rather than read as something else.
void TestDataFiles() {
	std::string text;
	for (int i = 0; i < 4000; ++i) text += "local unitDef = { name = \"armcom\", id = " + std::to_string(i) + " }\n";
	const std::string packed = PackDataFile(text);
	CHECK(packed.size() > kDataFileHeader && packed.size() < text.size() / 4);
	CHECK(std::memcmp(packed.data(), kDataFileMagic, 4) == 0);
	std::string a = packed;
	CHECK(UnpackDataFile(a) && a == text);
	std::string b = text;
	CHECK(UnpackDataFile(b) && b == text);                  // loose: as it is
	std::string empty;
	CHECK(UnpackDataFile(empty) && empty.empty());
	std::string cut = packed.substr(0, packed.size() / 2);
	CHECK(!UnpackDataFile(cut));                             // damaged: refused
	const std::string dir = (std::filesystem::temp_directory_path() / "barsim_data_file_test").string();
	std::string out;
	if (std::FILE* f = std::fopen((dir + ".packed").c_str(), "wb")) { std::fwrite(packed.data(), 1, packed.size(), f); std::fclose(f); }
	if (std::FILE* f = std::fopen((dir + ".loose").c_str(), "wb")) { std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); }
	CHECK(ReadDataFile(dir + ".packed", out) && out == text);
	CHECK(ReadDataFile(dir + ".loose", out) && out == text);
	CHECK(!ReadDataFile(dir + ".missing", out));
	std::remove((dir + ".packed").c_str());
	std::remove((dir + ".loose").c_str());
}

void TestDeterminism() {
	const std::vector<uint64_t> a = RunScenario(false, 900);
	const std::vector<uint64_t> b = RunScenario(false, 900);
	CHECK(a == b);                             // same inputs, same state every frame
	bool changes = false;
	for (size_t i = 1; i < a.size(); ++i) changes |= (a[i] != a[i - 1]);
	CHECK(changes);
	// Orders to different units commute; the hash must not depend on call order.
	const std::vector<uint64_t> c = RunScenario(true, 900);
	CHECK(a == c);
	std::printf("determinism: final state hash %016llx over %zu frames\n", static_cast<unsigned long long>(a.back()), a.size());
}

void TestUnitIds() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadTestDefs(), error));
	CHECK(sim.CreateUnit(77, 0, 10.0f, 10.0f, 0, &error) == -1);
	const int a = sim.CreateUnit(1, 0, 100.0f, 100.0f, 0);
	const int b = sim.CreateUnit(1, 0, 150.0f, 100.0f, 0);
	const int c = sim.CreateUnit(1, 1, 200.0f, 100.0f, 0);
	CHECK(a == 0 && b == 1 && c == 2);
	CHECK(sim.DestroyUnit(b));
	CHECK(!sim.DestroyUnit(b));
	CHECK(sim.UnitCount() == 2);
	CHECK(sim.CreateUnit(1, 0, 150.0f, 100.0f, 0) == 1);   // lowest free id is reused
	const std::vector<int> ids = sim.UnitIds();
	CHECK(ids.size() == 3 && ids[0] == 0 && ids[1] == 1 && ids[2] == 2);
	// positions are clamped onto the map
	const int d = sim.CreateUnit(1, 0, -50.0f, 99999.0f, 0);
	CHECK(sim.GetUnit(d)->pos.x == 0.0f && sim.GetUnit(d)->pos.z == sim.GetMap().MaxZ());
	for (int i = 0; i < 60; ++i) sim.Step();
}


// --- QTPFS node layers ------------------------------------------------------

struct QtLeaf {
	int x1, z1, x2, z2;
	float cost;
	unsigned int index;
	unsigned int number;
	std::vector<int> ngbs;
};

void CollectQtLeaves(const qtpfs::NodeLayer& nl, const qtpfs::INode* n, std::vector<QtLeaf>& out) {
	if (n->IsLeaf()) {
		QtLeaf l{n->xmin(), n->zmin(), n->xmax(), n->zmax(), n->GetMoveCost(), n->GetIndex(), n->GetNodeNumber(), {}};
		for (const auto& ngb : n->GetNeighbours()) l.ngbs.push_back(ngb.nodeId);
		out.push_back(l);
		return;
	}
	for (int i = 0; i < 4; ++i) CollectQtLeaves(nl, nl.GetPoolNode(n->GetChildBaseIndex() + i), out);
}

std::vector<QtLeaf> QtLeaves(const qtpfs::NodeLayer& nl) {
	std::vector<QtLeaf> out;
	for (int i = 0; i < nl.GetRootNodeCount(); ++i) CollectQtLeaves(nl, nl.GetPoolNode(i), out);
	return out;
}

// Leaves tile the map exactly: every square covered once.
bool QtLeavesTile(const std::vector<QtLeaf>& leaves, int mapx, int mapy) {
	std::vector<int> cover(size_t(mapx) * size_t(mapy), 0);
	long long area = 0;
	for (const QtLeaf& l : leaves) {
		if (l.x1 < 0 || l.z1 < 0 || l.x2 > mapx || l.z2 > mapy || l.x2 <= l.x1 || l.z2 <= l.z1) return false;
		area += (long long)(l.x2 - l.x1) * (l.z2 - l.z1);
		for (int z = l.z1; z < l.z2; ++z)
			for (int x = l.x1; x < l.x2; ++x) ++cover[size_t(x) + size_t(z) * size_t(mapx)];
	}
	if (area != (long long)mapx * mapy) return false;
	for (int c : cover) if (c != 1) return false;
	return true;
}

// How two leaf rectangles touch: 2 = share an edge segment, 1 = only a corner
// point, 0 = not at all. Worked out from the rectangles alone.
int QtTouch(const QtLeaf& a, const QtLeaf& b) {
	const int ox = std::min(a.x2, b.x2) - std::max(a.x1, b.x1);   // overlap length in x
	const int oz = std::min(a.z2, b.z2) - std::max(a.z1, b.z1);
	if (ox > 0 && oz == 0) return 2;
	if (oz > 0 && ox == 0) return 2;
	if (ox == 0 && oz == 0) return 1;
	return 0;
}

struct QtNeighbourStats {
	int edgeMissing = 0;      // an open edge neighbour that is not listed
	int listedNotTouching = 0;
	int listedClosed = 0;
	int listedTwice = 0;
	int edgeAsymmetric = 0;   // A lists edge neighbour B, B does not list A
	int cornerLinks = 0;
	int cornerAsymmetric = 0;
};

QtNeighbourStats QtCheckNeighbours(const std::vector<QtLeaf>& leaves) {
	QtNeighbourStats st;
	std::vector<int> byIndex;
	for (size_t i = 0; i < leaves.size(); ++i) {
		if (leaves[i].index >= byIndex.size()) byIndex.resize(leaves[i].index + 1, -1);
		byIndex[leaves[i].index] = int(i);
	}
	auto lists = [&](const QtLeaf& a, const QtLeaf& b) {
		return std::count(a.ngbs.begin(), a.ngbs.end(), int(b.index)) > 0;
	};
	const float inf = qtpfs::QTPFS_POSITIVE_INFINITY;
	for (const QtLeaf& a : leaves) {
		for (size_t i = 0; i < a.ngbs.size(); ++i) {
			const int id = a.ngbs[i];
			if (std::count(a.ngbs.begin(), a.ngbs.end(), id) != 1) ++st.listedTwice;
			if (id < 0 || size_t(id) >= byIndex.size() || byIndex[size_t(id)] < 0) { ++st.listedNotTouching; continue; }
			const QtLeaf& b = leaves[size_t(byIndex[size_t(id)])];
			const int touch = QtTouch(a, b);
			if (touch == 0) ++st.listedNotTouching;
			if (b.cost == inf) ++st.listedClosed;
			if (touch == 2 && a.cost != inf && !lists(b, a)) ++st.edgeAsymmetric;
			if (touch == 1) {
				++st.cornerLinks;
				if (a.cost != inf && !lists(b, a)) ++st.cornerAsymmetric;
			}
		}
		for (const QtLeaf& b : leaves) {
			if (&a == &b || b.cost == inf) continue;
			if (QtTouch(a, b) == 2 && !lists(a, b)) ++st.edgeMissing;
		}
	}
	return st;
}

std::string QtRectsAndCosts(const std::vector<QtLeaf>& leavesIn) {
	std::vector<QtLeaf> leaves = leavesIn;
	std::sort(leaves.begin(), leaves.end(), [](const QtLeaf& a, const QtLeaf& b) {
		return a.z1 != b.z1 ? a.z1 < b.z1 : a.x1 < b.x1;
	});
	std::string out;
	char line[96];
	for (const QtLeaf& l : leaves) {
		std::snprintf(line, sizeof line, "%d %d %d %d %08x\n", l.x1, l.z1, l.x2, l.z2, FloatBits(l.cost));
		out += line;
	}
	return out;
}

void QtDrain(qtpfs::NodeLayers& layers, int& frame, std::vector<qtpfs::NodeLayers::UpdatedRect>* rects = nullptr) {
	for (int i = 0; i < 4000 && layers.HasPendingUpdates(); ++i) {
		layers.Update(++frame);
		if (rects != nullptr) rects->insert(rects->end(), layers.GetUpdatedRects().begin(), layers.GetUpdatedRects().end());
	}
}

void TestQtpfsNodes() {
	using namespace qtpfs;
	const DefTable defs = LoadTestDefs();
	const int mapx = 128, mapy = 128;
	Map map = Map::Flat(mapx, mapy, 5.0f);
	const GameRules rules = RulesForMap(map);
	PathFinder pf;
	pf.Init(&map, &rules);

	NodeLayers layers;
	layers.Init(&map, &defs, &rules, &pf);
	CHECK(layers.Valid());
	CHECK(layers.GetNumLayers() == int(defs.moveDefs.size()));
	CHECK(layers.GetRootSize() == 64);
	CHECK(!layers.HasPendingUpdates());
	CHECK(layers.GetUpdatedRects().empty());

	// flat ground: speed mod 1 of at most 2 -> relative 0.5, stored as the
	// byte 127, so a node's speed mod is 127/255 and its cost 255/127
	const float flatSpeedMod = 127.0f / 255.0f;

	std::vector<std::string> flatDumps, flatRects;
	for (int layerNum = 0; layerNum < layers.GetNumLayers(); ++layerNum) {
		const NodeLayer& nl = layers.GetLayer(layerNum);
		CHECK(nl.GetNodelayer() == layerNum);
		CHECK(nl.GetRootNodeCount() == 4);
		CHECK(nl.GetRootMask() == 0xC0000000u);
		const std::vector<QtLeaf> leaves = QtLeaves(nl);
		CHECK(leaves.size() == 64);           // (128 / 16)^2
		CHECK(nl.GetNumLeafNodes() == leaves.size());
		CHECK(nl.GetNumOpenNodes() == leaves.size());
		CHECK(nl.GetNumClosedNodes() == 0);
		CHECK(QtLeavesTile(leaves, mapx, mapy));
		bool allOpen = true, sizeOk = true, costOk = true, lookupOk = true;
		for (const QtLeaf& l : leaves) {
			const INode* n = nl.GetPoolNode(l.index);
			allOpen = allOpen && n->AllSquaresAccessible() && !n->AllSquaresImpassable() && !n->IsExitOnly();
			// the needSplit rule: nothing stays wider than a damage quad
			sizeOk = sizeOk && (l.x2 - l.x1) <= int(QTPFS_MAP_DAMAGE_SIZE) && (l.z2 - l.z1) <= int(QTPFS_MAP_DAMAGE_SIZE);
			costOk = costOk && std::fabs(l.cost - 1.0f / flatSpeedMod) < 1e-4f;
			lookupOk = lookupOk && nl.GetNode(unsigned(l.x1), unsigned(l.z1)) == n && nl.GetNode(unsigned(l.x2 - 1), unsigned(l.z2 - 1)) == n;
		}
		CHECK(allOpen);
		CHECK(sizeOk);
		CHECK(costOk);
		CHECK(lookupOk);

		// roots take the first pool indices, row by row, and number themselves
		// in the top bits; children add (child + 1) << 3 * (MAX_DEPTH - depth)
		CHECK(INode::MaxDepth(nl.GetRootMask()) == 10);
		for (int i = 0; i < 4; ++i) {
			const INode* root = nl.GetPoolNode(unsigned(i));
			CHECK(root->GetIndex() == unsigned(i));
			CHECK(root->GetNodeNumber() == (unsigned(i) << 30));
			CHECK(root->xmin() == (i % 2) * 64 && root->zmin() == (i / 2) * 64 && root->xsize() == 64 && root->zsize() == 64);
			CHECK(root->GetDepth() == 0);
			CHECK(nl.GetRootNode(root->xmin() + 3, root->zmin() + 60) == root);
			const INode* tr = nl.GetPoolNode(root->GetChildBaseIndex() + NODE_IDX_TR);
			CHECK(tr->GetDepth() == 1);
			CHECK(tr->xmin() == root->xmin() + 32 && tr->zmin() == root->zmin());
			CHECK(tr->GetNodeNumber() == (unsigned(i) << 30) + (2u << 27));
		}
		// first root's first split takes indices 4..7, its TL child's 8..11
		CHECK(nl.GetPoolNode(0)->GetChildBaseIndex() == 4);
		CHECK(nl.GetPoolNode(4)->GetChildBaseIndex() == 8);
		CHECK(nl.GetMaxNodesAlloced() == 4 + 4 * (4 + 16));

		const QtNeighbourStats st = QtCheckNeighbours(leaves);
		CHECK(st.edgeMissing == 0);
		CHECK(st.listedNotTouching == 0);
		CHECK(st.listedClosed == 0);
		CHECK(st.listedTwice == 0);
		CHECK(st.edgeAsymmetric == 0);
		// Corner links are NOT symmetric in Recoil: a re-tesselated area links
		// its nodes to the diagonal nodes around it, but the nodes on that
		// rim only get their edge links redone. The initial build goes root
		// by root, so of the 4 directed links at each of the 13 leaf corners
		// lying on a root boundary, 2 are missing: 49 * 4 - 13 * 2.
		CHECK(st.cornerLinks == 170);
		CHECK(st.cornerAsymmetric == 26);

		// speed-mod info is scanned over the whole map at Init
		CHECK_NEAR(nl.GetMaxRelSpeedMod(), flatSpeedMod, 1e-5);
		CHECK_NEAR(nl.GetAvgRelSpeedMod(), flatSpeedMod, 1e-5);
		CHECK(layers.GetMaxSpeedModForLayer(layerNum) == nl.GetMaxRelSpeedMod());

		const std::string dump = nl.DumpLeaves();
		CHECK(size_t(std::count(dump.begin(), dump.end(), '\n')) == leaves.size());
		CHECK(dump.rfind("0 0 16 16 ", 0) == 0);
		flatDumps.push_back(dump);
		flatRects.push_back(QtRectsAndCosts(leaves));
	}

	// distances and transition points
	{
		const NodeLayer& nl = layers.GetLayer(0);
		const INode* a = nl.GetNode(0, 0);       // (0,0)-(16,16)
		const INode* b = nl.GetNode(16, 0);      // (16,0)-(32,16)
		const INode* c = nl.GetNode(16, 16);     // (16,16)-(32,32)
		CHECK(a->GetNeighborRelation(b) == REL_NGB_EDGE_R);
		CHECK(b->GetNeighborRelation(a) == REL_NGB_EDGE_L);
		CHECK(a->GetNeighborRelation(c) == (REL_NGB_EDGE_R | REL_NGB_EDGE_B));
		CHECK(a->GetDistance(b, NODE_DIST_MANHATTAN) == 128.0f);
		CHECK(a->GetDistance(c, NODE_DIST_MANHATTAN) == 256.0f);
		CHECK_NEAR(a->GetDistance(c, NODE_DIST_EUCLIDEAN), 181.019336, 1e-3);
		const float2 pe = a->GetNeighborEdgeTransitionPoint(b, Vec3(), 0.5f);
		CHECK(pe.x == 128.0f && pe.y == 64.0f);
		const float2 pc = a->GetNeighborEdgeTransitionPoint(c, Vec3(), 0.5f);
		CHECK(pc.x == 128.0f && pc.y == 128.0f);
		CHECK(a->GetRectangleRelation(SRectangle(2, 2, 5, 5)) == REL_RECT_INTERIOR_NODE);
		CHECK(a->GetRectangleRelation(SRectangle(16, 0, 20, 4)) == REL_RECT_EXTERIOR_NODE);
		CHECK(a->GetRectangleRelation(SRectangle(8, 8, 24, 24)) == REL_NODE_OVERLAPS_RECT);
		CHECK(a->GetRectangleRelation(SRectangle(-1, -1, 16, 16)) == REL_NODE_INTERIOR_RECT);
		// the stored netpoint is the transition point at alpha 0.5
		bool found = false;
		for (const auto& ngb : a->GetNeighbours()) {
			if (ngb.nodeId != int(b->GetIndex())) continue;
			found = true;
			CHECK(ngb.netpoints[0].x == pe.x && ngb.netpoints[0].y == pe.y);
		}
		CHECK(found);

		NodeLayer& mnl = layers.GetLayer(0);
		std::vector<INode*> tmp;
		CHECK(mnl.GetNearestNodeInArea(SRectangle(0, 0, 128, 128), int2{20, 20}, tmp) == c);
		CHECK(mnl.GetNodeThatEncasesPowerOfTwoArea(SRectangle(16, 16, 32, 32)) == c);
		CHECK(mnl.GetNodeThatEncasesPowerOfTwoArea(SRectangle(0, 0, 64, 64)) == mnl.GetPoolNode(0));
		mnl.GetNodesInArea(SRectangle(15, 15, 17, 17), tmp);
		CHECK(tmp.size() == 4);
	}

	// two Init runs give the same trees, indices, numbers and neighbour order
	{
		NodeLayers again;
		again.Init(&map, &defs, &rules, &pf);
		for (int layerNum = 0; layerNum < layers.GetNumLayers(); ++layerNum) {
			const std::vector<QtLeaf> a = QtLeaves(layers.GetLayer(layerNum));
			const std::vector<QtLeaf> b = QtLeaves(again.GetLayer(layerNum));
			bool same = a.size() == b.size();
			for (size_t i = 0; same && i < a.size(); ++i) {
				same = a[i].x1 == b[i].x1 && a[i].z1 == b[i].z1 && a[i].x2 == b[i].x2 && a[i].z2 == b[i].z2 &&
				       FloatBits(a[i].cost) == FloatBits(b[i].cost) && a[i].index == b[i].index &&
				       a[i].number == b[i].number && a[i].ngbs == b[i].ngbs;
			}
			CHECK(same);
			CHECK(again.GetLayer(layerNum).DumpLeaves() == flatDumps[size_t(layerNum)]);
		}
	}

	// a structure: 8x8 squares at (40..47, 42..49); with the footprints it
	// touches the four damage quads of (32..63, 32..63)
	const int bx = 40, bz = 42, bw = 8, bh = 8;
	int frame = 0;
	layers.Update(++frame);
	CHECK(layers.GetUpdatedRects().empty());

	pf.BlockSquares(bx, bz, bw, bh, +1);
	layers.TerrainChange(bx, bz, bx + bw, bz + bh);     // as Recoil's blocking map reports it
	CHECK(layers.HasPendingUpdates());
	CHECK(layers.GetNumQueuedUpdates() == 4 * layers.GetNumLayers());
	std::vector<NodeLayers::UpdatedRect> rects;
	layers.Update(++frame);
	// rate limit: ceil(queued / 128) quads per layer and frame
	CHECK(layers.GetUpdatedRects().size() == size_t(layers.GetNumLayers()));
	CHECK(layers.GetNumQueuedUpdates() == 3 * layers.GetNumLayers());
	rects = layers.GetUpdatedRects();
	QtDrain(layers, frame, &rects);
	CHECK(!layers.HasPendingUpdates());
	CHECK(frame == 5);
	CHECK(rects.size() == 4 * size_t(layers.GetNumLayers()));
	for (const auto& ur : rects) {
		CHECK(ur.rect.GetWidth() == 16 && ur.rect.GetHeight() == 16);
		CHECK(ur.rect.x1 % 16 == 0 && ur.rect.z1 % 16 == 0);
		CHECK(ur.rect.x1 >= 32 && ur.rect.x2 <= 64 && ur.rect.z1 >= 32 && ur.rect.z2 <= 64);
	}

	for (int layerNum = 0; layerNum < layers.GetNumLayers(); ++layerNum) {
		const NodeLayer& nl = layers.GetLayer(layerNum);
		const MoveDef& md = defs.moveDefs[size_t(layerNum)];
		const std::vector<QtLeaf> leaves = QtLeaves(nl);
		CHECK(QtLeavesTile(leaves, mapx, mapy));
		CHECK(nl.GetNumLeafNodes() == leaves.size());
		CHECK(nl.GetNumOpenNodes() + nl.GetNumClosedNodes() == leaves.size());

		// a square is closed when a unit centered there would overlap the
		// structure: centers within the footprint half-size of it
		int wrong = 0, closedSquares = 0, partial = 0;
		for (int z = 0; z < mapy; ++z) {
			for (int x = 0; x < mapx; ++x) {
				const bool expectClosed = x + md.xsizeh >= bx && x - md.xsizeh <= bx + bw - 1 &&
				                          z + md.zsizeh >= bz && z - md.zsizeh <= bz + bh - 1;
				const INode* n = nl.GetNode(unsigned(x), unsigned(z));
				closedSquares += expectClosed ? 1 : 0;
				if (n->AllSquaresImpassable() != expectClosed) ++wrong;
				if (!n->AllSquaresImpassable() && !n->AllSquaresAccessible()) ++partial;
			}
		}
		CHECK(wrong == 0);
		CHECK(partial == 0);
		CHECK(closedSquares == (bw + 2 * md.xsizeh) * (bh + 2 * md.zsizeh));
		unsigned closedLeaves = 0;
		for (const QtLeaf& l : leaves) closedLeaves += (l.cost == QTPFS_POSITIVE_INFINITY) ? 1 : 0;
		CHECK(closedLeaves > 0);
		CHECK(nl.GetNumClosedNodes() == closedLeaves);

		const QtNeighbourStats st = QtCheckNeighbours(leaves);
		CHECK(st.edgeMissing == 0);
		CHECK(st.listedNotTouching == 0);
		CHECK(st.listedClosed == 0);
		CHECK(st.listedTwice == 0);
		CHECK(st.edgeAsymmetric == 0);

		// the nearest-node query never returns a closed node
		NodeLayer& mnl = layers.GetLayer(layerNum);
		std::vector<INode*> tmp;
		const INode* near = mnl.GetNearestNodeInArea(SRectangle(32, 32, 64, 64), int2{44, 46}, tmp);
		CHECK(near != nullptr && !near->AllSquaresImpassable());
	}

	// removing it restores the flat tree
	pf.BlockSquares(bx, bz, bw, bh, -1);
	layers.TerrainChange(bx, bz, bx + bw, bz + bh);
	QtDrain(layers, frame);
	for (int layerNum = 0; layerNum < layers.GetNumLayers(); ++layerNum) {
		const NodeLayer& nl = layers.GetLayer(layerNum);
		const std::vector<QtLeaf> leaves = QtLeaves(nl);
		CHECK(QtRectsAndCosts(leaves) == flatRects[size_t(layerNum)]);
		CHECK(nl.GetNumOpenNodes() == 64 && nl.GetNumClosedNodes() == 0 && nl.GetNumLeafNodes() == 64);
		const QtNeighbourStats st = QtCheckNeighbours(leaves);
		CHECK(st.edgeMissing == 0 && st.listedNotTouching == 0 && st.listedTwice == 0 && st.edgeAsymmetric == 0);
	}

	// a quad whose squares did not change is not re-tesselated
	layers.TerrainChange(bx, bz, bx + bw, bz + bh);
	rects.clear();
	QtDrain(layers, frame, &rects);
	CHECK(rects.empty());

	// a feature blocks only the move classes that cannot crush it
	const int fx = 100, fz = 20;
	for (int z = fz; z < fz + 2; ++z)
		for (int x = fx; x < fx + 2; ++x) pf.SetFeatureCrush(x, z, 20.0f);
	layers.TerrainChange(fx, fz, fx + 2, fz + 2);
	QtDrain(layers, frame);
	CHECK(layers.GetLayer(0).GetNode(101, 21)->AllSquaresImpassable());       // bot, crushStrength 10
	CHECK(layers.GetLayer(0).GetNode(99, 19)->AllSquaresImpassable());        // footprint reaches it
	CHECK(!layers.GetLayer(0).GetNode(98, 21)->AllSquaresImpassable());
	CHECK(!layers.GetLayer(1).GetNode(101, 21)->AllSquaresImpassable());      // tank, crushStrength 30
	CHECK(QtRectsAndCosts(QtLeaves(layers.GetLayer(1))) == flatRects[1]);

	// The speed-mod info (heuristic scale of the search) is refreshed by a
	// sweep over the node pool in 900 per-frame slices; a sweep starts on the
	// first frame divisible by 900 and its result lands on the last slice.
	{
		const uint32_t meanBefore = FloatBits(layers.GetLayer(0).GetAvgRelSpeedMod());
		CHECK(frame < 898);
		while (frame < 1798) layers.Update(++frame);
		CHECK(FloatBits(layers.GetLayer(0).GetAvgRelSpeedMod()) == meanBefore);
		layers.Update(++frame);     // frame 1799: slice 899 of the sweep begun on frame 900
		CHECK(layers.GetLayer(0).GetAvgRelSpeedMod() < flatSpeedMod - 1e-3f);   // closed leaves count as 0
		CHECK_NEAR(layers.GetLayer(0).GetMaxRelSpeedMod(), flatSpeedMod, 1e-5);
		CHECK(layers.GetMaxSpeedModForLayer(0) == layers.GetLayer(0).GetMaxRelSpeedMod());
		// Recoil quirk, kept: the sweep counts every pool slot that looks like
		// a leaf, including slots freed by a merge that still hold their last
		// cost. The tank layer is flat and fully open again, yet its mean is
		// pulled down by the freed closed nodes of the removed structure.
		CHECK(layers.GetLayer(1).GetNumClosedNodes() == 0);
		CHECK(layers.GetLayer(1).GetAvgRelSpeedMod() < flatSpeedMod - 1e-3f);
		CHECK_NEAR(layers.GetLayer(1).GetMaxRelSpeedMod(), flatSpeedMod, 1e-5);
	}

	// maps Recoil's root tiling cannot cover are refused
	{
		Map odd = Map::Flat(48, 40, 5.0f);
		const GameRules oddRules = RulesForMap(odd);
		PathFinder oddPf;
		oddPf.Init(&odd, &oddRules);
		NodeLayers oddLayers;
		oddLayers.Init(&odd, &defs, &oddRules, &oddPf);
		CHECK(!oddLayers.Valid());
		oddLayers.TerrainChange(0, 0, 4, 4);
		oddLayers.Update(1);
		CHECK(!oddLayers.HasPendingUpdates());
	}
	// a non-square map: 192x64 gets 64-square roots, 3 in a row
	{
		Map wide = Map::Flat(192, 64, 5.0f);
		const GameRules wideRules = RulesForMap(wide);
		PathFinder widePf;
		widePf.Init(&wide, &wideRules);
		NodeLayers wideLayers;
		wideLayers.Init(&wide, &defs, &wideRules, &widePf);
		CHECK(wideLayers.Valid());
		const NodeLayer& nl = wideLayers.GetLayer(0);
		CHECK(nl.GetRootNodeCount() == 3);
		CHECK(QtLeavesTile(QtLeaves(nl), 192, 64));
		CHECK(nl.GetNode(191, 63)->xmax() == 192);
	}
}

// ---------------------------------------------------------------------------
// QTPFS search
// ---------------------------------------------------------------------------

// Samples every segment of a path at one-elmo steps and counts the samples
// that fall on a square holding a structure.
int QtBlockedSamples(const PathFinder& pf, const std::vector<Vec3>& pts) {
	int blocked = 0;
	for (size_t i = 0; i + 1 < pts.size(); ++i) {
		const Vec3 a = pts[i], b = pts[i + 1];
		const int steps = std::max(1, int(std::ceil(std::sqrt((b.x - a.x) * (b.x - a.x) + (b.z - a.z) * (b.z - a.z)))));
		for (int s = 0; s <= steps; ++s) {
			const float t = float(s) / float(steps);
			const float x = a.x + (b.x - a.x) * t, z = a.z + (b.z - a.z) * t;
			if (pf.BlockCount(int(x / SQUARE_SIZE), int(z / SQUARE_SIZE)) > 0) ++blocked;
		}
	}
	return blocked;
}

float QtPathLength(const std::vector<Vec3>& pts) {
	float len = 0.0f;
	for (size_t i = 0; i + 1 < pts.size(); ++i) len += pts[i].Distance2D(pts[i + 1]);
	return len;
}

bool QtSamePoints(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (FloatBits(a[i].x) != FloatBits(b[i].x) || FloatBits(a[i].y) != FloatBits(b[i].y) || FloatBits(a[i].z) != FloatBits(b[i].z)) return false;
	return true;
}

// PathManager::QueueSearch: a fresh two-point path for a request.
void QtNewPath(qtpfs::IPath& path, unsigned int id, int pathType, const Vec3& src, const Vec3& tgt, float radius, const qtpfs::PathOwner* owner) {
	path = qtpfs::IPath();
	path.SetID(id);
	path.SetRadius(radius);
	path.AllocPoints(2);
	path.AllocNodes(0);
	if (owner != nullptr) path.SetOwner(*owner);
	path.SetSourcePoint(src);
	path.SetTargetPoint(tgt);
	path.SetGoalPosition(tgt);
	path.SetPathType(pathType);
}

// PathManager::InitializeSearch + ExecuteSearch for one search, with the
// share-chain decisions made by the caller: `partialHead` is the head of the
// partial share chain to connect to (or nullptr).
bool QtExecuteSearch(const qtpfs::SearchContext& ctx, qtpfs::NodeLayer& nl, qtpfs::SearchThreadData& td,
                     qtpfs::PathSearch& search, qtpfs::IPath& path, qtpfs::IPath* partialHead) {
	search.SetID(path.GetID());
	search.SetPathType(path.GetPathType());
	search.SetGoalDistance(path.GetRadius());
	search.Initialize(&ctx, &nl, path.GetSourcePoint(), path.GetGoalPosition(), path.GetOwner());
	path.SetHash(search.GetHash());
	path.SetVirtualHash(search.GetPartialSearchHash());
	if (partialHead != nullptr) search.doPartialSearch = true;
	search.tryPathRepair &= !search.doPartialSearch;
	search.InitializeThread(&td, &path);
	if (search.doPartialSearch) {
		search.LoadPartialPath(partialHead);
	} else if (search.doPathRepair) {
		search.LoadRepairPath(&path);
	}
	if (search.Execute()) search.Finalize(&path);
	return search.PathWasFound();
}

void TestSearchQueueOrder() {
	// CPU-2 P10: the open list is a 4-ary heap of integer keys; its pops must be
	// std::priority_queue's with Recoil's functor (lowest priority, then index),
	// for ties, -0, infinities, denormals and duplicates too.
	using namespace qtpfs;
	std::priority_queue<SearchQueueNode, std::vector<SearchQueueNode>, ShouldMoveTowardsBottomOfPriorityQueue> ref;
	SearchPriorityQueue q;
	uint64_t s = 0x9E3779B97F4A7C15ull;
	auto next = [&]() { s = s * 6364136223846793005ull + 1442695040888963407ull; return uint32_t(s >> 33); };
	const float special[] = {0.0f, -0.0f, 1.0f, -1.0f, 1e-45f, -1e-45f, 3.0e38f, std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), 7.25f};
	int mismatches = 0;
	for (int op = 0; op < 400000; ++op) {
		const uint32_t r = next();
		if (r % 7 < 4 || ref.empty()) {
			float p;
			const uint32_t k = next();
			if (k % 4 == 0) p = special[k / 4 % 10];
			else if (k % 4 == 1) p = float(k % 64);           // many ties
			else { uint32_t b = next(); std::memcpy(&p, &b, sizeof p); if (p != p) p = float(b % 1000) * 0.5f; }
			const int index = int(next() % ((r & 1) ? 16u : 200000u));
			ref.emplace(index, p);
			q.emplace(index, p);
		} else {
			const SearchQueueNode a = ref.top(), b = q.top();
			if (a.nodeIndex != b.nodeIndex || !(a.heapPriority == b.heapPriority)) ++mismatches;
			ref.pop(); q.pop();
		}
		if (ref.size() != q.size()) ++mismatches;
		if (r % 100000 == 0) { while (!ref.empty()) ref.pop(); q.clear(); }
	}
	while (!ref.empty()) {
		const SearchQueueNode a = ref.top(), b = q.top();
		if (a.nodeIndex != b.nodeIndex || !(a.heapPriority == b.heapPriority)) ++mismatches;
		ref.pop(); q.pop();
	}
	CHECK(mismatches == 0);
	CHECK(q.empty());
}

void TestQtpfsPoolNumbers() {
	// MEM-2: the pool's free numbers are kept as a counter of never-used ones
	// plus the freed ones, not as Recoil's stack of all POOL_TOTAL_SIZE
	// (nodeIndcs). The numbers handed out must be the stack's, in its order.
	using namespace qtpfs;
	const DefTable defs = LoadTestDefs();
	Map map = Map::Flat(128, 128, 5.0f);
	const GameRules rules = RulesForMap(map);
	PathFinder pf;
	pf.Init(&map, &rules);

	NodeLayer nl;
	nl.Init(0, &map, &defs.moveDefs[0], &rules, &pf);
	std::vector<unsigned int> stack(POOL_TOTAL_SIZE);   // Recoil's nodeIndcs
	for (unsigned int i = 0; i < POOL_TOTAL_SIZE; i++) stack[i] = POOL_TOTAL_SIZE - 1 - i;
	std::vector<unsigned int> live;
	uint64_t r = 12345;
	bool same = true, countSame = true;
	for (int step = 0; step < 200000; ++step) {
		r = r * 6364136223846793005ull + 1442695040888963407ull;
		const bool alloc = live.empty() || (r >> 40) % 5 < 3;
		if (alloc) {
			const unsigned int want = stack.back();
			stack.pop_back();
			const unsigned int got = nl.AllocPoolNode(nullptr, 0, 0, 0, 16, 16);
			same = same && got == want && nl.GetPoolNode(got)->GetIndex() == want;
			live.push_back(got);
		} else {
			const size_t k = size_t((r >> 20) % live.size());
			const unsigned int idx = live[k];
			live[k] = live.back();
			live.pop_back();
			stack.push_back(idx);
			nl.FreePoolNode(idx);
		}
		countSame = countSame && nl.GetNodeCount() == int(POOL_TOTAL_SIZE - stack.size());
	}
	CHECK(same);
	CHECK(countSame);
	CHECK(nl.GetMaxNodesAlloced() > 4096);   // more than one chunk was used

	// the pool runs dry as Recoil's does: -1u once all numbers are out
	NodeLayer full;
	full.Init(0, &map, &defs.moveDefs[0], &rules, &pf);
	bool allGiven = true;
	for (unsigned int i = 0; i < POOL_TOTAL_SIZE; i++) allGiven = allGiven && full.AllocPoolNode(nullptr, 0, 0, 0, 16, 16) == i;
	CHECK(allGiven);
	CHECK(full.AllocPoolNode(nullptr, 0, 0, 0, 16, 16) == -1u);
	full.FreePoolNode(77);
	CHECK(full.AllocPoolNode(nullptr, 0, 0, 0, 16, 16) == 77u);
	CHECK(full.GetNodeCount() == int(POOL_TOTAL_SIZE));

	// one exit-only map for all layers: marking a square shows in every layer
	NodeLayers layers;
	layers.Init(&map, &defs, &rules, &pf);
	bool noneBefore = true, allAfter = true, noneAgain = true;
	for (int i = 0; i < layers.GetNumLayers(); ++i) noneBefore = noneBefore && !layers.GetLayer(i).IsInExitOnly(40, 40);
	// (IsInExitOnly samples every second square of a footprint: mark a 2 x 2 block)
	const auto mark = [&layers](bool on) { for (int z = 40; z < 42; ++z) for (int x = 40; x < 42; ++x) layers.SetExitOnlySquare(x, z, on); };
	mark(true);
	for (int i = 0; i < layers.GetNumLayers(); ++i) allAfter = allAfter && layers.GetLayer(i).IsInExitOnly(40, 40);
	mark(false);
	for (int i = 0; i < layers.GetNumLayers(); ++i) noneAgain = noneAgain && !layers.GetLayer(i).IsInExitOnly(40, 40);
	CHECK(noneBefore);
	CHECK(allAfter);
	CHECK(noneAgain);
	// a new Init starts without exit-only squares, as new layers do in Recoil
	mark(true);
	layers.Init(&map, &defs, &rules, &pf);
	bool clearAfterInit = true;
	for (int i = 0; i < layers.GetNumLayers(); ++i) clearAfterInit = clearAfterInit && !layers.GetLayer(i).IsInExitOnly(40, 40);
	CHECK(clearAfterInit);
}

void TestQtpfsSearch() {
	using namespace qtpfs;
	const DefTable defs = LoadTestDefs();
	const int mapx = 128, mapy = 128;
	Map map = Map::Flat(mapx, mapy, 5.0f);
	const GameRules rules = RulesForMap(map);

	// --- the open queue: lowest priority first, equal priorities by node index
	{
		SearchPriorityQueue q;
		q.emplace(5, 1.0f);
		q.emplace(3, 1.0f);
		q.emplace(9, 0.5f);
		q.emplace(1, 1.0f);
		q.emplace(7, 2.0f);
		q.emplace(3, 0.75f);                 // a node queued again with a better cost
		q.emplace(4, 1.0f);
		const int wantIdx[] = {9, 3, 1, 3, 4, 5, 7};
		const float wantPri[] = {0.5f, 0.75f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f};
		bool orderOk = true;
		for (int i = 0; i < 7; ++i) {
			orderOk = orderOk && !q.empty() && q.top().nodeIndex == wantIdx[i] && q.top().heapPriority == wantPri[i];
			if (!q.empty()) q.pop();
		}
		CHECK(orderOk);
		CHECK(q.empty());
		q.emplace(2, 1.0f);
		q.clear();
		CHECK(q.empty());
	}

	// --- SearchNode copy semantics and SparseData generations
	{
		SearchNode a(7);
		a.SetPathCosts(2.0f, 3.0f);
		a.SetStepIndex(4);
		a.SetNeighborEdgeTransitionPoint({1.0f, 2.0f});
		CHECK(a.GetHeapPriority() == 5.0f);
		const SearchNode b(a);                 // costs, step index and net point are not copied
		CHECK(b.GetIndex() == 7 && b.GetPathCost(NODE_PATH_COST_G) == QTPFS_POSITIVE_INFINITY);
		CHECK(b.GetStepIndex() == 0 && b.GetNeighborEdgeTransitionPoint().x == 0.0f);

		SearchThreadData td;
		td.Init(100, 10);
		auto& nodes = td.allSearchedNodes[SearchThreadData::SEARCH_FORWARD];
		CHECK(!nodes.isSet(42));
		SearchNode* first = &nodes.InsertINode(42);
		first->SetStepIndex(9);
		for (int i = 100; i < 3000; ++i) nodes.InsertINodeIfNotPresent(i);   // spans chunks
		CHECK(&nodes[42] == first && nodes[42].GetStepIndex() == 9);         // addresses are stable
		CHECK(&nodes.InsertINodeIfNotPresent(42) == first);
		td.Init(100, 10);                      // next search: everything forgotten
		CHECK(!nodes.isSet(42) && !nodes.isSet(100));
		CHECK(nodes.InsertINode(42).GetStepIndex() == 0);
	}

	// --- open flat map
	{
		PathFinder pf;
		pf.Init(&map, &rules);
		NodeLayers layers;
		layers.Init(&map, &defs, &rules, &pf);
		NodeLayer& nl = layers.GetLayer(0);
		SearchContext ctx;
		ctx.map = &map; ctx.defs = &defs; ctx.rules = &rules; ctx.blocking = &pf;
		SearchThreadData td;

		const Vec3 src(100.0f, 0.0f, 100.0f), tgt(900.0f, 0.0f, 700.0f);
		IPath path;
		CHECK(ExecuteImmediate(ctx, nl, td, src, tgt, 8.0f, path));
		// as in Recoil, a full path is flagged partial too (havePartPath is
		// "the search got anywhere"); IsFullPath() is what tells them apart
		CHECK(path.IsFullPath() && path.IsPartialPath() && !path.IsRawPath());
		CHECK(path.NumPoints() >= 3);
		CHECK(path.GetSourcePoint().Same(src));
		CHECK(path.GetTargetPoint().Distance2D(tgt) <= 8.0f + 0.01f);
		CHECK(path.GetGoalPosition().Same(tgt));
		const float straight = src.Distance2D(tgt);
		const float len = QtPathLength(path.GetPoints());
		CHECK(len >= straight - 8.0f - 0.01f && len <= straight * 1.2f);
		bool inMap = true, flat = true, progress = true;
		for (unsigned int i = 0; i < path.NumPoints(); ++i) {
			const Vec3& p = path.GetPoint(i);
			inMap = inMap && p.x >= 0.0f && p.z >= 0.0f && p.x <= float(mapx * SQUARE_SIZE) && p.z <= float(mapy * SQUARE_SIZE);
			flat = flat && p.y == 0.0f;
			if (i > 0) progress = progress && p.Distance2D(tgt) < path.GetPoint(i - 1).Distance2D(tgt);
		}
		CHECK(inMap && flat && progress);
		// the node list: one more node than transition points, each a leaf that exists
		CHECK(path.GetNodeList().size() + 1 >= path.NumPoints() - 1);
		CHECK(path.IsBoundingBoxOverriden());
		CHECK(path.GetNextPointIndex() == 0 && path.GetRepathTriggerIndex() == 0);
		CHECK(path.GetHash() != BAD_HASH && path.GetVirtualHash() != BAD_HASH);   // immediate searches allow sharing hashes
		std::printf("qtpfs search: open path %u points, %zu nodes, length %.1f (straight %.1f)\n",
		            path.NumPoints(), path.GetNodeList().size(), double(len), double(straight));

		// same request again, and once more with fresh search memory: identical
		IPath again, fresh;
		CHECK(ExecuteImmediate(ctx, nl, td, src, tgt, 8.0f, again));
		SearchThreadData td2;
		CHECK(ExecuteImmediate(ctx, nl, td2, src, tgt, 8.0f, fresh));
		CHECK(QtSamePoints(path.GetPoints(), again.GetPoints()));
		CHECK(QtSamePoints(path.GetPoints(), fresh.GetPoints()));
		CHECK(path.CalculateHash() == fresh.CalculateHash());

		// source and target in the same leaf: two points, no nodes
		IPath shortPath;
		CHECK(ExecuteImmediate(ctx, nl, td, Vec3(20.0f, 0.0f, 20.0f), Vec3(60.0f, 3.0f, 50.0f), 8.0f, shortPath));
		CHECK(shortPath.IsFullPath() && shortPath.NumPoints() == 2 && shortPath.GetNodeList().empty());
		CHECK(shortPath.GetTargetPoint().Same(Vec3(60.0f, 0.0f, 50.0f)));
		CHECK(!shortPath.IsBoundingBoxOverriden());

		// off-map points are clamped into the map (float3::ClampInBounds)
		IPath clamped;
		CHECK(ExecuteImmediate(ctx, nl, td, Vec3(-50.0f, 0.0f, 300.0f), Vec3(5000.0f, 0.0f, 300.0f), 8.0f, clamped));
		CHECK(clamped.GetSourcePoint().x == 0.0f && clamped.GetGoalPosition().x == map.MaxX());

		// raw search: a clear straight line, owned searches only
		int2 nearest;
		CHECK(DoRawSearch(ctx, nl, src, tgt, 8.0f, true, true, false, nullptr, nullptr, &nearest));
		const PathOwner owner{17, 0};
		IPath rawPath;
		QtNewPath(rawPath, 5, 0, src, tgt, 8.0f, &owner);
		PathSearch rawSearch(PATH_SEARCH_ASTAR);
		rawSearch.rawPathCheck = true;
		CHECK(QtExecuteSearch(ctx, nl, td, rawSearch, rawPath, nullptr));
		CHECK(rawPath.IsRawPath() && rawPath.IsFullPath() && rawPath.NumPoints() == 2);
		CHECK(rawPath.GetSourcePoint().Same(src) && rawPath.GetTargetPoint().Distance2D(tgt) <= 8.0f);
		CHECK(rawPath.GetHash() == BAD_HASH && rawPath.GetVirtualHash() == BAD_HASH);

		// an owned search: sharable hashes, and a second unit close by reuses the path
		IPath head;
		QtNewPath(head, 6, 0, src, tgt, 8.0f, &owner);
		PathSearch headSearch(PATH_SEARCH_ASTAR);
		headSearch.allowPartialSearch = true;
		CHECK(QtExecuteSearch(ctx, nl, td, headSearch, head, nullptr));
		CHECK(head.IsFullPath() && QtSamePoints(head.GetPoints(), path.GetPoints()));
		CHECK(head.GetHash() != BAD_HASH && head.GetVirtualHash() != BAD_HASH);

		const PathOwner owner2{18, 0};
		const Vec3 src2(110.0f, 0.0f, 90.0f);              // same leaf as src
		IPath shared;
		QtNewPath(shared, 7, 0, src2, tgt, 8.0f, &owner2);
		PathSearch sharedSearch(PATH_SEARCH_ASTAR);
		sharedSearch.allowPartialSearch = true;
		sharedSearch.Initialize(&ctx, &nl, shared.GetSourcePoint(), shared.GetGoalPosition(), shared.GetOwner());
		CHECK(sharedSearch.GetHash() == head.GetHash());   // same source quad, same target leaf
		CHECK(sharedSearch.SharedFinalize(&head, &shared));
		CHECK(sharedSearch.PathWasFound() && shared.IsFullPath());
		CHECK(shared.NumPoints() == head.NumPoints() && shared.GetNodeList().size() == head.GetNodeList().size());
		CHECK(shared.GetSourcePoint().Same(src2) && shared.GetTargetPoint().Same(head.GetTargetPoint()));

		// a unit further away connects to the head's path with a partial search
		const PathOwner owner3{19, 0};
		const Vec3 src3(100.0f, 0.0f, 420.0f);
		IPath part;
		QtNewPath(part, 8, 0, src3, tgt, 8.0f, &owner3);
		PathSearch partSearch(PATH_SEARCH_ASTAR);
		partSearch.allowPartialSearch = true;
		const bool partFound = QtExecuteSearch(ctx, nl, td, partSearch, part, &head);
		CHECK(partFound || partSearch.rejectPartialSearch);
		std::printf("qtpfs search: partial search found=%d rejected=%d points=%u\n",
		            int(partFound), int(partSearch.rejectPartialSearch), part.NumPoints());
		if (partFound) {
			CHECK(part.IsFullPath());
			CHECK(part.GetSourcePoint().Same(src3));
			CHECK(part.GetTargetPoint().Distance2D(tgt) <= 8.0f + 0.01f);
			CHECK(QtPathLength(part.GetPoints()) <= src3.Distance2D(tgt) * 1.5f);
		}

		// path repair: the owner moved on; the tail of the old path is kept
		if (head.GetGoodNodeCount() >= 4) {
			IPath repaired = head;
			const unsigned int cleanId = 2;
			repaired.SetFirstNodeIdOfCleanPath(cleanId);
			const Vec3 pos = Mix(head.GetPoint(0), head.GetPoint(1), 0.5f);
			repaired.SetSourcePoint(pos);
			PathSearch repairSearch(PATH_SEARCH_ASTAR);
			repairSearch.tryPathRepair = true;
			const bool repairFound = QtExecuteSearch(ctx, nl, td, repairSearch, repaired, nullptr);
			std::printf("qtpfs search: repair doPathRepair=%d found=%d waiting=%d points=%u (was %u)\n",
			            int(repairSearch.doPathRepair), int(repairFound), int(repairSearch.pathRequestWaiting),
			            repaired.NumPoints(), head.NumPoints());
			CHECK(repairSearch.doPathRepair);
			CHECK(repairFound || repairSearch.pathRequestWaiting);
			if (repairFound) {
				CHECK(repaired.IsFullPath());
				CHECK(repaired.GetSourcePoint().Same(pos));
				CHECK(repaired.GetTargetPoint().Same(head.GetTargetPoint()));
				CHECK(repaired.GetFirstNodeIdOfCleanPath() == 0);
			}
		}
	}

	// --- a wall with a gap at the bottom
	{
		PathFinder pf;
		pf.Init(&map, &rules);
		pf.BlockSquares(60, 0, 4, 100, +1);
		NodeLayers layers;
		layers.Init(&map, &defs, &rules, &pf);
		SearchContext ctx;
		ctx.map = &map; ctx.defs = &defs; ctx.rules = &rules; ctx.blocking = &pf;
		SearchThreadData td;

		for (int layerNum = 0; layerNum < layers.GetNumLayers(); ++layerNum) {
			NodeLayer& nl = layers.GetLayer(layerNum);
			const Vec3 src(200.0f, 0.0f, 200.0f), tgt(800.0f, 0.0f, 200.0f);
			IPath path;
			CHECK(ExecuteImmediate(ctx, nl, td, src, tgt, 8.0f, path));
			CHECK(path.IsFullPath());
			CHECK(path.GetSourcePoint().Same(src));
			CHECK(path.GetTargetPoint().Distance2D(tgt) <= 8.0f + 0.01f);
			CHECK(QtBlockedSamples(pf, path.GetPoints()) == 0);
			float maxZ = 0.0f;
			for (const Vec3& p : path.GetPoints()) maxZ = std::max(maxZ, p.z);
			CHECK(maxZ >= 100.0f * SQUARE_SIZE);                       // went around the end of the wall
			const float detour = src.Distance2D(Vec3(496.0f, 0.0f, 800.0f)) + Vec3(496.0f, 0.0f, 800.0f).Distance2D(tgt);
			CHECK(QtPathLength(path.GetPoints()) >= detour - 64.0f && QtPathLength(path.GetPoints()) <= detour * 1.3f);
			std::printf("qtpfs search: wall layer %d: %u points, length %.1f (taut %.1f)\n", layerNum, path.NumPoints(),
			            double(QtPathLength(path.GetPoints())), double(detour));

			IPath again;
			CHECK(ExecuteImmediate(ctx, nl, td, src, tgt, 8.0f, again));
			CHECK(QtSamePoints(path.GetPoints(), again.GetPoints()));

			// the straight line is blocked: the raw search fails
			CHECK(!DoRawSearch(ctx, nl, src, tgt, 8.0f, true, true, false, nullptr, nullptr, nullptr));

			// a goal on a blocked square: Recoil paths to the nearest open node and
			// reports that as a PARTIAL path (badGoal), never as a full one
			const Vec3 inWall(62.0f * SQUARE_SIZE, 0.0f, 40.0f * SQUARE_SIZE);
			IPath bad;
			CHECK(ExecuteImmediate(ctx, nl, td, src, inWall, 8.0f, bad));
			CHECK(!bad.IsFullPath() && bad.IsPartialPath());
			CHECK(bad.GetGoalPosition().Same(inWall));
			CHECK(QtBlockedSamples(pf, bad.GetPoints()) == 0);
			CHECK(bad.GetTargetPoint().Distance2D(inWall) <= 6.0f * SQUARE_SIZE);
		}
	}

	// --- a goal inside a closed ring of walls: not reachable
	{
		PathFinder pf;
		pf.Init(&map, &rules);
		pf.BlockSquares(84, 84, 32, 4, +1);
		pf.BlockSquares(84, 112, 32, 4, +1);
		pf.BlockSquares(84, 84, 4, 32, +1);
		pf.BlockSquares(112, 84, 4, 32, +1);
		NodeLayers layers;
		layers.Init(&map, &defs, &rules, &pf);
		NodeLayer& nl = layers.GetLayer(0);
		SearchContext ctx;
		ctx.map = &map; ctx.defs = &defs; ctx.rules = &rules; ctx.blocking = &pf;
		SearchThreadData td;

		// Recoil does not report "not found" here: the search returns the path to
		// the reachable node nearest the goal as a partial path.
		const Vec3 src(100.0f, 0.0f, 100.0f), tgt(100.0f * SQUARE_SIZE, 0.0f, 100.0f * SQUARE_SIZE);
		IPath path;
		CHECK(ExecuteImmediate(ctx, nl, td, src, tgt, 8.0f, path));
		CHECK(!path.IsFullPath() && path.IsPartialPath());
		CHECK(path.GetSourcePoint().Same(src));
		CHECK(path.GetGoalPosition().Same(tgt));
		CHECK(QtBlockedSamples(pf, path.GetPoints()) == 0);
		const Vec3 end = path.GetTargetPoint();
		const bool endOutsideRing = end.x <= 84.0f * SQUARE_SIZE || end.z <= 84.0f * SQUARE_SIZE ||
		                            end.x >= 116.0f * SQUARE_SIZE || end.z >= 116.0f * SQUARE_SIZE;
		CHECK(endOutsideRing);
		CHECK(end.Distance2D(tgt) < src.Distance2D(tgt) * 0.5f);     // but as near as it gets
		std::printf("qtpfs search: enclosed goal: partial path of %u points ends %.1f from the goal\n",
		            path.NumPoints(), double(end.Distance2D(tgt)));

		IPath again;
		CHECK(ExecuteImmediate(ctx, nl, td, src, tgt, 8.0f, again));
		CHECK(QtSamePoints(path.GetPoints(), again.GetPoints()));

		// from inside the ring the goal is reachable
		IPath inside;
		CHECK(ExecuteImmediate(ctx, nl, td, Vec3(92.0f * SQUARE_SIZE, 0.0f, 108.0f * SQUARE_SIZE), tgt, 8.0f, inside));
		CHECK(inside.IsFullPath());

		// an owned search to the same goal gets a repath trigger index when the
		// partial path is long enough (qtRefreshPathMinDist)
		const PathOwner owner{3, 0};
		IPath owned;
		QtNewPath(owned, 9, 0, src, tgt, 8.0f, &owner);
		PathSearch ownedSearch(PATH_SEARCH_ASTAR);
		ownedSearch.allowPartialSearch = true;
		CHECK(QtExecuteSearch(ctx, nl, td, ownedSearch, owned, nullptr));
		CHECK(!owned.IsFullPath() && owned.IsPartialPath());
		CHECK(owned.GetRepathTriggerIndex() < owned.NumPoints());
		std::printf("qtpfs search: owned partial path: %u points, repath trigger index %u\n",
		            owned.NumPoints(), owned.GetRepathTriggerIndex());
	}
}

}  // namespace

// The path manager on its own: request timing, temporary waypoints, shared
// routes, delayed deletes, routes the map changes under, id recycling.
namespace {

struct TestOwners : qtpfs::PathOwnerSource {
	std::map<int, qtpfs::OwnerInfo> units;
	bool GetOwnerInfo(int ownerId, qtpfs::OwnerInfo& out) const override {
		const auto it = units.find(ownerId);
		if (it == units.end()) return false;
		out = it->second;
		return true;
	}
	void Put(int id, const Vec3& pos) { units[id].pos = pos; units[id].team = 0; }
};

struct ManagerWorld {
	DefTable defs = LoadTestDefs();
	Map map = Map::Flat(128, 128, 5.0f);
	GameRules rules = RulesForMap(map);
	PathFinder pf;
	qtpfs::NodeLayers layers;
	TestOwners owners;
	qtpfs::PathManager pm;
	int frame = 0;

	ManagerWorld() {
		pf.Init(&map, &rules);
		layers.Init(&map, &defs, &rules, &pf);
		pm.Init(&layers, &map, &defs, &rules, &pf, &owners);
	}
	// a wall across the map at x = 60..63 squares, open at z = 100..107
	void BuildWall() {
		for (int z = 0; z < 128; ++z) {
			if (z >= 100 && z < 108) continue;
			pf.BlockSquares(60, z, 4, 1, +1);
		}
		layers.TerrainChange(60, 0, 64, 128);
	}
	void Update() { pm.SetFrameNum(frame); pm.Update(frame); ++frame; }
	unsigned Request(int owner, const Vec3& from, const Vec3& to) {
		owners.Put(owner, from);
		const qtpfs::PathOwner o{owner, 0};
		pm.SetFrameNum(frame);
		return pm.RequestPath(&o, 0, from, to, 8.0f, true);
	}
	uint64_t Hash() const {
		StateSink sink;
		pm.HashState(sink);
		return sink.Finish();
	}
};

// One scripted session; returns a digest of the manager's state after every step.
std::vector<uint64_t> ManagerScript() {
	ManagerWorld w;
	std::vector<uint64_t> out;
	w.BuildWall();
	w.layers.PostFinalizeRefresh();
	const Vec3 tgt(900.0f, 0.0f, 300.0f);
	std::vector<unsigned> ids;
	for (int i = 0; i < 6; ++i) ids.push_back(w.Request(10 + i, Vec3(100.0f + 3.0f * float(i % 2), 0.0f, 100.0f + 150.0f * float(i / 2)), tgt));
	for (int f = 0; f < 80; ++f) {
		if (f == 5) w.pm.DeletePath(ids[1]);
		if (f == 7) ids.push_back(w.Request(20, Vec3(100.0f, 0.0f, 100.0f), tgt));
		if (f == 12) w.pm.DeletePath(ids[0], true);
		if (f == 20) { w.pf.BlockSquares(30, 0, 2, 60, +1); w.layers.TerrainChange(30, 0, 32, 60); }
		if (f == 40) ids.push_back(w.Request(21, Vec3(120.0f, 0.0f, 500.0f), tgt));
		w.Update();
		out.push_back(w.Hash());
	}
	return out;
}

}  // namespace

void TestQtpfsManager() {
	using namespace qtpfs;

	// --- the registry: entt's storage order
	{
		Registry r;
		const entity e0 = r.create(), e1 = r.create(), e2 = r.create(), e3 = r.create();
		CHECK(e0 == 0 && e3 == 3 && r.alive() == 4);
		for (entity e : {e0, e1, e2, e3}) r.emplace(e, Registry::C_PathIsDirty);
		r.remove(e1, Registry::C_PathIsDirty);              // swap and pop: the last one fills the hole
		const auto& packed = r.pool(Registry::C_PathIsDirty).packed;
		CHECK(packed.size() == 3 && packed[0] == e0 && packed[1] == e3 && packed[2] == e2);
		CHECK(!r.all_of(e1, Registry::C_PathIsDirty) && r.all_of(e3, Registry::C_PathIsDirty));

		// ids are recycled last-freed-first with the next version
		r.destroy(e2);
		r.destroy(e0);
		CHECK(!r.valid(e2) && !r.valid(e0) && r.alive() == 2);
		const entity n0 = r.create(), n2 = r.create();
		CHECK(n0 == (entity(1) << 20 | 0) && n2 == (entity(1) << 20 | 2));
		CHECK(r.valid(n0) && !r.valid(e0) && !r.all_of(n0, Registry::C_PathIsDirty));
		CHECK(r.create() == 4);
		// versions wrap after 6 (7 is entt's tombstone)
		entity v = n2;
		for (int i = 0; i < 6; ++i) { r.destroy(v); v = r.create(); }
		CHECK(v == 2);

		// the owning group <PathSearch, ProcessPath>: members sit at the front
		// of the PathSearch pool in the order they joined
		Registry g;
		entity s[5];
		for (entity& e : s) { e = g.create(); g.emplace(e, Registry::C_PathSearch); }
		g.emplace(s[3], Registry::C_ProcessPath);
		g.emplace(s[1], Registry::C_ProcessPath);
		const auto& gp = g.pool(Registry::C_PathSearch).packed;
		CHECK(g.group_size() == 2 && gp[0] == s[3] && gp[1] == s[1]);
		CHECK(gp[2] == s[2] && gp[3] == s[0] && gp[4] == s[4]);
		g.destroy(s[3]);                                     // leaves the group, then swap and pop
		CHECK(g.group_size() == 1 && gp.size() == 4 && gp[0] == s[1] && gp[1] == s[4]);
	}

	const Vec3 src(100.0f, 0.0f, 100.0f), tgt(900.0f, 0.0f, 300.0f);

	// --- open ground: temporary waypoints, then the straight line one Update later
	{
		ManagerWorld w;
		const unsigned id = w.Request(1, src, tgt);
		CHECK(id == 1);                                      // entity 0 is the manager's own
		CHECK(w.pm.PathIsTemp(id) && w.pm.PathHasSearch(id));
		const PathOwner o{1, 0};
		const Vec3 t0 = w.pm.NextWayPoint(&o, id, 0, src, 10.0f, true);
		CHECK(t0.y == -1.0f);
		CHECK_NEAR(t0.Distance2D(src), 8.0f, 1e-3f);         // SQUARE_SIZE toward the target
		CHECK_NEAR((t0.x - src.x) * (tgt.z - src.z) - (t0.z - src.z) * (tgt.x - src.x), 0.0f, 1e-2f);
		const Vec3 t1 = w.pm.NextWayPoint(&o, id, 0, t0, 10.0f, true);
		CHECK(t1.y == -1.0f && t1.Distance2D(src) > 15.0f);
		CHECK(w.pm.NextWayPoint(&o, id, 0, src, 10.0f, false).x == -1.0f);   // synced path, unsynced caller
		CHECK(w.pm.NextWayPoint(&o, 999, 0, src, 10.0f, true).x == -1.0f);   // no such path
		std::vector<Vec3> pts; std::vector<int> starts;
		w.pm.GetPathWayPoints(id, pts, starts);
		CHECK(pts.size() == 2 && pts[0].Same(src) && pts[1].Same(tgt));

		w.Update();
		CHECK(!w.pm.PathIsTemp(id) && !w.pm.PathHasSearch(id));
		const IPath* path = w.pm.FindPath(id);
		CHECK(path != nullptr && path->IsRawPath() && path->NumPoints() == 2 && path->IsFullPath());
		CHECK(w.pm.NumSearches() == 0);
		CHECK(w.pm.NextWayPoint(&o, id, 0, t1, 10.0f, true).Same(tgt));
		CHECK(w.pm.NextWayPoint(&o, id, 0, tgt, 10.0f, true).Same(tgt));    // stays on the last point
		CHECK(!w.pm.CurrentWaypointIsUnreachable(id));
		CHECK(!w.pm.PathUpdated(id));

		// a request nobody owns skips the straight-line check and is searched
		const unsigned ownerless = w.pm.RequestPath(nullptr, 0, src, tgt, 8.0f, true);
		CHECK(ownerless != 0 && w.pm.PathIsTemp(ownerless));
		w.Update();
		CHECK(w.pm.PathIsTemp(ownerless));                   // searched, result not applied yet
		w.Update();
		CHECK(!w.pm.PathIsTemp(ownerless) && !w.pm.FindPath(ownerless)->IsRawPath());
		// unsynced and immediate requests are not the manager's (ExecuteImmediate)
		CHECK(w.pm.RequestPath(nullptr, 0, src, tgt, 8.0f, false) == 0);
		CHECK(w.pm.RequestPath(nullptr, 0, src, tgt, 8.0f, true, true) == 0);
	}

	// --- a wall in the way: the searched route arrives two Updates after the request
	{
		ManagerWorld w;
		w.BuildWall();
		w.layers.PostFinalizeRefresh();
		const unsigned id = w.Request(1, src, tgt);
		w.Update();
		// the straight line failed; the search ran but its result is applied by the next Update
		CHECK(w.pm.PathIsTemp(id) && w.pm.PathHasSearch(id) && w.pm.NumSearches() == 1);
		const PathOwner o{1, 0};
		CHECK(w.pm.NextWayPoint(&o, id, 0, src, 10.0f, true).y == -1.0f);
		w.Update();
		CHECK(!w.pm.PathIsTemp(id) && !w.pm.PathHasSearch(id) && w.pm.NumSearches() == 0);
		const IPath* path = w.pm.FindPath(id);
		CHECK(path != nullptr && !path->IsRawPath() && path->IsFullPath() && path->NumPoints() > 2);
		bool throughGap = false, throughWall = false;
		for (unsigned n = 0; n + 1 < path->NumPoints(); ++n) {
			const Vec3 a = path->GetPoint(n), b = path->GetPoint(n + 1);
			if ((a.x < 496.0f) == (b.x < 496.0f)) continue;
			const float z = a.z + (b.z - a.z) * ((496.0f - a.x) / (b.x - a.x));
			if (z >= 800.0f && z <= 864.0f) throughGap = true; else throughWall = true;
		}
		CHECK(throughGap && !throughWall);
		CHECK(path->GetTargetPoint().Distance2D(tgt) <= 8.01f);

		// following it: the first call picks the point after the one the unit is at
		const Vec3 w0 = w.pm.NextWayPoint(&o, id, 0, src, 10.0f, true);
		CHECK(w0.y != -1.0f && w0.Same(path->GetPoint(1)));
		CHECK(w.pm.NextWayPoint(&o, id, 0, w0, 10.0f, true).Same(path->GetPoint(2)));
	}

	// --- two owners in the same start quad going to the same place share one search
	{
		ManagerWorld w;
		w.BuildWall();
		w.layers.PostFinalizeRefresh();
		const Vec3 srcB(103.0f, 0.0f, 101.0f);
		const unsigned a = w.Request(1, src, tgt);
		const unsigned b = w.Request(2, srcB, tgt);
		w.Update();
		CHECK(w.pm.PathIsTemp(a) && w.pm.PathIsTemp(b));
		w.Update();
		// one of them headed the share chain and was searched; the other waited for it
		const unsigned head = w.pm.PathIsTemp(a) ? b : a;
		const unsigned copy = (head == a) ? b : a;
		CHECK(!w.pm.PathIsTemp(head) && w.pm.PathIsTemp(copy));
		w.Update();
		CHECK(!w.pm.PathIsTemp(copy));
		const IPath* hp = w.pm.FindPath(head);
		const IPath* cp = w.pm.FindPath(copy);
		CHECK(hp->NumPoints() == cp->NumPoints() && hp->GetNodeList().size() == cp->GetNodeList().size());
		CHECK(hp->GetHash() == cp->GetHash() && hp->GetHash() != BAD_HASH);
		// the copy keeps its own start point; everything past the first leg is the head's
		CHECK(cp->GetSourcePoint().Same(copy == a ? src : srcB));
		CHECK(hp->GetSourcePoint().Same(head == a ? src : srcB));
		unsigned same = 0;
		for (unsigned n = 0; n < hp->NumPoints(); ++n) same += hp->GetPoint(n).Same(cp->GetPoint(n)) ? 1u : 0u;
		std::printf("qtpfs manager: shared route of %u points, %u identical in the copy\n", hp->NumPoints(), same);
		CHECK(same + 3 >= hp->NumPoints());                  // the start and at most the smoothed points next to it differ
		CHECK(hp->GetTargetPoint().Same(cp->GetTargetPoint()));
		for (unsigned n = 0; n < hp->GetNodeList().size(); ++n) CHECK(hp->GetNode(n).nodeId == cp->GetNode(n).nodeId);

		// --- DeletePath: a shared, finished route is kept for 30 frames so
		// later requests can still copy it; the sweep runs on frames 15k + 1
		w.frame = 100;
		w.pm.SetFrameNum(w.frame);
		w.pm.DeletePath(head);
		CHECK(w.pm.PathIsDelayedDelete(head) && w.pm.FindPath(head) != nullptr);
		const unsigned late = w.Request(3, src, tgt);        // same quads: copies the route being held
		for (int n = 0; n < 2; ++n) w.Update();
		CHECK(!w.pm.PathIsTemp(late) && w.pm.FindPath(late)->NumPoints() == hp->NumPoints());
		while (w.frame <= 130) { w.Update(); CHECK(w.pm.FindPath(head) != nullptr); }
		while (w.frame <= 136) w.Update();                   // frame 136 = 15 * 9 + 1, and > 130
		CHECK(w.pm.FindPath(head) == nullptr && !w.pm.PathIsDelayedDelete(head));
		CHECK(w.pm.FindPath(copy) != nullptr && w.pm.FindPath(late) != nullptr);

		// forced: no holding period; gone at the next sweep
		w.pm.DeletePath(copy, true);
		w.pm.DeletePath(copy, true);                         // twice is harmless
		while (w.frame <= 151) w.Update();
		CHECK(w.pm.FindPath(copy) == nullptr);
		// a route still being searched for is not held either
		const unsigned pending = w.Request(4, Vec3(100.0f, 0.0f, 600.0f), tgt);
		w.pm.DeletePath(pending);
		CHECK(w.pm.PathIsDelayedDelete(pending));
		while (w.frame <= 166) w.Update();
		CHECK(w.pm.FindPath(pending) == nullptr && w.pm.NumSearches() == 0);
		w.pm.DeletePath(0);                                  // the null path
		w.pm.DeletePath(pending);                            // already gone

		// ids are entities: the next path reuses a freed slot with a new version
		const unsigned reused = w.Request(5, src, tgt);
		CHECK((reused >> 20) >= 1 && (reused & 0xFFFFF) < 16 && w.pm.FindPath(reused) != nullptr);
		CHECK(w.pm.FindPath(reused & 0xFFFFF) == nullptr);    // the old id stays dead
	}

	// --- a structure placed across a live route marks it dirty; a new route follows
	{
		ManagerWorld w;
		const unsigned id = w.Request(1, src, tgt);
		w.Update();
		CHECK(w.pm.FindPath(id)->IsRawPath());
		const PathOwner o{1, 0};
		CHECK(w.pm.NextWayPoint(&o, id, 0, src, 10.0f, true).Same(tgt));

		// a wall segment across the straight line (which crosses x = 496 at z = 199)
		w.pf.BlockSquares(60, 10, 4, 40, +1);
		w.layers.TerrainChange(60, 10, 64, 50);
		const int placedFrame = w.frame;
		int dirtyFrame = -1, updatedFrame = -1;
		for (int n = 0; n < 120 && updatedFrame < 0; ++n) {
			w.Update();
			if (dirtyFrame < 0 && w.pm.PathIsDirty(id)) dirtyFrame = w.frame - 1;
			if (w.pm.PathUpdated(id)) updatedFrame = w.frame - 1;
		}
		std::printf("qtpfs manager: wall placed at frame %d, route dirty at %d, replaced at %d\n", placedFrame, dirtyFrame, updatedFrame);
		CHECK(dirtyFrame >= placedFrame && dirtyFrame <= placedFrame + 2);
		CHECK(updatedFrame >= dirtyFrame + 30 && updatedFrame <= dirtyFrame + 34);   // dirty routes wait a second
		const IPath* path = w.pm.FindPath(id);
		CHECK(!w.pm.PathIsDirty(id) && !path->IsRawPath() && path->NumPoints() > 2 && path->GetNextPointIndex() == 0);
		bool crosses = false;
		for (unsigned n = 0; n + 1 < path->NumPoints(); ++n) {
			const Vec3 a = path->GetPoint(n), b = path->GetPoint(n + 1);
			if ((a.x < 496.0f) == (b.x < 496.0f)) continue;
			const float z = a.z + (b.z - a.z) * ((496.0f - a.x) / (b.x - a.x));
			if (z >= 80.0f - 8.0f && z <= 400.0f + 8.0f) crosses = true;
		}
		CHECK(!crosses);
		w.pm.ClearPathUpdated(id);
		CHECK(!w.pm.PathUpdated(id));

		// Damage further along a route is deferred: the route gets a trigger
		// index and is re-searched when its owner asks for waypoints that far.
		// An owner that no longer exists gets its route dropped instead.
		w.owners.units.erase(1);
		w.pf.BlockSquares(60, 0, 4, 10, +1);
		w.layers.TerrainChange(60, 0, 64, 10);
		w.pf.BlockSquares(60, 50, 4, 78, +1);
		w.layers.TerrainChange(60, 50, 64, 128);
		for (int n = 0; n < 60; ++n) w.Update();
		const IPath* damaged = w.pm.FindPath(id);
		CHECK(damaged != nullptr && !w.pm.PathIsDirty(id) && damaged->GetRepathTriggerIndex() > 0);
		if (damaged != nullptr) {
			const unsigned steps = damaged->NumPoints();
			for (unsigned n = 0; n < steps; ++n) w.pm.NextWayPoint(&o, id, 0, src, 10.0f, true);
			CHECK(damaged->IsRepathTriggered());
		}
		w.Update();
		CHECK(w.pm.FindPath(id) == nullptr);
	}

	// --- the same session twice gives the same state on every frame
	{
		const std::vector<uint64_t> a = ManagerScript();
		const std::vector<uint64_t> b = ManagerScript();
		CHECK(a.size() == 80 && a == b);
		CHECK(a[0] != a[1] && a[30] != a[79]);
	}

	// --- through the simulation: a unit's waypoints and path ids
	{
		Sim sim;
		std::string error;
		CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
		const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
		const Vec3 goal(700.0f, 0.0f, 500.0f);
		CHECK(sim.GiveOrder(id, Command::Move(goal.x, 0.0f, goal.z)));
		const Unit* u = sim.GetUnit(id);
		const unsigned pathID = u->mover.pathID;
		CHECK(pathID != 0 && u->mover.nextPathId == 0);
		CHECK(u->mover.currWayPoint.y == -1.0f && u->mover.nextWayPoint.y == -1.0f);   // temporary
		CHECK(sim.Paths().PathIsTemp(pathID));
		std::vector<Vec3> pts;
		sim.GetUnitPathWayPoints(id, pts);
		CHECK(pts.size() == 2);
		sim.Step();                                          // the straight line is confirmed after the units moved
		CHECK(!sim.Paths().PathIsTemp(pathID) && u->mover.currWayPoint.y == -1.0f);
		sim.Step();
		CHECK(u->mover.currWayPoint.Same(goal) && u->mover.nextWayPoint.Same(goal));
		CHECK(u->mover.pathID == pathID);

		// a new order while moving: the replacement is adopted once it is real
		for (int n = 0; n < 30; ++n) sim.Step();
		const Vec3 goal2(300.0f, 0.0f, 800.0f);
		CHECK(sim.GiveOrder(id, Command::Move(goal2.x, 0.0f, goal2.z)));
		const unsigned nextID = u->mover.nextPathId;
		CHECK(u->mover.pathID == pathID && nextID != 0 && nextID != pathID);
		sim.Step();
		CHECK(u->mover.pathID == pathID && u->mover.nextPathId == nextID);
		sim.Step();
		CHECK(u->mover.pathID == nextID && u->mover.nextPathId == 0 && u->mover.deletePathId == 0);
		CHECK(sim.Paths().PathIsDelayedDelete(pathID));
		CHECK(u->mover.currWayPoint.Same(goal2));

		// stopping gives the path back; a destroyed unit's paths are deleted
		CHECK(sim.GiveOrder(id, Command::Stop()));
		CHECK(u->mover.pathID == 0 && sim.Paths().PathIsDelayedDelete(nextID));
		CHECK(sim.GiveOrder(id, Command::Move(goal.x, 0.0f, goal.z)));
		const unsigned lastID = u->mover.pathID;
		CHECK(lastID != 0);
		CHECK(sim.DestroyUnit(id));
		CHECK(sim.Paths().PathIsDelayedDelete(lastID));
		for (int n = 0; n < 20; ++n) sim.Step();
		CHECK(sim.Paths().NumPaths() == 0 && sim.Paths().NumSearches() == 0);
	}
}

// ---- economy ---------------------------------------------------------------

namespace {

// Made-up economy units. The numbers are BAR's where a unit has a BAR
// counterpart (solar collector, extractor, moho extractor, jammer).
const char* kEcoDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}
  ],
  "modRules": {"constructionDecay": true, "constructionDecayTime": 200, "constructionDecaySpeed": 0.05, "reclaimMethod": 1,
               "reclaimUnitMethod": 4, "resurrectEnergyCostFactor": 0.25, "nativeExcessSharing": true},
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "energyUpkeep": 6, "activateWhenBuilt": true},
    {"id": 10, "name": "solar", "xsize": 10, "zsize": 10, "energyUpkeep": -20, "energyStorage": 50, "activateWhenBuilt": true, "onOffable": true},
    {"id": 11, "name": "mex", "xsize": 8, "zsize": 8, "extractsMetal": 0.001, "extractRange": 90, "energyUpkeep": 3, "metalStorage": 50,
     "activateWhenBuilt": true, "onOffable": true},
    {"id": 12, "name": "moho", "xsize": 8, "zsize": 8, "extractsMetal": 0.004, "extractRange": 90, "energyUpkeep": 20,
     "activateWhenBuilt": true, "onOffable": true},
    {"id": 13, "name": "jammer", "xsize": 4, "zsize": 4, "energyUpkeep": 40, "activateWhenBuilt": true, "onOffable": true},
    {"id": 14, "name": "gen", "xsize": 8, "zsize": 8, "energyMake": 100, "activateWhenBuilt": true},
    {"id": 15, "name": "estor", "xsize": 6, "zsize": 6, "energyStorage": 6000, "activateWhenBuilt": true},
    {"id": 16, "name": "maker", "xsize": 6, "zsize": 6, "makesMetal": 1, "energyUpkeep": 60, "activateWhenBuilt": true, "onOffable": true},
    {"id": 17, "name": "wind", "xsize": 6, "zsize": 6, "windGenerator": 25, "activateWhenBuilt": true},
    {"id": 18, "name": "smallwind", "xsize": 6, "zsize": 6, "windGenerator": 5, "activateWhenBuilt": true},
    {"id": 19, "name": "tide", "xsize": 6, "zsize": 6, "tidalGenerator": 1},
    {"id": 20, "name": "com", "xsize": 4, "zsize": 4, "metalMake": 2, "energyMake": 30, "metalStorage": 500, "energyStorage": 500,
     "workerTime": 300, "builder": true, "buildDistance": 145, "buildOptions": ["solar", "mex", "nosuchunit"], "yardmap": "oooo",
     "maxSlope": 20, "maxHeightDif": 14.5, "canResurrect": true, "resurrectSpeed": 100},
    {"id": 21, "name": "inert", "xsize": 4, "zsize": 4, "energyUpkeep": 10, "onOffable": true}
  ]
})";

DefTable LoadEcoDefs(bool nativeExcessSharing = true) {
	std::string text = kEcoDefs;
	if (!nativeExcessSharing) {
		const std::string on = "\"nativeExcessSharing\": true";
		text.replace(text.find(on), on.size(), "\"nativeExcessSharing\": false");
	}
	DefTable defs;
	std::string error;
	const bool ok = defs.LoadJsonText(text, error);
	CHECK(ok);
	if (!ok) std::printf("  eco defs error: %s\n", error.c_str());
	return defs;
}

// A fresh sim on flat ground with the economy units; team storage is set to
// `storage` for both resources before any unit exists.
void InitEcoSim(Sim& sim, float storage = 1000.0f, bool nativeExcessSharing = true) {
	std::string error;
	CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadEcoDefs(nativeExcessSharing), error));
	CHECK(sim.SetTeamResource(0, "ms", storage));
	CHECK(sim.SetTeamResource(0, "es", storage));
}

void StepFrames(Sim& sim, int frames) {
	for (int i = 0; i < frames; ++i) sim.Step();
}

// CScriptMoveType accepts no path requests while Lua controls a unit. The
// command queue can still accept a move and execute it when control returns.
void TestMoveDuringScriptControl() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 5.0f), LoadTestDefs(), error));
	const int id = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(sim.SetUnitMoveCtrl(id, true));
	const Unit* unit = sim.GetUnit(id);
	const Vec3 previousGoal = unit->mover.goalPos;
	CHECK(sim.GiveOrder(id, Command::Move(700.0f, 5.0f, 420.0f)));
	StepFrames(sim, UNIT_SLOWUPDATE_RATE + 1);
	CHECK(unit->queue.size() == 1 && unit->queue.front().id == CMD_MOVE);
	CHECK(unit->mover.pathID == 0 && unit->mover.goalPos.Same(previousGoal));
	CHECK(sim.SetUnitMoveCtrl(id, false));
	StepFrames(sim, 2 * UNIT_SLOWUPDATE_RATE);
	CHECK(unit->mover.pathID != 0 && unit->mover.goalPos.x == 700.0f);
}

void TestResourcePack() {
	SResourcePack a(3.0f, 5.0f);
	const SResourcePack b(1.0f, 7.0f);
	CHECK(!(a >= b) && !(a <= b));             // each component is compared; neither pack covers the other
	CHECK(a >= SResourcePack(3.0f, 5.0f) && a <= SResourcePack(3.0f, 5.0f));
	CHECK(SResourcePack(0.0f).empty() && !a.empty());
	a += b;
	CHECK(a.metal == 4.0f && a.energy == 12.0f);
	a -= b;
	CHECK(a.metal == 3.0f && a.energy == 5.0f);
	const SResourcePack half = a * 0.5f;
	CHECK(half.metal == 1.5f && half.energy == 2.5f);
	CHECK(a[0] == 3.0f && a[1] == 5.0f);
	// wind income: the strength in both slots, capped by a generator that only makes energy
	const SResourcePack wind = SResourcePack(14.0f).cap_at(SResourcePack(0.0f, 25.0f));
	CHECK(wind.metal == 0.0f && wind.energy == 14.0f);
	CHECK(SResourcePack(30.0f).cap_at(SResourcePack(0.0f, 25.0f)).energy == 25.0f);
}

void TestTeamResources() {
	Team t;
	CHECK(t.resStorage.metal == 1000000.0f && t.resShare.metal == 0.99f && t.resShare.energy == 0.95f);   // CTeam's defaults
	t.resStorage = SResourcePack(100.0f, 100.0f);
	t.res = SResourcePack(10.0f, 50.0f);

	// a use that cannot be paid changes nothing
	CHECK(!t.UseMetal(10.5f));
	CHECK(t.res.metal == 10.0f && t.resExpense.metal == 0.0f);
	CHECK(t.UseMetal(10.0f));                  // exactly what is there is enough
	CHECK(t.res.metal == 0.0f && t.resExpense.metal == 10.0f);
	CHECK(t.UseEnergy(20.0f) && t.res.energy == 30.0f && t.resExpense.energy == 20.0f);

	// the combined form is all or nothing: energy is there, metal is not
	CHECK(!t.UseResources({1.0f, 5.0f}));
	CHECK(t.res.metal == 0.0f && t.res.energy == 30.0f && t.resExpense.energy == 20.0f);
	CHECK(t.UseResources({0.0f, 5.0f}));
	CHECK(t.res.energy == 25.0f && t.resExpense.energy == 25.0f);
	CHECK(t.HaveResources({0.0f, 25.0f}) && !t.HaveResources({0.0f, 25.5f}));

	// income beyond storage is held back for the next team update, not lost yet
	t.AddEnergy(90.0f);
	CHECK(t.res.energy == 100.0f && t.resIncome.energy == 90.0f && t.resDelayedShare.energy == 15.0f);
	t.AddMetal(40.0f);
	CHECK(t.res.metal == 40.0f && t.resIncome.metal == 40.0f && t.resDelayedShare.metal == 0.0f);
	t.AddResources({70.0f, 1.0f});
	CHECK(t.res.metal == 100.0f && t.resDelayedShare.metal == 10.0f);
	CHECK(t.res.energy == 100.0f && t.resDelayedShare.energy == 16.0f);
	CHECK(t.resIncome.metal == 110.0f && t.resIncome.energy == 91.0f);

	// the income multiplier applies unless the caller says not to (reclaim)
	t.incomeMultiplier = 2.0f;
	t.res = SResourcePack(0.0f);
	t.AddMetal(5.0f);
	t.AddMetal(5.0f, false);
	CHECK(t.res.metal == 15.0f);

	t.resPull = SResourcePack(7.0f, 9.0f);
	t.ResetResourceState();
	CHECK(t.resPrevPull.metal == 7.0f && t.resPrevPull.energy == 9.0f && t.resPull.empty());
	CHECK(t.resPrevIncome.energy == 91.0f && t.resIncome.empty() && t.resPrevExpense.energy == 25.0f && t.resExpense.empty());
}

void TestEconomyDefs() {
	// the small test definitions still load, with engine defaults for everything new
	const DefTable plain = LoadTestDefs();
	const UnitDef* wall = plain.FindByName("wall");
	CHECK(wall != nullptr && wall->upkeep.empty() && wall->resourceMake.empty() && wall->storage.empty());
	CHECK(wall->isImmobile && wall->isBuilding && !wall->isBuilder && !wall->IsExtractorBuilding());
	CHECK(!wall->activateWhenBuilt && !wall->onoffable && wall->buildOptions.empty());
	CHECK(wall->buildDistance == 128.0f && wall->reclaimable && wall->levelGround && wall->idleTime == 600);
	CHECK(!plain.FindByName("bot")->isImmobile && !plain.FindByName("bot")->isBuilding);
	CHECK(!plain.hasModRules && plain.modRules.constructionDecayTime == 270 && plain.modRules.nativeExcessSharing);
	CHECK(plain.modRules.reclaimMethod == 0 && plain.modRules.reclaimUnitMethod == 1 && plain.modRules.resurrectEnergyCostFactor == 0.5f);

	const DefTable defs = LoadEcoDefs();
	const UnitDef* solar = defs.FindByName("solar");
	CHECK(solar->upkeep.energy == -20.0f && solar->upkeep.metal == 0.0f && solar->storage.energy == 50.0f);
	CHECK(solar->activateWhenBuilt && solar->onoffable);
	const UnitDef* mex = defs.FindByName("mex");
	CHECK(mex->extractsMetal == 0.001f && mex->extractRange == 90.0f && mex->isExtractor && mex->IsExtractorBuilding());
	CHECK(defs.FindByName("gen")->resourceMake.energy == 100.0f && defs.FindByName("maker")->makesResources.metal == 1.0f);
	CHECK(defs.FindByName("wind")->windGenerator.energy == 25.0f && defs.FindByName("wind")->windGenerator.metal == 0.0f);
	CHECK(defs.FindByName("tide")->tidalGenerator.energy == 1.0f);
	const UnitDef* com = defs.FindByName("com");
	CHECK(com->buildSpeed == 300.0f && com->isBuilder && com->buildDistance == 145.0f && com->yardmap == "oooo");
	CHECK(com->repairSpeed == 300.0f && com->canRepair && com->canReclaim && com->canAssist && !com->canCapture);
	CHECK(com->canResurrect && com->resurrectSpeed == 100.0f && com->maxSlopeDeg == 20.0f && com->maxHeightDif == 14.5f);
	// unknown build options are dropped from the id list, kept in the name list
	CHECK(com->buildOptionNames.size() == 3 && com->buildOptions.size() == 2 && com->buildOptions[0] == 10 && com->buildOptions[1] == 11);
	CHECK(!com->IsExtractorBuilding());

	CHECK(defs.hasModRules && defs.modRules.constructionDecayTime == 200 && defs.modRules.constructionDecaySpeed == 0.05f);
	CHECK(defs.modRules.reclaimMethod == 1 && defs.modRules.reclaimUnitMethod == 4 && defs.modRules.resurrectEnergyCostFactor == 0.25f);
	CHECK(defs.modRules.repairEnergyCostFactor == 0.0f);    // not in the file: BAR's default
	Sim sim;
	InitEcoSim(sim);
	CHECK(sim.Rules().constructionDecayTime == 200 && sim.Rules().reclaimUnitMethod == 4);   // mod rules reach the sim's rules
}

void TestUnitIncome() {
	// A structure earns: one solar collector, 20 energy per second, paid as 10
	// on each of its slow updates (frames 0, 15, 30 for the first unit).
	Sim sim;
	InitEcoSim(sim);
	const int solar = sim.CreateUnit(10, 0, 200.0f, 200.0f, 0);
	CHECK(solar >= 0 && sim.GetUnit(solar)->activated);
	CHECK(sim.GetTeam(0)->resStorage.energy == 1050.0f && sim.GetUnit(solar)->eco.storage.energy == 50.0f);
	CHECK(sim.GetTeam(0)->res.energy == 0.0f);
	sim.Step();                                // frame 0: first slow update, then the team closes its (empty) interval
	CHECK(sim.GetTeam(0)->res.energy == 10.0f && sim.GetTeam(0)->resPrevIncome.energy == 10.0f);
	StepFrames(sim, 14);                       // frames 1..14: nothing
	CHECK(sim.GetTeam(0)->res.energy == 10.0f);
	StepFrames(sim, 16);                       // frames 15..30
	CHECK(sim.GetTeam(0)->res.energy == 30.0f);
	// the team's interval covers frames 1..30: two slow updates = 20 per second
	CHECK(sim.GetTeam(0)->resPrevIncome.energy == 20.0f && sim.GetTeam(0)->resPrevExpense.energy == 0.0f);
	CHECK(sim.GetTeam(0)->resPrevPull.energy == 0.0f && sim.GetTeam(0)->resIncome.energy == 0.0f);
	CHECK(sim.GetUnit(solar)->eco.resourcesMake.energy == 20.0f && sim.GetUnit(solar)->eco.resourcesUse.energy == 0.0f);

	// metalMake and energyMake are unconditional: paid although the unit is not activated
	Sim plain;
	InitEcoSim(plain);
	const int com = plain.CreateUnit(20, 0, 200.0f, 200.0f, 0);
	CHECK(!plain.GetUnit(com)->activated);
	CHECK(plain.GetTeam(0)->resStorage.metal == 1500.0f && plain.GetTeam(0)->resStorage.energy == 1500.0f);
	StepFrames(plain, 31);
	CHECK(plain.GetTeam(0)->res.metal == 3.0f && plain.GetTeam(0)->res.energy == 45.0f);
	CHECK(plain.GetTeam(0)->resPrevIncome.metal == 2.0f && plain.GetTeam(0)->resPrevIncome.energy == 30.0f);

	// a mobile unit pays its upkeep too, and each team has its own account
	Sim two;
	InitEcoSim(two);
	const int bot = two.CreateUnit(1, 1, 300.0f, 300.0f, 0);
	two.CreateUnit(10, 0, 200.0f, 200.0f, 0);
	CHECK(two.SetTeamResource(1, "e", 100.0f));
	StepFrames(two, 31);                       // bot: slow updates at 0, 15, 30; solar (second unit): 1, 16
	CHECK(two.GetTeam(1)->res.energy == 91.0f && two.GetTeam(1)->resPrevExpense.energy == 6.0f);
	CHECK(two.GetTeam(0)->res.energy == 20.0f);
	CHECK(two.GetUnit(bot)->eco.resourcesUse.energy == 6.0f);
	CHECK(two.TeamIds().size() == 2 && two.GetTeam(5) == nullptr);
}

void TestUpkeepAndStall() {
	// 40 energy per second of upkeep, 20 per slow update, while there is energy
	Sim sim;
	InitEcoSim(sim);
	const int jammer = sim.CreateUnit(13, 0, 200.0f, 200.0f, 0);
	CHECK(sim.SetTeamResource(0, "e", 100.0f));
	StepFrames(sim, 31);
	CHECK(sim.GetTeam(0)->res.energy == 40.0f);
	CHECK(sim.GetTeam(0)->resPrevExpense.energy == 40.0f && sim.GetTeam(0)->resPrevPull.energy == 40.0f);
	CHECK(sim.GetUnit(jammer)->eco.resourcesUse.energy == 40.0f);

	// not enough for the second payment: it fails as a whole, nothing is
	// taken, but the attempt still counts as pull
	Sim stall;
	InitEcoSim(stall);
	stall.CreateUnit(13, 0, 200.0f, 200.0f, 0);
	CHECK(stall.SetTeamResource(0, "e", 30.0f));
	StepFrames(stall, 31);
	CHECK(stall.GetTeam(0)->res.energy == 10.0f);
	CHECK(stall.GetTeam(0)->resPrevExpense.energy == 0.0f && stall.GetTeam(0)->resPrevPull.energy == 40.0f);

	// makesMetal is paid only when the upkeep was: 60 energy/s buys 1 metal/s
	Sim maker;
	InitEcoSim(maker);
	maker.CreateUnit(16, 0, 200.0f, 200.0f, 0);
	CHECK(maker.SetTeamResource(0, "e", 100.0f));
	StepFrames(maker, 31);                     // three payments of 30
	CHECK(maker.GetTeam(0)->res.metal == 1.5f && maker.GetTeam(0)->res.energy == 10.0f);
	StepFrames(maker, 15);                     // frame 45: 10 left, payment fails, no metal
	CHECK(maker.GetTeam(0)->res.metal == 1.5f && maker.GetTeam(0)->res.energy == 10.0f);

	// a unit that is not activated pays no upkeep at all
	Sim inert;
	InitEcoSim(inert);
	const int idle = inert.CreateUnit(21, 0, 200.0f, 200.0f, 0);
	CHECK(!inert.GetUnit(idle)->activated);
	CHECK(inert.SetTeamResource(0, "e", 100.0f));
	StepFrames(inert, 31);
	CHECK(inert.GetTeam(0)->res.energy == 100.0f && inert.GetTeam(0)->resPrevPull.energy == 0.0f);

	// script-set resourcing (what BAR's energy converters use): unconditional
	// use and make, and conditional ones that need the unit on and the use paid
	Sim script;
	InitEcoSim(script);
	const int unit = script.CreateUnit(21, 0, 200.0f, 200.0f, 0);
	CHECK(script.SetTeamResource(0, "e", 100.0f));
	CHECK(script.SetUnitResourcing(unit, "uue", 10.0f) && script.SetUnitResourcing(unit, "umm", 2.0f));
	CHECK(script.SetUnitResourcing(unit, "cue", 4.0f) && script.SetUnitResourcing(unit, "cmm", 8.0f));
	CHECK(!script.SetUnitResourcing(unit, "xyz", 1.0f) && !script.SetUnitResourcing(999, "uue", 1.0f));
	script.Step();                             // off: only the unconditional pair
	CHECK(script.GetTeam(0)->res.energy == 95.0f && script.GetTeam(0)->res.metal == 1.0f);
	CHECK(script.GiveOrder(unit, Command::OnOff(true)));
	StepFrames(script, 15);                    // frame 15, on: + conditional use 2 and make 4, + the definition's upkeep 5
	CHECK(script.GetTeam(0)->res.energy == 83.0f && script.GetTeam(0)->res.metal == 6.0f);
	CHECK(script.AddUnitResource(unit, "m", 3.0f) && script.UseUnitResource(unit, "e", 3.0f));
	CHECK(!script.UseUnitResource(unit, "e", 500.0f));
	CHECK(script.GetTeam(0)->res.energy == 80.0f && script.GetTeam(0)->res.metal == 9.0f);
}

void TestStorage() {
	// storage follows the unit: added when it is finished, removed when it goes
	Sim sim;
	InitEcoSim(sim);
	const int estor = sim.CreateUnit(15, 0, 200.0f, 200.0f, 0);
	CHECK(sim.GetTeam(0)->resStorage.energy == 7000.0f && sim.GetTeam(0)->resStorage.metal == 1000.0f);
	CHECK(sim.SetTeamResource(0, "e", 9000.0f));
	CHECK(sim.GetTeam(0)->res.energy == 7000.0f);              // never set above storage
	sim.Step();
	CHECK(sim.GetTeam(0)->resPrevExcess.energy == 0.0f);
	CHECK(sim.DestroyUnit(estor));
	// the storage is gone at once; what no longer fits is lost at the next team update
	CHECK(sim.GetTeam(0)->resStorage.energy == 1000.0f && sim.GetTeam(0)->res.energy == 7000.0f);
	StepFrames(sim, 29);
	CHECK(sim.GetTeam(0)->res.energy == 7000.0f);
	sim.Step();                                // frame 30
	CHECK(sim.GetTeam(0)->res.energy == 1000.0f && sim.GetTeam(0)->resPrevExcess.energy == 6000.0f);

	// production beyond storage: clamped at once, counted as excess per interval
	Sim over;
	InitEcoSim(over);
	over.CreateUnit(14, 0, 200.0f, 200.0f, 0);                 // 100 energy/s, no storage of its own
	CHECK(over.SetTeamResource(0, "e", 990.0f));
	over.Step();                                               // +50: 40 too many
	CHECK(over.GetTeam(0)->res.energy == 1000.0f);
	CHECK(over.GetTeam(0)->resPrevExcess.energy == 40.0f && over.GetTeam(0)->resPrevIncome.energy == 50.0f);
	StepFrames(over, 30);                                      // frames 1..30: two more payments, all excess
	CHECK(over.GetTeam(0)->res.energy == 1000.0f);
	CHECK(over.GetTeam(0)->resPrevExcess.energy == 100.0f && over.GetTeam(0)->resPrevIncome.energy == 100.0f);
	CHECK(over.GetTeam(0)->resDelayedShare.energy == 0.0f);

	// lowering storage through the script call cuts the amount with it
	CHECK(over.SetTeamResource(0, "es", 400.0f));
	CHECK(over.GetTeam(0)->res.energy == 400.0f);
	CHECK(!over.SetTeamResource(0, "bogus", 1.0f) && !over.SetTeamResource(-1, "m", 1.0f));
	CHECK(over.AddTeamResource(0, "m", 25.0f) && over.GetTeam(0)->res.metal == 25.0f);
	CHECK(over.UseTeamResource(0, "m", 5.0f) && !over.UseTeamResource(0, "m", 500.0f));
	CHECK(over.GetTeam(0)->res.metal == 20.0f && over.GetTeam(0)->resPull.metal == 505.0f);
}

void TestSharing() {
	for (const bool native : {true, false}) {
		Sim sim;
		InitEcoSim(sim, 1000.0f, native);
		CHECK(sim.SetAllyTeam(1, 0));                          // teams 0 and 1 allied, team 2 on its own
		for (const int team : {1, 2}) {
			CHECK(sim.SetTeamResource(team, "ms", 1000.0f) && sim.SetTeamResource(team, "es", 1000.0f));
		}
		CHECK(sim.SetTeamResource(0, "e", 1000.0f) && sim.SetTeamResource(0, "m", 1000.0f));
		CHECK(sim.SetTeamResource(1, "e", 100.0f) && sim.SetTeamResource(1, "m", 995.0f));
		CHECK(sim.AllyTeamOf(1) == 0 && sim.AllyTeamOf(2) == 2);
		sim.Step();                                            // frame 0: team update
		const Team& a = *sim.GetTeam(0);
		const Team& b = *sim.GetTeam(1);
		const Team& c = *sim.GetTeam(2);
		if (native) {
			// energy: 50 above the 95% share level, and the ally has room for 890
			CHECK_NEAR(a.res.energy, 950.0f, 1e-3);
			CHECK_NEAR(b.res.energy, 150.0f, 1e-3);
			CHECK(a.resSent.energy == b.resReceived.energy && a.resSent.energy > 49.9f);
			// metal: the ally is above 99% of its storage, so it takes nothing
			CHECK(a.res.metal == 1000.0f && b.res.metal == 995.0f && a.resSent.metal == 0.0f);
		} else {
			CHECK(a.res.energy == 1000.0f && b.res.energy == 100.0f && a.resSent.energy == 0.0f);
		}
		CHECK(c.res.energy == 0.0f && c.res.metal == 0.0f);    // enemies never receive
		CHECK(a.resPrevExcess.energy == 0.0f);
		CHECK(sim.SetTeamShareLevel(0, "e", 0.5f) && sim.GetTeam(0)->resShare.energy == 0.5f);
		CHECK(sim.SetTeamShareLevel(0, "m", 7.0f) && sim.GetTeam(0)->resShare.metal == 1.0f);
	}
}

void TestExtractors() {
	// A 3x3 block of metal squares (16 elmos each) worth 2 per square, centred on (168, 168).
	std::vector<float> metal(32 * 32, 0.0f);
	for (int z = 9; z <= 11; ++z) {
		for (int x = 9; x <= 11; ++x) metal[size_t(z) * 32 + size_t(x)] = 2.0f;
	}
	float one = 0.0f, extra = 0.0f, deep = 0.0f;               // nine squares at depth 0.001, 0.004 - 0.001, 0.004
	for (int i = 0; i < 9; ++i) {
		one += 0.001f * 2.0f;
		extra += (0.004f - 0.001f) * 2.0f;
		deep += 0.004f * 2.0f;
	}

	Sim sim;
	InitEcoSim(sim);
	CHECK(!sim.SetMetalMap(std::vector<float>(5, 1.0f)));       // wrong size
	CHECK(sim.SetMetalMap(metal));
	CHECK(sim.GetMetalMap().GetMetalAmount(10, 10) == 2.0f && sim.GetMetalMap().GetMetalAmount(12, 10) == 0.0f);
	CHECK(sim.GetMetalMap().GetMetalAmount(-5, 10) == 0.0f);    // clamped to the map

	const int a = sim.CreateUnit(11, 0, 168.0f, 168.0f, 0);
	CHECK(sim.GetUnit(a)->eco.isExtractor && sim.GetUnit(a)->activated);
	CHECK(sim.GetUnit(a)->eco.metalExtract == one);
	CHECK(sim.GetUnit(a)->eco.metalAreaOfControl.size() > 9);   // every square centre within 90 elmos, metal or not
	CHECK(sim.GetMetalMap().GetMetalExtraction(10, 10) == 0.001f);
	CHECK(!sim.SetMetalMap(metal));                             // not once units exist

	// a second extractor four squares east covers the same nine squares: nothing left for it
	const int b = sim.CreateUnit(11, 0, 232.0f, 168.0f, 0);
	CHECK(sim.GetUnit(b)->eco.metalExtract == 0.0f && sim.GetUnit(a)->eco.metalExtract == one);
	CHECK(sim.GetUnit(a)->eco.neighbours == std::vector<int>{b} && sim.GetUnit(b)->eco.neighbours == std::vector<int>{a});

	// a deeper one gets only the extra depth
	const int c = sim.CreateUnit(12, 0, 168.0f, 232.0f, 0);
	CHECK(sim.GetUnit(c)->eco.metalExtract == extra);
	CHECK(sim.GetUnit(a)->eco.neighbours.size() == 2 && sim.GetUnit(c)->eco.neighbours.size() == 2);

	// The first one goes: its neighbours claim again in the order they became
	// neighbours. The shallow one finds the deep one's claim still on the
	// squares and gets nothing; the deep one then takes the full depth.
	CHECK(sim.DestroyUnit(a));
	CHECK(sim.GetUnit(b)->eco.metalExtract == 0.0f);
	CHECK(sim.GetUnit(c)->eco.metalExtract == deep);
	CHECK(sim.GetUnit(b)->eco.neighbours == std::vector<int>{c});

	// switching the deep one off frees the squares for the shallow one
	CHECK(sim.GiveOrder(c, Command::OnOff(false)));
	CHECK(!sim.GetUnit(c)->activated && sim.GetUnit(c)->eco.metalExtract == 0.0f && sim.GetUnit(c)->eco.metalAreaOfControl.empty());
	CHECK(sim.GetUnit(b)->eco.metalExtract == one);
	CHECK(sim.GiveOrder(c, Command::OnOff(true)));
	CHECK(sim.GetUnit(c)->eco.metalExtract == extra && sim.GetUnit(b)->eco.metalExtract == one);

	// income: half the extraction rate per slow update, while the 3 energy/s upkeep is paid
	CHECK(sim.SetTeamResource(0, "e", 500.0f));
	const float before = sim.GetTeam(0)->res.metal;
	sim.Step();                                                // frame 0: the first unit in the list, b
	CHECK(sim.GetTeam(0)->res.metal == before + one * 0.5f);
	CHECK(sim.GetTeam(0)->res.energy == 498.5f);
	sim.Step();                                                // frame 1: c
	CHECK(sim.GetTeam(0)->res.metal == before + one * 0.5f + extra * 0.5f);

	// a unit turned back into a build frame gives up its area and earns nothing
	CHECK(sim.TurnIntoNanoframe(b));
	CHECK(sim.GetUnit(b)->beingBuilt && sim.GetUnit(b)->eco.metalExtract == 0.0f);
	CHECK(sim.GetUnit(c)->eco.metalExtract == deep);
	CHECK(sim.GetTeam(0)->resStorage.metal == 1000.0f);        // b's 50 metal storage left with it

	// when everything is gone nothing is left claimed
	CHECK(sim.DestroyUnit(b) && sim.DestroyUnit(c));
	float claimed = 0.0f;
	for (const float depth : sim.GetMetalMap().ExtractionMap()) claimed = std::max(claimed, std::fabs(depth));
	CHECK(claimed < 1e-9f);

	// without energy for its upkeep an extractor makes nothing, and the failed payments show as pull
	Sim dry;
	InitEcoSim(dry);
	CHECK(dry.SetMetalMap(metal));
	const int mex = dry.CreateUnit(11, 0, 168.0f, 168.0f, 0);
	StepFrames(dry, 31);
	CHECK(dry.GetUnit(mex)->eco.metalExtract == one);
	CHECK(dry.GetTeam(0)->res.metal == 0.0f && dry.GetTeam(0)->resPrevPull.energy == 3.0f && dry.GetTeam(0)->resPrevExpense.energy == 0.0f);

	// the map's extractor radius can replace the one the definitions carry
	Sim small;
	InitEcoSim(small);
	CHECK(small.SetMetalMap(metal));
	small.SetExtractorRadius(20.0f);                            // reaches the centre square and its four edge neighbours
	const int tiny = small.CreateUnit(11, 0, 168.0f, 168.0f, 0);
	float five = 0.0f;
	for (int i = 0; i < 5; ++i) five += 0.001f * 2.0f;
	CHECK(small.GetUnit(tiny)->eco.metalExtract == five);
	small.SetExtractorRadius(0.0f);                             // a map without extraction: not an extractor at all
	const int none = small.CreateUnit(11, 0, 400.0f, 400.0f, 0);
	CHECK(!small.GetUnit(none)->eco.isExtractor && small.GetUnit(none)->eco.metalExtract == 0.0f);

	{	// CMetalMap::SetMetalAmount: a byte per square, in steps of the map's maxMetal
		Sim q;
		InitEcoSim(q);
		CHECK(q.SetMetalMap(metal));
		q.SetMetalAmount(3, 3, 200.0f);
		CHECK(q.GetMetalMap().GetMetalAmount(3, 3) == 200.0f);          // no scale known: as given
		q.SetMaxMetal(1.15f);                                         // Angel Crossing's
		const uint64_t h0 = q.StateHash();
		q.SetMetalAmount(3, 3, 200.0f);
		CHECK(q.GetMetalMap().GetMetalAmount(3, 3) == 173.0f * 1.15f);  // int(200 / 1.15) = 173 steps
		CHECK(q.StateHash() != h0);
		q.SetMetalAmount(4, 3, 1.0f);
		CHECK(q.GetMetalMap().GetMetalAmount(4, 3) == 0.0f);            // less than one step
		q.SetMetalAmount(5, 3, 1000.0f);
		CHECK(q.GetMetalMap().GetMetalAmount(5, 3) == 255.0f * 1.15f);  // 255 steps at most
		q.SetMetalAmount(6, 3, -4.0f);
		CHECK(q.GetMetalMap().GetMetalAmount(6, 3) == 0.0f);
		q.SetMetalAmount(7, 3, 204.7f);                               // an amount the map itself holds stays
		CHECK(q.GetMetalMap().GetMetalAmount(7, 3) == 178.0f * 1.15f);
		q.SetMaxMetal(0.0f);                                          // a map without metal: always nothing
		q.SetMetalAmount(8, 3, 50.0f);
		CHECK(q.GetMetalMap().GetMetalAmount(8, 3) == 0.0f);
	}
}

void TestWindAndTidal() {
	// tidal: a map constant times the generator's factor, paid whether or not the unit is on
	Sim sea;
	InitEcoSim(sea);
	sea.SetTidal(20.0f);
	const int tide = sea.CreateUnit(19, 0, 200.0f, 200.0f, 0);
	CHECK(!sea.GetUnit(tide)->activated);
	StepFrames(sea, 31);
	CHECK(sea.GetTeam(0)->res.energy == 30.0f && sea.GetTeam(0)->resPrevIncome.energy == 20.0f);
	CHECK(sea.Env().curWindStrength == 0.0f && sea.Env().windDirTimer == 0);   // no wind unless asked for

	// wind: stays within the map's range, changes over time, and a generator
	// earns half the strength per slow update, capped at its own maximum
	std::vector<float> first;
	for (int run = 0; run < 2; ++run) {
		Sim sim;
		InitEcoSim(sim, 1000000.0f);
		sim.SetWind(23.0f, 2.0f);                              // given the wrong way round, as LoadWind accepts
		CHECK(sim.Env().minWindStrength == 2.0f && sim.Env().maxWindStrength == 23.0f);
		sim.CreateUnit(17, 0, 200.0f, 200.0f, 0);              // cap 25: never reached
		sim.CreateUnit(18, 1, 300.0f, 200.0f, 0);              // cap 5
		float expectedBig = 0.0f, expectedSmall = 0.0f;
		float lo = 1e9f, hi = -1e9f;
		std::vector<float> strengths;
		for (int f = 0; f < 1400; ++f) {
			const float w = sim.Env().curWindStrength;         // what generators see during this frame
			if (f % 15 == 0) expectedBig += std::min(w, 25.0f) * 0.5f;
			if (f % 15 == 1) expectedSmall += std::min(w, 5.0f) * 0.5f;
			sim.Step();
			const float now = sim.Env().curWindStrength;
			lo = std::min(lo, now);
			hi = std::max(hi, now);
			strengths.push_back(now);
		}
		CHECK(lo >= 2.0f && hi <= 23.0f);
		CHECK(hi - lo > 1.0f);                                 // three targets were drawn; it did not stand still
		CHECK(sim.GetTeam(0)->res.energy == expectedBig && expectedBig > 0.0f);
		CHECK(sim.GetTeam(1)->res.energy == expectedSmall);
		CHECK(sim.Env().windDirTimer == 1400 % (WIND_UPDATE_RATE + 1));
		CHECK(sim.Env().allGeneratorIDs.size() == 2 && sim.Env().newGeneratorIDs.empty());
		if (run == 0) first = strengths;
		else CHECK(first == strengths);                        // the sim's own generator: same wind every run
	}

	// a forced strength (replaying a recorded wind) is what the next frame uses
	Sim replay;
	InitEcoSim(replay);
	replay.CreateUnit(17, 0, 200.0f, 200.0f, 0);
	replay.ForceWindStrength(12.0f);
	replay.Step();
	CHECK(replay.GetTeam(0)->res.energy == 6.0f);
	replay.ForceWindStrength(40.0f);                           // above the generator's 25
	StepFrames(replay, 15);
	CHECK(replay.GetTeam(0)->res.energy == 18.5f);
}

void TestKillAndOnOff() {
	// a killed unit is deleted by the next frame's unit update, as in Recoil
	Sim sim;
	InitEcoSim(sim);
	const int estor = sim.CreateUnit(15, 0, 200.0f, 200.0f, 0);
	const int solar = sim.CreateUnit(10, 0, 300.0f, 200.0f, 0);
	CHECK(sim.GetTeam(0)->resStorage.energy == 7050.0f);
	CHECK(!sim.KillUnit(999) && sim.KillUnit(estor));
	CHECK(sim.GetUnit(estor) != nullptr && sim.GetUnit(estor)->isDead);
	sim.Step();                                // queued for deletion; still there, storage and all
	CHECK(sim.GetUnit(estor) != nullptr && sim.GetTeam(0)->resStorage.energy == 7050.0f);
	sim.Step();
	CHECK(sim.GetUnit(estor) == nullptr && sim.UnitCount() == 1 && sim.GetTeam(0)->resStorage.energy == 1050.0f);
	// the id can be handed out again without the old death catching up with it
	CHECK(sim.KillUnit(solar) && sim.DestroyUnit(solar));
	const int again = sim.CreateUnit(10, 0, 300.0f, 200.0f, 0);
	StepFrames(sim, 3);
	CHECK(sim.GetUnit(again) != nullptr && sim.UnitCount() == 1);

	// ON/OFF: only for units that can be switched, only 0 or 1, effective at once
	Sim sw;
	InitEcoSim(sw);
	const int sun = sw.CreateUnit(10, 0, 200.0f, 200.0f, 0);
	const int jam = sw.CreateUnit(13, 0, 300.0f, 200.0f, 0);
	const int store = sw.CreateUnit(15, 0, 400.0f, 200.0f, 0);
	CHECK(sw.SetTeamResource(0, "e", 100.0f));
	CHECK(!sw.GiveOrder(store, Command::OnOff(false)) && sw.GetUnit(store)->activated);   // not onoffable
	Command bad = Command::OnOff(true);
	bad.params[0] = 2.0f;
	CHECK(!sw.GiveOrder(sun, bad));
	CHECK(sw.GiveOrder(sun, Command::OnOff(false)) && sw.GiveOrder(jam, Command::OnOff(false)));
	CHECK(!sw.GetUnit(sun)->activated && sw.GetUnit(sun)->queue.empty());
	StepFrames(sw, 31);
	CHECK(sw.GetTeam(0)->res.energy == 100.0f && sw.GetTeam(0)->resPrevPull.energy == 0.0f);   // neither earns nor pays
	CHECK(sw.GetTeam(0)->resStorage.energy == 7050.0f);        // storage does not depend on being on
	CHECK(sw.GiveOrder(sun, Command::OnOff(true)));
	StepFrames(sw, 30);                        // frames 31..60: the solar's slow updates at 45 and 60
	CHECK(sw.GetTeam(0)->res.energy == 120.0f);

	// a build frame holds no storage and earns nothing until it is finished
	CHECK(sw.TurnIntoNanoframe(sun) && sw.GetTeam(0)->resStorage.energy == 7000.0f);
	CHECK(!sw.GiveOrder(sun, Command::OnOff(false)));          // no orders to switch while being built
	StepFrames(sw, 30);
	CHECK(sw.GetTeam(0)->res.energy == 120.0f);
	CHECK(sw.FinishUnit(sun) && !sw.GetUnit(sun)->beingBuilt && sw.GetTeam(0)->resStorage.energy == 7050.0f);
	StepFrames(sw, 30);
	CHECK(sw.GetTeam(0)->res.energy == 140.0f);
}

void TestResourceOrder() {
	Sim sim;
	InitEcoSim(sim, 100.0f);
	const int unit = sim.CreateUnit(21, 0, 200.0f, 200.0f, 0);
	CHECK(sim.SetTeamResource(0, "m", 90.0f) && sim.SetTeamResource(0, "e", 20.0f));

	// all or nothing: refused, but the wish still counts as pull
	SResourceOrder quantum;
	quantum.use = SResourcePack(0.0f, 40.0f);
	quantum.add = SResourcePack(20.0f, 0.0f);
	quantum.quantum = true;
	CHECK(!sim.IssueUnitResourceOrder(unit, &quantum));
	CHECK(sim.GetTeam(0)->res.metal == 90.0f && sim.GetTeam(0)->res.energy == 20.0f && sim.GetTeam(0)->resPull.energy == 40.0f);

	// otherwise scaled to what can be paid and what fits: half of it here
	SResourceOrder order;
	order.use = SResourcePack(0.0f, 40.0f);
	order.add = SResourcePack(20.0f, 0.0f);
	CHECK(sim.IssueUnitResourceOrder(unit, &order));
	CHECK(order.use.energy == 20.0f && order.add.metal == 10.0f);
	CHECK(sim.GetTeam(0)->res.metal == 100.0f && sim.GetTeam(0)->res.energy == 0.0f);
	// Recoil counts the request and then the scaled use: 40 + 40 + 20
	CHECK(sim.GetTeam(0)->resPull.energy == 100.0f);
	CHECK(sim.GetTeam(0)->resDelayedShare.metal == 0.0f);

	// nothing can be paid at all: refused
	SResourceOrder empty;
	empty.use = SResourcePack(0.0f, 5.0f);
	CHECK(!sim.IssueUnitResourceOrder(unit, &empty));
	CHECK(!sim.IssueUnitResourceOrder(999, &empty));
}

std::vector<uint64_t> RunEconomy(float startEnergy) {
	std::vector<float> metal(32 * 32, 0.0f);
	for (int z = 9; z <= 11; ++z) {
		for (int x = 9; x <= 11; ++x) metal[size_t(z) * 32 + size_t(x)] = 2.0f;
	}
	Sim sim;
	std::string error;
	sim.Init(Map::Flat(64, 64, 0.0f), LoadEcoDefs(), error);
	sim.SetMetalMap(metal);
	sim.SetTidal(20.0f);
	sim.SetWind(2.0f, 23.0f);
	sim.SetAllyTeam(1, 0);
	for (const int team : {0, 1}) {
		sim.SetTeamResource(team, "ms", 500.0f);
		sim.SetTeamResource(team, "es", 500.0f);
	}
	sim.SetTeamResource(0, "e", startEnergy);
	const int defs[] = {20, 10, 11, 12, 13, 14, 16, 17, 19, 1};
	int n = 0;
	for (const int def : defs) {
		sim.CreateUnit(def, n % 2, 120.0f + 40.0f * float(n), 168.0f + 30.0f * float(n % 3), 0, &error);
		++n;
	}
	std::vector<uint64_t> hashes;
	for (int f = 0; f < 300; ++f) {
		if (f == 100) sim.GiveOrder(2, Command::OnOff(false));
		if (f == 150) sim.KillUnit(3);
		if (f == 200) sim.GiveOrder(2, Command::OnOff(true));
		sim.Step();
		hashes.push_back(sim.StateHash());
	}
	return hashes;
}

void TestEconomyHash() {
	const std::vector<uint64_t> a = RunEconomy(100.0f);
	CHECK(a == RunEconomy(100.0f));                            // same inputs, same state every frame
	const std::vector<uint64_t> c = RunEconomy(101.0f);
	CHECK(a.front() != c.front());                             // team resources are part of the state hash

	// two sims that differ only in what a unit has claimed or switched hash differently
	Sim x, y;
	InitEcoSim(x);
	InitEcoSim(y);
	const int ux = x.CreateUnit(10, 0, 200.0f, 200.0f, 0);
	y.CreateUnit(10, 0, 200.0f, 200.0f, 0);
	CHECK(x.StateHash() == y.StateHash());
	CHECK(x.GiveOrder(ux, Command::OnOff(false)));
	CHECK(x.StateHash() != y.StateHash());

	// A match picked up mid-way: the slow-update round starts where Recoil's
	// is on that frame. Frame 121 is the turn of the second unit in the list.
	Sim mid;
	InitEcoSim(mid);
	CHECK(mid.SetStartFrame(121));
	const int s0 = mid.CreateUnit(10, 0, 200.0f, 200.0f, 0);
	const int s1 = mid.CreateUnit(10, 0, 300.0f, 200.0f, 0);
	mid.Step();
	CHECK(mid.Frame() == 121);
	CHECK(mid.GetUnit(s0)->eco.resourcesMakeI.energy == 0.0f && mid.GetUnit(s1)->eco.resourcesMakeI.energy == 10.0f);
	StepFrames(mid, 14);                                       // frame 135: the first unit's turn; no team update before 150
	CHECK(mid.GetUnit(s0)->eco.resourcesMakeI.energy == 10.0f && mid.GetTeam(0)->res.energy == 20.0f);
	CHECK(mid.GetTeam(0)->resIncome.energy == 20.0f);
}


// ---- construction -----------------------------------------------------------

// Builders and what they build. "con" has 90 build power (3 per frame) and
// reaches 100 elmos; "solar" has BAR's diamond yardmap with open corners.
const char* kBuildDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}
  ],
  "modRules": {"constructionDecay": true, "constructionDecayTime": 100, "constructionDecaySpeed": 0.05, "reclaimMethod": 0,
               "reclaimUnitMethod": 1, "nativeExcessSharing": true},
  "unitDefs": [
    {"id": 1, "name": "con", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "radius": 10, "workerTime": 90, "builder": true,
     "buildDistance": 100, "terraformSpeed": 300, "buildOptions": ["solar", "mex", "wall", "lab", "geo", "corner", "blob"]},
    {"id": 2, "name": "con2", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "radius": 10, "workerTime": 60, "builder": true,
     "buildDistance": 100, "buildOptions": ["solar"]},
    {"id": 3, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "radius": 10},
    {"id": 4, "name": "scout", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "radius": 10, "metalCost": 100, "energyCost": 1000,
     "buildTime": 3000},
    {"id": 10, "name": "solar", "xsize": 10, "zsize": 10, "yardmap": "yyoyy yoooy ooooo yoooy yyoyy", "health": 400, "metalCost": 120,
     "energyCost": 600, "buildTime": 900, "radius": 40, "energyUpkeep": -20, "energyStorage": 50, "activateWhenBuilt": true,
     "maxHeightDif": 10, "isBuilding": true},
    {"id": 11, "name": "mex", "xsize": 8, "zsize": 8, "yardmap": "h cbbbbbbc bsossbsb bbsbbsob bsbbbbsb bsbbbbsb bosbbsbb bsbssosb cbbbbbbc",
     "health": 270, "metalCost": 50, "energyCost": 500, "buildTime": 600, "radius": 24, "maxHeightDif": 40, "isBuilding": true,
     "extractsMetal": 0.001, "extractRange": 90, "activateWhenBuilt": true},
    {"id": 12, "name": "wall", "xsize": 4, "zsize": 4, "yardmap": "oooo", "health": 200, "metalCost": 30, "energyCost": 0, "buildTime": 300,
     "radius": 16, "maxHeightDif": 40, "isBuilding": true},
    {"id": 13, "name": "lab", "xsize": 12, "zsize": 12, "yardmap": "oooooooooooooooooocccccceeeeeeeeeeee", "health": 2000,
     "metalCost": 500, "energyCost": 900, "buildTime": 3000, "radius": 48, "maxHeightDif": 20, "isBuilding": true, "isFactory": true,
     "canMove": true},
    {"id": 14, "name": "geo", "xsize": 4, "zsize": 4, "yardmap": "gggg", "health": 500, "metalCost": 100, "energyCost": 100,
     "buildTime": 600, "radius": 16, "maxHeightDif": 40, "isBuilding": true},
    {"id": 15, "name": "corner", "xsize": 4, "zsize": 4, "yardmap": "oyyy", "health": 100, "metalCost": 10, "energyCost": 0,
     "buildTime": 300, "radius": 16, "maxHeightDif": 40, "isBuilding": true},
    {"id": 20, "name": "nano", "xsize": 4, "zsize": 4, "health": 500, "metalCost": 200, "energyCost": 2000, "buildTime": 3000,
     "radius": 16, "workerTime": 150, "builder": true, "buildDistance": 200, "canMove": false, "isBuilding": false,
     "canRepeat": false, "maxHeightDif": 40},
    {"id": 21, "name": "blob", "xsize": 4, "zsize": 4, "yardmap": "oooo", "health": 200, "metalCost": 30, "energyCost": 0, "buildTime": 300,
     "radius": 60, "buildeeBuildRadius": 10, "maxHeightDif": 40, "isBuilding": true}
  ]
})";

const char* kBuildFeatureDefs = R"({
  "schema": "barsim.feature_defs.v1",
  "featureDefs": [
    {"id": 10, "name": "tree", "mass": 20, "health": 0.1, "crushResistance": 20, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 0, "energy": 250, "reclaimTime": 60, "radius": 20, "height": 150, "upright": true},
    {"id": 11, "name": "rock", "mass": 500, "health": 400, "xsize": 4, "zsize": 4, "blocking": true, "reclaimable": false,
     "metal": 12, "energy": 0, "radius": 24, "height": 20},
    {"id": 14, "name": "vent", "mass": 100000, "health": 0, "xsize": 0, "zsize": 0, "blocking": false,
     "destructable": false, "geoThermal": true},
    {"id": 15, "name": "scrap", "mass": 50, "health": 100, "xsize": 2, "zsize": 2, "blocking": false, "autoreclaim": false,
     "metal": 40, "energy": 0, "reclaimTime": 60, "radius": 10, "height": 10},
    {"id": 16, "name": "oak", "mass": 50, "health": 100, "xsize": 2, "zsize": 2, "blocking": false,
     "metal": 0, "energy": 500, "reclaimTime": 6000, "radius": 10, "height": 100}
  ]
})";

void InitBuildSim(Sim& sim, Map map = Map::Flat(64, 64, 10.0f), float metal = 1000.0f, float energy = 1000.0f) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kBuildDefs, error);
	ok = ok && defs.LoadFeatureDefsJsonText(kBuildFeatureDefs, error);
	if (!ok) std::printf("  build defs error: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(std::move(map), std::move(defs), error));
	CHECK(sim.SetTeamResource(0, "ms", 5000.0f));
	CHECK(sim.SetTeamResource(0, "es", 5000.0f));
	CHECK(sim.SetTeamResource(0, "m", metal));
	CHECK(sim.SetTeamResource(0, "e", energy));
}

// The first unit created after the start units, or -1.
int FirstCreated(Sim& sim, int defId) {
	for (const int id : sim.UnitIds()) {
		const Unit* u = sim.GetUnit(id);
		if (u->def->id == defId) return id;
	}
	return -1;
}

void TestUnitIdPool() {
	// Recoil's generator and its shuffled id pool. With the oracle's seed (1)
	// and the 396 numbers BAR's definition files draw first, the pool hands out
	// the ids every recording starts with.
	PCG32 rng;
	rng.seed(1);
	for (int i = 0; i < 396; ++i) rng.next();
	SimObjectIDPool pool;
	pool.Expand(RECOIL_MAX_UNITS, rng);
	const uint32_t expected[] = {21640, 25947, 9983, 28820, 13225, 22640, 17116, 21347, 28531};
	for (const uint32_t id : expected) CHECK(pool.ExtractID() == id);
	// a freed id waits until all others were used; a reserved one is skipped
	pool.FreeID(21640, true);
	CHECK(!pool.HasID(21640) && pool.HasID(14835));
	pool.ReserveID(14835);
	CHECK(pool.ExtractID() == 27255);

	// the sim: recorded units reserve their ids, new units take the next of the pool
	Sim sim;
	InitBuildSim(sim);
	CHECK(sim.SetUnitIdPool(1, 396));
	std::string error;
	CHECK(sim.CreateUnit(1, 0, 100.0f, 100.0f, 0, &error, 21640) == 21640);
	CHECK(sim.CreateUnit(3, 0, 300.0f, 300.0f, 0, &error, 25947) == 25947);
	CHECK(sim.CreateUnit(3, 0, 300.0f, 400.0f, 0, &error, 25947) == -1);          // taken
	const int a = sim.CreateUnit(3, 0, 300.0f, 400.0f, 0);
	CHECK(a == 9983);
	CHECK(sim.DestroyUnit(a));
	CHECK(sim.CreateUnit(3, 0, 300.0f, 400.0f, 0) == 28820);                     // not 9983 again
	CHECK(!sim.SetUnitIdPool(1, 396));                                           // only before any unit exists
	// without a pool: the lowest free id, as before
	Sim plain;
	InitBuildSim(plain);
	CHECK(plain.CreateUnit(3, 0, 100.0f, 100.0f, 0) == 0 && plain.CreateUnit(3, 0, 200.0f, 100.0f, 0) == 1);
}

void TestYardmaps() {
	// UnitDef::CreateYardMap: low resolution (one character per 2x2 squares) and high ('h')
	const std::vector<uint8_t> diamond = CreateYardMap("yyoyy yoooy ooooo yoooy yyoyy", 10, 10);
	CHECK(diamond.size() == 100);
	CHECK(diamond[0] == YARDMAP_OPEN && diamond[1] == YARDMAP_OPEN && diamond[11] == YARDMAP_OPEN);      // corner 2x2
	CHECK(diamond[4] == YARDMAP_BLOCKED && diamond[5] == YARDMAP_BLOCKED && diamond[55] == YARDMAP_BLOCKED);
	const std::vector<uint8_t> mex = CreateYardMap("h cbbbbbbc bsossbsb bbsbbsob bsbbbbsb bsbbbbsb bosbbsbb bsbssosb cbbbbbbc", 8, 8);
	CHECK(mex.size() == 64 && mex[0] == YARDMAP_YARD && mex[1] == YARDMAP_BUILDONLY && mex[9] == YARDMAP_STACKABLE && mex[10] == YARDMAP_BLOCKED);
	CHECK(CreateYardMap("", 4, 4).empty());
	CHECK(CreateYardMap("o", 4, 4).size() == 16 && CreateYardMap("o", 4, 4)[15] == YARDMAP_BLOCKED);     // missing characters block

	Sim sim;
	InitBuildSim(sim);
	const int solar = sim.CreateUnit(10, 0, 200.0f, 200.0f, 0);        // squares 20..29 both ways
	CHECK(solar >= 0);
	const PathFinder& grid = sim.Blocking();
	CHECK(grid.BlockCount(20, 20) == 0 && grid.BlockCount(21, 21) == 0 && grid.BlockCount(28, 29) == 0);  // open corners
	CHECK(grid.BlockCount(24, 20) == 1 && grid.BlockCount(22, 22) == 1 && grid.BlockCount(25, 25) == 1 && grid.BlockCount(29, 24) == 1);
	CHECK(grid.BlockCount(19, 24) == 0 && grid.BlockCount(30, 24) == 0);
	CHECK(sim.GroundBlocked(25, 25) == solar && sim.GroundBlocked(20, 20) == -1 && sim.GroundBlocked(19, 25) == -1);
	int blocked = 0;
	for (int z = 20; z < 30; ++z) for (int x = 20; x < 30; ++x) blocked += grid.BlockCount(x, z);
	CHECK(blocked == 13 * 4);                                           // 13 of the 25 yardmap cells block
	// removing it clears exactly what it marked
	CHECK(sim.DestroyUnit(solar));
	blocked = 0;
	for (int z = 18; z < 32; ++z) for (int x = 18; x < 32; ++x) blocked += grid.BlockCount(x, z);
	CHECK(blocked == 0 && sim.GroundBlocked(25, 25) == -1);

	// a structure without a yardmap line for a square blocks it; one with a
	// single blocking cell turns with its facing: south -> north-west quarter,
	// east -> south-west, north -> south-east, west -> north-east
	const int16_t headings[4] = {0, 16384, -32768, -16384};
	const int wantX[4] = {0, 0, 1, 1}, wantZ[4] = {0, 1, 1, 0};
	for (int facing = 0; facing < 4; ++facing) {
		Sim turn;
		InitBuildSim(turn);
		const int c = turn.CreateUnit(15, 0, 200.0f, 200.0f, headings[facing]);   // squares 23..26
		CHECK(turn.GetUnit(c)->buildFacing == facing);
		for (int qz = 0; qz < 2; ++qz) {
			for (int qx = 0; qx < 2; ++qx) {
				const bool want = (qx == wantX[facing] && qz == wantZ[facing]);
				CHECK((turn.Blocking().BlockCount(23 + qx * 2, 23 + qz * 2) == 1) == want);
				CHECK((turn.Blocking().BlockCount(24 + qx * 2, 24 + qz * 2) == 1) == want);
			}
		}
	}

	// a factory: three rows that always block, one row of yard, two exit-only
	Sim fac;
	InitBuildSim(fac);
	const int lab = fac.CreateUnit(13, 0, 240.0f, 240.0f, 0);          // squares 24..35
	CHECK(lab >= 0);
	CHECK(fac.Blocking().BlockCount(24, 24) == 1 && fac.Blocking().BlockCount(35, 29) == 1);
	CHECK(fac.Blocking().BlockCount(24, 30) == 1 && fac.Blocking().BlockCount(35, 31) == 1);    // the yard is closed
	CHECK(fac.Blocking().BlockCount(24, 32) == 0 && fac.Blocking().BlockCount(35, 35) == 0);    // exit-only squares never block
	CHECK((fac.YardmapStatus(24, 32) & YM_EXIT_ONLY) != 0 && (fac.YardmapStatus(30, 35) & YM_BLOCK_BUILDING) != 0);
	CHECK(fac.YardmapStatus(24, 30) == 0 && fac.YardmapStatus(24, 24) == 0);
	CHECK(fac.OpenBlockingYard(lab) && fac.GetUnit(lab)->yardOpen);
	CHECK(fac.Blocking().BlockCount(24, 30) == 0 && fac.Blocking().BlockCount(35, 31) == 0 && fac.Blocking().BlockCount(24, 29) == 1);
	CHECK(fac.CloseBlockingYard(lab) && !fac.GetUnit(lab)->yardOpen);
	CHECK(fac.Blocking().BlockCount(24, 30) == 1 && fac.Blocking().BlockCount(24, 29) == 1 && fac.Blocking().BlockCount(24, 32) == 0);
	// nothing may be built on its exit, a wall elsewhere is fine
	CHECK(fac.TestUnitBuildSquare(12, fac.Pos2BuildPos(12, 240.0f, 272.0f, 0), 0) == BUILDSQUARE_BLOCKED);
	CHECK(fac.TestUnitBuildSquare(12, fac.Pos2BuildPos(12, 400.0f, 272.0f, 0), 0) == BUILDSQUARE_OPEN);
	CHECK(fac.DestroyUnit(lab));
	CHECK(fac.YardmapStatus(24, 32) == 0 && fac.Blocking().BlockCount(24, 24) == 0);

	// walking between two diamonds: the gap is three squares wide at the
	// waist, which is exactly a small bot's footprint; with whole footprints
	// blocked there is no way through and the route goes around
	Sim walk;
	InitBuildSim(walk);
	walk.CreateUnit(10, 0, 152.0f, 328.0f, 0);                          // squares 14..23
	walk.CreateUnit(10, 0, 256.0f, 328.0f, 0);                          // squares 27..36
	const int bot = walk.CreateUnit(3, 0, 204.0f, 440.0f, 0);
	CHECK(walk.GiveOrder(bot, Command::Move(204.0f, 0.0f, 216.0f)));
	float maxDrift = 0.0f;
	bool arrived = false;
	for (int f = 0; f < 400 && !arrived; ++f) {
		walk.Step();
		const Unit* u = walk.GetUnit(bot);
		maxDrift = std::max(maxDrift, std::fabs(u->pos.x - 204.0f));
		arrived = u->queue.empty();
	}
	CHECK(arrived);
	CHECK(maxDrift < 12.0f);                                            // went straight through the gap
	CHECK_NEAR(walk.GetUnit(bot)->pos.z, 216.0f, 12.0f);
}

void TestBuildPlacement() {
	Sim sim;
	InitBuildSim(sim);
	// Pos2BuildPos: a footprint of 10 squares (odd in build squares) snaps to
	// 8 + 16n, one of 8 or 4 squares to 16n; the height is the ground's
	Vec3 p = sim.Pos2BuildPos(10, 300.0f, 207.9f, 0);
	CHECK(p.x == 296.0f && p.z == 200.0f && p.y == 10.0f);
	p = sim.Pos2BuildPos(11, 300.0f, 207.9f, 0);
	CHECK(p.x == 304.0f && p.z == 208.0f);
	p = sim.Pos2BuildPos(12, 311.9f, 200.0f, 0);
	CHECK(p.x == 304.0f && p.z == 208.0f);

	const Vec3 site = sim.Pos2BuildPos(10, 296.0f, 200.0f, 0);
	int feature = -2;
	CHECK(sim.TestUnitBuildSquare(10, site, 0, &feature) == BUILDSQUARE_OPEN && feature == -1);
	// off the map
	CHECK(sim.TestUnitBuildSquare(10, sim.Pos2BuildPos(10, 8.0f, 200.0f, 0), 0) == BUILDSQUARE_BLOCKED);
	// a mobile unit on it: occupied, it can move away
	const int bot = sim.CreateUnit(3, 0, 300.0f, 204.0f, 0);
	CHECK(sim.TestUnitBuildSquare(10, site, 0) == BUILDSQUARE_OCCUPIED);
	CHECK(sim.DestroyUnit(bot));
	// a reclaimable feature: reported, with its id
	std::string error;
	const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 204.0f, 0, &error);
	CHECK(tree >= 0);
	CHECK(sim.TestUnitBuildSquare(10, site, 0, &feature) == BUILDSQUARE_RECLAIMABLE && feature == tree);
	CHECK(sim.DestroyFeature(tree));
	// one that cannot be reclaimed, and a structure, block
	const int rock = sim.CreateFeature(sim.Defs().FindFeatureDef("rock"), 300.0f, 204.0f, 0, &error);
	CHECK(sim.TestUnitBuildSquare(10, site, 0) == BUILDSQUARE_BLOCKED);
	CHECK(sim.DestroyFeature(rock));
	const int wall = sim.CreateUnit(12, 0, 328.0f, 232.0f, 0);          // squares 39..42: touches the solar's blocked part? its corner
	CHECK(sim.TestUnitBuildSquare(10, site, 0) == BUILDSQUARE_BLOCKED);  // a footprint square with a structure on it, yardmap or not
	CHECK(sim.DestroyUnit(wall));
	CHECK(sim.TestUnitBuildSquare(10, site, 0) == BUILDSQUARE_OPEN);

	// a geothermal unit needs a vent under it
	CHECK(sim.Defs().Find(14)->needGeo);
	CHECK(sim.TestUnitBuildSquare(14, sim.Pos2BuildPos(14, 400.0f, 400.0f, 0), 0) == BUILDSQUARE_BLOCKED);
	CHECK(sim.CreateFeature(sim.Defs().FindFeatureDef("vent"), 404.0f, 398.0f, 0, &error) >= 0);
	CHECK(sim.TestUnitBuildSquare(14, sim.Pos2BuildPos(14, 400.0f, 400.0f, 0), 0) == BUILDSQUARE_OPEN);

	// terrain: a step of 30 elmos through the footprint is more than the
	// solar's maxHeightDif of 10 allows, 8 is fine; water deeper than the
	// definition's limit blocks
	auto stepMap = [](float low, float high) {
		std::vector<float> corners(65 * 65, low);
		for (int z = 0; z <= 64; ++z) for (int x = 37; x <= 64; ++x) corners[size_t(z) * 65 + x] = high;
		Map m;
		std::string err;
		CHECK(Map::FromCorners(64, 64, std::move(corners), m, err));
		return m;
	};
	Sim steep;
	InitBuildSim(steep, stepMap(10.0f, 40.0f));
	CHECK(steep.TestUnitBuildSquare(10, steep.Pos2BuildPos(10, 296.0f, 200.0f, 0), 0) == BUILDSQUARE_BLOCKED);
	CHECK(steep.TestUnitBuildSquare(10, steep.Pos2BuildPos(10, 152.0f, 200.0f, 0), 0) == BUILDSQUARE_OPEN);
	Sim gentle;
	InitBuildSim(gentle, stepMap(10.0f, 18.0f));
	const Vec3 slopeSite = gentle.Pos2BuildPos(10, 296.0f, 200.0f, 0);
	CHECK(gentle.TestUnitBuildSquare(10, slopeSite, 0) == BUILDSQUARE_OPEN);
	CHECK(slopeSite.y > 10.0f && slopeSite.y < 18.0f);                  // the build height lies between the two levels
	Sim wet;
	InitBuildSim(wet, Map::Flat(64, 64, -30.0f));
	CHECK(wet.TestUnitBuildSquare(10, wet.Pos2BuildPos(10, 296.0f, 200.0f, 0), 0) == BUILDSQUARE_OPEN);   // no depth limit in this definition
}

void TestBuildOrder() {
	// The core path: order, build frame, build steps paid from the team,
	// completion. No script library: the builder is in build stance at once.
	Sim sim;
	InitBuildSim(sim);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	sim.TakeUnitEvents();
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	// in range (96 of 100 + 40), so the frame exists at once
	const int solar = FirstCreated(sim, 10);
	CHECK(solar >= 0 && sim.GetUnitIsBuilding(con) == solar);
	{
		const Unit* s = sim.GetUnit(solar);
		CHECK(s->beingBuilt && s->buildProgress == 0.0f && s->health == 0.1f && s->maxHealth == 400.0f);
		CHECK(s->pos.x == 296.0f && s->pos.z == 200.0f && s->pos.y == 10.0f && s->buildFacing == 0);
		CHECK(!s->activated && s->eco.storage.energy == 0.0f && sim.GetTeam(0)->resStorage.energy == 5000.0f);
		CHECK(sim.Blocking().BlockCount(37, 25) == 1 && sim.Blocking().BlockCount(32, 20) == 0);   // blocks by its yardmap already
		const std::vector<Sim::UnitEvent> events = sim.TakeUnitEvents();
		CHECK(events.size() == 1 && events[0].type == Sim::UnitEvent::Created && events[0].id == solar && events[0].builder == con
		      && events[0].defId == 10 && events[0].pos.x == 296.0f);
	}
	// every frame: buildSpeed / buildTime of progress, that share of the cost
	// from the team, that share of the health
	const float buildSpeed = (1.0f / 30.0f) * 90.0f;
	const float step = buildSpeed / 900.0f;
	float progress = 0.0f, health = 0.1f, metal = 1000.0f, energy = 1000.0f;
	// (the first frame goes to levelling the ground, even where there is
	// nothing to level: CBuilder::UpdateTerraform comes before UpdateBuild)
	sim.Step();
	CHECK(sim.GetUnit(solar)->buildProgress == 0.0f && sim.GetUnit(solar)->groundLevelled);
	for (int f = 1; f < 60; ++f) {
		sim.Step();
		progress += step;
		health = std::min(health + 400.0f * step, 400.0f);
		metal -= 120.0f * step;
		energy -= 600.0f * step;
	}
	CHECK(sim.GetUnit(solar)->buildProgress == progress && sim.GetUnit(solar)->health == health);
	CHECK(sim.GetTeam(0)->res.metal == metal && sim.GetTeam(0)->res.energy == energy);
	CHECK(sim.GetUnit(solar)->beingBuilt && sim.GetUnit(con)->queue.size() == 1);
	CHECK(sim.GetUnit(con)->eco.resourcesUse.metal > 0.0f);             // the builder is the one who spends
	// a frame under construction earns nothing although its slow updates run
	CHECK(sim.GetUnit(solar)->eco.resourcesMake.energy == 0.0f);

	// completion: 1 / step frames in all (the last step is clamped to what is missing)
	int frames = 60;
	while (sim.GetUnit(solar)->beingBuilt && frames < 400) { sim.Step(); ++frames; }
	// one levelling frame, then as many steps as it takes floats to add up to 1
	int steps = 0;
	for (float p = 0.0f; p < 1.0f; ++steps) p += std::min(step, 1.0f - p);
	CHECK(steps == 301 && frames == steps + 1);
	{
		const Unit* s = sim.GetUnit(solar);
		CHECK(!s->beingBuilt && s->buildProgress == 1.0f && s->health == 400.0f && s->activated);
		CHECK(s->eco.storage.energy == 50.0f && sim.GetTeam(0)->resStorage.energy == 5050.0f);
		// the whole cost, give or take float rounding of 300 steps
		CHECK_NEAR(1000.0f - sim.GetTeam(0)->res.metal, 120.0f, 0.02);
		bool finished = false;
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) finished = finished || (ev.type == Sim::UnitEvent::Finished && ev.id == solar);
		CHECK(finished);
	}
	// the builder lets go on the next frame and its order ends on its next slow update
	sim.Step();
	CHECK(sim.GetUnitIsBuilding(con) == -1);
	StepFrames(sim, 15);
	CHECK(sim.GetUnit(con)->queue.empty() && !sim.GetUnit(con)->cai.building);
	// and the finished solar now earns
	StepFrames(sim, 30);
	CHECK(sim.GetUnit(solar)->eco.resourcesMake.energy == 20.0f);

	// out of range: the builder walks until the site is within its build
	// distance plus the buildee's radius, then starts; a queued second build
	// follows; an order for a blocked site is refused
	Sim far;
	InitBuildSim(far);
	const int walker = far.CreateUnit(1, 0, 60.0f, 200.0f, 0);
	CHECK(far.GiveOrder(walker, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	CHECK(far.GiveOrder(walker, Command::Build(12, 300.0f, 10.0f, 330.0f, 0, OPT_SHIFT)));
	CHECK(FirstCreated(far, 10) == -1 && far.GetUnit(walker)->queue.size() == 2);
	int startFrame = -1;
	for (int f = 0; f < 400 && startFrame < 0; ++f) {
		far.Step();
		if (FirstCreated(far, 10) >= 0) startFrame = f;
	}
	CHECK(startFrame > 30);
	const float dist = std::sqrt(far.GetUnit(walker)->pos.SqDistance2D(Vec3(296.0f, 0.0f, 200.0f)));
	CHECK(dist <= 140.0f && dist > 100.0f);                             // stopped as soon as it was in range
	CHECK(!far.GiveOrder(walker, Command::Build(12, 296.0f, 10.0f, 200.0f, 0, OPT_SHIFT)));   // on the solar's frame
	CHECK(!far.GiveOrder(far.CreateUnit(3, 0, 400.0f, 400.0f, 0), Command::Build(12, 100.0f, 10.0f, 400.0f, 0)));   // not a builder
	CHECK(!far.GiveOrder(walker, Command::Build(3, 100.0f, 10.0f, 400.0f, 0, OPT_SHIFT)));     // not among its build options
	int wallFrame = -1;
	for (int f = 0; f < 900 && wallFrame < 0; ++f) {
		far.Step();
		if (FirstCreated(far, 12) >= 0) wallFrame = f;
	}
	CHECK(wallFrame > 0 && !far.GetUnit(FirstCreated(far, 10))->beingBuilt);
	for (int f = 0; f < 200; ++f) far.Step();
	CHECK(!far.GetUnit(FirstCreated(far, 12))->beingBuilt && far.GetUnit(walker)->queue.empty());

	// a stop order ends the build: the builder lets go, the frame stays
	Sim stop;
	InitBuildSim(stop);
	const int c2 = stop.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(stop.GiveOrder(c2, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	StepFrames(stop, 30);
	CHECK(stop.GiveOrder(c2, Command::Stop()));
	const int frame = FirstCreated(stop, 10);
	const float before = stop.GetUnit(frame)->buildProgress;
	StepFrames(stop, 30);
	CHECK(stop.GetUnitIsBuilding(c2) == -1 && stop.GetUnit(frame)->buildProgress == before && before > 0.0f);
	// a new build order on the same spot picks the frame up again
	CHECK(stop.GiveOrder(c2, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	StepFrames(stop, 20);
	CHECK(stop.GetUnitIsBuilding(c2) == frame && stop.GetUnit(frame)->buildProgress > before);
	CHECK(FirstCreated(stop, 10) == frame && stop.UnitCount() == 2);
}

void TestBuildStall() {
	// All or nothing: a step the team cannot pay for in full is not taken,
	// nothing is used, and the request still counts as pull.
	Sim sim;
	InitBuildSim(sim, Map::Flat(64, 64, 10.0f), 0.0f, 1000.0f);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	const int solar = FirstCreated(sim, 10);
	CHECK(solar >= 0);
	StepFrames(sim, 31);
	const float step = ((1.0f / 30.0f) * 90.0f) / 900.0f;
	CHECK(sim.GetUnit(solar)->buildProgress == 0.0f && sim.GetUnit(solar)->health == 0.1f);
	CHECK(sim.GetTeam(0)->res.metal == 0.0f && sim.GetTeam(0)->res.energy == 1000.0f);     // no energy taken either
	CHECK(sim.GetTeam(0)->resPrevExpense.metal == 0.0f && sim.GetTeam(0)->resPrevExpense.energy == 0.0f);
	CHECK_NEAR(sim.GetTeam(0)->resPrevPull.metal, 120.0f * step * 30.0f, 1e-4);            // 30 frames of asking
	CHECK_NEAR(sim.GetTeam(0)->resPrevPull.energy, 600.0f * step * 30.0f, 1e-3);
	// enough for exactly two steps: two are taken
	CHECK(sim.SetTeamResource(0, "m", 120.0f * step * 2.5f));
	StepFrames(sim, 10);
	CHECK(sim.GetUnit(solar)->buildProgress == step + step);
	CHECK(sim.GetTeam(0)->res.metal < 120.0f * step && sim.GetTeam(0)->res.metal > 0.0f);
	// the stalled frame does not decay while the builder keeps asking
	StepFrames(sim, 300);
	CHECK(sim.GetUnit(solar) != nullptr && sim.GetUnit(solar)->buildProgress == step + step);

	// a game rule can veto steps (Recoil's AllowUnitBuildStep callin)
	Sim veto;
	InitBuildSim(veto);
	const int c = veto.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	int asked = 0;
	Sim::ConstructionCallins callins;
	callins.allowUnitBuildStep = [&asked](int, int, float) { ++asked; return false; };
	veto.SetConstructionCallins(callins);
	CHECK(veto.GiveOrder(c, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	StepFrames(veto, 20);
	CHECK(asked == 20 && veto.GetUnit(FirstCreated(veto, 10))->buildProgress == 0.0f && veto.GetTeam(0)->res.metal == 1000.0f);
}

void TestBuildAssist() {
	// A second builder told to REPAIR the frame adds its build power.
	Sim sim;
	InitBuildSim(sim);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int helper = sim.CreateUnit(2, 0, 200.0f, 260.0f, 0);
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	const int solar = FirstCreated(sim, 10);
	StepFrames(sim, 10);
	const float stepA = ((1.0f / 30.0f) * 90.0f) / 900.0f;
	const float stepB = ((1.0f / 30.0f) * 60.0f) / 900.0f;
	float progress = 0.0f;
	for (int i = 0; i < 9; ++i) progress += stepA;                     // nine build steps after the levelling frame
	CHECK(sim.GetUnit(solar)->buildProgress == progress);
	CHECK(sim.GiveOrder(helper, Command::Repair(solar)));
	CHECK(sim.GetUnitIsBuilding(helper) == solar);                      // in range: it starts at once
	for (int i = 0; i < 20; ++i) {
		sim.Step();
		progress += stepA;                                                // units update in creation order
		progress += stepB;
	}
	CHECK(sim.GetUnit(solar)->buildProgress == progress);
	// both let go when it is finished, and the helper's order ends
	int frames = 0;
	while (sim.GetUnit(solar)->beingBuilt && frames < 400) { sim.Step(); ++frames; }
	CHECK(frames < 160);                                                 // 302 frames alone
	StepFrames(sim, 17);
	CHECK(sim.GetUnitIsBuilding(con) == -1 && sim.GetUnitIsBuilding(helper) == -1);
	CHECK(sim.GetUnit(helper)->queue.empty() && sim.GetUnit(con)->queue.empty());

	// GUARD: a builder guarding another one helps with whatever that one builds
	Sim guard;
	InitBuildSim(guard);
	const int lead = guard.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int follower = guard.CreateUnit(2, 0, 200.0f, 260.0f, 0);
	CHECK(guard.GiveOrder(follower, Command::Guard(lead)));
	CHECK(!guard.GiveOrder(follower, Command::Guard(follower)));         // not itself
	StepFrames(guard, 20);
	CHECK(guard.GetUnitIsBuilding(follower) == -1 && guard.GetUnit(follower)->queue.size() == 1);
	CHECK(guard.GiveOrder(lead, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	StepFrames(guard, 40);
	const int guarded = FirstCreated(guard, 10);
	CHECK(guard.GetUnitIsBuilding(lead) == guarded && guard.GetUnitIsBuilding(follower) == guarded);
	CHECK(guard.GetUnit(follower)->queue.size() == 2 && guard.GetUnit(follower)->queue.front().id == CMD_REPAIR);   // pushed in front of the guard order
	while (guard.GetUnit(guarded)->beingBuilt && guard.Frame() < 400) guard.Step();
	CHECK(guard.Frame() < 250);
	StepFrames(guard, 20);
	CHECK(guard.GetUnit(follower)->queue.size() == 1 && guard.GetUnit(follower)->queue.front().id == CMD_GUARD);    // back to guarding

	// a builder may not help what it cannot assist; a plain unit takes no REPAIR order
	CHECK(!sim.GiveOrder(sim.CreateUnit(3, 0, 100.0f, 100.0f, 0), Command::Repair(solar)));
	// repair of something finished and undamaged ends at once
	CHECK(sim.GiveOrder(helper, Command::Repair(solar)));
	CHECK(sim.GetUnit(helper)->queue.empty());
}

void TestStaticBuilder() {
	// A builder that cannot move (a nano turret): CBuilderCAI with a static
	// mover. It takes REPAIR, RECLAIM, GUARD, FIGHT and PATROL, works on what
	// is within its build distance (plus the target's radius) and waits for
	// what is not.
	Sim sim;
	InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 3000.0f, 1000.0f);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int nano = sim.CreateUnit(20, 0, 300.0f, 300.0f, 0);
	const Unit* n = sim.GetUnit(nano);
	CHECK(n->def->isStaticBuilder && !n->def->isFactory && n->moveDef == nullptr && n->immobile);
	CHECK(n->moveState == MOVESTATE_MANEUVER);                          // UnitDef: what cannot move defaults to manoeuvre
	CHECK(sim.GetUnit(con)->moveState == MOVESTATE_MANEUVER);           // "none" in the definition: CUnit's default
	// orders it cannot take
	CHECK(!sim.GiveOrder(nano, Command::Move(400.0f, 10.0f, 400.0f)));
	CHECK(!sim.GiveOrder(nano, Command::Build(10, 380.0f, 10.0f, 300.0f, 0)));   // not one of its build options
	CHECK(!sim.GiveOrder(nano, Command::Repeat(true)));                 // canRepeat = false
	CHECK(!sim.GiveOrder(nano, Command::Guard(nano)));
	CHECK(sim.GiveOrder(nano, Command::MoveState(MOVESTATE_HOLDPOS)) && n->moveState == MOVESTATE_HOLDPOS && n->queue.empty());

	// REPAIR of a build frame in reach: it starts at once and adds 150 / 30 a frame
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	const int solar = FirstCreated(sim, 10);
	CHECK(solar >= 0);
	StepFrames(sim, 5);
	const float before = sim.GetUnit(solar)->buildProgress;
	CHECK(sim.GiveOrder(nano, Command::Repair(solar)));
	CHECK(sim.GetUnitIsBuilding(nano) == solar);
	sim.Step();
	const float stepCon = ((1.0f / 30.0f) * 90.0f) / 900.0f, stepNano = ((1.0f / 30.0f) * 150.0f) / 900.0f;
	CHECK(sim.GetUnit(solar)->buildProgress == (before + stepCon) + stepNano);
	while (sim.GetUnit(solar)->beingBuilt && sim.Frame() < 400) sim.Step();
	CHECK(sim.Frame() < 130);                                             // 300 frames for the bot alone
	StepFrames(sim, 16);
	CHECK(n->queue.empty() && sim.GetUnitIsBuilding(nano) == -1);

	// a frame out of reach (it stands 400 elmos away; reach is 200 + 40): the
	// order is kept and nothing happens; an order the turret gave itself for
	// such a target (internal, one parameter) is dropped on its slow update
	CHECK(sim.GiveOrder(con, Command::Build(10, 700.0f, 10.0f, 300.0f, 0)));
	for (int f = 0; f < 600 && sim.GetUnitIsBuilding(con) < 0; ++f) sim.Step();
	const int far = sim.GetUnitIsBuilding(con);
	CHECK(far >= 0 && far != solar);
	CHECK(sim.GiveOrder(con, Command::Stop()));                           // leave the frame as it is
	CHECK(sim.GiveOrder(nano, Command::Repair(far)));
	StepFrames(sim, 31);
	CHECK(n->queue.size() == 1 && n->queue.front().id == CMD_REPAIR && sim.GetUnitIsBuilding(nano) == -1);
	const float farProgress = sim.GetUnit(far)->buildProgress;
	CHECK(sim.GiveOrder(nano, Command::Repair(far, OPT_INTERNAL)));
	CHECK(n->queue.empty());                                              // CBuilderCAI::OutOfImmobileRange, on its first look
	StepFrames(sim, 16);
	CHECK(sim.GetUnit(far)->buildProgress <= farProgress);

	// FIGHT, the order BAR's ImmobileBuilder widget gives every nano turret
	// (50 elmos off, so it never counts as reached): nothing in reach, so
	// the far frame is not locked on to and the order stays as it is
	CHECK(sim.GiveOrder(nano, Command::MoveState(MOVESTATE_MANEUVER)));
	CHECK(sim.GiveOrder(nano, Command::Fight(350.0f, 10.0f, 350.0f, OPT_META)));
	StepFrames(sim, 31);
	CHECK(n->queue.size() == 1 && n->queue.front().id == CMD_FIGHT && sim.GetUnitIsBuilding(nano) == -1);
	// what the search finds counts by its model radius (60 here), what the
	// turret reaches by the radius builders must come to (10): a frame 240
	// elmos away is found and not locked on to
	CHECK(sim.GiveOrder(con, Command::Build(21, 540.0f, 10.0f, 300.0f, 0)));
	for (int f = 0; f < 600 && sim.GetUnitIsBuilding(con) < 0; ++f) sim.Step();
	const int blob = sim.GetUnitIsBuilding(con);
	CHECK(blob >= 0 && sim.GetUnit(blob)->def->id == 21 && sim.GetUnit(blob)->pos.x == 544.0f);
	CHECK(sim.GiveOrder(con, Command::Stop()));
	StepFrames(sim, 31);
	CHECK(n->queue.size() == 1 && n->queue.front().id == CMD_FIGHT && sim.GetUnitIsBuilding(nano) == -1);
	CHECK(sim.GiveOrder(con, Command::ReclaimUnit(blob)));
	for (int f = 0; f < 600 && sim.GetUnit(blob) != nullptr; ++f) sim.Step();
	CHECK(sim.GetUnit(blob) == nullptr);
	// a frame in reach is found on the next slow update: REPAIR (the unit,
	// then the search position and radius) in front, the way back behind it
	CHECK(sim.GiveOrder(con, Command::Build(12, 380.0f, 10.0f, 300.0f, 0)));
	for (int f = 0; f < 600 && sim.GetUnitIsBuilding(con) < 0; ++f) sim.Step();
	const int wall = sim.GetUnitIsBuilding(con);
	CHECK(wall >= 0 && sim.GetUnit(wall)->def->id == 12);
	CHECK(sim.GiveOrder(con, Command::Stop()));
	StepFrames(sim, 16);
	CHECK(n->queue.size() == 3 && sim.GetUnitIsBuilding(nano) == wall);
	if (n->queue.size() == 3) {
		const Command& front = n->queue.front();
		CHECK(front.id == CMD_REPAIR && front.numParams == 5 && int(front.params[0]) == wall && front.IsInternalOrder());
		CHECK(front.params[4] == 200.0f && (front.options & OPT_META));    // the search radius: its build distance, no more
		CHECK(n->queue[1].id == CMD_FIGHT && n->queue[1].numParams == 6 && n->queue[2].id == CMD_FIGHT && n->queue[2].numParams == 3);
		CHECK(n->queue[0].tag != n->queue[1].tag && n->queue[1].tag != n->queue[2].tag && n->queue[2].tag != 0);
	}
	while (sim.GetUnit(wall)->beingBuilt && sim.Frame() < 2000) sim.Step();
	CHECK(!sim.GetUnit(wall)->beingBuilt);
	StepFrames(sim, 31);
	CHECK(n->queue.size() == 1 && n->queue.front().id == CMD_FIGHT && n->queue.front().numParams == 3);   // back to the plain order

	// a tree in reach is reclaimed while the team has room for its energy,
	// and left alone when the storage is full (FIGHT checks resources)
	std::string error;
	CHECK(sim.SetTeamResource(0, "e", 9000.0f));                          // as much as fits: the storage, the solar collector's included
	CHECK(sim.GetTeam(0)->res.energy == sim.GetTeam(0)->resStorage.energy);
	const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 400.0f, 0, &error);
	const int farTree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 560.0f, 0, &error);
	StepFrames(sim, 31);
	CHECK(sim.GetFeature(tree) != nullptr && sim.GetFeature(tree)->reclaimLeft == 1.0f && n->queue.size() == 1);
	CHECK(sim.SetTeamResource(0, "e", 100.0f));
	StepFrames(sim, 46);
	CHECK(sim.GetFeature(tree) == nullptr);                               // 60 / 5 = 12 frames once found
	StepFrames(sim, 46);
	CHECK(sim.GetFeature(farTree) != nullptr && sim.GetFeature(farTree)->reclaimLeft == 1.0f);   // 260 elmos: out of reach
	CHECK(n->queue.size() == 1 && n->queue.front().id == CMD_FIGHT);

	// GUARD: it helps with what the guarded builder builds, in reach or not at all
	CHECK(sim.GiveOrder(nano, Command::Guard(con)));
	CHECK(sim.GiveOrder(con, Command::Build(12, 340.0f, 10.0f, 380.0f, 0)));
	for (int f = 0; f < 600 && sim.GetUnitIsBuilding(con) < 0; ++f) sim.Step();
	const int wall2 = sim.GetUnitIsBuilding(con);
	StepFrames(sim, 16);
	CHECK(wall2 >= 0 && sim.GetUnitIsBuilding(nano) == wall2 && n->queue.size() == 2 && n->queue.front().id == CMD_REPAIR);

	// the hash sees its move state and what it picked
	Sim a, b;
	InitBuildSim(a); InitBuildSim(b);
	const int na = a.CreateUnit(20, 0, 300.0f, 300.0f, 0), nb = b.CreateUnit(20, 0, 300.0f, 300.0f, 0);
	CHECK(a.StateHash() == b.StateHash());
	CHECK(a.GiveOrder(na, Command::MoveState(MOVESTATE_ROAM)));
	CHECK(a.StateHash() != b.StateHash());
	CHECK(b.GiveOrder(nb, Command::MoveState(MOVESTATE_ROAM)));
	CHECK(a.StateHash() == b.StateHash());
}

void TestAreaOrders() {
	// Area RECLAIM (four parameters: position and radius): the order stays in
	// the queue and, each time it runs, puts an internal RECLAIM for the
	// feature nearest the builder in front of itself (CBuilderCAI::
	// FindReclaimTargetAndReclaim); it ends when the area holds nothing more.
	std::string error;
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 1000.0f, 100.0f);
		const int con = sim.CreateUnit(1, 0, 200.0f, 400.0f, 0);
		const int treeDef = sim.Defs().FindFeatureDef("tree");
		const int t1 = sim.CreateFeature(treeDef, 420.0f, 400.0f, 0, &error);     // nearest the builder
		const int t2 = sim.CreateFeature(treeDef, 500.0f, 400.0f, 0, &error);     // the area's centre
		const int t3 = sim.CreateFeature(treeDef, 560.0f, 440.0f, 0, &error);
		const int out = sim.CreateFeature(treeDef, 700.0f, 400.0f, 0, &error);    // 200 from the centre: outside (radius 100 + its own 20)
		const int rock = sim.CreateFeature(sim.Defs().FindFeatureDef("rock"), 500.0f, 460.0f, 0, &error);   // not reclaimable
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 100.0f)));
		const Unit* c = sim.GetUnit(con);
		CHECK(c->queue.size() == 2);
		if (c->queue.size() == 2) {
			const Command& front = c->queue.front();
			CHECK(front.id == CMD_RECLAIM && front.numParams == 5 && front.IsInternalOrder() && int(front.params[0]) == t1 + RECOIL_MAX_UNITS);
			CHECK(front.params[1] == 500.0f && front.params[3] == 400.0f && front.params[4] == 100.0f);
			CHECK(c->queue[1].id == CMD_RECLAIM && c->queue[1].numParams == 4 && !c->queue[1].IsInternalOrder());
		}
		// they go nearest first: t1, t2, t3
		int goneFrame[3] = {-1, -1, -1};
		for (int f = 0; f < 1200 && !c->queue.empty(); ++f) {
			sim.Step();
			const int ids[3] = {t1, t2, t3};
			for (int i = 0; i < 3; ++i) if (goneFrame[i] < 0 && sim.GetFeature(ids[i]) == nullptr) goneFrame[i] = sim.Frame();
		}
		CHECK(goneFrame[0] > 0 && goneFrame[0] < goneFrame[1] && goneFrame[1] < goneFrame[2]);
		CHECK(c->queue.empty() && sim.GetFeature(out) != nullptr && sim.GetFeature(rock) != nullptr);
		CHECK(sim.GetFeature(out)->reclaimLeft == 1.0f);
		CHECK_NEAR(sim.GetTeam(0)->res.energy, 100.0f + 750.0f, 1e-2);

		// OPT_ALT keeps the order when the area is empty; what appears later is taken
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 100.0f, OPT_ALT)));
		StepFrames(sim, 40);
		CHECK(c->queue.size() == 1 && c->queue.front().numParams == 4);
		const int late = sim.CreateFeature(treeDef, 480.0f, 420.0f, 0, &error);
		for (int f = 0; f < 300 && sim.GetFeature(late) != nullptr; ++f) sim.Step();
		CHECK(sim.GetFeature(late) == nullptr && c->queue.size() >= 1 && c->queue.back().numParams == 4);
		// an area order needs no reclaimable target to be accepted, a unit that cannot reclaim does not take it
		CHECK(!sim.GiveOrder(con, Command::AreaReclaim(-50.0f, 10.0f, 400.0f, 100.0f)));    // off the map
	}

	// The options. Without OPT_META units are left alone; with it they come
	// first (a unit standing still before anything else); with OPT_META and
	// OPT_CONTROL only enemy units count; a friendly builder with orders is
	// never taken. OPT_CONTROL alone: features that are not auto-reclaimable
	// count too, and one with metal is preferred to a nearer one without.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 1000.0f, 100.0f);
		const int con = sim.CreateUnit(1, 0, 300.0f, 400.0f, 0);
		const int own = sim.CreateUnit(12, 0, 440.0f, 400.0f, 0);          // a wall of ours
		const int enemy = sim.CreateUnit(12, 1, 540.0f, 400.0f, 0);        // one of theirs, further off
		const int busy = sim.CreateUnit(2, 0, 500.0f, 460.0f, 0);          // an allied builder ...
		CHECK(sim.GiveOrder(busy, Command::Guard(con)));                    // ... with something to do
		const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 400.0f, 420.0f, 0, &error);
		const Unit* c = sim.GetUnit(con);

		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 150.0f, uint8_t(OPT_META | OPT_CONTROL))));
		CHECK(c->queue.size() == 2 && int(c->queue.front().params[0]) == enemy);
		for (int f = 0; f < 600 && !c->queue.empty(); ++f) sim.Step();
		CHECK(c->queue.empty() && sim.GetUnit(enemy) == nullptr && sim.GetUnit(own) != nullptr && sim.GetFeature(tree) != nullptr);
		CHECK(sim.GetTeam(0)->res.metal == 1030.0f);                        // the wall's metal, to the builder's team

		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 150.0f, OPT_META)));
		CHECK(c->queue.size() == 2 && int(c->queue.front().params[0]) == own);   // the unit before the nearer tree
		for (int f = 0; f < 900 && !c->queue.empty(); ++f) sim.Step();
		CHECK(c->queue.empty() && sim.GetUnit(own) == nullptr && sim.GetFeature(tree) == nullptr);
		CHECK(sim.GetUnit(busy) != nullptr && sim.GetUnit(busy)->health == sim.GetUnit(busy)->maxHealth);

		// no META: a unit in the area is not a target
		const int own2 = sim.CreateUnit(12, 0, 440.0f, 400.0f, 0);
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 150.0f)));
		CHECK(c->queue.empty() && sim.GetUnit(own2)->health == sim.GetUnit(own2)->maxHealth);

		// CONTROL: scrap (not auto-reclaimable, metal) and a nearer tree
		const int scrap = sim.CreateFeature(sim.Defs().FindFeatureDef("scrap"), 560.0f, 400.0f, 0, &error);
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 150.0f)));
		CHECK(c->queue.empty() && sim.GetFeature(scrap) != nullptr);        // alone in the area, it is not a target
		const int tree2 = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 400.0f, 420.0f, 0, &error);
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 150.0f)));
		CHECK(c->queue.size() == 2 && int(c->queue.front().params[0]) == tree2 + RECOIL_MAX_UNITS);   // plain: the tree; the scrap does not count
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(500.0f, 10.0f, 400.0f, 150.0f, OPT_CONTROL)));
		CHECK(c->queue.size() == 2 && int(c->queue.front().params[0]) == scrap + RECOIL_MAX_UNITS);   // metal first
		for (int f = 0; f < 900 && !c->queue.empty(); ++f) sim.Step();
		CHECK(c->queue.empty() && sim.GetFeature(scrap) == nullptr && sim.GetFeature(tree2) == nullptr);
		CHECK(sim.GetTeam(0)->res.metal == 1100.0f);                        // two walls at 30 and the scrap's 40
	}

	// Units: one that stands still is taken before a nearer one that moves,
	// and a target that has got more than 100 elmos beyond the area is given up.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 1000.0f, 100.0f);
		const int con = sim.CreateUnit(1, 0, 300.0f, 400.0f, 0);
		const int walker = sim.CreateUnit(4, 0, 400.0f, 400.0f, 0);        // nearer, and about to move
		const int still = sim.CreateUnit(12, 0, 540.0f, 400.0f, 0);
		const Unit* c = sim.GetUnit(con);
		CHECK(sim.GiveOrder(walker, Command::Move(400.0f, 10.0f, 700.0f)));
		StepFrames(sim, 12);
		CHECK(sim.GetUnit(walker)->moving);
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(480.0f, 10.0f, 400.0f, 150.0f, OPT_META)));
		CHECK(c->queue.size() == 2 && int(c->queue.front().params[0]) == still);
		// the walker alone: taken while it is in the area, dropped once it is
		// more than the radius + 100 from the centre (it walks 300 elmos off)
		CHECK(sim.GiveOrder(con, Command::Stop()));
		CHECK(sim.DestroyUnit(still));
		CHECK(sim.GiveOrder(walker, Command::Stop()));
		StepFrames(sim, 20);
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(480.0f, 10.0f, 400.0f, 150.0f, uint8_t(OPT_META | OPT_ALT))));
		CHECK(c->queue.size() == 2 && int(c->queue.front().params[0]) == walker);
		CHECK(sim.GiveOrder(walker, Command::Move(400.0f, 10.0f, 900.0f)));
		bool dropped = false;
		for (int f = 0; f < 600 && !dropped; ++f) {
			sim.Step();
			dropped = (c->queue.size() == 1);                                 // only the area order (kept by OPT_ALT) is left
		}
		CHECK(dropped && sim.GetUnit(walker) != nullptr);
		if (sim.GetUnit(walker) != nullptr) {
			const float d = sim.GetUnit(walker)->pos.Distance2D(Vec3(480.0f, 0.0f, 400.0f));
			CHECK(d > 250.0f && d < 250.0f + 60.0f);                          // dropped within two looks of crossing the line
		}
	}

	// While it reclaims, every fifth look (75 frames) it checks for something
	// nearer and, finding it, drops the target for the area order to pick
	// again. "Nearer" is Recoil's comparison, kept: a candidate's distance from
	// the builder against the current target's distance from the area's centre.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 1000.0f, 100.0f);
		const int con = sim.CreateUnit(1, 0, 300.0f, 400.0f, 0);
		const int oak = sim.CreateFeature(sim.Defs().FindFeatureDef("oak"), 380.0f, 400.0f, 0, &error);   // 2,000 frames of work
		CHECK(sim.GiveOrder(con, Command::AreaReclaim(440.0f, 10.0f, 400.0f, 150.0f)));    // the oak is 60 from the centre
		const Unit* c = sim.GetUnit(con);
		StepFrames(sim, 20);
		CHECK(sim.GetFeature(oak) != nullptr && sim.GetFeature(oak)->reclaimLeft < 1.0f && !c->queue.empty() && int(c->queue.front().params[0]) == oak + RECOIL_MAX_UNITS);
		const int nearer = sim.CreateFeature(sim.Defs().FindFeatureDef("oak"), 320.0f, 400.0f, 0, &error);  // 20 from the builder
		bool switched = false;
		for (int f = 0; f < 80 && !switched; ++f) {
			sim.Step();
			switched = (!c->queue.empty() && int(c->queue.front().params[0]) == nearer + RECOIL_MAX_UNITS);
		}
		CHECK(switched);
	}

	// A static builder takes an area order too, and only what it can reach.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 1000.0f, 100.0f);
		const int nano = sim.CreateUnit(20, 0, 300.0f, 400.0f, 0);
		const int inReach = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 480.0f, 400.0f, 0, &error);     // 180 away
		const int outOfReach = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 560.0f, 400.0f, 0, &error);  // 260 away; reach 200 + 20
		CHECK(sim.GiveOrder(nano, Command::AreaReclaim(520.0f, 10.0f, 400.0f, 100.0f)));
		for (int f = 0; f < 200 && !sim.GetUnit(nano)->queue.empty(); ++f) sim.Step();
		CHECK(sim.GetUnit(nano)->queue.empty());
		CHECK(sim.GetFeature(inReach) == nullptr && sim.GetFeature(outOfReach) != nullptr && sim.GetFeature(outOfReach)->reclaimLeft == 1.0f);
	}

	// Area REPAIR: the nearest unit that wants repair or help, one after the
	// other; with OPT_META only finished units (which nothing can damage yet).
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 3000.0f, 3000.0f);
		const int con = sim.CreateUnit(1, 0, 200.0f, 400.0f, 0);
		const int helper = sim.CreateUnit(2, 0, 560.0f, 400.0f, 0);
		const Unit* h = sim.GetUnit(helper);
		// two frames, started and left
		CHECK(sim.GiveOrder(con, Command::Build(12, 300.0f, 10.0f, 400.0f, 0)));
		for (int f = 0; f < 300 && sim.GetUnitIsBuilding(con) < 0; ++f) sim.Step();
		const int wallA = sim.GetUnitIsBuilding(con);
		StepFrames(sim, 70);                                                // 70 of its 100 build steps
		CHECK(sim.GiveOrder(con, Command::Build(12, 300.0f, 10.0f, 480.0f, 0)));
		for (int f = 0; f < 300 && (sim.GetUnitIsBuilding(con) < 0 || sim.GetUnitIsBuilding(con) == wallA); ++f) sim.Step();
		const int wallB = sim.GetUnitIsBuilding(con);
		StepFrames(sim, 70);
		CHECK(wallA >= 0 && wallB >= 0 && wallA != wallB);
		CHECK(sim.GiveOrder(con, Command::Stop()));
		if (sim.GetUnit(wallA) == nullptr || sim.GetUnit(wallB) == nullptr) { CHECK(false); return; }
		CHECK(sim.GetUnit(wallA)->beingBuilt && sim.GetUnit(wallB)->beingBuilt);

		CHECK(sim.GiveOrder(helper, Command::AreaRepair(300.0f, 10.0f, 440.0f, 100.0f, OPT_META)));
		CHECK(h->queue.empty());                                            // finished units only: nothing to do
		CHECK(sim.GiveOrder(helper, Command::AreaRepair(300.0f, 10.0f, 440.0f, 100.0f)));
		CHECK(h->queue.size() == 2 && h->queue.front().id == CMD_REPAIR && h->queue.front().numParams == 5 && h->queue.front().IsInternalOrder());
		const int first = h->queue.empty() ? -1 : int(h->queue.front().params[0]);
		CHECK(first == wallA || first == wallB);
		const float dA = sim.GetUnit(wallA)->pos.SqDistance2D(h->pos), dB = sim.GetUnit(wallB)->pos.SqDistance2D(h->pos);
		CHECK(first == ((dA <= dB) ? wallA : wallB));                       // nearest the helper
		for (int f = 0; f < 1500 && !h->queue.empty(); ++f) sim.Step();
		CHECK(h->queue.empty() && sim.GetUnit(wallA) != nullptr && sim.GetUnit(wallB) != nullptr);
		if (sim.GetUnit(wallA) != nullptr && sim.GetUnit(wallB) != nullptr) CHECK(!sim.GetUnit(wallA)->beingBuilt && !sim.GetUnit(wallB)->beingBuilt);
		// nothing in the circle: accepted, and over at once
		CHECK(sim.GiveOrder(helper, Command::AreaRepair(900.0f, 10.0f, 900.0f, 50.0f)));
		CHECK(h->queue.empty());
		CHECK(sim.GiveOrder(helper, Command::AreaRepair(900.0f, 10.0f, 900.0f, 50.0f, OPT_ALT)));
		CHECK(h->queue.size() == 1);
	}
}

void TestQueueOrders() {
	// WAIT (CCommandAI::GiveWaitCommand): in front of the queue it stops the
	// unit and everything behind it waits; given again it is taken off, and
	// the unit goes on at its next slow update.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f));
		const int bot = sim.CreateUnit(3, 0, 200.0f, 400.0f, 0);
		const Unit* b = sim.GetUnit(bot);
		CHECK(sim.GiveOrder(bot, Command::Move(600.0f, 10.0f, 400.0f)));
		StepFrames(sim, 60);
		const float xBefore = b->pos.x;
		CHECK(xBefore > 230.0f && b->moving);
		CHECK(sim.GiveOrder(bot, Command::Wait()));
		CHECK(b->queue.size() == 2 && b->queue.front().id == CMD_WAIT && b->queue[1].id == CMD_MOVE);
		StepFrames(sim, 60);
		CHECK(!b->moving && b->pos.x < xBefore + 30.0f);
		const float xHeld = b->pos.x;
		StepFrames(sim, 45);
		CHECK(b->pos.x == xHeld && b->queue.size() == 2);
		CHECK(sim.GiveOrder(bot, Command::Wait()));
		CHECK(b->queue.size() == 1 && b->queue.front().id == CMD_MOVE);
		CHECK(b->pos.x == xHeld && !b->moving);                             // not at once: on its next slow update
		for (int f = 0; f < 600 && !b->queue.empty(); ++f) sim.Step();
		CHECK(b->queue.empty() && std::fabs(b->pos.x - 600.0f) < 12.0f);

		// with shift it goes to the back, and a second one takes it off again
		CHECK(sim.GiveOrder(bot, Command::Move(300.0f, 10.0f, 400.0f)));
		CHECK(sim.GiveOrder(bot, Command::Wait(OPT_SHIFT)) && b->queue.size() == 2 && b->queue.back().id == CMD_WAIT);
		CHECK(sim.GiveOrder(bot, Command::Wait(OPT_SHIFT)) && b->queue.size() == 1);
		// a queued order given again (same kind, same spot) is cancelled, and a
		// WAIT right behind it goes with it (CCommandAI::CancelCommands)
		CHECK(sim.GiveOrder(bot, Command::Move(500.0f, 10.0f, 500.0f, OPT_SHIFT)));
		CHECK(sim.GiveOrder(bot, Command::Wait(OPT_SHIFT)) && b->queue.size() == 3);
		CHECK(sim.GiveOrder(bot, Command::Move(505.0f, 10.0f, 500.0f, OPT_SHIFT)));
		CHECK(b->queue.size() == 1 && b->queue.front().params[0] == 300.0f);
		CHECK(sim.GiveOrder(bot, Command::Move(540.0f, 10.0f, 500.0f, OPT_SHIFT)) && b->queue.size() == 2);   // 17 elmos or more apart: both stay
	}

	// A builder that is told to wait holds its build: nothing is spent, and
	// the frame does not decay (CBuilder::UpdateBuild adds zero build power).
	{
		Sim sim;
		InitBuildSim(sim);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
		const int solar = FirstCreated(sim, 10);
		StepFrames(sim, 30);
		CHECK(sim.GiveOrder(con, Command::Wait()));
		sim.Step();
		const float held = sim.GetUnit(solar)->buildProgress;
		const float metal = sim.GetTeam(0)->res.metal;
		CHECK(held > 0.0f && held < 1.0f);
		StepFrames(sim, 300);                                               // three times the decay time of these rules
		CHECK(sim.GetUnit(solar) != nullptr && sim.GetUnit(solar)->buildProgress == held && sim.GetTeam(0)->res.metal == metal);
		CHECK(sim.GetUnitIsBuilding(con) == solar);
		CHECK(sim.GiveOrder(con, Command::Wait()));
		StepFrames(sim, 20);
		CHECK(sim.GetUnit(solar)->buildProgress > held);
	}

	// REPEAT (CCommandAI::FinishCommand): a finished order goes to the back of
	// the queue; orders the unit gave itself and STOP do not.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f));
		const int bot = sim.CreateUnit(3, 0, 200.0f, 400.0f, 0);
		const Unit* b = sim.GetUnit(bot);
		CHECK(!sim.GetUnitRepeat(bot));
		CHECK(sim.GiveOrder(bot, Command::Repeat(true)) && sim.GetUnitRepeat(bot) && b->queue.empty());
		CHECK(sim.GiveOrder(bot, Command::Move(400.0f, 10.0f, 400.0f)));
		CHECK(sim.GiveOrder(bot, Command::Move(400.0f, 10.0f, 520.0f, OPT_SHIFT)));
		int visitsA = 0, visitsB = 0;
		bool nearA = false, nearB = false;
		for (int f = 0; f < 1500; ++f) {
			sim.Step();
			const bool a = b->pos.Distance2D(Vec3(400.0f, 0.0f, 400.0f)) < 20.0f, bb = b->pos.Distance2D(Vec3(400.0f, 0.0f, 520.0f)) < 20.0f;
			if (a && !nearA) ++visitsA;
			if (bb && !nearB) ++visitsB;
			nearA = a; nearB = bb;
			CHECK(b->queue.size() == 2);
		}
		CHECK(visitsA >= 3 && visitsB >= 3);
		CHECK(sim.GiveOrder(bot, Command::Repeat(false)) && !sim.GetUnitRepeat(bot));
		for (int f = 0; f < 600 && !b->queue.empty(); ++f) sim.Step();
		CHECK(b->queue.empty());
		Command half = Command::Repeat(true);
		half.params[0] = 0.5f;
		CHECK(!sim.GiveOrder(bot, half));
		// an order taken off with CMD_REMOVE does not come round again, even
		// when it is the one in front (repeat is off while ExecuteRemove works)
		CHECK(sim.GiveOrder(bot, Command::Repeat(true)));
		CHECK(sim.GiveOrder(bot, Command::Move(400.0f, 10.0f, 400.0f)));
		CHECK(sim.GiveOrder(bot, Command::Move(400.0f, 10.0f, 520.0f, OPT_SHIFT)));
		CHECK(sim.GiveOrder(bot, Command::Remove(int(b->queue.front().tag))));
		CHECK(b->queue.size() == 1 && b->queue.front().params[2] == 520.0f && sim.GetUnitRepeat(bot));
		// a PATROL point is not repeated on top of going round by itself
		CHECK(sim.GiveOrder(bot, Command::Patrol(300.0f, 10.0f, 400.0f)));
		StepFrames(sim, 900);
		CHECK(b->queue.size() == 3);
		CHECK(sim.GiveOrder(bot, Command::Repeat(false)));
		CHECK(sim.GiveOrder(bot, Command::Stop()));

		// an order whose target dies is removed, its repeated copies too
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		std::string error;
		const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 204.0f, 0, &error);
		CHECK(sim.GiveOrder(con, Command::Repeat(true)));
		CHECK(sim.GiveOrder(con, Command::ReclaimFeature(tree)));
		CHECK(sim.GiveOrder(con, Command::Move(220.0f, 10.0f, 260.0f, OPT_SHIFT)));
		for (int f = 0; f < 200 && sim.GetFeature(tree) != nullptr; ++f) sim.Step();
		CHECK(sim.GetFeature(tree) == nullptr);
		StepFrames(sim, 200);
		const Unit* c = sim.GetUnit(con);
		CHECK(c->queue.size() == 1 && c->queue.front().id == CMD_MOVE);       // the move goes round alone
	}

	// CMD_INSERT and CMD_REMOVE (CCommandAI::ExecuteInsert / ExecuteRemove).
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f));
		const int bot = sim.CreateUnit(3, 0, 200.0f, 400.0f, 0);
		const Unit* b = sim.GetUnit(bot);
		CHECK(sim.GiveOrder(bot, Command::Move(600.0f, 10.0f, 400.0f)));
		CHECK(sim.GiveOrder(bot, Command::Move(600.0f, 10.0f, 600.0f, OPT_SHIFT)));
		const uint32_t tagA = b->queue[0].tag, tagB = b->queue[1].tag;
		CHECK(tagA != 0 && tagB != 0 && tagA != tagB);
		// at index 0: it becomes the order being carried out
		CHECK(sim.GiveOrder(bot, Command::InsertAt(0, Command::Move(200.0f, 10.0f, 600.0f))));
		CHECK(b->queue.size() == 3 && b->queue[0].params[2] == 600.0f && b->queue[0].params[0] == 200.0f && b->queue[1].tag == tagA);
		CHECK(b->mover.goalPos.x == 200.0f && b->mover.goalPos.z == 600.0f);
		// at the end (-1), before a tag, after a tag
		CHECK(sim.GiveOrder(bot, Command::InsertAt(-1, Command::Move(100.0f, 10.0f, 100.0f))));
		CHECK(b->queue.size() == 4 && b->queue.back().params[0] == 100.0f);
		CHECK(sim.GiveOrder(bot, Command::InsertAtTag(tagB, Command::Move(700.0f, 10.0f, 700.0f))));
		CHECK(b->queue.size() == 5 && b->queue[2].params[0] == 700.0f && b->queue[3].tag == tagB);
		CHECK(sim.GiveOrder(bot, Command::InsertAtTag(tagB, Command::Move(800.0f, 10.0f, 800.0f), true)));
		CHECK(b->queue.size() == 6 && b->queue[3].tag == tagB && b->queue[4].params[0] == 800.0f);
		// every queued order has its own tag
		for (size_t i = 0; i < b->queue.size(); ++i) for (size_t k = i + 1; k < b->queue.size(); ++k) CHECK(b->queue[i].tag != b->queue[k].tag);
		// nothing happens, and GiveOrder says so: a tag that is not queued, an
		// order the unit may not have, too few parameters
		CHECK(!sim.GiveOrder(bot, Command::InsertAtTag(424242, Command::Move(1.0f, 10.0f, 1.0f))));
		CHECK(!sim.GiveOrder(bot, Command::InsertAt(0, Command::Build(10, 300.0f, 10.0f, 204.0f, 0))));
		Command shortInsert = Command::InsertAt(0, Command::Stop());
		shortInsert.numParams = 2;
		CHECK(!sim.GiveOrder(bot, shortInsert));
		CHECK(b->queue.size() == 6);

		// REMOVE by tag: one order; the one in front ends as a finished order does
		CHECK(sim.GiveOrder(bot, Command::Remove(int(tagB))));
		CHECK(b->queue.size() == 5);
		for (const Command& qc : b->queue) CHECK(qc.tag != tagB);
		const uint32_t front = b->queue.front().tag;
		CHECK(sim.GiveOrder(bot, Command::Remove(int(front))));
		CHECK(b->queue.size() == 4 && b->queue.front().tag == tagA);
		CHECK(b->mover.goalPos.x == 600.0f && b->mover.goalPos.z == 400.0f);   // the next order runs at once
		CHECK(!sim.GiveOrder(bot, Command::Remove(424242)));
		// REMOVE by id (OPT_ALT): every order of that kind
		CHECK(sim.GiveOrder(bot, Command::Wait(OPT_SHIFT)));
		CHECK(sim.GiveOrder(bot, Command::Remove(CMD_MOVE, true)));
		CHECK(b->queue.size() == 1 && b->queue.front().id == CMD_WAIT);
		CHECK(!sim.GiveOrder(bot, Command::Remove(CMD_MOVE, true)));

		// in front of a builder's queue the order under way is set aside, not
		// carried on under the new order's name: the inserted building is the
		// one started next, the first frame is left as it is
		Sim bsim;
		InitBuildSim(bsim, Map::Flat(128, 128, 10.0f), 3000.0f, 3000.0f);
		const int con = bsim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		CHECK(bsim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
		StepFrames(bsim, 20);
		const int solar = bsim.GetUnitIsBuilding(con);
		CHECK(solar >= 0);
		CHECK(bsim.GiveOrder(con, Command::InsertAt(0, Command::Build(12, 200.0f, 10.0f, 290.0f, 0))));
		for (int f = 0; f < 300 && FirstCreated(bsim, 12) < 0; ++f) bsim.Step();
		const int wall = FirstCreated(bsim, 12);
		CHECK(wall >= 0 && bsim.GetUnitIsBuilding(con) == wall);
		if (wall >= 0) CHECK(bsim.GetUnit(wall)->pos.z > 270.0f);
		for (int f = 0; f < 900 && !bsim.GetUnit(con)->queue.empty(); ++f) bsim.Step();
		CHECK(bsim.GetUnit(con)->queue.empty() && wall >= 0 && !bsim.GetUnit(wall)->beingBuilt);
		CHECK(bsim.GetUnit(solar) != nullptr && !bsim.GetUnit(solar)->beingBuilt);      // and then the first one, as queued

		// a factory: without OPT_CONTROL they work on the orders for its units,
		// with it on the production queue (InsertBuildCommand, RemoveBuildCommand)
		Sim fsim;
		InitBuildSim(fsim, Map::Flat(128, 128, 10.0f));
		const int lab = fsim.CreateUnit(13, 0, 400.0f, 400.0f, 0);
		const std::deque<Command>* rally = fsim.GetFactoryRallyOrders(lab);
		CHECK(rally != nullptr);
		if (rally != nullptr) {
			CHECK(fsim.GiveOrder(lab, Command::Move(600.0f, 10.0f, 400.0f)));
			CHECK(fsim.GiveOrder(lab, Command::InsertAt(0, Command::Move(500.0f, 10.0f, 300.0f))));
			CHECK(rally->size() == 2 && rally->front().params[0] == 500.0f);
			CHECK(fsim.GiveOrder(lab, Command::Remove(int(rally->front().tag))));
			CHECK(rally->size() == 1 && rally->front().params[0] == 600.0f);
		}
	}

	// PATROL (CCommandAI::GiveAllowedCommand, CMobileCAI::ExecutePatrol): the
	// first patrol order makes a route of where the unit stands and the point
	// given; each point in turn becomes an internal FIGHT order and goes to
	// the back. FIGHT without weapons is a move along a line.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f));
		const int bot = sim.CreateUnit(3, 0, 200.0f, 400.0f, 0);
		const Unit* b = sim.GetUnit(bot);
		CHECK(sim.GiveOrder(bot, Command::Patrol(500.0f, 10.0f, 400.0f)));
		CHECK(b->queue.size() == 2 && b->queue[0].id == CMD_PATROL && b->queue[0].params[0] == 200.0f && b->queue[1].params[0] == 500.0f);
		int turnsEast = 0, turnsWest = 0;
		bool east = false, west = true;
		for (int f = 0; f < 1500; ++f) {
			sim.Step();
			// (with another move queued a point counts as reached some 40 elmos early)
			if (b->pos.x > 420.0f && !east) { ++turnsEast; east = true; west = false; }
			if (b->pos.x < 260.0f && !west) { ++turnsWest; west = true; east = false; }
		}
		CHECK(turnsEast >= 2 && turnsWest >= 2);
		CHECK(b->queue.size() == 3 && b->queue[0].id == CMD_FIGHT && b->queue[0].IsInternalOrder() && b->queue[1].id == CMD_PATROL && b->queue[2].id == CMD_PATROL);
		// a third point, queued
		CHECK(sim.GiveOrder(bot, Command::Patrol(350.0f, 10.0f, 600.0f, OPT_SHIFT)));
		CHECK(b->queue.size() == 4);
		bool south = false;
		for (int f = 0; f < 900 && !south; ++f) { sim.Step(); south = (b->pos.z > 580.0f); }
		CHECK(south);
		CHECK(sim.GiveOrder(bot, Command::Stop()));
		StepFrames(sim, 60);
		CHECK(b->queue.empty() && !b->moving);

		// FIGHT: there and done
		CHECK(sim.GiveOrder(bot, Command::Fight(200.0f, 10.0f, 400.0f)));
		CHECK(b->queue.size() == 1 && b->queue.front().id == CMD_FIGHT && b->cai.commandPos2.x == 200.0f);
		for (int f = 0; f < 900 && !b->queue.empty(); ++f) sim.Step();
		CHECK(b->queue.empty() && b->pos.Distance2D(Vec3(200.0f, 0.0f, 400.0f)) < 12.0f);
		// units that have neither order
		Command noFight = Command::Fight(200.0f, 10.0f, 400.0f);
		noFight.numParams = 1;                                              // FIGHT at a unit: an attack, not ported
		CHECK(!sim.GiveOrder(bot, noFight));
	}

	// A builder on a FIGHT or PATROL order (CBuilderCAI::ExecuteFight) looks
	// for work from the nearest point of its line, within 300 elmos times its
	// move state plus its build distance: first something to repair or help
	// build, then something to reclaim, if the team has room for what it gives.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 3000.0f, 3000.0f);
		const int con = sim.CreateUnit(2, 0, 200.0f, 400.0f, 0);
		const int con2 = sim.CreateUnit(1, 0, 470.0f, 640.0f, 0);
		const Unit* c = sim.GetUnit(con);
		// a build frame 360 elmos from the builder (a solar collector: 300 frames of work for the other builder)
		CHECK(sim.GiveOrder(con2, Command::Build(10, 500.0f, 10.0f, 600.0f, 0)));
		for (int f = 0; f < 300 && sim.GetUnitIsBuilding(con2) < 0; ++f) sim.Step();
		const int wall = sim.GetUnitIsBuilding(con2);
		CHECK(wall >= 0);
		if (wall < 0) return;

		// on hold position it looks 100 elmos far and walks past
		CHECK(sim.GiveOrder(con, Command::MoveState(MOVESTATE_HOLDPOS)));
		CHECK(sim.GiveOrder(con, Command::Fight(320.0f, 10.0f, 400.0f)));
		CHECK(c->queue.size() == 1);
		for (int f = 0; f < 600 && !c->queue.empty(); ++f) sim.Step();
		CHECK(c->queue.empty() && sim.GetUnit(wall) != nullptr && sim.GetUnit(wall)->beingBuilt && c->pos.x > 250.0f);
		CHECK(std::fabs(c->pos.z - 400.0f) < 4.0f);
		// the other builder leaves the frame
		CHECK(sim.GiveOrder(con2, Command::Stop()));
		CHECK(sim.GiveOrder(con2, Command::Move(900.0f, 10.0f, 900.0f)));
		if (sim.GetUnit(wall) == nullptr) return;

		// on manoeuvre (400 elmos) it goes and finishes it, comes back to the
		// line and walks on to the end
		CHECK(sim.GiveOrder(con, Command::MoveState(MOVESTATE_MANEUVER)));
		CHECK(sim.GiveOrder(con, Command::Fight(800.0f, 10.0f, 400.0f)));
		CHECK(c->queue.size() == 3 && c->queue[0].id == CMD_REPAIR && c->queue[0].numParams == 5 && int(c->queue[0].params[0]) == wall);
		if (c->queue.size() == 3) {
			CHECK(c->queue[0].params[4] == 400.0f && c->queue[0].IsInternalOrder());
			CHECK(c->queue[1].id == CMD_FIGHT && c->queue[1].numParams == 6 && c->queue[1].params[3] == 800.0f);   // the return point, then the order's own
			CHECK(c->queue[2].id == CMD_FIGHT && c->queue[2].numParams == 3);
			CHECK(c->cai.tempOrder);
		}
		float farthestFromLine = 0.0f;
		for (int f = 0; f < 2000 && !c->queue.empty(); ++f) {
			sim.Step();
			farthestFromLine = std::max(farthestFromLine, std::fabs(c->pos.z - 400.0f));
		}
		CHECK(c->queue.empty() && sim.GetUnit(wall) != nullptr && !sim.GetUnit(wall)->beingBuilt);
		CHECK(farthestFromLine > 80.0f);                                    // it left the line for the frame
		CHECK(c->pos.Distance2D(Vec3(800.0f, 0.0f, 400.0f)) < 64.0f + 8.0f);   // a FIGHT order ends 64 elmos short

		// PATROL: a tree near the line is reclaimed while the team has room for
		// its energy; the patrol goes on afterwards
		std::string error;
		const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 600.0f, 500.0f, 0, &error);
		CHECK(sim.SetTeamResource(0, "e", 9000.0f));                        // full
		CHECK(sim.GiveOrder(con, Command::Patrol(500.0f, 10.0f, 400.0f)));
		StepFrames(sim, 300);
		CHECK(sim.GetFeature(tree) != nullptr && sim.GetFeature(tree)->reclaimLeft == 1.0f);
		CHECK(sim.SetTeamResource(0, "e", 100.0f));
		for (int f = 0; f < 600 && sim.GetFeature(tree) != nullptr; ++f) sim.Step();
		CHECK(sim.GetFeature(tree) == nullptr);
		StepFrames(sim, 300);
		CHECK(c->queue.size() >= 2 && c->queue.back().id == CMD_PATROL);
	}
}

void TestConstructionDecay() {
	// An abandoned frame: after constructionDecayTime (100 frames here) every
	// slow update takes 1 / (buildTime * decaySpeed) off its progress and the
	// same share of its health, gives the metal back, and it dies at zero.
	Sim sim;
	InitBuildSim(sim);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	const int solar = FirstCreated(sim, 10);
	StepFrames(sim, 30);                                                 // frames 0..29
	CHECK(sim.GiveOrder(con, Command::Move(100.0f, 0.0f, 400.0f)));      // walks off; the last build step was on frame 29
	const float built = sim.GetUnit(solar)->buildProgress;
	const float metalAfterBuild = sim.GetTeam(0)->res.metal;
	CHECK(built > 0.09f && sim.GetUnitIsBuilding(con) == -1);
	// the frame is the second unit: its slow updates fall on frames 1, 16, 31, ...
	// The first one more than 100 frames after frame 29 is frame 136.
	while (sim.Frame() < 135) sim.Step();
	CHECK(sim.GetUnit(solar)->buildProgress == built);
	sim.Step();                                                          // frame 136
	const float decay = 1.0f / (900.0f * 0.05f);
	CHECK(sim.GetUnit(solar)->buildProgress == built - decay);
	CHECK_NEAR(sim.GetUnit(solar)->health, 0.1f + 400.0f * built - 400.0f * decay, 1e-3);
	CHECK_NEAR(sim.GetTeam(0)->res.metal, metalAfterBuild + 120.0f * decay, 1e-4);
	sim.TakeUnitEvents();
	// 0.1 of progress at 0.0222 per slow update: gone on the fifth
	int deathFrame = -1;
	for (int f = 0; f < 200 && deathFrame < 0; ++f) {
		sim.Step();
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) {
			if (ev.type == Sim::UnitEvent::Destroyed && ev.id == solar) deathFrame = sim.Frame();
		}
	}
	// killed on its slow update (frame 196); queued for deletion on the next
	// frame's unit update and deleted at the start of the one after
	CHECK(deathFrame == 136 + 4 * 15);
	CHECK(sim.GetUnit(solar) != nullptr && sim.GetUnit(solar)->isDead);
	StepFrames(sim, 2);
	CHECK(sim.GetUnit(solar) == nullptr && sim.Blocking().BlockCount(37, 25) == 0);
	CHECK_NEAR(sim.GetTeam(0)->res.metal, 1000.0f, 1e-3);                // all the metal came back
	CHECK(sim.GetTeam(0)->res.energy < 1000.0f);                         // the energy did not
}

void TestBuildSiteOccupied() {
	// A unit standing on the site is told to get out of the way; a tree on it
	// is reclaimed first.
	Sim sim;
	InitBuildSim(sim);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int bot = sim.CreateUnit(3, 0, 300.0f, 204.0f, 0);
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	CHECK(FirstCreated(sim, 10) == -1);
	CHECK(sim.GetUnit(bot)->cai.lastBuggerOffTime == -1 && sim.GetUnit(bot)->cai.buggerOffPos.x == 296.0f);
	int startFrame = -1;
	for (int f = 0; f < 300 && startFrame < 0; ++f) {
		sim.Step();
		if (FirstCreated(sim, 10) >= 0) startFrame = f;
	}
	CHECK(startFrame > 0);
	const Unit* b = sim.GetUnit(bot);
	CHECK(std::fabs(b->pos.x - 296.0f) > 40.0f || std::fabs(b->pos.z - 200.0f) > 40.0f);   // off the footprint
	CHECK(sim.GetUnit(con)->cai.buildRetries >= 0 && sim.GetUnitIsBuilding(con) == FirstCreated(sim, 10));

	Sim wood;
	InitBuildSim(wood, Map::Flat(64, 64, 10.0f), 1000.0f, 100.0f);
	const int c = wood.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	std::string error;
	const int tree = wood.CreateFeature(wood.Defs().FindFeatureDef("tree"), 300.0f, 204.0f, 0, &error);
	CHECK(wood.GiveOrder(c, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	// the reclaim order went in front of the build order
	CHECK(wood.GetUnit(c)->queue.size() == 2 && wood.GetUnit(c)->queue.front().id == CMD_RECLAIM);
	CHECK(int(wood.GetUnit(c)->queue.front().params[0]) == tree + RECOIL_MAX_UNITS);
	int goneFrame = -1, buildFrame = -1;
	for (int f = 0; f < 300 && buildFrame < 0; ++f) {
		wood.Step();
		if (goneFrame < 0 && wood.GetFeature(tree) == nullptr) goneFrame = f;
		if (FirstCreated(wood, 10) >= 0) buildFrame = f;
	}
	// reclaimSpeed 3 per frame against reclaimTime 60: 20 frames
	CHECK(goneFrame == 19 && buildFrame > goneFrame);
	CHECK(wood.GetTeam(0)->resPrevIncome.energy > 0.0f || wood.GetTeam(0)->res.energy > 100.0f);
}

void TestReclaim() {
	// Reclaiming a tree: its energy arrives in proportion (gradual reclaim),
	// 250 in all, and it is removed on the frame the last of it is taken.
	Sim sim;
	InitBuildSim(sim, Map::Flat(64, 64, 10.0f), 1000.0f, 100.0f);
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	std::string error;
	const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 204.0f, 0, &error);
	const int far = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 400.0f, 0, &error);
	CHECK(sim.GiveOrder(con, Command::ReclaimFeature(tree)));
	CHECK(sim.GiveOrder(con, Command::ReclaimFeature(far, OPT_SHIFT)));
	CHECK(!sim.GiveOrder(con, Command::ReclaimFeature(sim.CreateFeature(sim.Defs().FindFeatureDef("rock"), 100.0f, 400.0f, 0, &error), OPT_SHIFT)));
	sim.Step();
	const float step = ((1.0f / 30.0f) * 90.0f) / 60.0f;
	CHECK(sim.GetFeature(tree)->reclaimLeft == 1.0f - step);
	CHECK_NEAR(sim.GetTeam(0)->res.energy, 100.0f + 250.0f * step, 1e-4);
	CHECK(sim.GetTeam(0)->res.metal == 1000.0f);
	StepFrames(sim, 18);
	CHECK(sim.GetFeature(tree) != nullptr);
	sim.Step();                                                          // the 20th step
	CHECK(sim.GetFeature(tree) == nullptr);
	CHECK_NEAR(sim.GetTeam(0)->res.energy, 350.0f, 1e-3);
	CHECK(sim.Blocking().FeatureCrush(37, 25) == PathFinder::NO_FEATURE);
	// the queued one: the builder walks there and takes it too
	for (int f = 0; f < 400 && sim.GetFeature(far) != nullptr; ++f) sim.Step();
	CHECK(sim.GetFeature(far) == nullptr);
	CHECK_NEAR(sim.GetTeam(0)->res.energy, 600.0f, 1e-2);
	StepFrames(sim, 16);
	CHECK(sim.GetUnit(con)->queue.empty());

	// a game rule can make every step take more (BAR's reclaim-fix gadget)
	Sim fix;
	InitBuildSim(fix);
	const int c = fix.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int t = fix.CreateFeature(fix.Defs().FindFeatureDef("tree"), 300.0f, 204.0f, 0, &error);
	Sim::ConstructionCallins callins;
	callins.allowFeatureBuildStep = [&fix](int, int featureId, float s) {
		if (s < 0.0f) fix.SetFeatureReclaim(featureId, fix.GetFeature(featureId)->reclaimLeft - 0.1f);
		return true;
	};
	fix.SetConstructionCallins(callins);
	CHECK(fix.GiveOrder(c, Command::ReclaimFeature(t)));
	fix.Step();
	CHECK(fix.GetFeature(t)->reclaimLeft == (1.0f - 0.1f) - step);

	// reclaiming a unit: with BAR's rule (reclaimUnitMethod 1) the metal comes
	// in one lump when it is gone, the unit loses health on the way
	Sim unit;
	InitBuildSim(unit);
	const int rc = unit.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int wall = unit.CreateUnit(12, 0, 280.0f, 200.0f, 0);
	CHECK(unit.GiveOrder(rc, Command::ReclaimUnit(wall)));
	StepFrames(unit, 50);
	CHECK(unit.GetUnit(wall) != nullptr && unit.GetUnit(wall)->health < 200.0f && unit.GetTeam(0)->res.metal == 1000.0f);
	StepFrames(unit, 60);                                                // 300 / 3 = 100 steps in all
	CHECK(unit.GetUnit(wall) == nullptr);
	CHECK(unit.GetTeam(0)->res.metal == 1030.0f);
	StepFrames(unit, 16);
	CHECK(unit.GetUnit(rc)->queue.empty() && unit.Blocking().BlockCount(35, 25) == 0);

	{	// a reclaimed unit gives back its metal, never its energy
		// (modInfo.reclaimUnitEfficiency is {unitEfficiency, 0}), and its death
		// names the reclaimer
		Sim geo;
		InitBuildSim(geo);
		const int r = geo.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		const int g = geo.CreateUnit(14, 0, 280.0f, 200.0f, 0);          // 100 metal, 100 energy
		geo.TakeUnitEvents();
		CHECK(geo.GiveOrder(r, Command::ReclaimUnit(g)));
		for (int i = 0; i < 400 && geo.GetUnit(g) != nullptr; ++i) geo.Step();
		CHECK(geo.GetUnit(g) == nullptr);
		CHECK(geo.GetTeam(0)->res.metal == 1100.0f);
		CHECK(geo.GetTeam(0)->res.energy == 1000.0f);
		bool seen = false;
		for (const Sim::UnitEvent& ev : geo.TakeUnitEvents()) {
			if (ev.type != Sim::UnitEvent::Destroyed || ev.id != g) continue;
			seen = true;
			CHECK(ev.reclaimed && ev.attacker == r);
		}
		CHECK(seen);
		// a unit killed otherwise names nobody
		const int w = geo.CreateUnit(12, 0, 400.0f, 200.0f, 0);
		geo.TakeUnitEvents();
		CHECK(geo.KillUnit(w, false, true));
		const std::vector<Sim::UnitEvent> events = geo.TakeUnitEvents();
		CHECK(events.size() == 1 && !events[0].reclaimed && events[0].attacker == -1);
	}
}

void TestTerraform() {
	// A structure on uneven ground: the builder first levels its footprint to
	// the build height (terraformSpeed per frame against a cost that grows
	// with the height differences), smoothing three squares around it, and
	// only then puts build power in.
	std::vector<float> corners(65 * 65, 10.0f);
	for (int z = 0; z <= 64; ++z) for (int x = 37; x <= 64; ++x) corners[size_t(z) * 65 + x] = 18.0f;
	Map map;
	std::string error;
	CHECK(Map::FromCorners(64, 64, std::move(corners), map, error));
	Sim sim;
	InitBuildSim(sim, std::move(map));
	const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const Vec3 site = sim.Pos2BuildPos(10, 300.0f, 204.0f, 0);
	CHECK(site.x == 296.0f && site.y == 14.0f);                          // the corners around the centre: two at 10, two at 18
	CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
	const int solar = FirstCreated(sim, 10);
	CHECK(solar >= 0);
	const Unit* s = sim.GetUnit(solar);
	CHECK(!s->groundLevelled && s->terraformLeft > 0.0f && sim.GetUnit(con)->builder.terraforming);
	// the frame stands on the ground at its centre, not at the build height
	CHECK(s->pos.y == sim.GetMap().HeightReal(296.0f, 200.0f));
	const float cost = s->terraformLeft;
	const float perFrame = (1.0f / 30.0f) * 300.0f;
	int levelFrames = 0;
	while (sim.GetUnit(con)->builder.terraforming && levelFrames < 500) { sim.Step(); ++levelFrames; }
	CHECK(levelFrames == int(cost / perFrame) + 1);
	CHECK(sim.GetUnit(solar)->groundLevelled && sim.GetUnit(solar)->buildProgress == 0.0f);   // no build power while levelling
	// footprint corners (squares 32..41 both ways -> corners 32..42) are level now
	const Map& m = sim.GetMap();
	float lo = 1e9f, hi = -1e9f;
	for (int z = 20; z <= 30; ++z) for (int x = 32; x <= 42; ++x) {
		lo = std::min(lo, m.corner[size_t(z) * 65 + x]);
		hi = std::max(hi, m.corner[size_t(z) * 65 + x]);
	}
	CHECK(hi - lo < 0.01f);
	CHECK_NEAR(lo, sim.GetUnit(solar)->pos.y, 0.5f);
	// the border is smoothed: what was a step of 8 next to the footprint is a ramp
	CHECK(m.corner[size_t(25) * 65 + 44] == 18.0f);                      // the high side was level with it already
	CHECK(m.corner[size_t(25) * 65 + 30] < lo && m.corner[size_t(25) * 65 + 30] > 10.0f);
	std::printf("terraform: cost %.1f, %d frames, footprint levelled to %.3f (build height %.3f)\n", double(cost), levelFrames, double(lo), double(site.y));
	CHECK(m.corner[size_t(25) * 65 + 46] == 18.0f && m.corner[size_t(25) * 65 + 28] == 10.0f);   // beyond three squares: untouched
	CHECK(m.originalCorner[size_t(25) * 65 + 40] == 18.0f);              // the original heights are kept
	// then it builds
	StepFrames(sim, 10);
	CHECK(sim.GetUnit(solar)->buildProgress > 0.0f);
	// what is derived from the heights caught up while the builder levelled
	// (its slow updates): the square under the centre is flat now
	CHECK_NEAR(m.center[size_t(25) * 64 + 37], lo, 0.01f);
	// ... up to its last slow update before the levelling ended: the slope
	// map keeps the little that was left then (Recoil does the same: nothing
	// recomputes it after the last levelling frame)
	CHECK(m.slope[size_t(12) * 32 + 18] < 0.01f && m.slope[size_t(12) * 32 + 18] > 0.0f);

	// units stand on the changed ground at once
	const int bot = sim.CreateUnit(3, 0, 296.0f, 300.0f, 0);
	CHECK(sim.GetUnit(bot)->pos.y == m.HeightReal(296.0f, 300.0f));

	// CUnitLoader::FlattenGround (the engine's /give): the footprint corners
	// are set to the build height in one go, nothing around is smoothed, and
	// the derived maps follow at once
	std::vector<float> stepped(65 * 65, 10.0f);
	for (int z = 0; z <= 64; ++z) for (int x = 37; x <= 64; ++x) stepped[size_t(z) * 65 + x] = 18.0f;
	Map map2;
	CHECK(Map::FromCorners(64, 64, std::move(stepped), map2, error));
	Sim flat;
	InitBuildSim(flat, std::move(map2));
	const int given = flat.CreateUnit(10, 0, 296.0f, 200.0f, 0);
	CHECK(flat.GetUnit(given)->pos.y == 18.0f);                          // on the ground at its centre
	CHECK(flat.FlattenGround(given));
	const Map& fm = flat.GetMap();
	for (int z = 20; z <= 30; ++z) for (int x = 32; x <= 42; ++x) CHECK(fm.corner[size_t(z) * 65 + x] == 14.0f);
	CHECK(fm.corner[size_t(25) * 65 + 31] == 10.0f && fm.corner[size_t(25) * 65 + 43] == 18.0f && fm.corner[size_t(19) * 65 + 40] == 18.0f);
	CHECK(fm.center[size_t(25) * 64 + 37] == 14.0f && fm.originalCorner[size_t(25) * 65 + 40] == 18.0f);
	CHECK(flat.GetUnit(given)->pos.y == 18.0f);                          // until its next slow update
	CHECK(flat.SettleStructure(given) && flat.GetUnit(given)->pos.y == 14.0f);
	CHECK(!flat.FlattenGround(flat.CreateUnit(3, 0, 100.0f, 100.0f, 0))); // not for mobile units
}

void TestConstructionHash() {
	// Construction state is part of the state hash, and runs repeat.
	auto run = [](int frames, bool assist, uint64_t* midHash) {
		Sim sim;
		InitBuildSim(sim);
		sim.SetUnitIdPool(1, 396);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		const int helper = sim.CreateUnit(2, 0, 200.0f, 260.0f, 0);
		sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0));
		sim.GiveOrder(con, Command::Build(12, 300.0f, 10.0f, 330.0f, 0, OPT_SHIFT));
		for (int f = 0; f < frames; ++f) {
			if (f == 40 && assist) sim.GiveOrder(helper, Command::Repair(FirstCreated(sim, 10)));
			sim.Step();
			if (f == 39 && midHash != nullptr) *midHash = sim.StateHash();
		}
		return sim.StateHash();
	};
	uint64_t midA = 0, midB = 0;
	const uint64_t a = run(500, true, &midA);
	const uint64_t b = run(500, true, &midB);
	const uint64_t c = run(500, false, nullptr);
	CHECK(a == b && midA == midB);
	CHECK(a != c && a != midA);
	std::printf("construction: final state hash %016llx over 500 frames\n", static_cast<unsigned long long>(a));

	// one build step is enough to change the hash
	Sim one, two;
	InitBuildSim(one);
	InitBuildSim(two);
	const int c1 = one.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	const int c2 = two.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	one.GiveOrder(c1, Command::Build(10, 300.0f, 10.0f, 204.0f, 0));
	two.GiveOrder(c2, Command::Build(10, 300.0f, 10.0f, 204.0f, 0));
	one.Step(); two.Step();
	CHECK(one.StateHash() == two.StateHash());
	CHECK(two.AddBuildPower(FirstCreated(two, 10), c2, 0.5f));
	CHECK(one.StateHash() != two.StateHash());
}


// ---- factories ----------------------------------------------------------------

// A factory with 150 build power (5 per frame) whose whole footprint but the
// back row is exit-only yard, so that without unit scripts (no build piece:
// units are built at the factory's own position) a finished unit can walk
// out. "scout" takes 32 frames and "bot" 128; their costs divide evenly.
const char* kFactoryDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}
  ],
  "modRules": {"constructionDecay": true, "constructionDecayTime": 100, "constructionDecaySpeed": 0.05, "reclaimMethod": 0,
               "reclaimUnitMethod": 1, "nativeExcessSharing": true},
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 320, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "radius": 10, "metalCost": 64, "energyCost": 640,
     "buildTime": 640},
    {"id": 2, "name": "scout", "health": 64, "speed": 90, "turnRate": 1200, "maxAcc": 0.2, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100, "radius": 10, "metalCost": 16, "energyCost": 160,
     "buildTime": 160},
    {"id": 3, "name": "single", "health": 64, "speed": 90, "turnRate": 1200, "maxAcc": 0.2, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100, "radius": 10, "metalCost": 16, "energyCost": 160,
     "buildTime": 160, "maxThisUnit": 1},
    {"id": 4, "name": "plane", "health": 64, "xsize": 4, "zsize": 4, "canMove": true, "canFly": true, "radius": 10, "metalCost": 16,
     "energyCost": 160, "buildTime": 160, "speed": 150, "turnRate": 400, "maxAcc": 0.1, "maxDec": 0.4, "collidable": false,
     "air": {"wantedHeight": 60, "hoverAttack": true}},
    {"id": 6, "name": "post", "health": 64, "xsize": 2, "zsize": 2, "radius": 8, "metalCost": 16, "energyCost": 160, "buildTime": 160},
    {"id": 5, "name": "other", "health": 64, "xsize": 4, "zsize": 4, "radius": 10, "buildTime": 160},
    {"id": 30, "name": "fac", "xsize": 12, "zsize": 12, "yardmap": "oooooo eeeeee eeeeee eeeeee eeeeee eeeeee", "health": 2000,
     "metalCost": 500, "energyCost": 900, "buildTime": 3000, "radius": 48, "maxHeightDif": 20, "isBuilding": true, "isFactory": true,
     "builder": true, "workerTime": 150, "canMove": true, "buildOptions": ["bot", "scout", "single", "plane", "post"]},
    {"id": 31, "name": "yardfac", "xsize": 12, "zsize": 12, "yardmap": "oooooo eeeeee eeeeee eeeeee cccccc eeeeee", "health": 2000,
     "radius": 48, "isBuilding": true, "isFactory": true, "builder": true, "workerTime": 150, "canMove": true, "buildOptions": ["scout"]}
  ]
})";

void InitFactorySim(Sim& sim, float metal = 1000.0f, float energy = 2000.0f) {
	DefTable defs;
	std::string error;
	const bool ok = defs.LoadJsonText(kFactoryDefs, error);
	if (!ok) std::printf("  factory defs error: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(Map::Flat(64, 64, 10.0f), std::move(defs), error));
	CHECK(sim.SetTeamResource(0, "ms", 5000.0f));
	CHECK(sim.SetTeamResource(0, "es", 5000.0f));
	CHECK(sim.SetTeamResource(0, "m", metal));
	CHECK(sim.SetTeamResource(0, "e", energy));
}

// The queue as Spring.GetRealBuildQueue gives it, as text: "2x5 1x1"
std::string QueueText(const Sim& sim, int fac) {
	std::vector<std::pair<int, int>> queue;
	if (!sim.GetRealBuildQueue(fac, queue)) return "not a factory";
	std::string out;
	for (const auto& entry : queue) out += (out.empty() ? "" : " ") + std::to_string(entry.first) + "x" + std::to_string(entry.second);
	return out;
}

void TestFactoryQueue() {
	// CFactoryCAI: build orders as queue entries with counts and options.
	// The factory is a build frame here, so nothing is started and the queue
	// stays as given.
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(sim.TurnIntoNanoframe(fac));
	const Unit* f = sim.GetUnit(fac);
	CHECK(f->factory.buildSpeed == 5.0f && f->factory.boOffset == 24.0f && f->factory.boRadius == 24.0f);
	CHECK(f->factory.buildOptions.size() == 5 && f->factory.buildOptions.count(-2) == 1);
	CHECK(QueueText(sim, fac).empty());

	// one, shift = 5, ctrl = 20, both = 100
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	CHECK(QueueText(sim, fac) == "2x1");
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_SHIFT)));
	CHECK(QueueText(sim, fac) == "2x1 1x5");
	CHECK(sim.GiveOrder(fac, Command::Produce(2, OPT_CONTROL)));
	CHECK(QueueText(sim, fac) == "2x1 1x5 2x20");
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_SHIFT | OPT_CONTROL)));
	CHECK(QueueText(sim, fac) == "2x1 1x5 2x20 1x100" && f->queue.size() == 126);
	std::map<int, int> counts;
	CHECK(sim.GetFactoryCounts(fac, counts) && counts[1] == 105 && counts[2] == 21 && counts.size() == 2);
	CHECK(f->factory.buildOptions.at(-1) == 105 && f->factory.buildOptions.at(-2) == 21);

	// right = take off, from the back; the entries become STOPs in place
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_SHIFT | OPT_CONTROL | OPT_RIGHT)));
	CHECK(QueueText(sim, fac) == "2x1 1x5 2x20" && f->queue.size() == 126 && f->queue.back().id == CMD_STOP);
	CHECK(sim.GiveOrder(fac, Command::Produce(2, OPT_RIGHT)));
	CHECK(QueueText(sim, fac) == "2x1 1x5 2x19" && f->queue[25].id == CMD_STOP && f->queue[24].id == -2);
	// right + alt = take off from the front
	CHECK(sim.GiveOrder(fac, Command::Produce(2, OPT_RIGHT | OPT_ALT)));
	CHECK(QueueText(sim, fac) == "1x5 2x19" && f->queue.front().id == CMD_STOP);
	// more than are queued: the count stops at zero
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_CONTROL | OPT_RIGHT)));
	CHECK(QueueText(sim, fac) == "2x19" && f->factory.buildOptions.at(-1) == 0);
	// alt = at the front
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_ALT)));
	CHECK(f->queue.front().id == -1 && f->factory.buildOptions.at(-1) == 1);

	// not one of its build options; not a unit at all; a build order with a NaN
	CHECK(!sim.GiveOrder(fac, Command::Produce(5)));
	CHECK(!sim.GiveOrder(fac, Command::Produce(77)));
	CHECK(!sim.GiveOrder(fac, Command::Patrol(300.0f, 10.0f, 5000.0f)));  // off the map
	Command bad = Command::Produce(2);
	bad.numParams = 1;
	bad.params[0] = std::nanf("");
	CHECK(!sim.GiveOrder(fac, bad));

	// repeat is a state, not a queue entry
	const size_t queued = f->queue.size();
	CHECK(!sim.GetUnitRepeat(fac));
	CHECK(sim.GiveOrder(fac, Command::Repeat(true)) && sim.GetUnitRepeat(fac) && f->queue.size() == queued);
	CHECK(sim.GiveOrder(fac, Command::Repeat(false)) && !sim.GetUnitRepeat(fac));
	Command half = Command::Repeat(true);
	half.params[0] = 0.5f;
	CHECK(!sim.GiveOrder(fac, half));

	// anything else goes to the orders its units are given: MOVE sets the
	// rally point, shift appends, an order at the same spot takes the old one
	// off, STOP clears
	const std::deque<Command>* rally = sim.GetFactoryRallyOrders(fac);
	CHECK(rally != nullptr && rally->empty() && sim.GetFactoryRallyOrders(999) == nullptr);
	// (PATROL, FIGHT, REPAIR and RECLAIM are taken for its units too)
	CHECK(sim.GiveOrder(fac, Command::Patrol(300.0f, 10.0f, 400.0f)) && rally->size() == 1 && rally->front().id == CMD_PATROL);
	CHECK(sim.GiveOrder(fac, Command::Fight(320.0f, 10.0f, 420.0f, OPT_SHIFT)) && rally->size() == 2 && rally->back().id == CMD_FIGHT);
	CHECK(sim.GiveOrder(fac, Command::Stop()) && rally->empty());
	// GUARD is taken for its units too, as in Recoil (CCommandAI::AllowedCommand checks canGuard only)
	CHECK(sim.GiveOrder(fac, Command::Guard(fac)) && rally->size() == 1 && rally->front().id == CMD_GUARD);
	CHECK(sim.GiveOrder(fac, Command::Stop()) && rally->empty());
	CHECK(sim.GiveOrder(fac, Command::Move(300.0f, 10.0f, 400.0f)));
	CHECK(rally->size() == 1 && rally->front().params[0] == 300.0f && f->queue.size() == queued);
	CHECK(sim.GiveOrder(fac, Command::Move(100.0f, 10.0f, 400.0f)));
	CHECK(rally->size() == 1 && rally->front().params[0] == 100.0f);
	CHECK(sim.GiveOrder(fac, Command::Move(200.0f, 10.0f, 450.0f, OPT_SHIFT)));
	CHECK(rally->size() == 2 && rally->back().params[2] == 450.0f);
	CHECK(sim.GiveOrder(fac, Command::Move(210.0f, 10.0f, 455.0f, OPT_SHIFT)));     // within 17 elmos of the last: cancels it
	CHECK(rally->size() == 1 && rally->front().params[0] == 100.0f);
	CHECK(sim.GiveOrder(fac, Command::Stop()));
	CHECK(rally->empty() && f->queue.size() == queued);

	// WAIT goes to the front of the queue and comes off again
	CHECK(sim.GiveOrder(fac, Command::Wait()) && f->queue.front().id == CMD_WAIT && f->queue.size() == queued + 1);
	CHECK(sim.GiveOrder(fac, Command::Wait()) && f->queue.front().id == -1 && f->queue.size() == queued);

	// nothing was started: the factory is a build frame
	CHECK(f->factory.curBuild == -1 && f->factory.curBuildDefId == 0 && sim.UnitCount() == 1);
	std::vector<std::pair<int, int>> none;
	CHECK(!sim.GetRealBuildQueue(999, none));
}

// GetHeadingFromFacing: a structure built facing north has heading 32767 (not
// 32768), which is one step of the engine's 4096-entry direction table away
// from due north; a factory's pad and what it builds turn with it.
void TestFacingHeadings() {
	const int16_t expected[4] = {0, 16384, 32767, -16384};
	for (int facing = 0; facing < 4; ++facing) {
		Sim sim;
		InitBuildSim(sim);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		sim.TakeUnitEvents();
		CHECK(sim.GiveOrder(con, Command::Build(12, 280.0f, 10.0f, 200.0f, facing)));
		int wall = -1;
		for (int i = 0; i < 60 && wall < 0; ++i) {
			sim.Step();
			for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) {
				if (ev.type == Sim::UnitEvent::Created) { wall = ev.id; CHECK(ev.facing == facing); }
			}
		}
		CHECK(wall >= 0);
		if (wall < 0) continue;
		CHECK(sim.GetUnit(wall)->buildFacing == facing);
		CHECK(sim.GetUnit(wall)->heading == expected[facing]);
	}
}

// eventHandler.AllowUnitCreation: a gadget's veto on starting a unit.
void TestAllowUnitCreation() {
	{	// factory: refused and dropped, refused and kept, allowed
		Sim sim;
		InitFactorySim(sim);
		const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
		int mode = 0, asked = 0;
		Sim::ConstructionCallins callins;
		callins.allowUnitCreation = [&](int defId, int builderId, bool& drop) {
			++asked;
			CHECK(builderId == fac && (defId == 1 || defId == 2));
			if (mode == 0) return false;                    // refuse, drop the entry
			if (mode == 1) { drop = false; return false; }  // refuse, keep it
			return true;
		};
		sim.SetConstructionCallins(callins);
		CHECK(sim.GiveOrder(fac, Command::Produce(1)));
		CHECK(asked == 1 && sim.GetUnit(fac)->queue.empty());       // dropped as it is given
		mode = 1;
		CHECK(sim.GiveOrder(fac, Command::Produce(1)));
		StepFrames(sim, 40);
		CHECK(sim.GetUnit(fac)->queue.size() == 1 && FirstCreated(sim, 1) < 0);   // kept, nothing started
		CHECK(asked >= 3);                                          // asked again on the factory's slow updates
		mode = 2;
		StepFrames(sim, 40);
		CHECK(FirstCreated(sim, 1) >= 0);
	}
	{	// builder: refused and dropped, then allowed
		Sim sim;
		InitBuildSim(sim);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		bool allow = false;
		Sim::ConstructionCallins callins;
		callins.allowUnitCreation = [&](int defId, int builderId, bool&) { CHECK(defId == 12 && builderId == con); return allow; };
		sim.SetConstructionCallins(callins);
		CHECK(sim.GiveOrder(con, Command::Build(12, 280.0f, 10.0f, 200.0f, 0)));
		StepFrames(sim, 40);
		CHECK(sim.GetUnit(con)->queue.empty() && sim.UnitIds().size() == 1);     // the order is gone, nothing built
		allow = true;
		CHECK(sim.GiveOrder(con, Command::Build(12, 280.0f, 10.0f, 200.0f, 0)));
		StepFrames(sim, 40);
		CHECK(sim.UnitIds().size() == 2);
	}
}

void TestFactoryProduction() {
	// The core path: order, yard open, build frame on the pad, build power
	// every frame paid by the team, completion, the move out, the yard closing.
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	const Unit* f = sim.GetUnit(fac);
	sim.TakeUnitEvents();
	StepFrames(sim, 3);
	CHECK(!f->yardOpen && f->factory.curBuild == -1);

	// the order is accepted at once (QueueBuild); nothing exists yet
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	CHECK(f->factory.curBuildDefId == 2 && f->factory.curBuild == -1 && sim.UnitCount() == 1 && f->queue.size() == 1);
	CHECK(sim.GetUnitIsBuilding(fac) == -1);

	// the factory's next update opens the yard and, in build stance at once
	// without a script, starts the unit and puts the first build power in
	sim.Step();
	const int scout = FirstCreated(sim, 2);
	CHECK(scout >= 0 && f->yardOpen && f->factory.curBuild == scout && f->factory.curBuildDefId == 0 && sim.GetUnitIsBuilding(fac) == scout);
	{
		const Unit* s = sim.GetUnit(scout);
		CHECK(s->beingBuilt && s->buildProgress == 1.0f / 32.0f && s->health == 0.1f + 2.0f);
		CHECK(s->pos.x == 256.0f && s->pos.z == 200.0f && s->pos.y == 10.0f && s->heading == 0 && s->team == 0);
		CHECK(s->queue.empty() && s->groundBlocking);
		const std::vector<Sim::UnitEvent> events = sim.TakeUnitEvents();
		CHECK(events.size() == 1 && events[0].type == Sim::UnitEvent::Created && events[0].id == scout && events[0].builder == fac);
		CHECK(sim.GetTeam(0)->res.metal == 1000.0f - 0.5f && sim.GetTeam(0)->res.energy == 2000.0f - 5.0f);
	}
	// 5 build power a frame against 160: 1/32 a frame, that share of the cost
	for (int n = 2; n <= 31; ++n) {
		sim.Step();
		const Unit* s = sim.GetUnit(scout);
		CHECK(s->beingBuilt && s->buildProgress == float(n) / 32.0f);
		CHECK(s->pos.x == 256.0f && s->pos.z == 200.0f && s->speed.x == 0.0f && s->speed.z == 0.0f);
		CHECK(sim.GetTeam(0)->res.metal == 1000.0f - 0.5f * float(n));
	}
	CHECK(f->queue.size() == 1 && f->queue.front().id == -2);

	// the 32nd step finishes it: it gets its orders, the entry leaves the queue
	sim.Step();
	const int doneFrame = sim.Frame();
	{
		const Unit* s = sim.GetUnit(scout);
		CHECK(!s->beingBuilt && s->buildProgress == 1.0f && s->health == 64.0f && s->mass == 100.0f);
		CHECK(sim.GetTeam(0)->res.metal == 1000.0f - 16.0f && sim.GetTeam(0)->res.energy == 2000.0f - 160.0f);
		CHECK(f->queue.empty() && f->factory.curBuild == -1 && f->factory.buildOptions.at(-2) == 0 && sim.GetUnitIsBuilding(fac) == -1);
		// SendToEmptySpot: first a point just outside the exit (factory radius
		// + unit radius ahead), then a free spot 4 * (48 + 10) elmos out
		CHECK(s->queue.size() == 2 && s->queue[0].id == CMD_MOVE && s->queue[1].id == CMD_MOVE);
		if (s->queue.size() != 2) return;
		CHECK_NEAR(s->queue[0].params[0], 256.0f, 1e-3f);
		CHECK_NEAR(s->queue[0].params[2], 258.0f, 1e-3f);
		CHECK((s->queue[0].options & OPT_SHIFT) != 0);
		const float dx = s->queue[1].params[0] - 256.0f, dz = s->queue[1].params[2] - 200.0f;
		CHECK_NEAR(std::sqrt(dx * dx + dz * dz), 232.0f, 0.01f);
		CHECK(dz >= 0.0f);                                  // never behind the factory
		bool finished = false;
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) finished = finished || (ev.type == Sim::UnitEvent::Finished && ev.id == scout);
		CHECK(finished);
		CHECK(s->mover.progress == MoveProgress::Active);
	}
	// it walks out through the exit-only yard and stops at its spot
	bool leftYard = false;
	for (int n = 0; n < 400; ++n) {
		sim.Step();
		const Unit* s = sim.GetUnit(scout);
		if (s->pos.z > 250.0f) leftYard = true;
	}
	{
		const Unit* s = sim.GetUnit(scout);
		CHECK(leftYard && s->queue.empty() && s->mover.progress == MoveProgress::Done);
		const float dx = s->pos.x - 256.0f, dz = s->pos.z - 200.0f;
		CHECK(std::sqrt(dx * dx + dz * dz) > 200.0f);
	}
	// the yard closes 210 frames after the last build update, not before
	Sim again;
	InitFactorySim(again);
	const int fac2 = again.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	StepFrames(again, 3);
	CHECK(again.GiveOrder(fac2, Command::Produce(2)));
	StepFrames(again, 32);
	CHECK(again.Frame() == doneFrame && again.GetUnit(fac2)->yardOpen);
	StepFrames(again, 209);
	CHECK(again.GetUnit(fac2)->yardOpen);
	again.Step();
	CHECK(!again.GetUnit(fac2)->yardOpen && again.Frame() == doneFrame + 210);
}

void TestFactoryStall() {
	// A build step is all or nothing: without the resources for one the unit
	// makes no progress and the request counts as pull.
	Sim sim;
	InitFactorySim(sim, 2.0f, 2000.0f);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	StepFrames(sim, 4);                             // 0.5 metal a frame: four steps
	const int scout = FirstCreated(sim, 2);
	CHECK(scout >= 0 && sim.GetUnit(scout)->buildProgress == 4.0f / 32.0f && sim.GetTeam(0)->res.metal == 0.0f);
	if (scout < 0) return;
	const float pullBefore = sim.GetTeam(0)->resPull.metal;
	StepFrames(sim, 10);
	CHECK(sim.GetUnit(scout)->buildProgress == 4.0f / 32.0f && sim.GetUnit(scout)->beingBuilt);
	CHECK(sim.GetTeam(0)->resPull.metal == pullBefore + 10.0f * 0.5f);
	// the frame does not decay while the factory keeps trying
	StepFrames(sim, 300);
	CHECK(sim.GetUnit(scout) != nullptr && sim.GetUnit(scout)->buildProgress == 4.0f / 32.0f);
	CHECK(sim.AddTeamResource(0, "m", 100.0f));
	StepFrames(sim, 28);
	CHECK(!sim.GetUnit(scout)->beingBuilt && sim.GetTeam(0)->res.metal == 100.0f - 14.0f);
}

void TestFactoryRepeatAndRally() {
	// REPEAT: a finished entry goes to the back of the queue and the counts
	// stay. Rally orders: every finished unit gets a move clear of the
	// factory, then the factory's own orders, each MOVE jittered.
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	const Unit* f = sim.GetUnit(fac);
	sim.TakeUnitEvents();
	CHECK(sim.GiveOrder(fac, Command::Repeat(true)));
	CHECK(sim.GiveOrder(fac, Command::Move(400.0f, 10.0f, 420.0f)));
	CHECK(sim.GiveOrder(fac, Command::Move(420.0f, 10.0f, 300.0f, OPT_SHIFT)));
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	CHECK(sim.GiveOrder(fac, Command::Produce(1)));
	CHECK(QueueText(sim, fac) == "2x1 1x1");

	StepFrames(sim, 32);
	const int scout = FirstCreated(sim, 2);
	CHECK(scout >= 0 && !sim.GetUnit(scout)->beingBuilt);
	if (scout < 0) return;
	CHECK(QueueText(sim, fac) == "1x1 2x1" && f->factory.buildOptions.at(-2) == 1 && f->factory.buildOptions.at(-1) == 1);
	{
		const Unit* s = sim.GetUnit(scout);
		// the inserted move: straight ahead until it is clear of where the
		// footprint would be around the unit (radius 48: 2 * 48 = 96 > 48)
		CHECK(s->queue.size() == 3 && s->queue[0].id == CMD_MOVE && (s->queue[0].options & OPT_SHIFT) == 0);
		if (s->queue.size() != 3) return;
		CHECK_NEAR(s->queue[0].params[0], 256.0f, 1e-3f);
		CHECK_NEAR(s->queue[0].params[2], 296.0f, 1e-3f);
		// the rally orders, in order, each off by less than 2 pi in x and z
		CHECK(s->queue[1].id == CMD_MOVE && (s->queue[1].options & OPT_SHIFT) != 0 && s->queue[2].id == CMD_MOVE);
		const float j1x = s->queue[1].params[0] - 400.0f, j1z = s->queue[1].params[2] - 420.0f;
		const float j2x = s->queue[2].params[0] - 420.0f, j2z = s->queue[2].params[2] - 300.0f;
		CHECK(j1x >= 0.0f && j1x < 6.2832f && j1z >= 0.0f && j1z < 6.2832f && j2x >= 0.0f && j2x < 6.2832f && j2z >= 0.0f && j2z < 6.2832f);
		CHECK(j1x != j2x && j1x != j1z);
		// the factory's list itself is untouched
		CHECK(sim.GetFactoryRallyOrders(fac)->size() == 2 && sim.GetFactoryRallyOrders(fac)->front().params[0] == 400.0f);
	}
	// the bot is next (started on the factory's next slow update), then the scout again
	StepFrames(sim, 160);
	const int bot = FirstCreated(sim, 1);
	CHECK(bot >= 0 && !sim.GetUnit(bot)->beingBuilt && QueueText(sim, fac) == "2x1 1x1");
	if (bot < 0) return;
	StepFrames(sim, 60);
	int scouts = 0;
	for (const int id : sim.UnitIds()) scouts += (sim.GetUnit(id)->def->id == 2);
	CHECK(scouts == 2 && QueueText(sim, fac) == "1x1 2x1");
	// both scouts went to the rally point
	StepFrames(sim, 300);
	CHECK(std::fabs(sim.GetUnit(scout)->pos.x - 420.0f) < 12.0f && std::fabs(sim.GetUnit(scout)->pos.z - 300.0f) < 12.0f);

	// a host replaying a recording supplies the positions Recoil drew
	Sim replay;
	InitFactorySim(replay);
	const int fac2 = replay.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	Sim::ConstructionCallins callins;
	int asked = 0;
	callins.buildeeOrderPos = [&](int factoryId, int unitId, int orderIndex, bool random, Vec3& pos) {
		++asked;
		CHECK(factoryId == fac2 && unitId >= 0 && orderIndex == 1 && !random);
		pos = Vec3(401.5f, 10.0f, 423.25f);
	};
	replay.SetConstructionCallins(callins);
	CHECK(replay.GiveOrder(fac2, Command::Move(400.0f, 10.0f, 420.0f)));
	CHECK(replay.GiveOrder(fac2, Command::Produce(2)));
	StepFrames(replay, 32);
	const int scout2 = FirstCreated(replay, 2);
	CHECK(asked == 1 && scout2 >= 0 && replay.GetUnit(scout2)->queue.size() == 2);
	if (scout2 < 0 || replay.GetUnit(scout2)->queue.size() != 2) return;
	CHECK(replay.GetUnit(scout2)->queue[1].params[0] == 401.5f && replay.GetUnit(scout2)->queue[1].params[2] == 423.25f);
	// the default move-out on level ground picks a random spot: asked as well
	Sim spot;
	InitFactorySim(spot);
	const int fac3 = spot.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	int randomAsked = 0;
	callins.buildeeOrderPos = [&](int, int, int orderIndex, bool random, Vec3& pos) {
		randomAsked += (random && orderIndex == 1);
		pos = Vec3(300.0f, 10.0f, 400.0f);
	};
	spot.SetConstructionCallins(callins);
	CHECK(spot.GiveOrder(fac3, Command::Produce(2)));
	StepFrames(spot, 32);
	const int scout3 = FirstCreated(spot, 2);
	CHECK(randomAsked == 1 && scout3 >= 0 && spot.GetUnit(scout3)->queue.size() == 2 && spot.GetUnit(scout3)->queue[1].params[0] == 300.0f);
}

void TestFactoryStop() {
	// Taking the entry that is being built off the queue cancels the unit and
	// gives back the metal spent; so does putting another entry in front; a
	// factory that dies or becomes a build frame again takes its unit along.
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	const Unit* f = sim.GetUnit(fac);
	CHECK(sim.GiveOrder(fac, Command::Produce(1)));
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	StepFrames(sim, 64);                            // half of the bot: 32 metal, 320 energy
	const int bot = FirstCreated(sim, 1);
	CHECK(bot >= 0 && sim.GetUnit(bot)->buildProgress == 0.5f && sim.GetTeam(0)->res.metal == 1000.0f - 32.0f);
	if (bot < 0) return;
	sim.TakeUnitEvents();
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_RIGHT)));
	// at once: the unit is killed, the metal comes back (not the energy), the
	// scout is accepted as the next entry
	CHECK(sim.GetUnit(bot)->isDead && f->factory.curBuild == -1 && f->factory.curBuildDefId == 2);
	CHECK(sim.GetTeam(0)->res.metal == 1000.0f && sim.GetTeam(0)->res.energy == 2000.0f - 320.0f);
	CHECK(QueueText(sim, fac) == "2x1" && f->queue.size() == 1);
	{
		const std::vector<Sim::UnitEvent> events = sim.TakeUnitEvents();
		CHECK(events.size() == 1 && events[0].type == Sim::UnitEvent::Destroyed && events[0].id == bot);
	}
	// the dead frame stays on the pad until it is deleted (queued on the next
	// frame, gone on the one after); the scout starts on that frame
	sim.Step();
	CHECK(sim.GetUnit(bot) != nullptr && FirstCreated(sim, 2) < 0);
	sim.Step();
	CHECK(FirstCreated(sim, 1) < 0);                // (the scout may have taken its id: no id pool here)
	const int scout = FirstCreated(sim, 2);
	CHECK(scout >= 0 && sim.GetUnit(scout)->beingBuilt && f->factory.curBuild == scout);
	if (scout < 0) return;

	// alt puts an entry in front of the one being built: that one is cancelled
	const float metalBefore = sim.GetTeam(0)->res.metal;
	const float progress = sim.GetUnit(scout)->buildProgress;
	CHECK(sim.GiveOrder(fac, Command::Produce(1, OPT_ALT)));
	CHECK(sim.GetUnit(scout)->isDead && f->factory.curBuild == -1 && QueueText(sim, fac) == "1x1 2x1");
	CHECK(sim.GetTeam(0)->res.metal == metalBefore + 16.0f * progress);
	StepFrames(sim, 6);
	const int bot2 = FirstCreated(sim, 1);
	CHECK(bot2 >= 0 && f->factory.curBuild == bot2);
	if (bot2 < 0) return;

	// WAIT: the build frame is kept alive but gets no build power
	const float before = sim.GetUnit(bot2)->buildProgress;
	CHECK(sim.GiveOrder(fac, Command::Wait()));
	StepFrames(sim, 150);
	CHECK(sim.GetUnit(bot2) != nullptr && sim.GetUnit(bot2)->buildProgress == before && !sim.GetUnit(bot2)->isDead);
	CHECK(sim.GiveOrder(fac, Command::Wait()));
	StepFrames(sim, 2);
	CHECK(sim.GetUnit(bot2)->buildProgress > before);

	// the factory dies: the unit under construction dies with it
	CHECK(sim.KillUnit(fac));
	CHECK(sim.GetUnit(bot2)->isDead);
	StepFrames(sim, 3);
	CHECK(sim.GetUnit(fac) == nullptr && sim.GetUnit(bot2) == nullptr && sim.UnitCount() == 0);

	// a factory that becomes a build frame again (reclaim) stops its build
	Sim again;
	InitFactorySim(again);
	const int fac2 = again.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(again.GiveOrder(fac2, Command::Produce(1)));
	StepFrames(again, 10);
	const int bot3 = FirstCreated(again, 1);
	CHECK(bot3 >= 0 && again.TurnIntoNanoframe(fac2));
	if (bot3 < 0) return;
	again.Step();
	CHECK(again.GetUnit(bot3)->isDead && again.GetUnit(fac2)->factory.curBuild == -1);
	// the entry stays queued and is built once the factory is finished again
	CHECK(QueueText(again, fac2) == "1x1");
	CHECK(again.FinishUnit(fac2));
	StepFrames(again, 20);
	CHECK(FirstCreated(again, 1) >= 0 && again.GetUnit(fac2)->factory.curBuild == FirstCreated(again, 1));
}

void TestFactoryLimitsAndBlocking() {
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	const Unit* f = sim.GetUnit(fac);

	// an entry for a unit the team may not have more of is skipped (an
	// aircraft is built like anything else: TestAircraft)
	const int have = sim.CreateUnit(3, 0, 100.0f, 400.0f, 0);
	CHECK(have >= 0);
	CHECK(sim.GiveOrder(fac, Command::Produce(3)));
	CHECK(f->queue.empty() && f->factory.curBuildDefId == 0 && f->factory.buildOptions.at(-3) == 0);
	StepFrames(sim, 5);
	CHECK(sim.UnitCount() == 2 && !f->yardOpen);

	// a unit standing on the pad: the factory opens, tells it to move every
	// 8th frame, and starts only when the pad is free on the blocking map
	const int parked = sim.CreateUnit(1, 0, 256.0f, 200.0f, 0);
	CHECK(parked >= 0 && sim.GetUnit(parked)->groundBlocking);
	StepFrames(sim, 2);
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	sim.Step();
	CHECK(f->yardOpen && f->factory.curBuildDefId == 2 && f->factory.curBuild == -1 && FirstCreated(sim, 2) < 0);
	int startFrame = -1, leftFrame = -1;
	for (int n = 0; n < 200 && startFrame < 0; ++n) {
		sim.Step();
		const Unit* p = sim.GetUnit(parked);
		const bool onPad = p->groundBlocking && 32 >= p->groundBlockSx && 32 < p->groundBlockSx + p->xsize && 25 >= p->groundBlockSz && 25 < p->groundBlockSz + p->zsize;
		if (!onPad && leftFrame < 0) leftFrame = sim.Frame();
		if (FirstCreated(sim, 2) >= 0) startFrame = sim.Frame();
	}
	CHECK(sim.GetUnit(parked)->cai.lastBuggerOffTime > 0);
	CHECK(leftFrame > 0 && startFrame == leftFrame);            // the frame its blocking mark left the pad square, no sooner
	{
		// the mark moves on the unit's slow update only: the unit itself was off the square earlier
		const Unit* p = sim.GetUnit(parked);
		const float dx = p->pos.x - 256.0f, dz = p->pos.z - 200.0f;
		CHECK(std::sqrt(dx * dx + dz * dz) > 16.0f);
	}

	// Sim::SetFactoryUnblocking (BAR's unit_factory_unblocking gadget): the
	// build frame is off the blocking map until it is finished
	Sim bar;
	InitFactorySim(bar);
	bar.SetFactoryUnblocking(true);
	const int fac2 = bar.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(bar.GiveOrder(fac2, Command::Produce(2)));
	bar.Step();
	const int scout = FirstCreated(bar, 2);
	CHECK(scout >= 0 && !bar.GetUnit(scout)->groundBlocking);
	if (scout < 0) return;
	StepFrames(bar, 30);
	CHECK(bar.GetUnit(scout)->beingBuilt && !bar.GetUnit(scout)->groundBlocking);
	bar.Step();
	CHECK(!bar.GetUnit(scout)->beingBuilt && bar.GetUnit(scout)->groundBlocking && bar.GetUnit(scout)->groundBlockSx == 31);
	CHECK(bar.SetUnitBlocking(scout, false) && !bar.GetUnit(scout)->groundBlocking);
	// a structure as well (BAR's mines), and one that is not solid is not put back
	CHECK(bar.GetUnit(fac2)->blocksAsStructure && bar.SetUnitBlocking(fac2, false) && !bar.GetUnit(fac2)->blocksAsStructure);
	CHECK(bar.SetUnitSolid(fac2, false) && bar.SetUnitBlocking(fac2, true) && !bar.GetUnit(fac2)->blocksAsStructure);
	CHECK(bar.SetUnitSolid(fac2, true) && bar.SetUnitBlocking(fac2, true) && bar.GetUnit(fac2)->blocksAsStructure);
	CHECK(!bar.SetUnitBlocking(9999, false) && !bar.SetUnitSolid(9999, true));

	// a yard square ('c') is checked before the yard closes: a unit standing
	// on one keeps the factory open
	Sim yard;
	InitFactorySim(yard);
	const int fac3 = yard.CreateUnit(31, 0, 256.0f, 200.0f, 0);
	CHECK(yard.Blocking().BlockCount(32, 27) == 1 && yard.Blocking().BlockCount(32, 25) == 0);     // row 4 is yard: closed
	CHECK(yard.GiveOrder(fac3, Command::Produce(2)));
	yard.Step();
	CHECK(yard.GetUnit(fac3)->yardOpen && yard.Blocking().BlockCount(32, 27) == 0);                // open: walkable
	const int stander = yard.CreateUnit(1, 0, 258.0f, 220.0f, 0);                                  // squares 31..33 x 26..28
	StepFrames(yard, 31 + 215);
	CHECK(yard.GetUnit(fac3)->yardOpen);                                                           // 210 frames idle, but occupied
	CHECK(yard.DestroyUnit(stander));
	yard.Step();
	CHECK(!yard.GetUnit(fac3)->yardOpen && yard.Blocking().BlockCount(32, 27) == 1);
}

void TestFactoryImmobileBuildee() {
	// A factory builds whatever its options name, a unit that cannot move
	// included (Recoil has no rule against it; no BAR factory has such an
	// option). It is finished on the pad and stays there, and the factory
	// cannot start its next unit while the pad's square is taken.
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(sim.GiveOrder(fac, Command::Produce(6)));
	CHECK(sim.GiveOrder(fac, Command::Produce(2)));
	int post = -1;
	for (int n = 0; n < 400 && post < 0; ++n) {
		sim.Step();
		post = sim.GetUnitIsBuilding(fac);
	}
	CHECK(post >= 0);
	if (post < 0) return;
	CHECK(sim.GetUnit(post)->def->id == 6 && sim.GetUnit(post)->beingBuilt && sim.GetUnit(post)->moveDef == nullptr);
	const Vec3 at = sim.GetUnit(post)->pos;
	for (int n = 0; n < 400 && sim.GetUnit(post)->beingBuilt; ++n) sim.Step();
	CHECK(!sim.GetUnit(post)->beingBuilt);
	StepFrames(sim, 300);
	CHECK(sim.GetUnit(post) != nullptr && sim.GetUnit(post)->pos.x == at.x && sim.GetUnit(post)->pos.z == at.z);
	CHECK(sim.GetUnit(post)->queue.empty());
	// the scout behind it is accepted from the queue but never started
	CHECK(sim.UnitCount() == 2 && sim.GetUnit(fac)->queue.size() == 1 && sim.GetUnit(fac)->factory.curBuildDefId == 2);
	CHECK(sim.DestroyUnit(post));
	for (int n = 0; n < 200 && sim.UnitCount() < 2; ++n) sim.Step();
	CHECK(sim.UnitCount() == 2 && sim.GetUnitIsBuilding(fac) >= 0);
}

void TestUnitLimits() {
	// CTeam::AtUnitLimit: a builder that has reached its site keeps the
	// order and waits (CBuilderCAI::ExecuteBuildCmd); when a unit goes, it
	// starts on its next slow update.
	{
		Sim sim;
		InitBuildSim(sim, Map::Flat(128, 128, 10.0f), 3000.0f, 3000.0f);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		const int spare = sim.CreateUnit(3, 0, 600.0f, 600.0f, 0);
		CHECK(sim.GetTeam(0)->maxUnits == 32000);
		CHECK(sim.SetTeamMaxUnits(0, 2) && sim.GetTeam(0)->maxUnits == 2);
		CHECK(sim.GiveOrder(con, Command::Build(12, 280.0f, 10.0f, 200.0f, 0)));
		StepFrames(sim, 100);
		const Unit* c = sim.GetUnit(con);
		CHECK(sim.UnitCount() == 2 && c->queue.size() == 1 && c->queue.front().id == -12 && sim.GetUnitIsBuilding(con) == -1);
		CHECK(sim.DestroyUnit(spare));
		StepFrames(sim, 16);
		CHECK(sim.UnitCount() == 2 && sim.GetUnitIsBuilding(con) >= 0);
		// the build frame counts: a second order waits behind the limit again
		CHECK(sim.GiveOrder(con, Command::Build(12, 280.0f, 10.0f, 280.0f, 0, OPT_SHIFT)));
		StepFrames(sim, 300);
		CHECK(sim.UnitCount() == 2 && c->queue.size() == 1 && sim.GetUnitIsBuilding(con) == -1);
		CHECK(sim.SetTeamMaxUnits(0, 3));
		StepFrames(sim, 16);
		CHECK(sim.UnitCount() == 3);

		// the state hash sees the limit
		Sim a, b;
		InitBuildSim(a); InitBuildSim(b);
		CHECK(a.StateHash() == b.StateHash());
		CHECK(a.SetTeamMaxUnits(0, 9));
		CHECK(a.StateHash() != b.StateHash());
	}

	// A factory at the team's limit keeps its queue entry (CFactory::QueueBuild)
	// and takes it up when there is room; an entry over the definition's own
	// limit is dropped (TestFactoryLimitsAndBlocking).
	{
		Sim sim;
		InitFactorySim(sim);
		const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
		const int spare = sim.CreateUnit(1, 0, 100.0f, 400.0f, 0);
		const Unit* f = sim.GetUnit(fac);
		CHECK(sim.SetTeamMaxUnits(0, 2));
		CHECK(sim.GiveOrder(fac, Command::Produce(2)));
		StepFrames(sim, 120);
		CHECK(sim.UnitCount() == 2 && f->queue.size() == 1 && f->factory.curBuildDefId == 0 && sim.GetUnitIsBuilding(fac) == -1);
		CHECK(sim.DestroyUnit(spare));
		for (int n = 0; n < 200 && sim.UnitCount() < 2; ++n) sim.Step();
		CHECK(sim.UnitCount() == 2 && sim.GetUnitIsBuilding(fac) >= 0);
	}
}

void TestExitOnlyAndAir() {
	// A unit outside a factory's exit-only yard may not step into it (MoveDef::
	// TestMovePositionForObjects); one inside walks out freely.
	Sim sim;
	InitFactorySim(sim);
	const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(fac >= 0 && sim.YardmapStatus(32, 28) != 0 && sim.YardmapStatus(32, 19) == 0);
	// squares 26..37 x 21..30 are exit-only; send a bot from the east side to the west side
	const int bot = sim.CreateUnit(1, 0, 340.0f, 210.0f, 0);
	CHECK(sim.GiveOrder(bot, Command::Move(170.0f, 10.0f, 210.0f)));
	bool entered = false;
	for (int n = 0; n < 400; ++n) {
		sim.Step();
		const Unit* b = sim.GetUnit(bot);
		const int sx = int(b->pos.x / 8.0f), sz = int(b->pos.z / 8.0f);
		// its 2x2 footprint covers sx - 1 .. sx + 1 (as the engine samples it)
		if (sx + 1 >= 26 && sx - 1 <= 37 && sz + 1 >= 21 && sz - 1 <= 30) entered = true;
	}
	CHECK(!entered);
	CHECK(std::fabs(sim.GetUnit(bot)->pos.x - 170.0f) < 12.0f && std::fabs(sim.GetUnit(bot)->pos.z - 210.0f) < 12.0f);

	// the physical state the mover reads: on the ground after every update
	const Unit* b = sim.GetUnit(bot);
	CHECK(b->onGround && !b->inAir && !b->inWater);

	// The step rule itself: routes never lead into a yard, so only a push
	// can. An idle bot stands just south of the yard (its footprint reaches
	// square row 31; the yard ends at row 30) and three bots are sent past
	// it along the yard's front. It is pushed along the edge, never onto a
	// yard square. (The recording exit_only is the same against Recoil.)
	Sim push;
	InitFactorySim(push);
	CHECK(push.CreateUnit(30, 0, 256.0f, 200.0f, 0) >= 0);
	const int idle = push.CreateUnit(1, 0, 256.0f, 262.0f, 0);
	const int p1 = push.CreateUnit(1, 0, 150.0f, 268.0f, 0), p2 = push.CreateUnit(1, 0, 120.0f, 274.0f, 0), p3 = push.CreateUnit(1, 0, 90.0f, 266.0f, 0);
	CHECK(push.GiveOrder(p1, Command::Move(400.0f, 10.0f, 268.0f)));
	CHECK(push.GiveOrder(p2, Command::Move(400.0f, 10.0f, 274.0f)));
	CHECK(push.GiveOrder(p3, Command::Move(400.0f, 10.0f, 266.0f)));
	float northmost = 1e9f, moved = 0.0f;
	bool onYard = false;
	for (int n = 0; n < 400; ++n) {
		push.Step();
		const Unit* i = push.GetUnit(idle);
		northmost = std::min(northmost, i->pos.z);
		moved = std::max(moved, i->pos.Distance2D(Vec3(256.0f, 0.0f, 262.0f)));
		const int sx = int(i->pos.x / 8.0f), sz = int(i->pos.z / 8.0f);
		if (sx + 1 >= 26 && sx - 1 <= 37 && sz - 1 <= 30) onYard = true;
	}
	CHECK(moved > 4.0f);                                                 // it was pushed
	CHECK(!onYard && northmost >= 256.0f);
}

void TestFactoryHash() {
	// Everything a factory keeps is in the state hash.
	auto make = [](Sim& sim) {
		InitFactorySim(sim);
		const int fac = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
		CHECK(sim.TurnIntoNanoframe(fac));
		return fac;
	};
	Sim a, b;
	const int fa = make(a), fb = make(b);
	CHECK(a.StateHash() == b.StateHash());
	CHECK(b.GiveOrder(fb, Command::Repeat(true)));
	CHECK(a.StateHash() != b.StateHash());
	CHECK(a.GiveOrder(fa, Command::Repeat(true)));
	CHECK(a.StateHash() == b.StateHash());
	CHECK(b.GiveOrder(fb, Command::Move(300.0f, 10.0f, 400.0f)));
	CHECK(a.StateHash() != b.StateHash());
	CHECK(a.GiveOrder(fa, Command::Move(300.0f, 10.0f, 400.5f)));
	CHECK(a.StateHash() != b.StateHash());
	CHECK(a.GiveOrder(fa, Command::Move(300.0f, 10.0f, 400.0f)));
	// the same order, but a's list has handed out two tags and b's one
	// (CCommandQueue: tags are state, CMD_INSERT and CMD_REMOVE go by them)
	CHECK(a.StateHash() != b.StateHash());
	CHECK(b.GiveOrder(fb, Command::Move(300.0f, 10.0f, 400.0f)));
	CHECK(a.StateHash() == b.StateHash());
	CHECK(b.GiveOrder(fb, Command::Produce(2)));
	CHECK(a.StateHash() != b.StateHash());
	CHECK(a.GiveOrder(fa, Command::Produce(1)));
	CHECK(a.StateHash() != b.StateHash());
	// the same production twice gives the same hash on every frame
	Sim one, two;
	InitFactorySim(one);
	InitFactorySim(two);
	const int f1 = one.CreateUnit(30, 0, 256.0f, 200.0f, 0), f2 = two.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	for (Sim* s : {&one, &two}) {
		const int f = (s == &one) ? f1 : f2;
		CHECK(s->GiveOrder(f, Command::Move(400.0f, 10.0f, 420.0f)));
		CHECK(s->GiveOrder(f, Command::Produce(2, OPT_SHIFT)));
	}
	bool same = true;
	for (int n = 0; n < 400; ++n) {
		one.Step(); two.Step();
		same = same && (one.StateHash() == two.StateHash());
	}
	CHECK(same && one.UnitCount() == 6);
	two.SetFactoryUnblocking(true);
	CHECK(one.StateHash() != two.StateHash());
	std::printf("factories: final state hash %016llx over 400 frames, %zu units\n", static_cast<unsigned long long>(one.StateHash()), one.UnitCount());
}

}  // namespace

// The start of a match on a BAR map: features created above the ground fall,
// re-register on the blocking map on every frame they move, and leave the
// pathfinder a queue it works off slowly (CFeature::Update,
// QTPFS::PathManager::MapChanged / Update).
void TestMatchStart() {
	std::string error;
	const DefTable defs = LoadTestDefs();
	const int kTree = defs.FindFeatureDef("tree"), kVent = defs.FindFeatureDef("vent");
	auto makeMap = []() { Map m = Map::Flat(256, 256, 10.0f); m.gravity = 100.0f; return m; };
	// 12 x 12 trees, 150 elmos apart: every one in a 16x16-square block of its own
	auto plantTrees = [&](Sim& sim, float above) {
		for (int j = 0; j < 12; ++j)
			for (int i = 0; i < 12; ++i)
				CHECK(sim.CreateFeatureAbove(kTree, 100.0f + 150.0f * float(i), 100.0f + 150.0f * float(j), above) >= 0);
	};

	{	// the fall: 5 elmos under a gravity of 100 take ten frames
		Sim sim;
		CHECK(sim.Init(makeMap(), LoadTestDefs(), error));
		plantTrees(sim, 5.0f);
		const int vent = sim.CreateFeature(kVent, 1000.0f, 1000.0f);
		const int first = sim.FeatureIds().front();
		CHECK_NEAR(sim.GetFeature(first)->pos.y, 15.0f, 0.0f);
		CHECK(sim.GetFeature(first)->blocking && sim.GetFeature(first)->inAir && !sim.GetFeature(first)->onGround);
		CHECK(sim.UpdatingFeatureCount() == 145);
		sim.FinalizePathing();
		CHECK(sim.QueuedPathUpdates() == 0);            // what stands at load is worked in at once

		int moved = 0;
		float lastY = 15.0f;
		std::vector<int> queue;
		for (int frame = 0; frame < 14; ++frame) {
			sim.Step();
			const Feature* f = sim.GetFeature(first);
			if (f->pos.y != lastY) { ++moved; lastY = f->pos.y; }
			if (frame == 0) CHECK_NEAR(f->pos.y, 15.0f - 100.0f / 900.0f, 1e-5f);
			queue.push_back(sim.QueuedPathUpdates());
		}
		CHECK(moved == 10);
		CHECK(sim.GetFeature(first)->pos.y == 10.0f);    // exactly on the ground
		CHECK(sim.GetFeature(first)->speedY == 0.0f && sim.GetFeature(first)->onGround && sim.GetFeature(first)->blocking);
		CHECK(sim.UpdatingFeatureCount() == 1);         // only the vent stays in the queue
		CHECK(sim.GetFeature(vent)->inUpdateQue && sim.GetFeature(vent)->pos.y == 10.0f);
		// every tree's block was queued on frame 0, for both move classes, and
		// put back while the trees moved; then the queue shrinks
		CHECK(queue[0] >= 2 * 144);
		CHECK(queue[8] == queue[0]);
		CHECK(queue[13] < queue[0]);
		// worked off at ceil(n / 128) blocks per frame and move class, 16 at most
		const int layers = int(sim.PathLayers().GetNumLayers());
		CHECK(layers == 2);
		std::vector<int> perLayer;
		for (int l = 0; l < layers; ++l) perLayer.push_back(sim.PathLayers().GetNumQueuedUpdates(l));
		int frames = 0;
		while (sim.QueuedPathUpdates() > 0 && frames < 2000) {
			int expected = 0;
			for (int& n : perLayer) { n -= std::min(16, (n + 127) / 128); expected += n; }
			sim.Step();
			++frames;
			if (sim.QueuedPathUpdates() != expected) { CHECK(sim.QueuedPathUpdates() == expected); break; }
		}
		CHECK(frames > 100 && frames < 2000);
		CHECK(sim.QueuedPathUpdates() == 0);
	}

	{	// a feature created on the ground never moves and queues nothing more
		Sim sim;
		CHECK(sim.Init(makeMap(), LoadTestDefs(), error));
		plantTrees(sim, 0.0f);
		sim.FinalizePathing();
		for (int frame = 0; frame < 3; ++frame) { sim.Step(); CHECK(sim.QueuedPathUpdates() == 0); }
		CHECK(sim.UpdatingFeatureCount() == 0);
		CHECK(sim.GetFeature(sim.FeatureIds().front())->pos.y == 10.0f);
	}

	{	// high above the ground a feature is not on the blocking map (FootPrintOnGround)
		Sim sim;
		CHECK(sim.Init(makeMap(), LoadTestDefs(), error));
		const int high = sim.CreateFeatureAbove(kTree, 500.0f, 500.0f, 40.0f);    // radius 20: 20 elmos clear
		const int low = sim.CreateFeatureAbove(kTree, 700.0f, 500.0f, 15.0f);
		CHECK(!sim.GetFeature(high)->blocking && sim.GetFeature(low)->blocking);
		for (int frame = 0; frame < 40; ++frame) sim.Step();
		CHECK(sim.GetFeature(high)->blocking && sim.GetFeature(high)->pos.y == 10.0f);
	}

	{	// what the queue does to a unit: a wall put up on frame 12 is not in the
		// quad trees while the queue is worked off, so a bot ordered past it is
		// given the straight line and walks into it; with the features on the
		// ground from the start it goes round at once
		auto run = [&](float above, float& deviationEarly, int& arrived, int& queuedAtOrder) {
			Sim sim;
			CHECK(sim.Init(makeMap(), LoadTestDefs(), error));
			plantTrees(sim, above);
			sim.FinalizePathing();
			for (int frame = 0; frame < 12; ++frame) sim.Step();
			for (int i = 0; i < 4; ++i) CHECK(sim.CreateUnit(3, 0, 480.0f, 1808.0f + 64.0f * float(i), 0, &error) >= 0);
			const int bot = sim.CreateUnit(1, 0, 330.0f, 1900.0f, 16384, &error);
			CHECK(bot >= 0);
			// (a new structure's own blocks take a few frames even on an empty queue)
			for (int frame = 0; frame < 20; ++frame) sim.Step();
			queuedAtOrder = sim.QueuedPathUpdates();
			CHECK(sim.GiveOrder(bot, Command::Move(640.0f, 0.0f, 1900.0f)));
			deviationEarly = 0.0f;
			arrived = -1;
			for (int frame = 0; frame < 3000; ++frame) {
				sim.Step();
				const Unit* u = sim.GetUnit(bot);
				if (frame == 2) {
					// the route it was given: how far its waypoints leave the straight line
					std::vector<Vec3> points;
					sim.GetUnitPathWayPoints(bot, points);
					CHECK(points.size() >= 2);
					for (const Vec3& p : points) deviationEarly = std::max(deviationEarly, std::fabs(p.z - 1900.0f));
				}
				if (u->queue.empty() && u->mover.currentSpeed == 0.0f) { arrived = frame; break; }
			}
			CHECK(sim.GetUnit(bot)->pos.Distance2D(Vec3(640.0f, 0.0f, 1900.0f)) < 20.0f);
		};
		float devBacklog = 0.0f, devClear = 0.0f;
		int arrivedBacklog = -1, arrivedClear = -1, queuedBacklog = 0, queuedClear = 0;
		run(5.0f, devBacklog, arrivedBacklog, queuedBacklog);
		run(0.0f, devClear, arrivedClear, queuedClear);
		std::printf("match start: queue at order %d / %d, route deviation %.2f / %.2f, arrival %d / %d\n", queuedBacklog, queuedClear, double(devBacklog), double(devClear), arrivedBacklog, arrivedClear);
		CHECK(queuedBacklog > 250 && queuedClear == 0);
		CHECK(devBacklog < 70.0f);             // a route through the wall (it spans 125 elmos either side)
		CHECK(devClear > 120.0f);              // a route round its end
		CHECK(arrivedClear > 0 && arrivedBacklog > arrivedClear + 60);   // it ran into the wall first
	}

	{	// FootPrintOnGround tests the whole footprint: a wide object whose centre
		// hangs 50 elmos over low ground next to a ledge touches the ledge
		std::vector<float> corners(size_t(65) * 65, 0.0f);
		for (int z = 0; z <= 64; ++z)
			for (int x = 32; x <= 64; ++x) corners[size_t(z) * 65 + size_t(x)] = 60.0f;
		Map m;
		CHECK(Map::FromCorners(64, 64, std::move(corners), m, error));
		Sim sim;
		CHECK(sim.Init(std::move(m), LoadTestDefs(), error));
		const int kSlab = defs.FindFeatureDef("slab");
		CHECK(kSlab >= 0);
		// squares 25..32 of the footprint; square 32 is on the ledge (60 high)
		const int onLedge = sim.CreateFeatureAbove(kSlab, 236.0f, 240.0f, 50.0f);
		// the same height over low ground only: 33 elmos (the footprint's outer radius) or more above it
		const int clear = sim.CreateFeatureAbove(kSlab, 120.0f, 240.0f, 50.0f);
		CHECK(sim.GetMap().HeightReal(236.0f, 240.0f) == 0.0f);
		CHECK(sim.GetFeature(onLedge)->blocking);
		CHECK(!sim.GetFeature(clear)->blocking);
		// within the outer radius of the ground under the centre is enough by itself
		const int near = sim.CreateFeatureAbove(kSlab, 120.0f, 300.0f, 30.0f);
		CHECK(sim.GetFeature(near)->blocking);
	}

	{	// ground that changes under a feature (CFeatureHandler::TerrainChanged):
		// it is lifted at once where the ground rose and falls where it sank
		std::vector<float> corners(size_t(65) * 65, 0.0f);
		for (int z = 0; z <= 64; ++z)
			for (int x = 30; x <= 64; ++x) corners[size_t(z) * 65 + size_t(x)] = 20.0f;
		Map m;
		CHECK(Map::FromCorners(64, 64, std::move(corners), m, error));
		Sim sim;
		CHECK(sim.Init(std::move(m), LoadTestDefs(), error));
		const int low = sim.CreateFeature(kTree, 220.0f, 240.0f), high = sim.CreateFeature(kTree, 262.0f, 240.0f);
		sim.FinalizePathing();
		for (int frame = 0; frame < 3; ++frame) sim.Step();
		CHECK(sim.UpdatingFeatureCount() == 0);
		CHECK(sim.GetFeature(low)->pos.y == 0.0f && sim.GetFeature(high)->pos.y == 20.0f);
		const int wall = sim.CreateUnit(3, 0, 240.0f, 240.0f, 0, &error);
		CHECK(wall >= 0 && sim.FlattenGround(wall));
		const float ground = sim.GetMap().HeightReal(220.0f, 240.0f);
		CHECK(ground > 0.5f && ground < 19.5f);
		CHECK_NEAR(sim.GetMap().HeightReal(262.0f, 240.0f), ground, 1e-4f);
		// nothing has moved yet; both are back in the update queue
		CHECK(sim.GetFeature(low)->pos.y == 0.0f && sim.GetFeature(high)->pos.y == 20.0f);
		CHECK(sim.GetFeature(low)->inUpdateQue && sim.GetFeature(high)->inUpdateQue);
		sim.Step();
		CHECK(sim.GetFeature(low)->pos.y == ground);                 // lifted in one update
		CHECK(sim.GetFeature(high)->pos.y < 20.0f && sim.GetFeature(high)->pos.y > ground);   // falling
		int frames = 1;
		while (sim.GetFeature(high)->inUpdateQue && frames < 200) { sim.Step(); ++frames; }
		CHECK(frames > 5 && frames < 200);
		CHECK(sim.GetFeature(high)->pos.y == ground && sim.GetFeature(high)->blocking);
	}

	{	// AdvanceIdleFrames is Step() for a match in which no unit acts; both in the hash
		Sim a, b;
		CHECK(a.Init(makeMap(), LoadTestDefs(), error));
		CHECK(b.Init(makeMap(), LoadTestDefs(), error));
		plantTrees(a, 5.0f);
		plantTrees(b, 5.0f);
		a.FinalizePathing();
		const uint64_t before = a.StateHash();
		for (int frame = 0; frame < 5; ++frame) a.Step();
		CHECK(b.AdvanceIdleFrames(5));
		CHECK(a.Frame() == 4 && b.Frame() == 4);
		CHECK(a.StateHash() == b.StateHash());
		CHECK(a.StateHash() != before);
		for (int frame = 0; frame < 30; ++frame) a.Step();
		CHECK(b.AdvanceIdleFrames(30));
		CHECK(a.StateHash() == b.StateHash());
		CHECK(!a.AdvanceIdleFrames(1));        // not once the match is being stepped
	}
}

// --- synced random numbers (synced_rng.cpp, weapon.cpp) ----------------------

// One armed bot (two weapons, as defs.json alone gives them: no definitions),
// one unarmed bot, a structure.
const char* kArmedDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10}],
  "unitDefs": [
    {"id": 1, "name": "gunbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 2},
    {"id": 2, "name": "walker", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300},
    {"id": 3, "name": "tower", "health": 2000, "xsize": 4, "zsize": 4, "numWeapons": 1},
    {"id": 4, "name": "shieldbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 3}
  ]
})";

// Combat definitions in the shape sim/oracle exports them (combat_defs.json).
const char* kCombatDefs = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default", "commanders", "mines"],
  "weaponDefs": [
    {"id": 7, "name": "Gunbot_Laser", "type": "BeamLaser", "range": 430, "reload": 0.4666667, "beamtime": 0.12, "turret": true,
     "damages": [75, 112.5, 5], "impulseFactor": 0, "craterMult": 0, "damageAreaOfEffect": 6, "edgeEffectiveness": 0.15,
     "impactOnly": true, "noSelfDamage": true, "targetBorder": 1, "heightMod": 1, "projectilespeed": 75, "salvoSize": 1,
     "avoidFeature": false, "energyCost": 20, "raw_tolerance": 10000, "onlyTargetCategories": []},
    {"id": 9, "name": "gunbot_plasma", "type": "Cannon", "range": 600, "reload": 2.5, "accuracy": 0.01, "sprayAngle": 0.02,
     "damages": [100, 100, 100], "damageAreaOfEffect": 24, "projectilespeed": 10, "raw_firetolerance": 5000,
     "raw_avoidground": false, "noFeatureCollide": true, "paralyzer": true, "paralyzeDamageTime": 5,
     "onlyTargetCategories": ["surface"]},
    {"id": 11, "name": "shieldbot_shield", "type": "Shield", "isShield": true, "shieldRadius": 100, "damages": [0, 0, 0]},
    {"id": 12, "name": "boom", "type": "Cannon", "damages": [500, 500, 500], "damageAreaOfEffect": 60}
  ],
  "units": [
    {"id": 1, "name": "gunbot", "armorType": 1, "armoredMultiple": 0.5, "modCategories": ["surface", "weapon"],
     "noChaseCategories": ["vtol"], "canAttack": true, "canManualFire": true, "seismicSignature": 4, "mass": 300,
     "deathExplosion": "BOOM", "selfDExplosion": "nosuch", "corpse": "gunbot_dead", "autoHeal": 0.5, "idleAutoHeal": 2.5, "idleTime": 1800,
     "collisionVolume": {"type": "cylinder", "scaleX": 32, "scaleY": 77, "scaleZ": 32, "offsetX": 0, "offsetY": -31, "offsetZ": 0, "boundingRadius": 41.7},
     "model": {"minx": -16, "miny": 0, "minz": -16, "maxx": 16, "maxy": 74, "maxz": 26, "midx": 0, "midy": 66, "midz": 1},
     "raw": {"collisionvolumetype": "CylY", "holdsteady": true},
     "weapons": [
       {"def": "gunbot_laser", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": ["vtol"], "onlyTargets": ["surface"]},
       {"def": "gunbot_plasma", "slavedTo": 1, "maxAngleDif": 0.5, "mainDirX": 1, "mainDirY": 0, "mainDirZ": 0, "badTargets": [], "onlyTargets": []}
     ]},
    {"id": 4, "name": "shieldbot", "armorType": 0, "modCategories": ["surface"], "noChaseCategories": [], "seismicSignature": 0,
     "weapons": [
       {"def": "shieldbot_shield", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []},
       {"def": "gunbot_plasma", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []},
       {"def": "unknown_weapon", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}
     ]}
  ],
  "features": [
    {"id": 1, "name": "gunbot_dead", "maxHealth": 2200, "destructable": true, "deathFeature": "gunbot_heap",
     "collisionVolume": {"type": "box", "scaleX": 30, "scaleY": 14, "scaleZ": 32, "offsetX": 0, "offsetY": -1, "offsetZ": 1, "boundingRadius": 23}}
  ]
})";

DefTable LoadArmedDefs(bool withCombat) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kArmedDefs, error);
	if (ok && withCombat) ok = defs.LoadCombatDefsJsonText(kCombatDefs, error);
	if (!ok) std::printf("armed defs failed to load: %s\n", error.c_str());
	CHECK(ok);
	return defs;
}

void TestSyncedRandom() {
	// Recoil's generator: the numbers a real match drew (seed 1, the engine's
	// /DumpRNG file of the fac_queue recording: stream positions 7 to 10, then
	// a bounded draw of 2 at position 126 and a COB script's RAND at 1249)
	SyncedRNG rng;
	CHECK(rng.seed == 18655 && rng.steps == 0);     // GlobalSynced.cpp's default until a match seeds it
	rng.SetSeed(1);
	rng.Skip(7);
	CHECK(rng.NextInt(1u << 24) == 4319538u);
	CHECK(rng.NextInt(1u << 24) == 6930858u);
	CHECK(rng.NextInt(1u << 24) == 15364262u);
	CHECK(rng.NextInt(1u << 24) == 4043329u);
	CHECK(rng.steps == 11);
	rng.Skip(126 - 11);
	CHECK(rng.NextInt(2) == 1u);
	rng.Skip(1249 - 127);
	CHECK(rng.NextInt(100) == 48u && rng.steps == 1250);
	// a bounded draw that falls in the biased part of the range is drawn again
	// (PCG32::bnext): two generator steps for one number
	rng.SetSeed(1);
	rng.Skip(6);
	CHECK(rng.NextInt(3000000000u) == 2202134834u && rng.steps == 8);
	// floats are multiples of 2^-24 in [0, 1); a vector takes three draws per
	// try and is drawn again while it lies outside the unit ball. From seed 1:
	// the first number, then a vector that is accepted at once, then one that
	// is not (what a commander's creation drew in the recording)
	rng.SetSeed(1);
	const float first = rng.NextFloat();
	CHECK(first >= 0.0f && first < 1.0f && first * 16777216.0f == float(int(first * 16777216.0f)));
	CHECK_NEAR(first * 2.0f - 1.0f, -0.220, 0.001);
	const Vec3 v1 = rng.NextVector();
	CHECK(rng.steps == 4 && v1.SqLength() <= 1.0f);
	CHECK_NEAR(v1.x, -0.718, 0.001); CHECK_NEAR(v1.y, -0.477, 0.001); CHECK_NEAR(v1.z, -0.286, 0.001);
	const Vec3 v2 = rng.NextVector();
	CHECK(rng.steps == 10 && v2.SqLength() <= 1.0f);     // (-0.990, -0.782, -0.876) was refused
	CHECK_NEAR(v2.x, -0.485, 0.001); CHECK_NEAR(v2.z, 0.832, 0.001);
	// NextVector2D draws the middle number too and scales it away
	rng.SetSeed(1);
	rng.Skip(1);
	const Vec3 flat = rng.NextVector2D();
	CHECK(flat.y == 0.0f && rng.steps == 4);
	CHECK_NEAR(flat.x, -0.718, 0.001); CHECK_NEAR(flat.z, -0.286, 0.001);
	// synced Lua's math.random: (lower, upper) is one float scaled, (u) a bounded draw from 1
	rng.SetSeed(1);
	const int tree = rng.LuaRandom(3700, 4700);
	CHECK(rng.steps == 1 && tree == 3700 + int(first * 1001.0f));
	rng.SetSeed(1);
	rng.Skip(126);
	CHECK(rng.LuaRandom(2) == 2);                    // 1 + NextInt(2)
	rng.SetSeed(1);
	rng.Skip(9);                                     // the number there is 0.916
	CHECK(rng.LuaRandom(0, 1) == 1);                 // lower + int(r * (upper - lower + 1))
	CHECK(rng.LuaRandom(5, 5) == 5 && rng.steps == 11);

	// the Sim's stream: seeded like Recoil's, part of the state hash
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(64, 64, 0.0f), LoadArmedDefs(false), error));
	CHECK(sim.SyncedRandomSeed() == 18655 && sim.SyncedRandomPosition() == 0);
	sim.SetSyncedRandomSeed(1);
	const uint64_t hashAt0 = sim.StateHash();
	sim.SetSyncedRandomSeed(1, 1);
	CHECK(sim.SyncedRandomPosition() == 1 && sim.StateHash() != hashAt0);
	sim.SetSyncedRandomSeed(1);
	CHECK(sim.StateHash() == hashAt0);
	// a unit with a CMobileCAI draws the side it circles on, then its
	// position error (CUnit::PostInit): four numbers here, as the recording's
	// commander did. A structure draws the error only (here: one refused try).
	const int bot = sim.CreateUnit(2, 0, 100.0f, 100.0f, 0);
	CHECK(sim.SyncedRandomPosition() == 4);
	CHECK(sim.GetUnit(bot)->cai.moveDir == false);   // 0.39 is not above 0.5
	CHECK(sim.GetUnit(bot)->nextPosErrorUpdate == UNIT_SLOWUPDATE_RATE);
	CHECK_NEAR(sim.GetUnit(bot)->posErrorDelta.x * 256.0f, -0.718, 0.001);
	CHECK_NEAR(sim.GetUnit(bot)->posErrorDelta.y * 256.0f, -0.477 * 0.2, 0.001);
	const int tower = sim.CreateUnit(3, 0, 300.0f, 300.0f, 0);
	CHECK(sim.SyncedRandomPosition() == 10);
	// the new error opposes the old one: its sign is flipped (posErrorVector is still 0 here, so not yet)
	CHECK_NEAR(sim.GetUnit(tower)->posErrorDelta.x * 256.0f, -0.485, 0.001);

	// slow updates: the unarmed bot (first in the round, frames divisible by
	// 15) draws nothing; the tower (frames 1, 16, ...) one vector and one
	// number for its one weapon; a position error is drawn again on a unit's
	// fifteenth slow update
	uint64_t pos = sim.SyncedRandomPosition();
	sim.Step();                                      // frame 0: the bot
	CHECK(sim.SyncedRandomPosition() == pos);
	sim.Step();                                      // frame 1: the tower's weapon
	const uint64_t towerDraws = sim.SyncedRandomPosition() - pos;
	CHECK(towerDraws >= 4 && (towerDraws - 4) % 3 == 0);
	const Weapon towerWeapon = sim.GetUnit(tower)->weapons[0];
	CHECK(towerWeapon.errorVectorAdd.SqLength() > 0.0f && towerWeapon.errorVectorAdd.SqLength() <= 1.0f / 225.0f);
	CHECK(towerWeapon.predictSpeedMod >= 0.0f && towerWeapon.predictSpeedMod < 2.0f && towerWeapon.predictSpeedMod != 1.0f);
	pos = sim.SyncedRandomPosition();
	for (int f = 2; f < 16; ++f) sim.Step();          // frames 2..15: only the weapon's error vector moves
	CHECK(sim.SyncedRandomPosition() == pos);
	// fifteen frames of errorVectorAdd bring the error vector to what was drawn
	CHECK_NEAR(sim.GetUnit(tower)->weapons[0].errorVector.x, towerWeapon.errorVectorAdd.x * 15.0f, 1e-5);
	for (int f = 16; f < 210; ++f) sim.Step();        // up to the bot's fourteenth slow update
	pos = sim.SyncedRandomPosition();
	sim.Step();                                      // frame 210: its fifteenth
	const uint64_t botDraws = sim.SyncedRandomPosition() - pos;
	CHECK(botDraws >= 3 && botDraws % 3 == 0);
	CHECK(sim.GetUnit(bot)->nextPosErrorUpdate == UNIT_SLOWUPDATE_RATE);

	// a stunned unit: no weapon draws; BAR's start paralysis (1.075 times the
	// health) has worn off at the unit's sixth slow update, frame 75
	Sim stun;
	CHECK(stun.Init(Map::Flat(64, 64, 0.0f), LoadArmedDefs(false), error));
	stun.SetSyncedRandomSeed(1);
	const int gun = stun.CreateUnit(1, 0, 100.0f, 100.0f, 0);
	CHECK(stun.GetUnit(gun)->weapons.size() == 2);
	CHECK(stun.SetUnitParalyzeDamage(gun, float(400.0 * 1.075)));
	CHECK(stun.GetUnit(gun)->stunned);
	pos = stun.SyncedRandomPosition();
	for (int f = 0; f < 75; ++f) stun.Step();
	CHECK(stun.GetUnit(gun)->stunned && stun.SyncedRandomPosition() == pos);
	stun.Step();                                     // frame 75
	CHECK(!stun.GetUnit(gun)->stunned);
	const uint64_t gunDraws = stun.SyncedRandomPosition() - pos;
	CHECK(gunDraws >= 8 && (gunDraws - 8) % 3 == 0);  // two weapons, in the same slow update
	CHECK(stun.GetUnit(gun)->paralyzeDamage == 400.0f);
	CHECK(!stun.SetUnitParalyzeDamage(999, 1.0f));
	// below the health the unit is not stunned; a negative value ends a stun
	CHECK(stun.SetUnitParalyzeDamage(gun, 100.0f) && !stun.GetUnit(gun)->stunned);
	CHECK(stun.SetUnitParalyzeDamage(gun, 500.0f) && stun.GetUnit(gun)->stunned);
	CHECK(stun.SetUnitParalyzeDamage(gun, -1.0f) && !stun.GetUnit(gun)->stunned && stun.GetUnit(gun)->paralyzeDamage == 0.0f);

	// the frames before a recording's first: the same draws without the rest of a frame
	Sim idle;
	CHECK(idle.Init(Map::Flat(64, 64, 0.0f), LoadArmedDefs(false), error));
	idle.SetSyncedRandomSeed(1);
	const int idleGun = idle.CreateUnit(1, 0, 100.0f, 100.0f, 0);
	Sim stepped;
	CHECK(stepped.Init(Map::Flat(64, 64, 0.0f), LoadArmedDefs(false), error));
	stepped.SetSyncedRandomSeed(1);
	const int steppedGun = stepped.CreateUnit(1, 0, 100.0f, 100.0f, 0);
	for (int f = 0; f < 40; ++f) {
		CHECK(idle.AdvanceIdleFrames(1) && idle.AdvanceIdleUnitDraws());
		stepped.Step();
	}
	CHECK(idle.SyncedRandomPosition() == stepped.SyncedRandomPosition() && idle.SyncedRandomPosition() > 4);
	CHECK(idle.GetUnit(idleGun)->weapons[1].errorVector.x == stepped.GetUnit(steppedGun)->weapons[1].errorVector.x);
	CHECK(!stepped.AdvanceIdleUnitDraws());           // only before the first Step()

	// the wind: the match's start vector is the host's (Recoil draws it before
	// the match seeds its stream); a new target takes two numbers at frame 0
	Sim wind;
	CHECK(wind.Init(Map::Flat(64, 64, 0.0f), LoadArmedDefs(false), error));
	wind.SetWind(2.0f, 18.0f);
	wind.SetWindVector(6.0f, 8.0f);
	wind.SetSyncedRandomSeed(1);
	CHECK(wind.Env().curWindStrength == 10.0f && wind.Env().curWindDir.x == 0.6f && wind.Env().oldWindVec.z == 8.0f);
	wind.Step();
	CHECK(wind.SyncedRandomPosition() == 2);
	for (int f = 1; f < 451; ++f) wind.Step();
	CHECK(wind.SyncedRandomPosition() == 2);
	wind.Step();                                     // frame 451: the next target
	CHECK(wind.SyncedRandomPosition() == 4);

	// BAR's supply drops gadget: one math.random on every thirtieth frame after frame 2
	BarGadgets gadgets;
	CHECK(gadgets.Enable("pve_supply_drops") && gadgets.Enabled("pve_supply_drops") && !gadgets.HasCallins());
	Sim drops;
	CHECK(drops.Init(Map::Flat(64, 64, 0.0f), LoadArmedDefs(false), error));
	gadgets.GameFrame(drops, 0);
	gadgets.GameFrame(drops, 29);
	CHECK(drops.SyncedRandomPosition() == 0);
	gadgets.GameFrame(drops, 30);
	CHECK(drops.SyncedRandomPosition() == 1);
	gadgets.Clear();
	gadgets.GameFrame(drops, 60);
	CHECK(drops.SyncedRandomPosition() == 1);

	// BAR's tree feller draws once for a felled tree (how fast it sinks), and
	// its reclaim effects gadget three times per shard when a feature worth
	// something is destroyed above ground: 15 shards for a 250-energy tree.
	// A unit that dies without an attacker gets 1 + ceil(cost / 250) shards.
	for (const bool withFx : {false, true}) {
		Sim felling;
		CHECK(felling.Init(Map::Flat(128, 128, 0.0f), LoadTestDefs(), error));
		BarGadgets fx;
		Sim::ConstructionCallins callins;
		if (withFx) CHECK(fx.Enable("gfx_reclaim_fx") && fx.HasCallins());
		fx.Install(felling, callins);
		felling.SetConstructionCallins(callins);
		const int kTree = felling.Defs().FindFeatureDef("tree");
		const int tank = felling.CreateUnit(2, 0, 300.0f, 300.0f, 16384);
		const int tree = felling.CreateFeature(kTree, 400.0f, 300.0f);
		felling.SetSyncedRandomSeed(1);
		CHECK(felling.GiveOrder(tank, Command::Move(700.0f, 0.0f, 300.0f)));
		int felledOn = -1;
		for (int f = 0; f < 150 && felledOn < 0; ++f) {
			const uint64_t before = felling.SyncedRandomPosition();
			felling.Step();
			const Feature* t = felling.GetFeature(tree);
			if (t != nullptr && t->Dying()) {
				felledOn = f;
				CHECK(felling.SyncedRandomPosition() - before == (withFx ? 46u : 1u));
			} else {
				CHECK(felling.SyncedRandomPosition() == before);
			}
		}
		CHECK(felledOn > 0);
		const uint64_t before = felling.SyncedRandomPosition();
		CHECK(felling.KillUnit(tank));
		CHECK(felling.SyncedRandomPosition() - before == (withFx ? 3u : 0u));
	}
}

void TestCombatDefs() {
	DefTable defs = LoadArmedDefs(true);
	const CombatDefs& combat = defs.combat;
	CHECK(combat.loaded && combat.armorTypes.size() == 3 && combat.ArmorTypeByName("commanders") == 1 && combat.ArmorTypeByName("x") == -1);
	CHECK(combat.weaponDefs.size() == 4 && combat.units.size() == 2 && combat.features.size() == 1);
	// names are matched in lower case, as the engine keeps them
	const int laser = combat.FindWeaponDef("gunbot_laser");
	CHECK(laser == 0 && combat.FindWeaponDef("nosuch") == -1 && combat.WeaponDefById(9) == &combat.weaponDefs[1]);
	const WeaponDef& wl = combat.weaponDefs[0];
	CHECK(wl.type == WeaponType::BeamLaser && wl.typeName == "BeamLaser" && wl.id == 7);
	CHECK(wl.range == 430.0f && wl.turret && wl.impactOnly && wl.noSelfDamage && wl.targetBorder == 1.0f && wl.heightMod == 1.0f);
	CHECK(wl.Damage(0) == 75.0f && wl.Damage(1) == 112.5f && wl.Damage(2) == 5.0f && wl.Damage(9) == 75.0f);
	CHECK(wl.impulseFactor == 0.0f && wl.craterMult == 0.0f && wl.damageAreaOfEffect == 6.0f && wl.edgeEffectiveness == 0.15f);
	CHECK(wl.beamTime == 0.12f && wl.projectileSpeed == 75.0f && wl.energyCost == 20.0f && !wl.avoidFeature && wl.avoidFriendly && wl.avoidGround);
	// tags the engine does not expose come from BAR's files (raw_*), else the engine's default
	CHECK(wl.fireTolerance == 3640.0f && wl.onlyTargetCategory == 0xffffffffu);
	const WeaponDef& wp = combat.weaponDefs[1];
	CHECK(wp.type == WeaponType::Cannon && wp.fireTolerance == 5000.0f && !wp.avoidGround && wp.noFeatureCollide);
	CHECK(wp.accuracy == 0.01f && wp.sprayAngle == 0.02f && wp.paralyzer && wp.paralyzeDamageTime == 5.0f && wp.reload == 2.5f);
	CHECK(combat.weaponDefs[2].type == WeaponType::Shield && combat.weaponDefs[2].isShield);
	CHECK(WeaponTypeFromName("MissileLauncher") == WeaponType::MissileLauncher && WeaponTypeFromName("notFlame") == WeaponType::Unknown);
	CHECK(std::string(WeaponTypeName(WeaponType::DGun)) == "DGun");

	// categories: one bit per name; a weapon without a list targets everything
	CHECK(combat.categories.size() == 3);
	const uint32_t surface = combat.CategoryBit("surface"), vtol = combat.CategoryBit("vtol"), weapon = combat.CategoryBit("weapon");
	CHECK(surface != 0 && vtol != 0 && weapon != 0 && (surface & vtol) == 0 && (surface & weapon) == 0 && combat.CategoryBit("air") == 0);
	CHECK(wp.onlyTargetCategory == surface);

	const UnitDef* gunbot = defs.FindByName("gunbot");
	const CombatUnitDef* cu = defs.CombatOf(*gunbot);
	CHECK(cu != nullptr && cu == combat.FindUnit("gunbot") && defs.CombatOf(*defs.FindByName("walker")) == nullptr);
	CHECK(cu->armorType == 1 && cu->armoredMultiple == 0.5f && cu->category == (surface | weapon) && cu->noChaseCategory == vtol);
	CHECK(cu->canManualFire && cu->holdSteady && cu->seismicSignature == 4.0f && cu->idleTime == 1800 && cu->idleAutoHeal == 2.5f);
	CHECK(cu->deathExplosion == "boom" && cu->deathExplosionDef == 3 && cu->selfDExplosionDef == -1 && cu->corpse == "gunbot_dead");
	CHECK(cu->weapons.size() == 2 && cu->weapons[0].def == 0 && cu->weapons[1].def == 1);
	CHECK(cu->weapons[0].badTargetCat == vtol && cu->weapons[0].onlyTargetCat == surface && cu->weapons[1].onlyTargetCat == 0xffffffffu);
	CHECK(cu->weapons[1].slavedTo == 1 && cu->weapons[1].maxMainDirAngleDif == 0.5f && cu->weapons[1].mainDir.x == 1.0f);
	CHECK(cu->collisionVolume.present && cu->collisionVolume.type == CollisionVolumeDef::Cylinder && cu->collisionVolume.primaryAxis == 1);
	CHECK(cu->collisionVolume.scales.y == 77.0f && cu->collisionVolume.offsets.y == -31.0f);
	CHECK(cu->model.present && cu->model.mid.y == 66.0f && cu->model.mid.z == 1.0f && cu->model.maxs.z == 26.0f);
	const CombatFeatureDef* wreck = combat.FindFeature("gunbot_dead");
	CHECK(wreck != nullptr && wreck->maxHealth == 2200.0f && wreck->deathFeature == "gunbot_heap" && wreck->collisionVolume.type == CollisionVolumeDef::Box);
	const auto perType = combat.UnitsPerWeaponType();
	CHECK(perType.size() == 3);     // BeamLaser, Cannon (both units), Shield

	std::string error;
	DefTable bad;
	CHECK(bad.LoadJsonText(kArmedDefs, error) && !bad.LoadCombatDefsJsonText(R"({"schema":"other"})", error) && !bad.combat.loaded);

	// with definitions a unit has the weapons of its mounts: a mount whose
	// definition is unknown is left out, a shield draws nothing on a slow update
	Sim sim;
	CHECK(sim.Init(Map::Flat(64, 64, 0.0f), std::move(defs), error));
	sim.SetSyncedRandomSeed(1);
	const int shieldbot = sim.CreateUnit(4, 0, 100.0f, 100.0f, 0);
	const Unit* sb = sim.GetUnit(shieldbot);
	CHECK(sb->weapons.size() == 2 && sb->weapons[0].type == WeaponType::Shield && sb->weapons[1].type == WeaponType::Cannon && sb->weapons[1].def == 1);
	uint64_t pos = sim.SyncedRandomPosition();
	sim.Step();
	const uint64_t draws = sim.SyncedRandomPosition() - pos;
	CHECK(draws >= 4 && (draws - 4) % 3 == 0 && draws < 8 + 12);
	CHECK(sb->weapons[0].errorVectorAdd.SqLength() == 0.0f && sb->weapons[1].errorVectorAdd.SqLength() > 0.0f);
	// a unit with a seismic signature draws two more numbers on each slow
	// update while it is on the move (CUnit::DoSeismicPing); the shield bot's is 0
	const int gunbotId = sim.CreateUnit(1, 0, 300.0f, 100.0f, 0);
	CHECK(sim.GiveOrder(gunbotId, Command::Move(300.0f, 0.0f, 500.0f)));
	CHECK(sim.GiveOrder(shieldbot, Command::Move(100.0f, 0.0f, 500.0f)));
	for (int f = 1; f < 15; ++f) sim.Step();
	pos = sim.SyncedRandomPosition();
	sim.Step();                                      // frame 15: the shield bot, moving
	const uint64_t movingShield = sim.SyncedRandomPosition() - pos;
	CHECK(movingShield >= 4 && (movingShield - 4) % 3 == 0);
	pos = sim.SyncedRandomPosition();
	sim.Step();                                      // frame 16: the gun bot, moving: two weapons and the ping
	const uint64_t movingGun = sim.SyncedRandomPosition() - pos;
	CHECK(movingGun >= 10 && (movingGun - 10) % 3 == 0);
	CHECK(sim.GetUnit(gunbotId)->mover.progress == MoveProgress::Active);
}

// ---- damage, death, wrecks, craters (slice 3, part A) -------------------------

const char* kDamageDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10}],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100},
    {"id": 2, "name": "wall", "health": 1000, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 3, "name": "bomber", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100},
    {"id": 4, "name": "healer", "health": 400, "xsize": 4, "zsize": 4, "mass": 100},
    {"id": 5, "name": "flanker", "health": 4000, "xsize": 4, "zsize": 4, "mass": 100},
    {"id": 6, "name": "armsolar", "health": 340, "xsize": 4, "zsize": 4, "mass": 100},
    {"id": 7, "name": "armpw", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100}
  ]
})";

const char* kDamageFeatureDefs = R"({
  "schema": "barsim.feature_defs.v1",
  "featureDefs": [
    {"id": 20, "name": "bot_dead", "model": "x.s3o", "mass": 80, "health": 300, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 180, "energy": 0, "reclaimTime": 60, "radius": 12, "height": 10, "deathFeature": "bot_heap"},
    {"id": 21, "name": "bot_heap", "model": "h.s3o", "mass": 40, "health": 100, "xsize": 2, "zsize": 2, "blocking": false,
     "metal": 60, "energy": 0, "reclaimTime": 30, "radius": 8, "height": 4},
    {"id": 22, "name": "tree", "model": "t.s3o", "mass": 20, "health": 50, "crushResistance": 20, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 0, "energy": 250, "reclaimTime": 60, "radius": 20, "height": 150, "upright": true}
  ]
})";

const char* kDamageCombatDefs = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default", "heavy"],
  "weaponDefs": [
    {"id": 3, "name": "blast", "type": "Cannon", "damages": [200, 50], "damageAreaOfEffect": 80, "craterAreaOfEffect": 80,
     "edgeEffectiveness": 0, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0},
    {"id": 4, "name": "flat", "type": "Cannon", "damages": [200, 50], "damageAreaOfEffect": 80, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0},
    {"id": 5, "name": "slowblast", "type": "Cannon", "damages": [200, 50], "damageAreaOfEffect": 80, "edgeEffectiveness": 0,
     "explosionSpeed": 2, "impulseFactor": 0, "craterMult": 0},
    {"id": 6, "name": "pop", "type": "Cannon", "damages": [150, 150], "damageAreaOfEffect": 60, "edgeEffectiveness": 0,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0},
    {"id": 7, "name": "emp", "type": "Cannon", "damages": [300, 300], "damageAreaOfEffect": 80, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "paralyzer": true, "paralyzeDamageTime": 5},
    {"id": 8, "name": "dig", "type": "Cannon", "damages": [500, 500], "damageAreaOfEffect": 60, "craterAreaOfEffect": 60,
     "edgeEffectiveness": 0, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 1, "craterBoost": 0},
    {"id": 9, "name": "push", "type": "Cannon", "damages": [10, 10], "damageAreaOfEffect": 80, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 5, "craterMult": 0},
    {"id": 10, "name": "nudge", "type": "Cannon", "damages": [300, 300], "damageAreaOfEffect": 80, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0.14, "craterMult": 0}
  ],
  "units": [
    {"id": 1, "name": "bot", "armorType": 0, "corpse": "bot_dead", "mass": 100, "power": 100},
    {"id": 2, "name": "wall", "armorType": 1, "mass": 5000, "power": 100},
    {"id": 3, "name": "bomber", "armorType": 0, "deathExplosion": "pop", "selfDExplosion": "blast", "selfDCountdown": 1,
     "corpse": "bot_dead", "mass": 100, "power": 100},
    {"id": 4, "name": "healer", "armorType": 0, "autoHeal": 0.5, "idleAutoHeal": 2, "idleTime": 30, "mass": 100, "power": 100},
    {"id": 5, "name": "flanker", "armorType": 0, "flankingBonusMode": 1, "flankingBonusMax": 2, "flankingBonusMin": 1,
     "flankingBonusMobilityAdd": 0.01, "flankingBonusDirX": 1, "flankingBonusDirY": 0, "flankingBonusDirZ": 0, "mass": 100, "power": 100},
    {"id": 6, "name": "armsolar", "armorType": 0, "mass": 100, "power": 100},
    {"id": 7, "name": "armpw", "armorType": 0, "corpse": "bot_dead", "mass": 100, "power": 100}
  ],
  "features": [
    {"id": 20, "name": "bot_dead", "maxHealth": 300, "destructable": true, "deathFeature": "bot_heap", "resurrectable": -1},
    {"id": 21, "name": "bot_heap", "maxHealth": 100, "destructable": true, "deathFeature": "", "resurrectable": 0},
    {"id": 22, "name": "tree", "maxHealth": 50, "destructable": true, "deathFeature": ""}
  ]
})";

void InitDamageSim(Sim& sim) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kDamageDefs, error);
	ok = ok && defs.LoadFeatureDefsJsonText(kDamageFeatureDefs, error);
	ok = ok && defs.LoadCombatDefsJsonText(kDamageCombatDefs, error);
	if (!ok) std::printf("damage defs: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(Map::Flat(128, 128, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
}

int FeatureByName(const Sim& sim, const char* name) {
	for (const int fid : sim.FeatureIds()) {
		if (sim.GetFeature(fid)->def->name == name) return fid;
	}
	return -1;
}

void TestDamageAndDeath() {
	const auto wd = [](const Sim& sim, const char* name) { return sim.Defs().combat.FindWeaponDef(name); };

	// ---- explosions: distance falloff, armor classes, edge effectiveness ----
	{
		Sim sim;
		InitDamageSim(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(2, 0, 300.0f, 500.0f, 0);
		const int far = sim.CreateUnit(1, 0, 300.0f, 700.0f, 0);
		CHECK(bot >= 0 && wall >= 0 && far >= 0);
		const uint64_t before = sim.StateHash();
		// 50 elmos from a unit whose hit volume is a sphere of its radius (16):
		// 34 from the surface, of a radius of 80
		CHECK(sim.SpawnExplosion(Vec3(350.0f, 10.0f, 300.0f), wd(sim, "blast")));
		const float dist = (Vec3(350.0f, 10.0f, 300.0f) - sim.GetUnit(bot)->pos).Length() - 16.0f;
		CHECK_NEAR(dist, 34.0f, 0.01f);
		// (a unit's direction vectors are Recoil's, a few millionths short of unit
		// length, and the distance is taken in the unit's space: 33.999)
		const float mod = (80.0f + 0.001f - dist) / (80.0f + 0.001f - 0.0f);
		CHECK_NEAR(sim.GetUnit(bot)->health, 400.0f - 200.0f * mod, 5e-3f);
		CHECK(sim.StateHash() != before);
		// the armor class picks the damage (the wall is "heavy": 50)
		CHECK(sim.SpawnExplosion(Vec3(350.0f, 10.0f, 500.0f), wd(sim, "blast")));
		const float distWall = (Vec3(350.0f, 10.0f, 500.0f) - sim.GetUnit(wall)->pos).Length() - 16.0f;
		CHECK_NEAR(sim.GetUnit(wall)->health, 1000.0f - 50.0f * ((80.0f + 0.001f - distWall) / (80.0f + 0.001f - 0.0f)), 5e-3f);
		// inside the volume, or less than an elmo from it: all of it
		CHECK(sim.SpawnExplosion(Vec3(300.0f, 10.0f, 716.5f), wd(sim, "blast")));
		CHECK(sim.GetUnit(far)->health == 200.0f);
		// out of reach: nothing (96.5 from the centre is 80.5 from the surface)
		const float h = sim.GetUnit(bot)->health;
		CHECK(sim.SpawnExplosion(Vec3(396.5f, 10.0f, 300.0f), wd(sim, "blast")));
		CHECK(sim.GetUnit(bot)->health == h);
		// edge effectiveness 1: no falloff
		CHECK(sim.SpawnExplosion(Vec3(350.0f, 10.0f, 300.0f), wd(sim, "flat")));
		CHECK(sim.GetUnit(bot)->health == h - 200.0f);
		// the events a client draws from
		int explosions = 0, damaged = 0;
		for (const CombatEvent& ev : sim.TakeCombatEvents()) {
			explosions += (ev.type == CombatEvent::Explosion);
			damaged += (ev.type == CombatEvent::UnitDamaged);
		}
		CHECK(explosions == 5 && damaged == 4);
		CHECK(!sim.SpawnExplosion(Vec3(0.0f, 0.0f, 0.0f), 99));
	}

	// ---- a slow shock front: the damage arrives int(dist / speed) - 3 frames later ----
	{
		Sim sim;
		InitDamageSim(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		sim.Step();
		// (35 elmos from the surface at 2 elmos a frame: int(17.5) - 3 = 14 frames on)
		CHECK(sim.SpawnExplosion(Vec3(351.0f, 10.0f, 300.0f), wd(sim, "slowblast")));
		for (int i = 0; i < 13; ++i) sim.Step();
		CHECK(sim.GetUnit(bot)->health == 400.0f);
		sim.Step();
		CHECK(sim.GetUnit(bot)->health < 400.0f);
	}

	// ---- death: how much of a wreck is left goes by the recent damage ----
	{
		Sim sim;
		InitDamageSim(sim);
		const int a = sim.CreateUnit(1, 0, 300.0f, 300.0f, 8192);
		const int b = sim.CreateUnit(1, 0, 500.0f, 300.0f, 0);
		const int c = sim.CreateUnit(1, 0, 700.0f, 300.0f, 0);
		(void)sim.TakeUnitEvents();
		CHECK(sim.AddUnitDamage(a, 390.0f) && sim.AddUnitDamage(b, 300.0f));
		CHECK(sim.GetUnit(a)->health == 10.0f && sim.GetUnit(a)->cs.recentDamage == 390.0f);
		for (int i = 0; i < 60; ++i) sim.Step();
		CHECK(sim.GetUnit(a)->cs.recentDamage < 1.0f);        // it wears off, a tenth a frame
		// a: killed by 50 more, an eighth of its health: the corpse
		CHECK(sim.AddUnitDamage(a, 50.0f));
		// b: killed by 150, over a quarter: the heap; c: 900 at once: nothing
		CHECK(sim.AddUnitDamage(b, 150.0f) && sim.AddUnitDamage(c, 900.0f));
		CHECK(sim.GetUnit(a)->isDead && sim.GetUnit(a)->cs.delayedWreckLevel == 1 && sim.GetUnit(b)->cs.delayedWreckLevel == 2);
		CHECK(sim.GetUnit(c)->cs.delayedWreckLevel == 3);
		int destroyed = 0;
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) destroyed += (ev.type == Sim::UnitEvent::Destroyed && ev.attacker == -1);
		CHECK(destroyed == 3);
		CHECK(!sim.AddUnitDamage(-5, 1.0f));
		const Vec3 posA = sim.GetUnit(a)->pos;
		sim.Step();
		CHECK(sim.GetUnit(a) != nullptr && sim.FeatureCount() == 0);   // still there for a frame
		sim.Step();
		CHECK(sim.GetUnit(a) == nullptr && sim.GetUnit(b) == nullptr && sim.GetUnit(c) == nullptr);
		CHECK(sim.FeatureCount() == 2);
		const int dead = FeatureByName(sim, "bot_dead"), heap = FeatureByName(sim, "bot_heap");
		CHECK(dead >= 0 && heap >= 0);
		const Feature* fd = sim.GetFeature(dead);
		// where the unit died, with its heading and team; it can be resurrected
		CHECK(fd->pos.x == posA.x && fd->pos.z == posA.z && fd->heading == 8192 && fd->team == 0 && fd->health == 300.0f);
		CHECK(fd->cs.udef != nullptr && fd->cs.udef->id == 1 && fd->cs.moveXZ);
		// a heap is not the unit any more
		CHECK(sim.GetFeature(heap)->cs.udef == nullptr && !sim.GetFeature(heap)->cs.moveXZ && sim.GetFeature(heap)->pos.x == 500.0f);
		int wrecks = 0;
		for (const CombatEvent& ev : sim.TakeCombatEvents()) wrecks += (ev.type == CombatEvent::FeatureCreated);
		CHECK(wrecks == 2);

		// ---- features take damage and die into what their definition says ----
		CHECK(sim.AddFeatureDamage(dead, 100.0f) && sim.GetFeature(dead)->health == 200.0f);
		// paralysis does nothing to a feature
		CHECK(sim.SpawnExplosion(sim.GetFeature(dead)->pos, wd(sim, "emp")) && sim.GetFeature(dead)->health == 200.0f);
		// half of its metal gone, then blasted: its heap is worth half as well
		CHECK(sim.SetFeatureResources(dead, 90.0f, 0.0f) && !sim.SetFeatureResources(-3, 1.0f, 1.0f));
		const float metalLeft = sim.GetFeature(dead)->resources.metal;
		CHECK(metalLeft == 90.0f);
		CHECK(sim.AddFeatureDamage(dead, 250.0f));
		CHECK(sim.FeatureCount() == 3);                         // the wreck goes in the next feature update
		sim.Step();
		CHECK(sim.GetFeature(dead) == nullptr && sim.FeatureCount() == 2);
		int heap2 = -1;
		for (const int fid : sim.FeatureIds()) if (fid != heap && sim.GetFeature(fid)->def->name == "bot_heap") heap2 = fid;
		CHECK(heap2 >= 0 && sim.GetFeature(heap2)->pos.x == posA.x);
		CHECK_NEAR(sim.GetFeature(heap2)->resources.metal, 60.0f * (metalLeft / 180.0f), 1e-4f);
		// a heap leaves nothing
		CHECK(sim.AddFeatureDamage(heap2, 1000.0f));
		sim.Step();
		CHECK(sim.GetFeature(heap2) == nullptr && sim.FeatureCount() == 1);
		CHECK(!sim.AddFeatureDamage(heap2, 1.0f));
	}

	// ---- death explosions chain; self-destruct ----
	{
		Sim sim;
		InitDamageSim(sim);
		const int bomber = sim.CreateUnit(3, 0, 300.0f, 300.0f, 0);
		const int glass = sim.CreateUnit(1, 0, 340.0f, 300.0f, 0);
		const int bystander = sim.CreateUnit(1, 0, 300.0f, 450.0f, 0);
		sim.SetUnitHealth(glass, 80.0f);
		(void)sim.TakeUnitEvents();
		// 24 elmos from the glass unit's surface: 150 * (60.001 - 24) / 60.001 = 90
		CHECK(sim.AddUnitDamage(bomber, 1000.0f));
		CHECK(sim.GetUnit(bomber)->isDead && sim.GetUnit(glass)->isDead && !sim.GetUnit(bystander)->isDead);
		CHECK_NEAR(sim.GetUnit(glass)->health, 80.0f - 150.0f * ((60.001f - 24.0f) / 60.001f), 1e-3f);
		std::vector<Sim::UnitEvent> evs = sim.TakeUnitEvents();
		CHECK(evs.size() == 2 && evs[0].id == bomber && evs[1].id == glass && evs[1].attacker == bomber);

		// self-destruct: 2 * countdown + 1 slow updates, and the order again takes it back
		const int sd = sim.CreateUnit(3, 0, 600.0f, 600.0f, 0);
		const int near = sim.CreateUnit(1, 0, 650.0f, 600.0f, 0);
		Command selfd;
		selfd.id = CMD_SELFD;
		CHECK(sim.GiveOrder(sd, selfd) && sim.SelfDCountdown(sd) == 3);
		CHECK(sim.GiveOrder(sd, selfd) && sim.SelfDCountdown(sd) == 0);
		CHECK(sim.GiveOrder(sd, selfd) && sim.SelfDCountdown(sd) == 3);
		int frames = 0;
		while (!sim.GetUnit(sd)->isDead && frames < 100) { sim.Step(); ++frames; }
		CHECK(frames > 30 && frames <= 46);
		// its self-destruct explosion (not the death explosion) reached the neighbour
		CHECK_NEAR(sim.GetUnit(near)->health, 400.0f - 200.0f * ((80.0f + 0.001f - 34.0f) / (80.0f + 0.001f - 0.0f)), 0.05f);
		// blown to bits: no wreck
		CHECK(sim.GetUnit(sd)->cs.delayedWreckLevel == 3);
		const size_t featuresBefore = sim.FeatureCount();
		sim.Step(); sim.Step();
		CHECK(sim.GetUnit(sd) == nullptr && sim.FeatureCount() == featuresBefore);
		CHECK(sim.KillUnitBy(near, -1, false, true) && sim.GetUnit(near)->deathScriptFinished);
	}

	// ---- paralysis, auto-heal, experience, flanking ----
	{
		Sim sim;
		InitDamageSim(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		CHECK(sim.AddUnitDamage(bot, 300.0f, 5));
		CHECK(sim.GetUnit(bot)->paralyzeDamage == 300.0f && !sim.GetUnit(bot)->stunned && sim.GetUnit(bot)->health == 400.0f);
		// never more than health * (1 + time / decline rate): 400 + 400 / 40 * 5 = 450
		CHECK(sim.AddUnitDamage(bot, 300.0f, 5));
		CHECK(sim.GetUnit(bot)->paralyzeDamage == 450.0f && sim.GetUnit(bot)->stunned);
		for (int i = 0; i < 200 && sim.GetUnit(bot)->stunned; ++i) sim.Step();
		CHECK(!sim.GetUnit(bot)->stunned && sim.GetUnit(bot)->paralyzeDamage <= 400.0f);

		const int healer = sim.CreateUnit(4, 0, 600.0f, 300.0f, 0);
		// (at rest for longer than its idle time; a hit starts the count again)
		for (int i = 0; i < 40; ++i) sim.Step();
		CHECK(sim.GetUnit(healer)->cs.restTime > 30);
		CHECK(sim.AddUnitDamage(healer, 100.0f) && sim.GetUnit(healer)->cs.restTime == 0);
		bool sawSmall = false, sawIdle = false;
		float last = sim.GetUnit(healer)->health;
		for (int i = 0; i < 90; ++i) {
			sim.Step();
			const float now = sim.GetUnit(healer)->health;
			if (now - last == 0.5f) sawSmall = true;
			if (now - last == 2.5f) sawIdle = true;
			if (i < 14) CHECK(now - last == 0.0f || now - last == 0.5f);   // not at rest long enough yet
			last = now;
		}
		CHECK(sawSmall && sawIdle);
		for (int i = 0; i < 700; ++i) sim.Step();
		CHECK(sim.GetUnit(healer)->health == 400.0f);

		// an enemy's damage is experience, and experience is health
		const int victim = sim.CreateUnit(1, 1, 900.0f, 300.0f, 0);
		const int ally = sim.CreateUnit(1, 0, 900.0f, 500.0f, 0);
		CHECK(sim.AddUnitDamage(ally, 100.0f, 0, healer) && sim.GetUnit(healer)->maxHealth == 400.0f);
		CHECK(sim.AddUnitDamage(victim, 100.0f, 0, healer));
		const float exp = 0.1f * 0.3f * (100.0f / 100.0f) * (100.0f / 400.0f);
		const float lim = exp / (exp + 1.0f);
		CHECK_NEAR(sim.GetUnit(healer)->maxHealth, 400.0f * (1.0f + lim * 2.5f), 1e-3f);
		CHECK(sim.GetUnit(healer)->health == sim.GetUnit(healer)->maxHealth && sim.GetUnit(victim)->cs.lastAttackerId == healer);

		// flanking: the first hit swings the unit's guard round to the attacker,
		// a second one from behind right after finds it open
		const int flanker = sim.CreateUnit(5, 1, 600.0f, 700.0f, 0);
		const int west = sim.CreateUnit(1, 0, 500.0f, 700.0f, 0);
		const int east = sim.CreateUnit(1, 0, 700.0f, 700.0f, 0);
		CHECK(sim.AddUnitDamage(flanker, 100.0f, 0, west));
		CHECK_NEAR(sim.GetUnit(flanker)->health, 3900.0f, 1e-2f);
		CHECK(sim.AddUnitDamage(flanker, 100.0f, 0, east));
		CHECK_NEAR(sim.GetUnit(flanker)->health, 3700.0f, 1e-2f);
	}

	// ---- craters ----
	{
		Sim sim, open;
		InitDamageSim(sim);
		InitDamageSim(open);
		const int wall = sim.CreateUnit(2, 0, 640.0f, 600.0f, 0);
		const int wall2 = open.CreateUnit(2, 0, 640.0f, 600.0f, 0);
		CHECK(open.SetUnitBlockHeightChanges(wall2, false));
		const uint64_t before = sim.StateHash();
		CHECK(sim.SpawnExplosion(Vec3(600.0f, 10.0f, 600.0f), wd(sim, "dig")));
		CHECK(open.SpawnExplosion(Vec3(600.0f, 10.0f, 600.0f), wd(open, "dig")));
		const size_t centre = size_t(75) * 129 + 75;
		CHECK(sim.GetMap().corner[centre] == 10.0f);
		sim.Step();
		const float step = 10.0f - sim.GetMap().corner[centre];
		// -3 * strength^0.6 * the crater table's first entry / (map hardness 100 * terrain hardness 1)
		CHECK_NEAR(step, 3.0f * float(std::pow(500.0, 0.6)) * float(std::cos(0.1 * (3.14159265358979 + 0.3))) / 100.0f, 1e-4f);
		for (int i = 0; i < 9; ++i) sim.Step();
		CHECK_NEAR(10.0f - sim.GetMap().corner[centre], 10.0f * step, 1e-4f);
		const float deepest = sim.GetMap().corner[centre];
		sim.Step();
		CHECK(sim.GetMap().corner[centre] == deepest && sim.StateHash() != before);
		// what is derived from the heights has caught up
		CHECK_NEAR(sim.GetMap().HeightReal(600.0f, 600.0f), deepest, 1e-4f);
		CHECK(sim.GetMap().center[size_t(75) * 128 + 75] < 9.9f && sim.GetMap().slope[size_t(36) * 64 + 36] > 0.0f);
		// the ground under a structure moves as one with it ...
		float lo = 1e9f, hi = -1e9f;
		for (int z = 73; z < 77; ++z) for (int x = 78; x < 82; ++x) {
			lo = std::min(lo, sim.GetMap().corner[size_t(z) * 129 + size_t(x)]);
			hi = std::max(hi, sim.GetMap().corner[size_t(z) * 129 + size_t(x)]);
		}
		CHECK(lo == hi && lo < 10.0f);
		CHECK_NEAR(sim.GetUnit(wall)->pos.y, lo, 1e-4f);
		// ... unless the unit does not hold it (BAR's map_explosion_deformation_fix)
		for (int i = 0; i < 11; ++i) open.Step();
		lo = 1e9f; hi = -1e9f;
		for (int z = 73; z < 77; ++z) for (int x = 78; x < 82; ++x) {
			lo = std::min(lo, open.GetMap().corner[size_t(z) * 129 + size_t(x)]);
			hi = std::max(hi, open.GetMap().corner[size_t(z) * 129 + size_t(x)]);
		}
		CHECK(hi - lo > 0.05f);
		// too weak or too small: none
		const uint64_t h2 = sim.StateHash();
		CHECK(sim.SpawnExplosion(Vec3(200.0f, 10.0f, 200.0f), wd(sim, "blast")));
		for (int i = 0; i < 12; ++i) sim.Step();
		CHECK(sim.GetMap().corner[size_t(25) * 129 + 25] == 10.0f && sim.StateHash() != h2);
	}

	// ---- impulse: a unit is thrown, skids and comes to rest; one draw per throw ----
	{
		Sim sim;
		InitDamageSim(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		for (int i = 0; i < 5; ++i) sim.Step();
		const uint64_t streamBefore = sim.SyncedRandomPosition();
		CHECK(sim.SpawnExplosion(Vec3(260.0f, 10.0f, 300.0f), wd(sim, "push")));
		CHECK(sim.SyncedRandomPosition() == streamBefore + 1);
		CHECK(sim.GetUnit(bot)->cs.skidding && sim.GetUnit(bot)->speed.x > 0.4f);
		int frames = 0;
		while (sim.GetUnit(bot)->cs.skidding && frames < 300) { sim.Step(); ++frames; }
		// (0.5 elmos a frame sideways; ground friction takes 0.35 of it a frame)
		CHECK(frames > 1 && frames < 10 && sim.GetUnit(bot)->pos.x > 300.1f && sim.GetUnit(bot)->pos.x < 301.0f);
		for (int i = 0; i < 30; ++i) sim.Step();
		CHECK(sim.GetUnit(bot)->speedLen == 0.0f);
		// a structure does not move (a light one: 100 mass, like the bot)
		const int wall = sim.CreateUnit(4, 0, 600.0f, 300.0f, 0);
		CHECK(sim.SpawnExplosion(Vec3(560.0f, 10.0f, 300.0f), wd(sim, "push")));
		CHECK(sim.GetUnit(wall)->speedLen == 0.0f && !sim.GetUnit(wall)->cs.skidding);
	}

	// ---- BAR's combat gadgets, stood in for ----
	{
		Sim plain, bar;
		InitDamageSim(plain);
		InitDamageSim(bar);
		BarGadgets gadgets;
		for (const char* g : {"unit_collision_damage_behavior", "unit_death_animations", "unit_dynamic_collision_volume", "gfx_tree_feller",
		                      "map_explosion_deformation_fix", "gfx_reclaim_fx"}) CHECK(gadgets.Enable(g) && gadgets.Enabled(g));
		Sim::CombatCallins callins;
		gadgets.InstallCombat(bar, callins);
		bar.SetCombatCallins(callins);
		CHECK(gadgets.HasCombatCallins());

		const int p1 = plain.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int b1 = bar.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int solar = bar.CreateUnit(6, 0, 600.0f, 300.0f, 0);
		const int pw = bar.CreateUnit(7, 0, 900.0f, 300.0f, 0);
		for (const Sim::UnitEvent& ev : bar.TakeUnitEvents()) gadgets.OnUnitEvent(bar, ev);
		// a weapon with an impulse factor under 0.15 pushes nothing in BAR
		CHECK(plain.SpawnExplosion(Vec3(260.0f, 10.0f, 300.0f), wd(plain, "nudge")) && plain.GetUnit(p1)->cs.skidding);
		CHECK(bar.SpawnExplosion(Vec3(260.0f, 10.0f, 300.0f), wd(bar, "nudge")) && !bar.GetUnit(b1)->cs.skidding);
		CHECK(bar.GetUnit(b1)->speedLen == 0.0f && bar.GetUnit(b1)->health == plain.GetUnit(p1)->health);
		// one that does is capped at 5.5 times the unit's mass
		CHECK(bar.SpawnExplosion(Vec3(260.0f, 10.0f, 300.0f), wd(bar, "push")) && bar.GetUnit(b1)->cs.skidding);
		// no unit holds its ground
		CHECK(!bar.GetUnit(solar)->cs.blockHeightChanges);
		// a solar collector's hit volume while open: an ellipsoid 73 wide
		CHECK(bar.GetUnit(solar)->cs.colVol.volumeType == CollisionVolume::TYPE_SPHERE);
		gadgets.CombatGameFrame(bar, 14);
		CHECK(bar.GetUnit(solar)->cs.colVol.volumeType == CollisionVolume::TYPE_SPHERE);
		gadgets.CombatGameFrame(bar, 15);
		CHECK(bar.GetUnit(solar)->cs.colVol.volumeType == CollisionVolume::TYPE_ELLIPSOID);
		CHECK(bar.GetUnit(solar)->cs.colVol.halfAxisScales.x == 36.5f && bar.GetUnit(solar)->cs.colVol.axisOffsets.y == -18.0f);
		// a unit with a death animation is held where it died, from the
		// moment it dies (gadget:UnitDestroyed, before its script's Killed)
		{
			Sim::ConstructionCallins deathCallins;
			BarGadgets deathOnly;
			CHECK(deathOnly.Enable("unit_death_animations") && deathOnly.HasCallins());
			deathOnly.Install(bar, deathCallins);
			bar.SetConstructionCallins(deathCallins);
		}
		CHECK(bar.AddUnitDamage(pw, 320.0f));
		CHECK(bar.GetUnit(pw)->isDead && bar.GetUnit(pw)->scriptMoveCtrl);
		for (const Sim::UnitEvent& ev : bar.TakeUnitEvents()) gadgets.OnUnitEvent(bar, ev);
		CHECK(bar.GetUnit(pw)->isDead && bar.GetUnit(pw)->scriptMoveCtrl);

		// a tree that takes its health in damage falls instead of vanishing
		const int treeDef = bar.Defs().FindFeatureDef("tree");
		const int tree = bar.CreateFeature(treeDef, 300.0f, 700.0f);
		const int tree2 = plain.CreateFeature(plain.Defs().FindFeatureDef("tree"), 300.0f, 700.0f);
		CHECK(bar.SpawnExplosion(Vec3(310.0f, 10.0f, 700.0f), wd(bar, "blast")));
		CHECK(plain.SpawnExplosion(Vec3(310.0f, 10.0f, 700.0f), wd(plain, "blast")));
		bar.Step(); bar.Step(); plain.Step(); plain.Step();
		CHECK(bar.GetFeature(tree) != nullptr && bar.GetFeature(tree)->Dying() && !bar.GetFeature(tree)->blocking);
		CHECK(plain.GetFeature(tree2) == nullptr);            // the engine alone destroys it
		// shards for a wreck that survives a hit: three draws for each 90 metal, once in 15 frames
		const int wreck = bar.CreateFeature(bar.Defs().FindFeatureDef("bot_dead"), 600.0f, 700.0f);
		const uint64_t s0 = bar.SyncedRandomPosition();
		CHECK(bar.AddFeatureDamage(wreck, 10.0f) && bar.SyncedRandomPosition() == s0 + 6);
		CHECK(bar.AddFeatureDamage(wreck, 10.0f) && bar.SyncedRandomPosition() == s0 + 6);
		CHECK(bar.AddFeatureDamage(wreck, 3.0f) && bar.SyncedRandomPosition() == s0 + 6);
	}

	// ---- what only combat keeps is in the state hash ----
	{
		Sim hurt, whole;
		InitDamageSim(hurt);
		InitDamageSim(whole);
		const int a = hurt.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		whole.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		CHECK(hurt.StateHash() == whole.StateHash());
		// damaged and mended at once: only the recent damage tells
		CHECK(hurt.AddUnitDamage(a, 10.0f) && hurt.SetUnitHealth(a, 1000.0f));
		CHECK(hurt.GetUnit(a)->health == whole.GetUnit(a)->health && hurt.StateHash() != whole.StateHash());
	}

	// ---- determinism ----
	{
		uint64_t hashes[2];
		for (int run = 0; run < 2; ++run) {
			Sim sim;
			InitDamageSim(sim);
			const int a = sim.CreateUnit(3, 0, 300.0f, 300.0f, 0);
			sim.CreateUnit(1, 0, 340.0f, 300.0f, 0);
			sim.CreateUnit(2, 1, 380.0f, 380.0f, 0);
			Command selfd;
			selfd.id = CMD_SELFD;
			sim.GiveOrder(a, selfd);
			for (int i = 0; i < 120; ++i) {
				if (i == 70) sim.SpawnExplosion(Vec3(360.0f, 10.0f, 340.0f), sim.Defs().combat.FindWeaponDef("dig"));
				if (i == 80) sim.SpawnExplosion(Vec3(330.0f, 10.0f, 300.0f), sim.Defs().combat.FindWeaponDef("push"));
				sim.Step();
			}
			hashes[run] = sim.StateHash();
		}
		CHECK(hashes[0] == hashes[1]);
		std::printf("damage: final state hash %016llx\n", static_cast<unsigned long long>(hashes[0]));
	}
}


// ---- projectiles against hit volumes (slice 3, part B item 1) -----------------

const char* kHitDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10}],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100, "metalCost": 100},
    {"id": 2, "name": "wall", "health": 1000, "xsize": 4, "zsize": 4, "mass": 5000, "metalCost": 100},
    {"id": 3, "name": "armstumpy", "health": 1000, "xsize": 4, "zsize": 4, "mass": 500, "modelName": "tank.s3o", "metalCost": 100},
    {"id": 4, "name": "corcom", "health": 4000, "xsize": 4, "zsize": 4, "mass": 5000, "metalCost": 500},
    {"id": 5, "name": "armcom", "health": 4000, "xsize": 4, "zsize": 4, "mass": 5000, "metalCost": 500},
    {"id": 6, "name": "cormaw", "health": 1000, "xsize": 4, "zsize": 4, "mass": 500, "modelName": "tank.s3o", "metalCost": 100}
  ]
})";

const char* kHitFeatureDefs = R"({
  "schema": "barsim.feature_defs.v1",
  "featureDefs": [
    {"id": 20, "name": "bot_dead", "model": "x.s3o", "mass": 80, "health": 300, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 180, "energy": 0, "reclaimTime": 60, "radius": 12, "height": 10, "deathFeature": "bot_heap"},
    {"id": 21, "name": "bot_heap", "model": "h.s3o", "mass": 40, "health": 100, "xsize": 2, "zsize": 2, "blocking": false,
     "metal": 60, "energy": 0, "reclaimTime": 30, "radius": 8, "height": 4},
    {"id": 22, "name": "tree", "model": "tree.s3o", "mass": 20, "health": 50, "crushResistance": 20, "xsize": 2, "zsize": 2,
     "blocking": true, "metal": 0, "energy": 250, "reclaimTime": 60, "radius": 20, "height": 150, "upright": true},
    {"id": 23, "name": "corstone", "model": "s.s3o", "mass": 40, "health": 100, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 0, "energy": 0, "reclaimTime": 30, "radius": 8, "height": 4},
    {"id": 24, "name": "rock", "model": "r.s3o", "mass": 40, "health": 100, "xsize": 2, "zsize": 2, "blocking": true,
     "metal": 20, "energy": 0, "reclaimTime": 30, "radius": 8, "height": 4}
  ]
})";

const char* kHitCombatDefs = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default"],
  "weaponDefs": [
    {"id": 3, "name": "blast", "type": "Cannon", "damages": [200], "damageAreaOfEffect": 80, "craterAreaOfEffect": 80,
     "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0},
    {"id": 4, "name": "commanderexplosion", "type": "Cannon", "damages": [3000], "damageAreaOfEffect": 200, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0}
  ],
  "units": [
    {"id": 1, "name": "bot", "armorType": 0, "corpse": "bot_dead", "mass": 100, "power": 100},
    {"id": 2, "name": "wall", "armorType": 0, "mass": 5000, "power": 100},
    {"id": 3, "name": "armstumpy", "armorType": 0, "mass": 500, "power": 100,
     "collisionVolume": {"type": "box", "scaleX": 20, "scaleY": 10, "scaleZ": 20, "defaultToPieceTree": true}},
    {"id": 4, "name": "corcom", "armorType": 0, "mass": 5000, "power": 100, "deathExplosion": "commanderexplosion"},
    {"id": 5, "name": "armcom", "armorType": 0, "mass": 5000, "power": 100},
    {"id": 6, "name": "cormaw", "armorType": 0, "mass": 500, "power": 100,
     "collisionVolume": {"type": "box", "scaleX": 20, "scaleY": 10, "scaleZ": 20, "defaultToPieceTree": true}}
  ],
  "features": [
    {"id": 20, "name": "bot_dead", "maxHealth": 300, "destructable": true, "deathFeature": "bot_heap", "resurrectable": -1},
    {"id": 21, "name": "bot_heap", "maxHealth": 100, "destructable": true, "deathFeature": "", "resurrectable": 0},
    {"id": 22, "name": "tree", "maxHealth": 50, "destructable": true, "deathFeature": ""},
    {"id": 23, "name": "corstone", "maxHealth": 100, "destructable": true, "deathFeature": ""},
    {"id": 24, "name": "rock", "maxHealth": 100, "destructable": true, "deathFeature": ""}
  ]
})";

// a two-piece model: a hull 20 x 10 x 20 on the ground and a turret 8 x 8 x 8 on top of it
std::shared_ptr<ScriptLibrary> HitModelLibrary() {
	auto library = std::make_shared<ScriptLibrary>();
	std::string error;
	ModelDef tank;
	tank.name = "objects3d/tank.s3o";
	tank.radius = 14.0f;
	tank.height = 18.0f;
	ModelPieceDef hull;
	hull.name = "hull";
	hull.numVertices = 8; hull.numIndices = 36;
	hull.mins = Vec3(-10.0f, 0.0f, -10.0f); hull.maxs = Vec3(10.0f, 10.0f, 10.0f);
	ModelPieceDef turret;
	turret.name = "turret";
	turret.parent = 0;
	turret.offset = Vec3(0.0f, 10.0f, 0.0f);
	turret.numVertices = 8; turret.numIndices = 36;
	turret.mins = Vec3(-4.0f, 0.0f, -4.0f); turret.maxs = Vec3(4.0f, 8.0f, 4.0f);
	tank.pieces = {hull, turret};
	CHECK(tank.Finish(error) && library->AddModel(tank, error));
	// a tree whose midpoint is 30 elmos up
	ModelDef tree;
	tree.name = "objects3d/tree.s3o";
	tree.radius = 20.0f;
	tree.height = 150.0f;
	tree.mid = Vec3(0.0f, 30.0f, 0.0f);
	ModelPieceDef trunk;
	trunk.name = "trunk";
	tree.pieces = {trunk};
	CHECK(tree.Finish(error) && library->AddModel(tree, error));
	return library;
}

void InitHitSim(Sim& sim, bool models = false) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kHitDefs, error);
	ok = ok && defs.LoadFeatureDefsJsonText(kHitFeatureDefs, error);
	ok = ok && defs.LoadCombatDefsJsonText(kHitCombatDefs, error);
	if (!ok) std::printf("hit defs: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(Map::Flat(128, 128, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
	if (models) sim.SetScriptLibrary(HitModelLibrary());
}

const Projectile* FindProjectile(const Sim& sim, int id) {
	for (const Projectile& p : sim.Projectiles()) if (p.id == id) return &p;
	return nullptr;
}

void TestProjectileHits() {
	const Vec3 X(1.0f, 0.0f, 0.0f), Y(0.0f, 1.0f, 0.0f), Z(0.0f, 0.0f, 1.0f);
	const auto near3 = [](const Vec3& a, const Vec3& b, float tol) {
		return Fabs(a.x - b.x) <= tol && Fabs(a.y - b.y) <= tol && Fabs(a.z - b.z) <= tol;
	};

	// ---- a ray segment against each kind of hit volume (CCollisionHandler::Intersect) ----
	{
		Sim sim;
		InitHitSim(sim);
		const int u = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const Vec3 c = sim.GetUnit(u)->pos;        // (300, 10, 300); the volume sits on it (no model: no midpoint offset)
		CollisionQuery cq;

		// sphere of radius 16 (the default: the unit's radius)
		CHECK(sim.GetUnit(u)->cs.colVol.volumeType == CollisionVolume::TYPE_SPHERE);
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 50.0f, &cq));
		CHECK(cq.IngressHit() && cq.EgressHit() && !cq.InsideHit());
		CHECK(near3(cq.p0, c - X * 16.0f, 2e-2f) && near3(cq.p1, c + X * 16.0f, 2e-2f));
		CHECK(near3(cq.GetHitPos(), c - X * 16.0f, 2e-2f));
		CHECK_NEAR(cq.GetHitPosDist(c - X * 50.0f, X), 34.0f, 2e-2f);
		// a segment that ends before the surface, one that passes beside it
		CHECK(!sim.TestRayUnit(u, c - X * 50.0f, c - X * 20.0f, &cq) && !cq.AnyHit());
		CHECK(!sim.TestRayUnit(u, c - X * 50.0f + Z * 17.0f, c + X * 50.0f + Z * 17.0f, &cq));
		// one that ends inside: only the way in is on it
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c, &cq) && cq.IngressHit() && !cq.EgressHit());
		// one that starts inside: an inside hit, no positions
		CHECK(sim.TestRayUnit(u, c + X * 3.0f, c + X * 50.0f, &cq) && cq.InsideHit());
		CHECK(cq.GetHitPosDist(c, X) == 0.0f);

		// ellipsoid with half axes 20, 10, 30
		CHECK(sim.SetUnitCollisionVolumeData(u, Vec3(40.0f, 20.0f, 60.0f), Vec3(), CollisionVolume::TYPE_ELLIPSOID, 1, 2));
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 50.0f, &cq) && near3(cq.p0, c - X * 20.0f, 2e-2f) && near3(cq.p1, c + X * 20.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c + Y * 50.0f, c - Y * 50.0f, &cq) && near3(cq.p0, c + Y * 10.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c - Z * 50.0f, c + Z * 50.0f, &cq) && near3(cq.p0, c - Z * 30.0f, 2e-2f));
		CHECK(!sim.TestRayUnit(u, c - X * 50.0f + Y * 10.5f, c + X * 50.0f + Y * 10.5f, &cq));
		// off centre: x^2/400 + z^2/900 = 1 at z = 15 gives x = 17.32
		CHECK(sim.TestRayUnit(u, c - X * 50.0f + Z * 15.0f, c + X * 50.0f + Z * 15.0f, &cq));
		CHECK_NEAR(cq.p0.x, c.x - 17.3205f, 2e-2f);

		// upright cylinder: radius 20, half height 15
		CHECK(sim.SetUnitCollisionVolumeData(u, Vec3(40.0f, 30.0f, 40.0f), Vec3(), CollisionVolume::TYPE_CYLINDER, 1, CollisionVolume::AXIS_Y));
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 50.0f, &cq) && near3(cq.p0, c - X * 20.0f, 2e-2f) && near3(cq.p1, c + X * 20.0f, 2e-2f));
		// across it diagonally: the side is round
		CHECK(sim.TestRayUnit(u, c - X * 50.0f - Z * 50.0f, c + X * 50.0f + Z * 50.0f, &cq));
		CHECK(near3(cq.p0, c - X * 14.1421f - Z * 14.1421f, 2e-2f) && near3(cq.p1, c + X * 14.1421f + Z * 14.1421f, 2e-2f));
		// through the top cap
		CHECK(sim.TestRayUnit(u, c + Y * 50.0f + X * 5.0f, c - Y * 50.0f + X * 5.0f, &cq));
		CHECK(near3(cq.GetHitPos(), c + Y * 15.0f + X * 5.0f, 2e-2f));
		// over the top, beside it, and a slanted one that enters through the cap and leaves through the side
		CHECK(!sim.TestRayUnit(u, c - X * 50.0f + Y * 15.5f, c + X * 50.0f + Y * 15.5f, &cq));
		CHECK(!sim.TestRayUnit(u, c + Y * 50.0f + X * 21.0f, c - Y * 50.0f + X * 21.0f, &cq));
		CHECK(sim.TestRayUnit(u, c + Y * 30.0f - X * 15.0f, c - Y * 0.0f + X * 15.0f, &cq));
		CHECK_NEAR(cq.GetHitPos().y, c.y + 15.0f, 2e-2f);
		CHECK_NEAR(cq.GetHitPos().x, c.x, 2e-2f);
		// lying along x: half length 20, radii 15 (y) and 20 (z)
		CHECK(sim.SetUnitCollisionVolumeData(u, Vec3(40.0f, 30.0f, 40.0f), Vec3(), CollisionVolume::TYPE_CYLINDER, 1, CollisionVolume::AXIS_X));
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 50.0f, &cq) && near3(cq.GetHitPos(), c - X * 20.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c - Z * 50.0f, c + Z * 50.0f, &cq) && near3(cq.GetHitPos(), c - Z * 20.0f, 2e-2f));
		// (a cylinder's two radii are made equal, the larger of the two: 20)
		CHECK(sim.TestRayUnit(u, c + Y * 50.0f, c - Y * 50.0f, &cq) && near3(cq.GetHitPos(), c + Y * 20.0f, 2e-2f));
		CHECK(!sim.TestRayUnit(u, c - Z * 50.0f + X * 20.5f, c + Z * 50.0f + X * 20.5f, &cq));
		// along z
		CHECK(sim.SetUnitCollisionVolumeData(u, Vec3(40.0f, 30.0f, 60.0f), Vec3(), CollisionVolume::TYPE_CYLINDER, 1, CollisionVolume::AXIS_Z));
		CHECK(sim.TestRayUnit(u, c - Z * 50.0f, c + Z * 50.0f, &cq) && near3(cq.GetHitPos(), c - Z * 30.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 50.0f, &cq) && near3(cq.GetHitPos(), c - X * 20.0f, 2e-2f));

		// box 40 x 20 x 60
		CHECK(sim.SetUnitCollisionVolumeData(u, Vec3(40.0f, 20.0f, 60.0f), Vec3(), CollisionVolume::TYPE_BOX, 1, 2));
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 50.0f, &cq) && near3(cq.p0, c - X * 20.0f, 2e-2f) && near3(cq.p1, c + X * 20.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c + X * 50.0f, c - X * 50.0f, &cq) && near3(cq.p0, c + X * 20.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c - Z * 50.0f, c + Z * 50.0f, &cq) && near3(cq.p0, c - Z * 30.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c + Y * 50.0f, c - Y * 50.0f, &cq) && near3(cq.p0, c + Y * 10.0f, 2e-2f));
		CHECK(!sim.TestRayUnit(u, c - X * 50.0f + Z * 30.5f, c + X * 50.0f + Z * 30.5f, &cq));
		CHECK(!sim.TestRayUnit(u, c - X * 50.0f, c - X * 21.0f, &cq));
		CHECK(sim.TestRayUnit(u, c + X * 19.0f, c + X * 50.0f, &cq) && cq.InsideHit());
		// a segment that ends inside: the way out is not on it
		CHECK(sim.TestRayUnit(u, c - X * 50.0f, c + X * 5.0f, &cq) && cq.IngressHit() && !cq.EgressHit());
		// its corner, diagonally: enters where the nearer face is crossed
		CHECK(sim.TestRayUnit(u, c + (X * -40.0f) + (Z * -50.0f), c + (X * 0.0f) + (Z * -10.0f), &cq));
		CHECK(near3(cq.p0, c - X * 20.0f - Z * 30.0f, 2e-2f));

		// the volume's own offsets move it; the unit's heading turns it
		CHECK(sim.SetUnitCollisionVolumeData(u, Vec3(40.0f, 20.0f, 60.0f), Vec3(0.0f, 5.0f, 8.0f), CollisionVolume::TYPE_BOX, 1, 2));
		CHECK(sim.TestRayUnit(u, c - Z * 50.0f, c + Z * 50.0f, &cq) && near3(cq.p0, c - Z * 22.0f, 2e-2f));
		CHECK(sim.TestRayUnit(u, c + Y * 50.0f, c - Y * 50.0f, &cq) && near3(cq.p0, c + Y * 15.0f, 2e-2f));
		const int turned = sim.CreateUnit(2, 0, 600.0f, 300.0f, 16384);     // facing +x
		const Vec3 t = sim.GetUnit(turned)->pos;
		CHECK(sim.SetUnitCollisionVolumeData(turned, Vec3(40.0f, 20.0f, 60.0f), Vec3(), CollisionVolume::TYPE_BOX, 1, 2));
		CHECK(sim.TestRayUnit(turned, t - X * 50.0f, t + X * 50.0f, &cq) && near3(cq.p0, t - X * 30.0f, 1e-2f));
		CHECK(sim.TestRayUnit(turned, t - Z * 50.0f, t + Z * 50.0f, &cq) && near3(cq.p0, t - Z * 20.0f, 1e-2f));

		// a point in a volume (CCollisionHandler::Collision), each kind
		CollisionVolume v;
		const Mat44 at(Vec3(100.0f, 0.0f, 100.0f), X, Y, Z);
		v.InitShape(Vec3(40.0f, 20.0f, 60.0f), Vec3(), CollisionVolume::TYPE_BOX, 0, 2);
		CHECK(ColVolCollision(v, at, Vec3(119.0f, 9.0f, 129.0f)) && !ColVolCollision(v, at, Vec3(121.0f, 0.0f, 100.0f)));
		v.InitShape(Vec3(40.0f, 20.0f, 60.0f), Vec3(), CollisionVolume::TYPE_ELLIPSOID, 0, 2);
		CHECK(ColVolCollision(v, at, Vec3(119.0f, 0.0f, 100.0f)) && !ColVolCollision(v, at, Vec3(119.0f, 9.0f, 129.0f)));
		v.InitShape(Vec3(40.0f, 30.0f, 40.0f), Vec3(), CollisionVolume::TYPE_CYLINDER, 0, CollisionVolume::AXIS_Y);
		CHECK(ColVolCollision(v, at, Vec3(114.0f, 14.0f, 114.0f)) && !ColVolCollision(v, at, Vec3(100.0f, 15.5f, 100.0f)) &&
		      !ColVolCollision(v, at, Vec3(115.0f, 0.0f, 115.0f)));
		v.InitShape(Vec3(40.0f, 30.0f, 40.0f), Vec3(), CollisionVolume::TYPE_CYLINDER, 0, CollisionVolume::AXIS_X);
		CHECK(ColVolCollision(v, at, Vec3(119.0f, 10.0f, 10.0f + 100.0f)) && !ColVolCollision(v, at, Vec3(100.0f, 20.5f, 100.0f)) &&
		      !ColVolCollision(v, at, Vec3(120.5f, 0.0f, 100.0f)));
		v.InitShape(Vec3(40.0f, 30.0f, 40.0f), Vec3(), CollisionVolume::TYPE_CYLINDER, 0, CollisionVolume::AXIS_Z);
		CHECK(ColVolCollision(v, at, Vec3(110.0f, 10.0f, 119.0f)) && !ColVolCollision(v, at, Vec3(100.0f, 0.0f, 120.5f)));
		v.InitSphere(16.0f);
		CHECK(ColVolCollision(v, at, Vec3(109.0f, 9.0f, 109.0f)) && !ColVolCollision(v, at, Vec3(110.0f, 10.0f, 110.0f)));
	}

	// ---- a flying piece meets a unit: it ends there (or bounces), at the cost of one draw ----
	{
		Sim sim, through, own, ghost;
		for (Sim* s : {&sim, &through, &own, &ghost}) InitHitSim(*s);
		// the target 16 in radius at (300, 10, 300); the piece is thrown from x = 180
		// and is at x = 296, 14 elmos up, 24 frames later; the ground is 30 frames away
		int target[4], thrower[4], piece[4];
		Sim* sims[4] = {&sim, &through, &own, &ghost};
		for (int i = 0; i < 4; ++i) {
			Sim& s = *sims[i];
			target[i] = (i == 1) ? -1 : s.CreateUnit(2, 1, 300.0f, 300.0f, 0);
			thrower[i] = s.CreateUnit(2, 0, 180.0f, 300.0f, 0);
			// (its own piece never hits a unit: `own` throws the target's)
			piece[i] = s.SpawnDebris((i == 2) ? target[i] : thrower[i], Vec3(180.0f, 30.0f, 300.0f), Vec3(5.0f, 1.5f, 0.0f));
			CHECK(piece[i] >= 0 && FindProjectile(s, piece[i]) != nullptr && !FindProjectile(s, piece[i])->checkCol);
		}
		CHECK(sim.SpawnDebris(12345, Vec3(), Vec3()) == -1);
		CHECK(ghost.SetUnitCollidable(target[3], false, true) && !ghost.GetUnit(target[3])->cs.projCollidable);
		CHECK(!ghost.SetUnitCollidable(999, false, false));

		int hitFrame = -1, groundFrame[4] = {-1, -1, -1, -1};
		uint64_t pos0[4];
		Vec3 lastPos, lastSpeed;
		bool bounced = false;
		for (int f = 0; f < 60; ++f) {
			for (int i = 0; i < 4; ++i) pos0[i] = sims[i]->SyncedRandomPosition();
			if (const Projectile* p = FindProjectile(sim, piece[0])) { lastPos = p->pos; lastSpeed = p->speed; }
			for (Sim* s : sims) s->Step();
			if (hitFrame < 0 && sim.SyncedRandomPosition() != pos0[0]) {
				hitFrame = f;
				CHECK(sim.SyncedRandomPosition() == pos0[0] + 1);          // CPieceProjectile::Collision()'s draw
				const Projectile* p = FindProjectile(sim, piece[0]);
				// two times in three it is deleted (gone after the handler's next update), else it bounces
				bounced = (p != nullptr && !p->deleteMe);
				if (bounced) CHECK(p->speed.y > lastSpeed.y + 0.5f);
			}
			for (int i = 1; i < 4; ++i) {
				if (groundFrame[i] < 0 && sims[i]->SyncedRandomPosition() != pos0[i]) groundFrame[i] = f;
			}
		}
		// in the target's volume (within 16 of (300, 10, 300)), well above the ground, after its eleventh frame
		CHECK(hitFrame >= 22 && hitFrame <= 25);
		CHECK((lastPos + lastSpeed - Vec3(300.0f, 10.0f, 300.0f)).Length() < 16.0f || bounced);
		CHECK(bounced || FindProjectile(sim, piece[0]) == nullptr);
		// without a unit there, thrown by that unit itself, or with a unit projectiles pass through: the ground, later
		CHECK(groundFrame[1] > hitFrame + 3 && groundFrame[2] == groundFrame[1] && groundFrame[3] == groundFrame[1]);

		// the first ten frames a piece meets nothing: thrown from inside another unit it leaves it
		Sim early;
		InitHitSim(early);
		const int host = early.CreateUnit(2, 1, 300.0f, 300.0f, 0);
		const int other = early.CreateUnit(2, 0, 600.0f, 300.0f, 0);
		(void)host;
		const int inside = early.SpawnDebris(other, Vec3(300.0f, 14.0f, 300.0f), Vec3(0.0f, 8.0f, 0.0f));
		const uint64_t e0 = early.SyncedRandomPosition();
		for (int f = 0; f < 10; ++f) early.Step();
		CHECK(FindProjectile(early, inside) != nullptr && early.SyncedRandomPosition() == e0);
	}

	// ---- a feature stops it too, where its model's midpoint puts the volume ----
	{
		Sim sim, ghost;
		InitHitSim(sim, true);
		InitHitSim(ghost, true);
		const int treeDef = sim.Defs().FindFeatureDef("tree");
		const int tree = sim.CreateFeature(treeDef, 300.0f, 300.0f);
		const int tree2 = ghost.CreateFeature(treeDef, 300.0f, 300.0f);
		// (the tree's model has its midpoint 30 up: a sphere of 20 around (300, 40, 300))
		CHECK_NEAR(sim.GetFeature(tree)->cs.relMidPos.y, 30.0f, 1e-6f);
		CollisionQuery cq;
		CHECK(sim.TestRayFeature(tree, Vec3(250.0f, 40.0f, 300.0f), Vec3(350.0f, 40.0f, 300.0f), &cq));
		CHECK_NEAR(cq.GetHitPos().x, 280.0f, 2e-2f);
		CHECK(!sim.TestRayFeature(tree, Vec3(250.0f, 15.0f, 300.0f), Vec3(350.0f, 15.0f, 300.0f), &cq));   // under it
		CHECK(!sim.TestRayFeature(9999, Vec3(), Vec3(1.0f, 0.0f, 0.0f)));
		CHECK(ghost.SetFeatureCollidable(tree2, false, true) && !ghost.SetFeatureCollidable(9999, false, true));
		const int a = sim.CreateUnit(2, 0, 150.0f, 300.0f, 0);
		const int b = ghost.CreateUnit(2, 0, 150.0f, 300.0f, 0);
		const int pa = sim.SpawnDebris(a, Vec3(180.0f, 52.0f, 300.0f), Vec3(5.0f, 1.5f, 0.0f));
		const int pb = ghost.SpawnDebris(b, Vec3(180.0f, 52.0f, 300.0f), Vec3(5.0f, 1.5f, 0.0f));
		int hitA = -1, hitB = -1;
		for (int f = 0; f < 70; ++f) {
			const uint64_t ra = sim.SyncedRandomPosition(), rb = ghost.SyncedRandomPosition();
			sim.Step(); ghost.Step();
			if (hitA < 0 && sim.SyncedRandomPosition() != ra) hitA = f;
			if (hitB < 0 && ghost.SyncedRandomPosition() != rb) hitB = f;
		}
		(void)pa; (void)pb;
		CHECK(hitA >= 20 && hitA <= 26 && hitB > hitA + 5);
	}

	// ---- per-piece hit volumes ----
	{
		Sim sim;
		InitHitSim(sim, true);
		const int tank = sim.CreateUnit(3, 0, 500.0f, 500.0f, 0);
		const Vec3 c = sim.GetUnit(tank)->pos;
		CHECK(sim.GetUnit(tank)->cs.colVol.defaultToPieceTree && sim.UnitModelPieceCount(tank) == 2);
		CollisionQuery cq;
		// the hull: a box from the ground to 10 up; the turret: 8 wide from 10 to 18 up
		CHECK(sim.TestRayUnit(tank, c - X * 50.0f + Y * 5.0f, c + X * 50.0f + Y * 5.0f, &cq) && cq.hitPiece == 0);
		CHECK(near3(cq.GetHitPos(), c - X * 10.0f + Y * 5.0f, 2e-2f));
		CHECK(sim.TestRayUnit(tank, c - X * 50.0f + Y * 14.0f, c + X * 50.0f + Y * 14.0f, &cq) && cq.hitPiece == 1);
		CHECK(near3(cq.GetHitPos(), c - X * 4.0f + Y * 14.0f, 2e-2f));
		// beside the turret but over the hull: nothing, though the unit's own box would be hit... it is not asked
		CHECK(!sim.TestRayUnit(tank, c - X * 50.0f + Y * 14.0f + Z * 6.0f, c + X * 50.0f + Y * 14.0f + Z * 6.0f, &cq));
		CHECK(!sim.TestRayUnit(tank, c - X * 50.0f + Y * 19.0f, c + X * 50.0f + Y * 19.0f, &cq));
		// down through the turret: the turret is nearer than the hull
		CHECK(sim.TestRayUnit(tank, c + Y * 60.0f, c - Y * 5.0f, &cq) && cq.hitPiece == 1);
		CHECK_NEAR(cq.GetHitPos().y, c.y + 18.0f, 2e-2f);
		// and up from under it: the hull
		CHECK(sim.TestRayUnit(tank, c - Y * 5.0f, c + Y * 60.0f, &cq) && cq.hitPiece == 0);
		// Spring.SetUnitPieceCollisionVolumeData: switched off, reshaped
		CHECK(sim.SetUnitPieceCollisionVolumeData(tank, 1, false, Vec3(1.0f, 1.0f, 1.0f), Vec3(), 1, 1));
		CHECK(!sim.TestRayUnit(tank, c - X * 50.0f + Y * 14.0f, c + X * 50.0f + Y * 14.0f, &cq));
		CHECK(sim.TestRayUnit(tank, c + Y * 60.0f, c - Y * 5.0f, &cq) && cq.hitPiece == 0);
		CHECK(sim.SetUnitPieceCollisionVolumeData(tank, 1, true, Vec3(6.0f, 6.0f, 6.0f), Vec3(0.0f, 4.0f, 0.0f), CollisionVolume::TYPE_SPHERE, 1));
		CHECK(sim.TestRayUnit(tank, c - X * 50.0f + Y * 14.0f, c + X * 50.0f + Y * 14.0f, &cq) && cq.hitPiece == 1);
		CHECK(near3(cq.GetHitPos(), c - X * 3.0f + Y * 14.0f, 2e-2f));
		CHECK(!sim.SetUnitPieceCollisionVolumeData(tank, 2, true, Vec3(6.0f, 6.0f, 6.0f), Vec3()));
		CHECK(!sim.SetUnitPieceCollisionVolumeData(999, 0, true, Vec3(6.0f, 6.0f, 6.0f), Vec3()));

		// all of it is synced state; asking about a volume is not
		Sim a, b;
		InitHitSim(a, true);
		InitHitSim(b, true);
		const int ta = a.CreateUnit(3, 0, 500.0f, 500.0f, 0);
		const int tb = b.CreateUnit(3, 0, 500.0f, 500.0f, 0);
		const int fa = a.CreateFeature(a.Defs().FindFeatureDef("tree"), 300.0f, 300.0f);
		b.CreateFeature(b.Defs().FindFeatureDef("tree"), 300.0f, 300.0f);
		CHECK(a.StateHash() == b.StateHash());
		CHECK(a.TestRayUnit(ta, c - X * 50.0f + Y * 5.0f, c + X * 50.0f + Y * 5.0f) && a.StateHash() == b.StateHash());
		uint64_t h = b.StateHash();
		CHECK(a.SetUnitPieceCollisionVolumeData(ta, 1, false, Vec3(1.0f, 1.0f, 1.0f), Vec3(), 1, 1) && a.StateHash() != h);
		CHECK(b.SetUnitPieceCollisionVolumeData(tb, 1, false, Vec3(1.0f, 1.0f, 1.0f), Vec3(), 1, 1) && a.StateHash() == b.StateHash());
		CHECK(b.SetUnitPieceCollisionVolumeData(tb, 1, false, Vec3(3.0f, 1.0f, 1.0f), Vec3(), 1, 1) && a.StateHash() != b.StateHash());
		CHECK(a.SetUnitPieceCollisionVolumeData(ta, 1, false, Vec3(3.0f, 1.0f, 1.0f), Vec3(), 1, 1) && a.StateHash() == b.StateHash());
		h = b.StateHash();
		CHECK(a.SetUnitCollidable(ta, false, true) && a.StateHash() != h && a.SetUnitCollidable(ta, true, true) && a.StateHash() == h);
		CHECK(a.SetUnitCollidable(ta, true, false) && a.StateHash() != h && a.SetUnitCollidable(ta, true, true));
		CHECK(a.SetUnitNeutral(ta, true) && a.StateHash() != h && a.SetUnitNeutral(ta, false) && a.StateHash() == h);
		CHECK(a.SetUnitMidAndAimPos(ta, a.GetUnit(ta)->cs.relMidPos, Vec3(0.0f, 9.0f, 0.0f)) && a.StateHash() != h);
		CHECK(a.SetUnitMidAndAimPos(ta, b.GetUnit(tb)->cs.relMidPos, b.GetUnit(tb)->cs.relAimPos) && a.StateHash() == h);
		CHECK(a.SetUnitCollisionVolumeData(ta, Vec3(20.0f, 10.0f, 21.0f), Vec3(), CollisionVolume::TYPE_BOX, 1, 2) && a.StateHash() != h);
		CHECK(b.SetUnitCollisionVolumeData(tb, Vec3(20.0f, 10.0f, 21.0f), Vec3(), CollisionVolume::TYPE_BOX, 1, 2) && a.StateHash() == b.StateHash());
		h = b.StateHash();
		CHECK(a.SetFeatureCollidable(fa, false, true) && a.StateHash() != h && a.SetFeatureCollidable(fa, true, true) && a.StateHash() == h);

		// BAR's tables (unit_dynamic_collision_volume): "armstump" fits "armstumpy" too;
		// its piece 0 gets a 34 x 18 x 40 box 5 lower, its other listed piece is 18, every other piece is off
		BarGadgets gadgets;
		CHECK(gadgets.Enable("unit_dynamic_collision_volume"));
		Sim bar;
		InitHitSim(bar, true);
		const int stumpy = bar.CreateUnit(3, 0, 500.0f, 500.0f, 0);
		const int maw = bar.CreateUnit(6, 0, 700.0f, 500.0f, 0);
		for (const Sim::UnitEvent& ev : bar.TakeUnitEvents()) gadgets.OnUnitEvent(bar, ev);
		CHECK(bar.TestRayUnit(stumpy, c - X * 50.0f + Y * 3.0f, c + X * 50.0f + Y * 3.0f, &cq) && cq.hitPiece == 0);
		CHECK(near3(cq.GetHitPos(), c - X * 17.0f + Y * 3.0f, 2e-2f));
		CHECK(!bar.TestRayUnit(stumpy, c - X * 50.0f + Y * 14.0f, c - X * 3.0f + Y * 14.0f, &cq));   // the turret (piece 1) is off
		// "cormaw": a pop-up whose piece 0 is a cylinder 70 tall while open and 22 while closed, with its aim point
		const Vec3 m = bar.GetUnit(maw)->pos;
		CHECK(bar.TestRayUnit(maw, m - X * 50.0f + Y * 14.0f, m + X * 50.0f + Y * 14.0f, &cq));
		CHECK_NEAR(cq.GetHitPos().x, m.x - 16.0f, 2e-2f);
		// (a piece volume is only reached through the box around the model as its pieces
		// stand: this one is 18 tall, the cylinder reaches 40 up, a ray 35 up finds nothing)
		CHECK(!bar.TestRayUnit(maw, m - X * 50.0f + Y * 35.0f, m + X * 50.0f + Y * 35.0f, &cq));
		gadgets.CombatGameFrame(bar, 15);                                   // not armoured: the "on" state again, and its offsets
		CHECK(bar.GetUnit(maw)->cs.relAimPos.y == 27.0f && bar.GetUnit(maw)->cs.relMidPos.y == bar.GetUnit(maw)->cs.height / 2.0f);
		CHECK(bar.TestRayUnit(maw, m - X * 50.0f + Y * 14.0f, m + X * 50.0f + Y * 14.0f, &cq));
	}

	// ---- more of BAR's gadgets, stood in for ----
	{
		Sim sim;
		InitHitSim(sim);
		BarGadgets gadgets;
		for (const char* g : {"gfx_tree_feller", "gfx_reclaim_fx", "fx_reclaim_shards", "unit_tombstones", "mo_preventcombomb",
		                      "unit_prevent_nanoframe_blocking_hax"}) CHECK(gadgets.Enable(g) && gadgets.Enabled(g));
		Sim::ConstructionCallins build;
		gadgets.Install(sim, build);
		sim.SetConstructionCallins(build);
		Sim::CombatCallins combat;
		gadgets.InstallCombat(sim, combat);
		sim.SetCombatCallins(combat);
		CHECK(gadgets.HasCallins() && gadgets.HasCombatCallins());

		// fx_reclaim_shards: three draws for a build step on a wreck (a unit's corpse or
		// what it decays into), none on anything else
		const int wreck = sim.CreateFeature(sim.Defs().FindFeatureDef("bot_dead"), 800.0f, 200.0f);
		const int heap = sim.CreateFeature(sim.Defs().FindFeatureDef("bot_heap"), 840.0f, 200.0f);
		const int rock = sim.CreateFeature(sim.Defs().FindFeatureDef("rock"), 880.0f, 200.0f);
		uint64_t r = sim.SyncedRandomPosition();
		CHECK(build.allowFeatureBuildStep(-1, wreck, -0.1f) && sim.SyncedRandomPosition() == r + 3);
		CHECK(build.allowFeatureBuildStep(-1, heap, -0.1f) && sim.SyncedRandomPosition() == r + 6);
		CHECK(build.allowFeatureBuildStep(-1, rock, -0.1f) && sim.SyncedRandomPosition() == r + 6);

		// a tree a weapon fells is not replaced by a copy: nothing hears it destroyed
		// (a crushed one costs gfx_reclaim_fx 45 draws), only its sinking speed is drawn
		const int tree = sim.CreateFeature(sim.Defs().FindFeatureDef("tree"), 300.0f, 900.0f);
		r = sim.SyncedRandomPosition();
		CHECK(sim.SpawnExplosion(Vec3(310.0f, 10.0f, 900.0f), sim.Defs().combat.FindWeaponDef("blast")));
		sim.Step(); sim.Step();
		CHECK(sim.GetFeature(tree) != nullptr && sim.GetFeature(tree)->Dying() && sim.SyncedRandomPosition() == r + 1);
		// gfx_tree_feller: a feature that is no tree and takes its health in damage
		// costs one draw; less damage none (the rock's shards: 20 metal, none while it
		// lives, 15 of three draws each when it goes in the next feature update)
		r = sim.SyncedRandomPosition();
		CHECK(sim.AddFeatureDamage(rock, 50.0f) && sim.SyncedRandomPosition() == r);
		CHECK(sim.AddFeatureDamage(rock, 60.0f) && sim.SyncedRandomPosition() == r + 1);
		sim.Step();
		CHECK(sim.GetFeature(rock) == nullptr && sim.SyncedRandomPosition() == r + 1 + 45);

		// unit_prevent_nanoframe_blocking_hax: a unit a builder starts lets projectiles
		// through and is neutral until it is a twentieth built
		const int builder = sim.CreateUnit(2, 0, 200.0f, 600.0f, 0);
		const int frame = sim.CreateNanoframe(2, 0, Vec3(300.0f, 10.0f, 600.0f), 0, builder);
		const int plain = sim.CreateUnit(2, 0, 400.0f, 600.0f, 0);
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) gadgets.OnUnitEvent(sim, ev);
		CHECK(frame >= 0 && !sim.GetUnit(frame)->cs.projCollidable && sim.GetUnit(frame)->cs.neutral && gadgets.NanoframeUntargetable(frame));
		CHECK(sim.GetUnit(plain)->cs.projCollidable && !sim.GetUnit(plain)->cs.neutral && !gadgets.NanoframeUntargetable(plain));
		gadgets.CombatGameFrame(sim, sim.Frame() + 1);
		CHECK(!sim.GetUnit(frame)->cs.projCollidable);
		CHECK(sim.FinishUnit(frame));
		gadgets.CombatGameFrame(sim, sim.Frame() + 1);
		CHECK(sim.GetUnit(frame)->cs.projCollidable && !sim.GetUnit(frame)->cs.neutral && !gadgets.NanoframeUntargetable(frame));

		// unit_tombstones and mo_preventcombomb: a commander dies; its gravestone stands 40
		// elmos north of it before its blast goes off (three draws), every unit the blast
		// reaches costs a draw, and the other commander loses a third of its health at most
		const int com = sim.CreateUnit(4, 0, 1000.0f, 700.0f, 0);
		const int foe = sim.CreateUnit(5, 1, 1080.0f, 700.0f, 0);
		const int bystander = sim.CreateUnit(2, 1, 1000.0f, 780.0f, 0);
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) gadgets.OnUnitEvent(sim, ev);
		const size_t featuresBefore = sim.FeatureCount();
		r = sim.SyncedRandomPosition();
		CHECK(sim.KillUnitBy(com, foe, false, false));
		// (an attacker: no shards; 3 for the stone's tilt, 1 for the stone taking its health in damage, 2 for the units)
		CHECK(sim.SyncedRandomPosition() == r + 3 + 1 + 2);
		CHECK(sim.FeatureCount() == featuresBefore + 1);
		bool stone = false;
		for (const int fid : sim.FeatureIds()) {
			const Feature* f = sim.GetFeature(fid);
			if (f->def->name == "corstone") stone = (f->pos.x == 1000.0f && f->pos.z == 660.0f);
		}
		CHECK(stone);
		CHECK(sim.GetUnit(foe)->health >= 4000.0f * 0.67f - 0.01f && sim.GetUnit(foe)->health < 4000.0f);
		CHECK(sim.GetUnit(bystander) == nullptr || sim.GetUnit(bystander)->isDead);
	}
}

// --- weapons (weapon_base.cpp, weapon_targeting.cpp, trace_ray.cpp, weapon_beam.cpp,
// weapon_cannon.cpp, weapon_missile.cpp, weapon_projectile.cpp, mobile_attack_cai.cpp) ---

const char* kWeaponDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10}],
  "unitDefs": [
    {"id": 1, "name": "tower", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 2, "name": "gunbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 3, "name": "wall", "health": 1000, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 4, "name": "laserbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 5, "name": "rocketbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 6, "name": "flamer", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 7, "name": "runner", "health": 5000, "speed": 90, "turnRate": 1200, "maxAcc": 0.5, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300},
    {"id": 8, "name": "armpw", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 9, "name": "slowrocketbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400}
  ]
})";

const char* kWeaponCombatDefs = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default"],
  "weaponDefs": [
    {"id": 21, "name": "laser", "type": "BeamLaser", "range": 300, "reload": 1.0, "beamtime": 0.1, "beamTTL": 2, "turret": true,
     "damages": [90], "impulseFactor": 0, "craterMult": 0, "damageAreaOfEffect": 6, "edgeEffectiveness": 0.15,
     "explosionSpeed": 1000, "impactOnly": true, "noSelfDamage": true, "targetBorder": 0, "heightMod": 1, "projectilespeed": 75, "salvoSize": 1,
     "avoidFeature": false, "avoidFriendly": true, "energyCost": 10, "onlyTargetCategories": []},
    {"id": 22, "name": "plasma", "type": "Cannon", "range": 250, "reload": 2.0, "accuracy": 0, "sprayAngle": 0,
     "damages": [100], "damageAreaOfEffect": 16, "craterAreaOfEffect": 16, "craterMult": 1, "edgeEffectiveness": 1, "explosionSpeed": 1000,
     "impulseFactor": 0, "projectilespeed": 8, "myGravity": 0.12, "heightMod": 0.8, "collisionSize": 0.05, "onlyTargetCategories": []},
    {"id": 23, "name": "blaster", "type": "LaserCannon", "range": 200, "reload": 1.0, "damages": [50], "damageAreaOfEffect": 4,
     "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 20, "duration": 0.05,
     "intensity": 0.9, "impactOnly": true, "onlyTargetCategories": []},
    {"id": 24, "name": "rocket", "type": "MissileLauncher", "range": 300, "reload": 3.0, "damages": [80], "damageAreaOfEffect": 20,
     "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 6, "startvelocity": 3,
     "weaponAcceleration": 0.2, "tracks": true, "turnRate": 0.06, "selfExplode": true, "onlyTargetCategories": []},
    {"id": 25, "name": "flame", "type": "Flame", "range": 200, "reload": 1.0, "damages": [10], "projectilespeed": 10, "onlyTargetCategories": []},
    {"id": 26, "name": "emg", "type": "Cannon", "range": 180, "reload": 0.3, "salvoSize": 3, "salvoDelay": 0.1, "sprayAngle": 0.08,
     "damages": [9], "damageAreaOfEffect": 4, "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0,
     "projectilespeed": 20, "myGravity": 0.12, "flightTime": 12, "heightMod": 0.8, "cp_exclude_preaim": false, "onlyTargetCategories": []},
    {"id": 27, "name": "slowrocket", "type": "MissileLauncher", "range": 300, "reload": 3.0, "damages": [80], "damageAreaOfEffect": 20,
     "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 6, "startvelocity": 3,
     "weaponAcceleration": 0.2, "tracks": true, "turnRate": 0.01, "selfExplode": true, "onlyTargetCategories": []}
  ],
  "units": [
    {"id": 1, "name": "tower", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "raw": {"weaponmounts": [{"index": 1, "fastautoretargeting": true}]},
     "weapons": [{"def": "laser", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 2, "name": "gunbot", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "plasma", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 3, "name": "wall", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 4, "name": "laserbot", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "blaster", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 5, "name": "rocketbot", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "rocket", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 6, "name": "flamer", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "flame", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 7, "name": "runner", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 8, "name": "armpw", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "emg", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 9, "name": "slowrocketbot", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "slowrocket", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]}
  ],
  "features": []
})";

// (`unported`: the flamer's weapon is of a class that does not fire)
void InitWeaponSim(Sim& sim, float energy = 100000.0f, const Map* map = nullptr, bool unported = false) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kWeaponDefs, error);
	std::string combatDefs = kWeaponCombatDefs;
	if (unported) {
		const std::string flame = "\"type\": \"Flame\"";
		combatDefs.replace(combatDefs.find(flame), flame.size(), "\"type\": \"Rifle\"");
	}
	ok = ok && defs.LoadCombatDefsJsonText(combatDefs, error);
	if (!ok) std::printf("weapon defs: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init((map != nullptr) ? *map : Map::Flat(128, 128, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
	sim.AddTeam(0);
	sim.AddTeam(1);
	sim.SetTeamResource(0, "es", 1000000.0f);
	sim.SetTeamResource(0, "e", energy);
}

struct WeaponEventCount { int fired = 0, beams = 0, explosions = 0, craters = 0; int lastBeamHitUnit = -2; Vec3 lastFirePos, lastFireDir, lastFireTarget; int lastFireWeaponDef = 0; };
WeaponEventCount CountWeaponEvents(Sim& sim) {
	WeaponEventCount c;
	for (const CombatEvent& ev : sim.TakeCombatEvents()) {
		if (ev.type == CombatEvent::WeaponFired) { c.fired++; c.lastFirePos = ev.pos; c.lastFireDir = ev.dir; c.lastFireTarget = ev.target; c.lastFireWeaponDef = ev.weaponDef; }
		if (ev.type == CombatEvent::BeamFired) { c.beams++; c.lastBeamHitUnit = ev.c; }
		if (ev.type == CombatEvent::Explosion) c.explosions++;
		if (ev.type == CombatEvent::Crater) c.craters++;
	}
	return c;
}

// ---- the D-gun: CDGunWeapon, CFireBallProjectile, CMD_MANUALFIRE, BAR's unit_dgun_behaviour ----
const char* kDgunDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10}],
  "unitDefs": [
    {"id": 1, "name": "corcom", "health": 3700, "speed": 37, "turnRate": 1200, "maxAcc": 0.18, "maxDec": 0.6, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 5000, "numWeapons": 2, "canAttack": true, "sightDistance": 450},
    {"id": 2, "name": "armcom", "health": 3700, "speed": 37, "turnRate": 1200, "maxAcc": 0.18, "maxDec": 0.6, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 5000, "numWeapons": 2, "canAttack": true, "sightDistance": 450},
    {"id": 3, "name": "wall", "health": 1000, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 4, "name": "gunbot", "health": 400, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 5, "name": "armdecom", "health": 3700, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 6, "name": "silo", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 700},
    {"id": 7, "name": "seeker", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 700},
    {"id": 8, "name": "runner", "health": 5000, "speed": 90, "turnRate": 1200, "maxAcc": 0.5, "maxDec": 0.4, "turnInPlace": true,
     "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300}
  ]
})";

const char* kDgunCombatDefs = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default", "commanders"],
  "weaponDefs": [
    {"id": 31, "name": "comlaser", "type": "BeamLaser", "range": 300, "reload": 0.4, "beamtime": 0.1, "beamTTL": 2, "turret": true,
     "damages": [75, 75], "impulseFactor": 0, "craterMult": 0, "damageAreaOfEffect": 6, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impactOnly": true, "noSelfDamage": true, "targetBorder": 0, "heightMod": 1, "projectilespeed": 30, "salvoSize": 1,
     "avoidFeature": false, "avoidFriendly": true, "onlyTargetCategories": []},
    {"id": 32, "name": "disintegrator", "type": "DGun", "range": 250, "reload": 0.9, "turret": true, "manualFire": true, "noExplode": true,
     "damages": [99999, 1000], "damageAreaOfEffect": 18, "craterAreaOfEffect": 0, "craterMult": 0, "edgeEffectiveness": 0.15, "explosionSpeed": 1000,
     "impulseFactor": 0, "projectilespeed": 10, "collisionSize": 10, "energyCost": 500, "noSelfDamage": true, "waterWeapon": true,
     "avoidFeature": false, "avoidFriendly": false, "targetBorder": 0, "heightMod": 1, "onlyTargetCategories": []},
    {"id": 33, "name": "plasma", "type": "Cannon", "range": 250, "reload": 2.0, "accuracy": 0, "sprayAngle": 0,
     "damages": [100, 100], "damageAreaOfEffect": 16, "craterAreaOfEffect": 16, "craterMult": 1, "edgeEffectiveness": 1, "explosionSpeed": 1000,
     "impulseFactor": 0, "projectilespeed": 8, "myGravity": 0.12, "heightMod": 0.8, "collisionSize": 0.05, "onlyTargetCategories": []},
    {"id": 34, "name": "starburst", "type": "StarburstLauncher", "range": 600, "reload": 5.0, "damages": [200, 200], "damageAreaOfEffect": 30,
     "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 12, "startvelocity": 1,
     "weaponAcceleration": 0.5, "uptime": 0.5, "turnRate": 0.05, "tracks": false, "heightMod": 1, "avoidFriendly": false, "onlyTargetCategories": []},
    {"id": 35, "name": "seekerburst", "type": "StarburstLauncher", "range": 600, "reload": 5.0, "damages": [200, 200], "damageAreaOfEffect": 30,
     "edgeEffectiveness": 1, "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 12, "startvelocity": 1,
     "weaponAcceleration": 0.5, "uptime": 0.5, "turnRate": 0.05, "tracks": true, "heightMod": 1, "avoidFriendly": false, "onlyTargetCategories": []}
  ],
  "units": [
    {"id": 6, "name": "silo", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "starburst", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 7, "name": "seeker", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "seekerburst", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 8, "name": "runner", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 1, "name": "corcom", "armorType": 1, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true, "canManualFire": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "comlaser", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []},
                 {"def": "disintegrator", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 2, "name": "armcom", "armorType": 1, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true, "canManualFire": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "comlaser", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []},
                 {"def": "disintegrator", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 3, "name": "wall", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 4, "name": "gunbot", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "plasma", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 5, "name": "armdecom", "armorType": 1, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}}
  ],
  "features": []
})";

void InitDgunSim(Sim& sim, float energy = 5000.0f) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kDgunDefs, error);
	ok = ok && defs.LoadCombatDefsJsonText(kDgunCombatDefs, error);
	if (!ok) std::printf("dgun defs: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(Map::Flat(128, 128, 10.0f), std::move(defs), error));
	sim.SetAllyTeam(0, 0);
	sim.SetAllyTeam(1, 1);
	sim.AddTeam(0);
	sim.AddTeam(1);
	sim.SetTeamResource(0, "es", 1000000.0f);
	sim.SetTeamResource(0, "e", energy);
}

Command ManualFireUnit(int target) { Command c; c.id = CMD_MANUALFIRE; c.PushParam(float(target)); return c; }
Command ManualFireGround(float x, float y, float z) { Command c; c.id = CMD_MANUALFIRE; c.PushParam(x); c.PushParam(y); c.PushParam(z); return c; }

int CountFireBalls(const Sim& sim) {
	int n = 0;
	for (const Projectile& p : sim.Projectiles()) n += (p.type == ProjectileType::FireBall) ? 1 : 0;
	return n;
}
const Projectile* FirstFireBall(const Sim& sim) {
	for (const Projectile& p : sim.Projectiles()) if (p.type == ProjectileType::FireBall) return &p;
	return nullptr;
}

// ---- stockpiles, interceptors, lightning, flame, shields, torpedoes
// (weapon_stockpile.cpp, intercept_handler.cpp, weapon_lightning.cpp,
// weapon_flame.cpp, weapon_shield.cpp, weapon_torpedo.cpp) ----
const char* kWeapon3Defs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [{"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10},
               {"name": "uboat2", "footprintX": 2, "footprintZ": 2, "minWaterDepth": 15, "subMarine": true}],
  "unitDefs": [
    {"id": 1, "name": "silo", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 2, "name": "antinuke", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "sightDistance": 400},
    {"id": 3, "name": "wall", "health": 1000, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 4, "name": "zapper", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 5, "name": "burner", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 6, "name": "gate", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "sightDistance": 400},
    {"id": 7, "name": "gun", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 8, "name": "torp", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 400},
    {"id": 9, "name": "sub", "health": 2000, "speed": 60, "turnRate": 600, "maxAcc": 0.1, "maxDec": 0.1, "xsize": 4, "zsize": 4, "moveDef": "uboat2",
     "canMove": true, "mass": 300}
  ]
})";
const char* kWeapon3CombatDefs = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default", "shields"],
  "weaponDefs": [
    {"id": 31, "name": "nuke", "type": "StarburstLauncher", "range": 5000, "reload": 1.0, "damages": [400, 400], "damageAreaOfEffect": 100, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 12, "startvelocity": 2, "weaponAcceleration": 0.5, "turnRate": 0.1,
     "uptime": 1.0, "stockpile": true, "stockpileTime": 30, "metalCost": 60, "energyCost": 300, "targetable": 1, "noAutoTarget": true, "onlyTargetCategories": []},
    {"id": 32, "name": "amd", "type": "StarburstLauncher", "range": 5000, "reload": 1.0, "damages": [400, 400], "damageAreaOfEffect": 60, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 30, "startvelocity": 2, "weaponAcceleration": 2, "turnRate": 0.4, "tracks": true,
     "uptime": 0.2, "stockpile": true, "stockpileTime": 30, "interceptor": 1, "coverageRange": 500, "noAutoTarget": true, "onlyTargetCategories": []},
    {"id": 33, "name": "zap", "type": "LightningCannon", "turret": true, "range": 300, "reload": 1.0, "beamTTL": 2, "damages": [70, 0], "damageAreaOfEffect": 4, "projectilespeed": 20, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "impactOnly": true, "heightMod": 1, "onlyTargetCategories": []},
    {"id": 34, "name": "flame", "type": "Flame", "range": 250, "reload": 1.0, "damages": [25, 0], "damageAreaOfEffect": 16, "edgeEffectiveness": 1, "explosionSpeed": 1000,
     "impulseFactor": 0, "craterMult": 0, "projectilespeed": 10, "size": 4, "sizeGrowth": 0.5, "collisionSize": 0.5, "duration": 1, "onlyTargetCategories": []},
    {"id": 35, "name": "dome", "type": "Shield", "isShield": true, "range": 10, "shieldRadius": 150, "shieldPower": 300, "shieldStartingPower": 250, "shieldPowerRegen": 30,
     "shieldPowerRegenEnergy": 60, "shieldInterceptType": 1, "smartShield": true, "exteriorShield": true, "damages": [0, 0], "onlyTargetCategories": []},
    {"id": 36, "name": "shell", "type": "Cannon", "range": 400, "reload": 1.0, "damages": [100, 90], "damageAreaOfEffect": 8, "edgeEffectiveness": 1, "explosionSpeed": 1000,
     "impulseFactor": 0, "craterMult": 0, "projectilespeed": 12, "myGravity": 0.12, "heightMod": 0.8, "interceptedByShieldType": 1, "onlyTargetCategories": []},
    {"id": 37, "name": "torpedo", "type": "TorpedoLauncher", "range": 400, "reload": 2.0, "damages": [120, 0], "damageAreaOfEffect": 16, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 8, "startvelocity": 3, "turnRate": 0.1, "tracks": true, "waterWeapon": true,
     "avoidGround": false, "raw_firesubmersed": true, "raw_avoidground": false, "onlyTargetCategories": []}
  ],
  "units": [
    {"id": 1, "name": "silo", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "nuke", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 2, "name": "antinuke", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "amd", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 3, "name": "wall", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 4, "name": "zapper", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "zap", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 5, "name": "burner", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "flame", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 6, "name": "gate", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "dome", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 7, "name": "gun", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "shell", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 8, "name": "torp", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "torpedo", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 9, "name": "sub", "armorType": 0, "mass": 300, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 16, "maxz": 8, "midx": 0, "midy": 8, "midz": 0}}
  ],
  "features": []
})";

void InitWeapon3Sim(Sim& sim, float energy = 100000.0f, float height = 10.0f) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kWeapon3Defs, error);
	ok = ok && defs.LoadCombatDefsJsonText(kWeapon3CombatDefs, error);
	if (!ok) std::printf("weapon defs (3): %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(Map::Flat(256, 256, height), std::move(defs), error));
	for (const int team : {0, 1}) {
		sim.SetAllyTeam(team, team);
		sim.AddTeam(team);
		for (const char* key : {"es", "ms"}) sim.SetTeamResource(team, key, 1000000.0f);
		sim.SetTeamResource(team, "e", energy);
		sim.SetTeamResource(team, "m", energy);
	}
}

Command StockpileOrder(uint8_t options = 0) {
	Command c;
	c.id = CMD_STOCKPILE;
	c.options = options;
	return c;
}
Command AttackGroundOrder(float x, float y, float z) {
	Command c;
	c.id = CMD_ATTACK;
	c.PushParam(x); c.PushParam(y); c.PushParam(z);
	return c;
}

void TestWeapons3() {
	// ---- the stockpile: orders with their counts, cost per frame, events ----
	{
		Sim sim;
		InitWeapon3Sim(sim, 1000.0f);
		const int silo = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 0, 300.0f, 500.0f, 0);
		int ready = -1, queued = -1;
		float progress = -1.0f;
		CHECK(!sim.GetUnitStockpile(wall, ready, queued, progress));
		CHECK(!sim.GiveOrder(wall, StockpileOrder()));
		const auto queue = [&]() { CHECK(sim.GetUnitStockpile(silo, ready, queued, progress)); return queued; };
		CHECK(queue() == 0 && ready == 0 && progress == 0.0f);
		const uint64_t h0 = sim.StateHash();
		CHECK(sim.GiveOrder(silo, StockpileOrder()) && queue() == 1);
		CHECK(sim.StateHash() != h0);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_SHIFT)) && queue() == 6);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_CONTROL)) && queue() == 26);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_CONTROL | OPT_SHIFT)) && queue() == 126);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_RIGHT | OPT_CONTROL | OPT_SHIFT)) && queue() == 26);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_RIGHT | OPT_CONTROL | OPT_SHIFT)) && queue() == 0);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_SHIFT)) && sim.GiveOrder(silo, StockpileOrder(OPT_RIGHT)) && queue() == 4);
		CHECK(sim.GetUnit(silo)->queue.empty());

		// 30 frames, 10 energy and 2 metal each; the team has 1000 of both: the fourth missile never gets done
		int changes = 0, lastReady = -1;
		const float e0 = sim.GetTeam(0)->res.energy;
		for (int i = 0; i < 31; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				if (ev.type == CombatEvent::StockpileChanged) { ++changes; lastReady = ev.c; CHECK(ev.a == silo && ev.b == 0 && ev.f == float(ev.c - 1)); }
			}
		}
		CHECK(changes == 1 && lastReady == 1 && queue() == 3 && ready == 1);
		CHECK(std::fabs((e0 - sim.GetTeam(0)->res.energy) - 310.0f) < 1.0f);
		for (int i = 0; i < 300; ++i) sim.Step();
		CHECK(queue() == 1 && ready == 3 && progress > 0.2f && progress < 0.5f);
		const uint64_t h1 = sim.StateHash();
		CHECK(sim.SetUnitStockpile(silo, 3, 0.9f) && sim.StateHash() != h1);
		CHECK(sim.SetUnitStockpile(silo, -1, 5.0f) && sim.GetUnitStockpile(silo, ready, queued, progress) && ready == 3 && progress == 1.0f);

		// a launch takes one missile off; without a missile nothing is fired
		sim.SetUnitStockpile(silo, 1, 0.0f);
		sim.TakeCombatEvents();
		CHECK(sim.GiveOrder(silo, AttackGroundOrder(900.0f, 10.0f, 300.0f)));
		int fired = 0, taken = 0;
		for (int i = 0; i < 200; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				fired += (ev.type == CombatEvent::WeaponFired);
				if (ev.type == CombatEvent::StockpileChanged) { ++taken; CHECK(ev.c == 0 && ev.f == 1.0f); }
			}
			if (fired == 0) CHECK(sim.GetUnit(silo)->weapons[0].salvoLeft == 0 || taken == 1);
		}
		CHECK(taken == 1 && fired == 1 && queue() == 1 && ready == 0);
	}

	// ---- BAR's unit_stockpile_limit, stood in for ----
	{
		BarFrameGadgets frameGadgets;
		frameGadgets.Enable("unit_stockpile_limit");
		Sim sim;
		InitWeapon3Sim(sim, 0.0f);
		sim.SetGameHooks(&frameGadgets);
		const int silo = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		int ready = 0, queued = 0;
		float progress = 0.0f;
		CHECK(sim.GetUnitStockpile(silo, ready, queued, progress) && queued == 99);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_RIGHT | OPT_CONTROL)) && sim.GetUnitStockpile(silo, ready, queued, progress) && queued == 79);
		CHECK(sim.GiveOrder(silo, StockpileOrder(OPT_CONTROL | OPT_SHIFT)) && sim.GetUnitStockpile(silo, ready, queued, progress) && queued == 99);
		CHECK(sim.SetUnitStockpile(silo, 90) && sim.GiveOrder(silo, StockpileOrder(OPT_RIGHT)) && sim.GetUnitStockpile(silo, ready, queued, progress) && queued == 8);
	}

	// ---- an interceptor takes a missile aimed into its cover; not an ally's, not one aimed elsewhere ----
	for (int pass = 0; pass < 3; ++pass) {
		Sim sim;
		InitWeapon3Sim(sim);
		const int silo = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int anti = sim.CreateUnit(2, (pass == 1) ? 0 : 1, 300.0f, 1300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, (pass == 2) ? 500.0f : 1250.0f, 0);
		sim.SetUnitStockpile(silo, 1);
		sim.SetUnitStockpile(anti, 2);
		CHECK(sim.GiveOrder(silo, AttackGroundOrder(300.0f, 10.0f, (pass == 2) ? 500.0f : 1250.0f)));
		int intercepted = 0, fired = 0, nukeId = -1, blasts = 0;
		std::map<int, Vec3> at;
		const uint64_t start = sim.StateHash();
		for (int i = 0; i < 400; ++i) {
			sim.Step();
			for (const Projectile& p : sim.Projectiles()) {
				if (p.weaponDef == 31) nukeId = p.id;
				at[p.id] = p.pos;
				if (p.weaponDef == 32) CHECK(p.interceptTargetId == nukeId || p.interceptTargetId == -1);
			}
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				fired += (ev.type == CombatEvent::WeaponFired);
				blasts += (ev.type == CombatEvent::Explosion);
				if (ev.type == CombatEvent::ProjectileIntercepted) {
					++intercepted;
					CHECK((at[ev.a] - at[ev.b]).Length() > 5.0f);
					CHECK(ev.a == nukeId && ev.c == anti && ev.weaponDef == 31);
				}
			}
		}
		CHECK(start != sim.StateHash());
		int ready = 0, queued = 0;
		float progress = 0.0f;
		CHECK(sim.GetUnitStockpile(anti, ready, queued, progress));
		if (pass == 0) {
			// interceptSolo: one interceptor, one interception
			CHECK(intercepted == 1 && blasts == 2 && fired == 2 && ready == 1 && sim.GetUnit(wall)->health == 1000.0f);
		} else {
			CHECK(intercepted == 0 && fired == 1 && ready == 2 && sim.GetUnit(wall)->health < 1000.0f);
		}
		CHECK(sim.Projectiles().empty() && sim.GetUnit(anti)->weapons[0].incomingProjectileIDs.empty() && !sim.GetUnit(anti)->weapons[0].HaveTarget());
	}

	// ---- lightning: traced at once, its row lives beamTTL frames and draws its shape ----
	{
		Sim sim;
		InitWeapon3Sim(sim);
		const int zap = sim.CreateUnit(4, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		int fired = 0, rows = 0;
		bool sawDraws = false;
		for (int i = 0; i < 40 && fired == 0; ++i) {
			const uint64_t before = sim.SyncedRandomPosition();
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				if (ev.type == CombatEvent::WeaponFired) ++fired;
				if (ev.type == CombatEvent::BeamFired) CHECK(ev.a == zap && ev.c == wall);
			}
			// the bolt: a NextVector (3 or more), an id, 18 for its shape and 18 for its first update
			if (fired > 0) sawDraws = (sim.SyncedRandomPosition() - before >= 3 + 1 + 36);
		}
		CHECK(fired == 1 && sawDraws && sim.GetUnit(wall)->health == 930.0f);
		for (int i = 0; i < 6; ++i) {
			for (const Projectile& p : sim.Projectiles()) rows += (p.type == ProjectileType::Lightning);
			sim.Step();
		}
		CHECK(rows == 1 || rows == 2);
	}

	// ---- flame: grows, slides along the ground, burns out ----
	{
		Sim sim;
		InitWeapon3Sim(sim);
		const int burner = sim.CreateUnit(5, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		(void)burner;
		int fired = 0, maxAge = 0;
		float firstRadius = 0.0f, lastRadius = 0.0f;
		bool ground = true, spreads = false;
		std::map<int, int> age;
		for (int i = 0; i < 200; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) fired += (ev.type == CombatEvent::WeaponFired);
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type != ProjectileType::Flame) continue;
				maxAge = std::max(maxAge, ++age[p.id]);
				if (firstRadius == 0.0f) firstRadius = p.radius;
				lastRadius = std::max(lastRadius, p.radius);
				ground = ground && (p.pos.y >= 9.0f);
				spreads = spreads || (p.spread.SqLength() > 0.0f);
			}
		}
		CHECK(fired >= 3 && firstRadius == 2.5f && lastRadius > 8.0f && ground && spreads && maxAge <= 25);
		CHECK(sim.GetUnit(wall)->health < 1000.0f);
	}

	{
		// one puff on its own: its drift, its time, the ground
		Sim sim;
		InitWeapon3Sim(sim);
		const auto find = [&sim](int id) -> const Projectile* {
			for (const Projectile& p : sim.Projectiles()) if (p.id == id) return &p;
			return nullptr;
		};
		Sim::SpawnProjectileParams params;
		params.pos = Vec3(400.0f, 60.0f, 400.0f);
		params.speed = Vec3(5.0f, 0.0f, 0.0f);
		params.spread = Vec3(0.0f, 0.0f, 0.5f);
		params.ttl = 20;
		const int id = sim.SpawnProjectile(34, params);
		int frames = 0;
		Vec3 last;
		while (find(id) != nullptr && frames < 100) {
			last = find(id)->speed;
			sim.Step();
			++frames;
		}
		CHECK(frames == 21 || frames == 20);
		CHECK(last.x == 5.0f && std::fabs(last.z - 0.5f * float(frames - 1)) < 0.6f);
		params.pos = Vec3(400.0f, 14.0f, 400.0f);
		params.speed = Vec3(5.0f, -3.0f, 0.0f);
		params.spread = Vec3();
		const int low = sim.SpawnProjectile(34, params);
		for (int i = 0; i < 8; ++i) sim.Step();
		const Projectile* slid = find(low);
		CHECK(slid != nullptr && std::fabs(slid->speed.y) < 0.01f && slid->pos.y >= 10.0f && slid->pos.y < 11.0f);
	}

	// ---- a shield: takes shells from outside, not from inside, not its own side's; power, cost, off ----
	for (int pass = 0; pass < 4; ++pass) {
		Sim sim;
		InitWeapon3Sim(sim, (pass == 2) ? 0.0f : 100000.0f);
		const int gate = sim.CreateUnit(6, 1, 300.0f, 600.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 560.0f, 0);
		// (pass 1: the gun stands inside the sphere; pass 3: the shield is off)
		const int gun = sim.CreateUnit(7, 0, 300.0f, (pass == 1) ? 500.0f : 300.0f, 0);
		bool enabled = false;
		float power = 0.0f;
		CHECK(sim.GetUnitShieldState(gate, -1, enabled, power) && enabled && power == 250.0f);
		CHECK(!sim.GetUnitShieldState(wall, -1, enabled, power) && !sim.GetUnitShieldState(gun, 0, enabled, power));
		if (pass == 3) { const bool off = false; CHECK(sim.SetUnitShieldState(gate, 0, &off, nullptr)); }
		const uint64_t h = sim.StateHash();
		const float p0 = 251.0f;
		CHECK(sim.SetUnitShieldState(gate, -1, nullptr, &p0) && sim.StateHash() != h);
		CHECK(sim.GiveOrder(gun, [&]() { Command c; c.id = CMD_ATTACK; c.PushParam(float(wall)); return c; }()));
		int hits = 0;
		for (int i = 0; i < 100; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				if (ev.type != CombatEvent::ShieldHit) continue;
				++hits;
				CHECK(ev.a == gate && ev.b == 0 && ev.weaponDef == 36);
				CHECK(std::fabs((ev.pos - sim.GetUnit(gate)->weapons[0].weaponMuzzlePos).Length() - 150.0f) < 1.0f);
			}
		}
		CHECK(sim.GetUnitShieldState(gate, -1, enabled, power));
		const bool whole = sim.GetUnit(wall)->health == 1000.0f;
		if (pass == 0) CHECK(hits >= 2 && whole && power < 300.0f);
		if (pass == 1 || pass == 3) CHECK(hits == 0 && !whole);
		// without energy it does not regenerate: two hits of 90 leave less than 90, the third shell gets through
		if (pass == 2) {
			CHECK(hits == 2 && power == 251.0f - 180.0f);
			for (int i = 0; i < 100; ++i) sim.Step();
			CHECK(sim.GetUnit(wall)->health < 1000.0f);
		}
		if (pass == 1) CHECK(power == 300.0f || power > 300.0f - 1.01f);
	}
	{
		// the shield's own side fires out through it (and in)
		Sim sim;
		InitWeapon3Sim(sim);
		sim.CreateUnit(6, 0, 300.0f, 600.0f, 0);
		const int gun = sim.CreateUnit(7, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 560.0f, 0);
		CHECK(sim.GiveOrder(gun, [&]() { Command c; c.id = CMD_ATTACK; c.PushParam(float(wall)); return c; }()));
		int hits = 0;
		for (int i = 0; i < 100; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) hits += (ev.type == CombatEvent::ShieldHit);
		}
		CHECK(hits == 0 && sim.GetUnit(wall)->health < 1000.0f);
	}
	{
		// a recharge delay stops the regeneration
		Sim sim;
		InitWeapon3Sim(sim);
		const int gate = sim.CreateUnit(6, 1, 300.0f, 600.0f, 0);
		bool enabled = false;
		float power = 0.0f;
		CHECK(sim.SetUnitShieldRechargeDelay(gate, -1, 30));
		for (int i = 0; i < 29; ++i) sim.Step();
		CHECK(sim.GetUnitShieldState(gate, -1, enabled, power) && power == 250.0f);
		for (int i = 0; i < 11; ++i) sim.Step();
		CHECK(sim.GetUnitShieldState(gate, -1, enabled, power) && power > 258.0f && power < 262.0f);
	}

	// ---- torpedoes: under water, at something in the water ----
	{
		Sim sim;
		InitWeapon3Sim(sim, 100000.0f, -100.0f);
		const int torp = sim.CreateUnit(8, 0, 600.0f, 600.0f, 0);
		const int sub = sim.CreateUnit(9, 1, 600.0f, 850.0f, 0);
		CHECK(sim.GetUnit(sub)->underWater && sim.GetUnit(torp)->underWater);
		int fired = 0, sawTorpedo = 0;
		bool wet = true;
		for (int i = 0; i < 160; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) fired += (ev.type == CombatEvent::WeaponFired);
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type != ProjectileType::Torpedo) continue;
				++sawTorpedo;
				wet = wet && (p.pos.y < 0.0f) && (p.speedLen <= 8.5f);
			}
		}
		CHECK(fired >= 1 && sawTorpedo > 5 && wet && sim.GetUnit(sub)->health <= 2000.0f - 120.0f);
		// it turns after a target that moves on
		Sim chase;
		InitWeapon3Sim(chase, 100000.0f, -100.0f);
		chase.CreateUnit(8, 0, 600.0f, 600.0f, 0);
		const int runner = chase.CreateUnit(9, 1, 600.0f, 900.0f, 0);
		bool launched = false;
		for (int i = 0; i < 260 && chase.GetUnit(runner)->health == 2000.0f; ++i) {
			chase.Step();
			for (const Projectile& p : chase.Projectiles()) {
				if (p.type != ProjectileType::Torpedo) continue;
				if (!launched) CHECK(chase.GiveOrder(runner, Command::Move(1200.0f, -100.0f, 900.0f)));
				launched = true;
				CHECK(std::fabs(p.targetPos.x - chase.GetUnit(runner)->pos.x) < 25.0f);
			}
		}
		CHECK(launched && chase.GetUnit(runner)->health < 2000.0f);
		// nothing on dry land is a target for it
		Sim dry;
		InitWeapon3Sim(dry);
		const int launcher = dry.CreateUnit(8, 0, 600.0f, 600.0f, 0);
		dry.CreateUnit(3, 1, 600.0f, 750.0f, 0);
		for (int i = 0; i < 60; ++i) dry.Step();
		CHECK(!dry.GetUnit(launcher)->weapons[0].HaveTarget());
	}

	// ---- what blocks a submarine, a tank and a ship on the pathfinder's map ----
	{
		const Map map = Map::Flat(32, 32, -100.0f);
		GameRules rules;
		PathFinder pf;
		pf.Init(&map, &rules);
		MoveDef sub, tank, ship;
		sub.speedModClass = MoveDef::Ship; sub.isSubmarine = true; sub.followGround = false;
		ship.speedModClass = MoveDef::Ship; ship.followGround = false;
		tank.followGround = true;
		sub.xsizeh = sub.zsizeh = ship.xsizeh = ship.zsizeh = 1;
		pf.BlockSquare(5, 5, +1);
		pf.BlockSquare(6, 5, +1, true);
		CHECK(pf.BlockCount(sub, 5, 5) == 0 && pf.BlockCount(ship, 5, 5) == 1 && pf.BlockCount(tank, 5, 5) == 1);
		CHECK(pf.BlockCount(sub, 6, 5) == 1 && pf.BlockCount(ship, 6, 5) == 0 && pf.BlockCount(tank, 6, 5) == 1);
		CHECK(pf.StructureFree(sub, 5, 5) == false && pf.BlockCount(5, 5) == 1);
		pf.BlockSquare(6, 5, -1, true);
		CHECK(pf.BlockCount(sub, 6, 5) == 0 && pf.StructureFree(sub, 5, 5) && !pf.StructureFree(ship, 5, 5));
	}

	// ---- SpawnProjectile, SetUnitTarget's one-weapon form, SetUnitVelocity ----
	{
		Sim sim;
		InitWeapon3Sim(sim);
		const int zap = sim.CreateUnit(4, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		Sim::SpawnProjectileParams params;
		params.pos = Vec3(400.0f, 30.0f, 400.0f);
		params.end = Vec3(450.0f, 30.0f, 400.0f);
		params.ttl = 2;
		const int id = sim.SpawnProjectile(33, params);
		CHECK(id >= 0 && sim.Projectiles().size() == 1 && sim.Projectiles()[0].type == ProjectileType::Lightning && sim.Projectiles()[0].ownerId == -1);
		CHECK(sim.SpawnProjectile(9999, params) == -1);
		// every class a weapon can have: what its constructor takes from the parameters
		params.speed = Vec3(0.0f, 0.0f, 6.0f);
		params.tracking = 0.02f;
		params.upTime = 7;
		params.ttl = 0;
		size_t spawned = 0;
		for (const WeaponDef& wd : sim.Defs().combat.weaponDefs) {
			const int pid = sim.SpawnProjectile(wd.id, params);
			const bool none = (wd.type == WeaponType::Melee || wd.type == WeaponType::Shield || wd.type == WeaponType::Unknown);
			CHECK((pid == -1) == none);
			if (none) continue;
			++spawned;
			const Projectile& q = sim.Projectiles().back();
			CHECK(q.id == pid && q.weaponDef == wd.id);
			if (wd.type == WeaponType::StarburstLauncher) CHECK(q.type == ProjectileType::Starburst && q.uptime == 7 && q.ttl > 100 && q.maxSpeed == wd.projectileSpeed && q.maxGoodDif == Cos(0.02f * 0.6f));
			if (wd.type == WeaponType::MissileLauncher) CHECK(q.type == ProjectileType::Missile && q.maxSpeed == wd.projectileSpeed && q.speedLen == 6.0f);
			if (wd.type == WeaponType::TorpedoLauncher) CHECK(q.type == ProjectileType::Torpedo && q.tracking == 0.02f && q.maxSpeed == wd.projectileSpeed && q.nextBubble == 4);
			if (wd.type == WeaponType::LaserCannon) CHECK(q.type == ProjectileType::Laser && q.speedf == 6.0f && q.maxLength == wd.duration * 180.0f && q.intensity == wd.intensity);
			if (wd.type == WeaponType::DGun) CHECK(q.type == ProjectileType::FireBall && q.radius == wd.collisionSize);
		}
		CHECK(spawned >= 4);
		params.upTime = -1;
		for (const WeaponDef& wd : sim.Defs().combat.weaponDefs) {
			if (wd.type != WeaponType::StarburstLauncher) continue;
			sim.SpawnProjectile(wd.id, params);
			CHECK(sim.Projectiles().back().uptime == int(wd.uptime * 30.0f));
		}
		CHECK(!sim.UnitWeaponAttack(zap, 5, WeaponTarget::OfUnit(wall)) && sim.UnitWeaponAttack(zap, 0, WeaponTarget::OfUnit(wall, true)));
		CHECK(sim.GetUnit(zap)->weapons[0].currentTarget.unitId == wall);
		CHECK(sim.SetUnitVelocity(wall, Vec3(3.0f, 0.0f, 4.0f)) && sim.GetUnit(wall)->speedLen == 5.0f);
	}
}

void TestDGun() {
	// ---- the engine alone: a manual-fire weapon waits for MANUALFIRE, fires one salvo, the ball goes through ----
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		const int wall2 = sim.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(com >= 0 && wall >= 0 && wall2 >= 0);
		const Unit& u = *sim.GetUnit(com);
		CHECK(u.weapons.size() == 2 && u.weapons[1].type == WeaponType::DGun && u.weapons[1].muzzleFlareSize == 1.5f);
		CHECK(sim.GiveOrder(com, Command::FireState(FIRESTATE_HOLDFIRE)));

		// on its own the D-gun never takes a target (CWeapon::TestTarget: a
		// manual-fire weapon of a unit that can fire manually only takes
		// manual-fire targets), whatever the fire state
		CHECK(sim.GiveOrder(com, Command::FireState(FIRESTATE_FIREATWILL)));
		for (int i = 0; i < 40; ++i) sim.Step();
		CHECK(!u.weapons[1].HaveTarget() && CountFireBalls(sim) == 0);
		CHECK(u.weapons[0].HaveUnitTarget());                        // the laser does
		CHECK(sim.GetTeam(0)->res.energy == 5000.0f);
		CHECK(sim.GiveOrder(com, Command::FireState(FIRESTATE_HOLDFIRE)));
		CHECK(sim.GiveOrder(com, Command::Stop()));
		(void)sim.TakeCombatEvents();

		// MANUALFIRE on a unit: the D-gun (not the laser) gets a manual-fire
		// target, fires once, pays 500 energy, and the order is done
		CHECK(sim.GiveOrder(com, ManualFireUnit(wall)));
		int fireFrame = -1, fired = 0, fireDef = 0;
		for (int i = 0; i < 60 && fireFrame < 0; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				if (ev.type != CombatEvent::WeaponFired) continue;
				fired++; fireDef = ev.weaponDef; fireFrame = sim.Frame();
			}
		}
		CHECK(fireFrame >= 0 && fired == 1 && fireDef == 32);
		CHECK_NEAR(sim.GetTeam(0)->res.energy, 4500.0f, 1e-2f);
		CHECK(u.queue.empty());                                      // CCommandAI::WeaponFired: one salvo
		CHECK(!u.weapons[1].HaveTarget());                           // ClearTargetLock
		// (Frame() is one past the frame that fired; reload 0.9 s = 27 frames)
		CHECK(u.weapons[1].reloadStatus == (fireFrame - 1) + 27);
		CHECK(CountFireBalls(sim) == 1);
		{
			const Projectile& p = *FirstFireBall(sim);
			// CFireBallProjectile: radius = collisionSize, speed = projectile speed, its first spark
			CHECK(p.weapon && p.weaponDef == 32 && p.ownerId == com && p.radius == 10.0f && p.checkCol && !p.hitscan);
			CHECK_NEAR(p.speedLen, 10.0f, 1e-3f);
			CHECK(p.numSparks == 1 && p.sparkTtl[0] == 11);
			CHECK(p.speed.z > 9.9f);
		}
		// it kills the first wall and flies on (noExplode), kills the second,
		// stops colliding past its range and goes when its last spark has
		int framesAlive = 0, maxSparks = 0;
		bool sawNoCol = false;
		while (CountFireBalls(sim) == 1 && framesAlive < 80) {
			sim.Step();
			framesAlive++;
			if (const Projectile* p = FirstFireBall(sim)) {
				maxSparks = std::max(maxSparks, p->numSparks);
				sawNoCol = sawNoCol || !p->checkCol;
				CHECK(p->numSparks <= 12);
			}
		}
		CHECK(sim.GetUnit(wall) == nullptr || sim.GetUnit(wall)->isDead);
		CHECK(sim.GetUnit(wall2) == nullptr || sim.GetUnit(wall2)->isDead);
		// range 250 at 10 a frame: 25 frames colliding, then 11 more for the sparks
		CHECK(sawNoCol && maxSparks == 11);
		CHECK(framesAlive >= 34 && framesAlive <= 38);
		CHECK(CountFireBalls(sim) == 0);
		// the laser was never told to fire by MANUALFIRE
		CHECK(sim.GetTeam(0)->res.energy == 4500.0f);
	}

	// ---- MANUALFIRE on the ground; no energy; a unit that cannot ----
	{
		Sim sim, broke;
		InitDgunSim(sim);
		InitDgunSim(broke, 499.0f);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int poor = broke.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int bot = sim.CreateUnit(4, 0, 500.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 500.0f, 450.0f, 0);
		CHECK(sim.GiveOrder(com, Command::FireState(FIRESTATE_HOLDFIRE)));
		CHECK(sim.GiveOrder(bot, Command::FireState(FIRESTATE_HOLDFIRE)));
		// CCommandAI::AllowedCommand: canManualFire
		CHECK(!sim.GiveOrder(bot, ManualFireUnit(wall)));
		CHECK(sim.GetUnit(bot)->queue.empty());
		// outside the map: refused (IsCommandInMap)
		CHECK(!sim.GiveOrder(com, ManualFireGround(-50.0f, 10.0f, 300.0f)));

		CHECK(sim.GiveOrder(com, ManualFireGround(300.0f, 10.0f, 480.0f)));
		CHECK(sim.GetUnit(com)->weapons[1].HavePosTarget() && sim.GetUnit(com)->weapons[1].currentTarget.isManualFire);
		CHECK(!sim.GetUnit(com)->weapons[0].HaveTarget());           // the laser does not take a manual-fire target
		int fired = 0;
		Vec3 target;
		for (int i = 0; i < 60; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				if (ev.type == CombatEvent::WeaponFired) { fired++; target = ev.target; }
			}
		}
		CHECK(fired == 1 && sim.GetUnit(com)->queue.empty());
		CHECK_NEAR(target.x, 300.0f, 1e-3f);
		CHECK_NEAR(target.z, 480.0f, 1e-3f);

		CHECK(broke.GiveOrder(poor, ManualFireGround(300.0f, 10.0f, 480.0f)));
		int brokeFired = 0;
		for (int i = 0; i < 60; ++i) {
			broke.Step();
			for (const CombatEvent& ev : broke.TakeCombatEvents()) brokeFired += (ev.type == CombatEvent::WeaponFired) ? 1 : 0;
		}
		CHECK(brokeFired == 0 && CountFireBalls(broke) == 0 && broke.GetTeam(0)->res.energy == 499.0f);
		CHECK(!broke.GetUnit(poor)->queue.empty());                  // it keeps waiting for the energy
	}

	// ---- BAR's unit_dgun_behaviour (stand-in): hug the ground, explode each frame, a frame to be gone by ----
	{
		BarFrameGadgets frameGadgets;
		frameGadgets.Enable("unit_dgun_behaviour");
		Sim plain, bar;
		InitDgunSim(plain);
		InitDgunSim(bar);
		bar.SetGameHooks(&frameGadgets);
		CHECK(plain.StateHash() != bar.StateHash());
		int lifePlain = 0, lifeBar = 0, explosionsPlain = 0, explosionsBar = 0;
		bool grounded = false, groundedLevel = true;
		bool plainEvenSteps = true, plainOnGround = false;
		float plainLastZ = -1.0f;
		for (Sim* s : {&plain, &bar}) {
			const int com = s->CreateUnit(1, 0, 300.0f, 300.0f, 0);
			CHECK(s->GiveOrder(com, Command::FireState(FIRESTATE_HOLDFIRE)));
			CHECK(s->GiveOrder(com, ManualFireGround(300.0f, 10.0f, 380.0f)));
			bool seen = false;
			s->KeepFrameStartProjectiles(true);
			for (int i = 0; i < 120; ++i) {
				s->Step();
				const bool flying = (CountFireBalls(*s) == 1);
				if (!seen && !flying) { (void)s->TakeCombatEvents(); continue; }
				seen = true;
				if (!flying) break;
				for (const CombatEvent& ev : s->TakeCombatEvents()) {
					if (ev.type == CombatEvent::Explosion) (s == &bar ? explosionsBar : explosionsPlain)++;
				}
				(s == &bar ? lifeBar : lifePlain)++;
				if (s == &plain) {
					// CProjectileHandler::CheckGroundCollisions with blockPreciseCol: a
					// fireball under the ground is lifted onto it where it is (not moved
					// back along its path), so it goes on in even steps
					const Projectile& p = *FirstFireBall(*s);
					if (p.checkCol) {
						if (plainLastZ >= 0.0f) plainEvenSteps = plainEvenSteps && (std::fabs((p.pos.z - plainLastZ) - p.speed.z) < 1e-3f);
						plainLastZ = p.pos.z;
						plainOnGround = plainOnGround || (p.pos.y < 10.0f + 1e-3f);
					}
				}
				if (s == &bar) {
					// as a gadget's GameFrame left it: one elmo under the ground, level, as fast as before
					for (const Projectile& p : s->FrameStartProjectiles()) {
						if (p.type != ProjectileType::FireBall || p.speed.y != 0.0f) continue;
						grounded = true;
						groundedLevel = groundedLevel && (p.pos.y == 9.0f) && (std::fabs(p.speedLen - 10.0f) < 1e-4f) && (p.speed.z > 9.9995f);
					}
				}
			}
		}
		CHECK(grounded && groundedLevel);
		CHECK(plainOnGround && plainEvenSteps);
		// the engine's ball explodes only once it is under the ground;
		// BAR's explodes every frame, in flight and on the ground
		CHECK(explosionsBar >= lifeBar - 1 && explosionsPlain < explosionsBar);
		// BAR's is deleted when it has gone its range from the owner (25 frames
		// at most); the engine's flies its range and waits for its sparks
		CHECK(lifeBar >= 20 && lifeBar <= 26);
		CHECK(lifePlain >= 34);
	}

	// ---- BAR's rule for a commander's D-gun on a commander, and on a decoy ----
	{
		BarFrameGadgets barGadgets, decoyGadgets;
		barGadgets.Enable("unit_dgun_behaviour");
		decoyGadgets.Enable("unit_dgun_behaviour");
		Sim plain, bar, decoy;
		InitDgunSim(plain);
		InitDgunSim(bar);
		InitDgunSim(decoy);
		bar.SetGameHooks(&barGadgets);
		decoy.SetGameHooks(&decoyGadgets);
		struct Seen { int hits = 0; float firstDamage = 0.0f; bool allTheSame = true; bool stoppedAtFirstHit = false; float ballZAtFirstHit = 0.0f, ballZLater = 0.0f; };
		Seen seenPlain, seenBar, seenDecoy;
		for (Sim* s : {&plain, &bar, &decoy}) {
			Seen& seen = (s == &plain) ? seenPlain : (s == &bar) ? seenBar : seenDecoy;
			const int com = s->CreateUnit(1, 0, 300.0f, 300.0f, 0);
			const int enemy = s->CreateUnit((s == &decoy) ? 5 : 2, 1, 300.0f, 420.0f, 0);
			CHECK(s->GiveOrder(com, Command::FireState(FIRESTATE_HOLDFIRE)));
			if (s != &decoy) CHECK(s->GiveOrder(enemy, Command::FireState(FIRESTATE_HOLDFIRE)));
			CHECK(s->GiveOrder(com, ManualFireUnit(enemy)));
			(void)s->TakeCombatEvents();
			int framesAfterHit = 0;
			for (int i = 0; i < 80; ++i) {
				s->Step();
				for (const CombatEvent& ev : s->TakeCombatEvents()) {
					if (ev.type != CombatEvent::UnitDamaged || ev.a != enemy) continue;
					if (seen.hits == 0) {
						seen.firstDamage = ev.f;
						if (const Projectile* p = FirstFireBall(*s)) { seen.stoppedAtFirstHit = !p->checkCol; seen.ballZAtFirstHit = p->pos.z; }
					}
					seen.allTheSame = seen.allTheSame && (ev.f == seen.firstDamage);
					seen.hits++;
				}
				if (seen.hits > 0 && ++framesAfterHit == 4) {
					if (const Projectile* p = FirstFireBall(*s)) seen.ballZLater = p->pos.z;
				}
			}
		}
		// BAR: the weapon's plain damage for the commander's armor class (1000
		// here; 0 in BAR's own definitions), and the gadget deletes the ball:
		// it stops where it is (CFireBallProjectile::Collision() keeps it for
		// its sparks, and it goes on exploding there until they are out)
		CHECK(seenBar.hits >= 1 && seenBar.firstDamage == 1000.0f && seenBar.allTheSame);
		CHECK(seenBar.stoppedAtFirstHit && seenBar.ballZLater == seenBar.ballZAtFirstHit);
		// the engine alone: the ball flies on through the commander
		CHECK(seenPlain.hits >= 1 && !seenPlain.stoppedAtFirstHit && seenPlain.ballZLater > seenPlain.ballZAtFirstHit + 25.0f);
		// a decoy commander takes the default damage and the ball is not deleted
		CHECK(seenDecoy.hits >= 1 && seenDecoy.firstDamage == 99999.0f && !seenDecoy.stoppedAtFirstHit);
	}

	// ---- what Lua may do to a projectile in flight ----
	{
		Sim sim;
		InitDgunSim(sim);
		const int com = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		CHECK(sim.GiveOrder(com, Command::FireState(FIRESTATE_HOLDFIRE)));
		CHECK(sim.GiveOrder(com, ManualFireGround(300.0f, 10.0f, 500.0f)));
		for (int i = 0; i < 60 && CountFireBalls(sim) == 0; ++i) sim.Step();
		CHECK(CountFireBalls(sim) == 1);
		const int pid = FirstFireBall(sim)->id;
		CHECK(!sim.SetProjectilePosition(pid + 100000, Vec3()) && !sim.SetProjectileVelocity(pid + 100000, Vec3()));
		CHECK(!sim.SetProjectileCollision(pid + 100000) && !sim.DeleteProjectile(pid + 100000));
		const uint64_t h0 = sim.StateHash();
		CHECK(sim.SetProjectilePosition(pid, Vec3(310.0f, 40.0f, 320.0f)));
		CHECK(FirstFireBall(sim)->pos.x == 310.0f && FirstFireBall(sim)->pos.y == 40.0f && sim.StateHash() != h0);
		// SetVelocityAndSpeed: direction and length follow, each axis clamped to 1000
		CHECK(sim.SetProjectileVelocity(pid, Vec3(3.0f, 0.0f, 4.0f)));
		CHECK(FirstFireBall(sim)->speedLen == 5.0f && FirstFireBall(sim)->dir.x == 0.6f && FirstFireBall(sim)->dir.z == 0.8f);
		CHECK(sim.SetProjectileVelocity(pid, Vec3(5000.0f, 0.0f, 0.0f)) && FirstFireBall(sim)->speed.x == 1000.0f);
		CHECK(sim.SetProjectileVelocity(pid, Vec3(0.0f, 0.0f, 10.0f)));
		// Collision(): a fireball explodes where it is and is not deleted
		(void)sim.TakeCombatEvents();
		CHECK(sim.SetProjectileCollision(pid));
		int explosions = 0;
		Vec3 where;
		for (const CombatEvent& ev : sim.TakeCombatEvents()) if (ev.type == CombatEvent::Explosion) { explosions++; where = ev.pos; }
		CHECK(explosions == 1 && where.x == 310.0f && where.y == 40.0f);
		CHECK(!FirstFireBall(sim)->deleteMe && FirstFireBall(sim)->checkCol);
		// past its range a Collision() ends it (CWeaponProjectile::Explode:
		// CProjectile::Collision()), but CFireBallProjectile::Collision()
		// keeps it for its sparks: no longer colliding, not deleted
		CHECK(sim.SetProjectilePosition(pid, Vec3(310.0f, 40.0f, 900.0f)));
		CHECK(sim.SetProjectileCollision(pid));
		CHECK(!FirstFireBall(sim)->deleteMe && !FirstFireBall(sim)->checkCol);
		// Delete(): gone on the next update
		CHECK(sim.DeleteProjectile(pid) && FirstFireBall(sim)->deleteMe && !FirstFireBall(sim)->checkCol);
		sim.Step();
		CHECK(CountFireBalls(sim) == 0);
		// the sparks are synced state
		Sim a, b;
		InitDgunSim(a);
		InitDgunSim(b);
		for (Sim* s : {&a, &b}) {
			const int c = s->CreateUnit(1, 0, 300.0f, 300.0f, 0);
			s->GiveOrder(c, Command::FireState(FIRESTATE_HOLDFIRE));
			s->GiveOrder(c, ManualFireGround(300.0f, 10.0f, 500.0f));
			for (int i = 0; i < 60 && CountFireBalls(*s) == 0; ++i) s->Step();
		}
		CHECK(a.StateHash() == b.StateHash());
		// forceAim: the weapon's last aimed frame goes back
		const int last = a.GetUnit(0)->weapons[1].lastAimedFrame;
		CHECK(a.SetUnitWeaponState(0, 1, "forceAim", 7.0f) && a.GetUnit(0)->weapons[1].lastAimedFrame == last - 7);
		CHECK(a.StateHash() != b.StateHash());
	}

	// ---- CStarburstLauncher / CStarburstProjectile: up, turn, fly; homing when the weapon tracks ----
	{
		Sim sim, homing;
		InitDgunSim(sim);
		InitDgunSim(homing);
		const int silo = sim.CreateUnit(6, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 700.0f, 0);
		CHECK(silo >= 0 && wall >= 0 && sim.GetUnit(silo)->weapons[0].type == WeaponType::StarburstLauncher);
		auto missile = [](const Sim& s) -> const Projectile* {
			for (const Projectile& p : s.Projectiles()) if (p.type == ProjectileType::Starburst) return &p;
			return nullptr;
		};
		for (int i = 0; i < 60 && missile(sim) == nullptr; ++i) sim.Step();
		CHECK(missile(sim) != nullptr);
		if (const Projectile* p = missile(sim)) {
			// launched 2 elmos above the muzzle (1 above the unit), straight up at
			// the start velocity, and updated once in the frame it was fired
			CHECK(p->weapon && p->weaponDef == 34 && p->ownerId == silo && p->targetUnitId == wall);
			CHECK(p->dir.y == 1.0f && p->pos.x == 300.0f && p->pos.z == 300.0f);
			CHECK(p->uptime == 14 && p->speedLen == 1.5f);
			CHECK_NEAR(p->pos.y, 13.0f + 1.5f, 1e-4f);
			// ttl = min(3000, uptime + range / speed + 100), one update gone
			CHECK(p->ttl == 15 + 50 + 100 - 1);
			CHECK(p->distanceToTravel == 600.0f && p->turnToTarget && p->tracking == 0.0f && p->maxGoodDif == 1.0f);
		}
		// stage 1: straight up while uptime lasts, faster each frame up to the top speed
		int upFrames = 0;
		while (missile(sim) != nullptr && missile(sim)->uptime > 0 && upFrames < 40) {
			const float before = missile(sim)->speedLen;
			sim.Step();
			upFrames++;
			const Projectile* p = missile(sim);
			if (p == nullptr || p->uptime <= 0) break;
			CHECK(p->pos.x == 300.0f && p->pos.z == 300.0f && p->dir.y == 1.0f);
			CHECK(p->speedLen == std::min(before + 0.5f, 12.0f));
		}
		CHECK(upFrames == 14);
		// stage 2: it turns toward the target by the turn rate (no faster, and
		// not accelerating), then stage 3: locks on and flies in
		bool turned = false, locked = false;
		float travelBefore = 600.0f;
		int flight = 0;
		while (missile(sim) != nullptr && flight < 200) {
			const Projectile* p = missile(sim);
			const bool wasTurning = p->turnToTarget;
			const float speedBefore = p->speedLen;
			const Vec3 dirBefore = p->dir;
			sim.Step();
			flight++;
			p = missile(sim);
			if (p == nullptr) break;
			if (wasTurning && p->turnToTarget) {
				turned = true;
				CHECK(p->speedLen == speedBefore);
				const float turn = (p->dir - dirBefore).Length();
				CHECK(turn > 0.04f && turn < 0.05f + 1e-3f);
			}
			if (!p->turnToTarget) locked = true;
			CHECK(p->distanceToTravel < travelBefore);
			travelBefore = p->distanceToTravel;
		}
		CHECK(turned && locked && missile(sim) == nullptr);
		// it hit the wall: 200 damage
		CHECK(sim.GetUnit(wall) != nullptr && sim.GetUnit(wall)->health == 800.0f);

		// a tracking missile follows a target that moves away sideways; one
		// that does not track goes where the target was
		Sim fixed;
		InitDgunSim(fixed);
		Vec3 aimHoming, aimFixed;
		for (Sim* s : {&homing, &fixed}) {
			const int launcher = s->CreateUnit((s == &homing) ? 7 : 6, 0, 300.0f, 300.0f, 0);
			const int runner = s->CreateUnit(8, 1, 300.0f, 650.0f, 0);
			CHECK(launcher >= 0 && runner >= 0);
			for (int i = 0; i < 60 && missile(*s) == nullptr; ++i) s->Step();
			CHECK(missile(*s) != nullptr);
			const Vec3 first = (missile(*s) != nullptr) ? missile(*s)->targetPos : Vec3();
			CHECK(s->GiveOrder(runner, Command::Move(700.0f, 10.0f, 650.0f)));
			for (int i = 0; i < 40 && missile(*s) != nullptr; ++i) s->Step();
			const Projectile* p = missile(*s);
			CHECK(p != nullptr);
			if (p != nullptr) {
				(s == &homing ? aimHoming : aimFixed) = p->targetPos;
				if (s == &homing) CHECK(p->tracking == 0.05f && p->maxGoodDif < 1.0f && p->targetPos.x > first.x + 20.0f);
				if (s == &fixed) CHECK(p->targetPos.x == first.x && p->targetPos.z == first.z);
			}
		}
		CHECK(aimHoming.x > aimFixed.x + 20.0f);
	}

	// ---- the ground part of CWeapon::HaveFreeLineOfFire: a ridge between a beam weapon and its target ----
	{
		Sim open, ridge;
		for (Sim* s : {&open, &ridge}) {
			std::vector<float> corners;
			for (int z = 0; z <= 128; ++z) {
				// (the ridge: 60 elmos high across z = 392..408, between the two units)
				for (int x = 0; x <= 128; ++x) corners.push_back((s == &ridge && z >= 49 && z <= 51) ? 70.0f : 10.0f);
			}
			Map map;
			std::string mapError;
			CHECK(Map::FromCorners(128, 128, corners, map, mapError));
			DefTable defs;
			std::string error;
			CHECK(defs.LoadJsonText(kDgunDefs, error) && defs.LoadCombatDefsJsonText(kDgunCombatDefs, error));
			CHECK(s->Init(map, std::move(defs), error));
			s->SetAllyTeam(0, 0);
			s->SetAllyTeam(1, 1);
			s->AddTeam(0);
			s->AddTeam(1);
			s->SetTeamResource(0, "es", 1000000.0f);
			s->SetTeamResource(0, "e", 5000.0f);
		}
		int firedOpen = 0, firedRidge = 0;
		for (Sim* s : {&open, &ridge}) {
			const int com = s->CreateUnit(1, 0, 300.0f, 300.0f, 0);
			const int wall = s->CreateUnit(3, 1, 300.0f, 500.0f, 0);
			CHECK(com >= 0 && wall >= 0);
			CHECK(s->GiveOrder(com, Command::MoveState(MOVESTATE_HOLDPOS)));
			for (int i = 0; i < 90; ++i) {
				s->Step();
				for (const CombatEvent& ev : s->TakeCombatEvents()) (s == &open ? firedOpen : firedRidge) += (ev.type == CombatEvent::WeaponFired) ? 1 : 0;
			}
			if (s == &ridge) CHECK(s->GetUnit(wall)->health == 1000.0f);
		}
		// the laser has the wall in range in both; over open ground it fires, the ridge stops it
		CHECK(firedOpen > 0 && firedRidge == 0);
	}

	// ---- CGround::GetSmoothNormal: each normal is scaled by the x weight, then by the z weight ----
	{
		// bumpy ground, so that the four normals around a point differ
		std::vector<float> corners;
		for (int z = 0; z <= 64; ++z) {
			for (int x = 0; x <= 64; ++x) corners.push_back(10.0f + 0.37f * float((x * 7 + z * 13) % 11) + 0.05f * float(x) * float(z % 5));
		}
		Map map;
		std::string mapError;
		CHECK(Map::FromCorners(64, 64, corners, map, mapError));
		int differ = 0, checked = 0;
		for (int i = 0; i < 400; ++i) {
			const float x = 40.0f + 1.37f * float(i), z = 60.0f + 0.91f * float(i);
			const float fxs = x / float(SQUARE_SIZE), fzs = z / float(SQUARE_SIZE);
			const int sx = std::clamp(int(std::floor(fxs)), 1, map.mapx - 2), sz = std::clamp(int(std::floor(fzs)), 1, map.mapy - 2);
			const float dx = fxs - float(sx), dz = fzs - float(sz);
			int sx2, sz2; float fx, fz;
			if (dz > 0.5f) { sz2 = sz + 1; fz = dz - 0.5f; } else { sz2 = sz - 1; fz = 0.5f - dz; }
			if (dx > 0.5f) { sx2 = sx + 1; fx = dx - 0.5f; } else { sx2 = sx - 1; fx = 0.5f - dx; }
			const float ifz = 1.0f - fz, ifx = 1.0f - fx;
			const Vec3 twice = ((map.normal[size_t(sz) * map.mapx + sx] * ifx * ifz) + (map.normal[size_t(sz) * map.mapx + sx2] * fx * ifz)
			                    + (map.normal[size_t(sz2) * map.mapx + sx] * ifx * fz) + (map.normal[size_t(sz2) * map.mapx + sx2] * fx * fz)).Normalized();
			const Vec3 once = ((map.normal[size_t(sz) * map.mapx + sx] * (ifx * ifz)) + (map.normal[size_t(sz) * map.mapx + sx2] * (fx * ifz))
			                   + (map.normal[size_t(sz2) * map.mapx + sx] * (ifx * fz)) + (map.normal[size_t(sz2) * map.mapx + sx2] * (fx * fz))).Normalized();
			const Vec3 got = map.SmoothNormal(x, z);
			CHECK(got.x == twice.x && got.y == twice.y && got.z == twice.z);
			checked++;
			differ += (once.x != twice.x || once.y != twice.y || once.z != twice.z) ? 1 : 0;
		}
		// (the test means something: the two ways of scaling round differently somewhere)
		CHECK(checked == 400 && differ > 0);
	}
}

// The exact profile answers a unit script's GET WEAPON_RELOADSTATE and its
// five siblings as Recoil's CUnitScript::GetUnitVal does (XP-8: the scavenger
// boss's AimWeapon3 waits for its reload with it); the default profile keeps
// answering -1, as before. A negative weapon number sets the value and
// answers the old one.
void TestRecoilExactWeaponValues() {
	{
		Sim sim;
		InitWeaponSim(sim);
		sim.SetScriptLibrary(std::make_shared<ScriptLibrary>());
		const int u = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		CHECK(u >= 0);
		CUnitScript* s = sim.UnitScript(u);
		CHECK(s != nullptr);
		if (s == nullptr) return;
		CHECK(sim.SetUnitWeaponState(u, 0, "reloadFrame", 77.0f));
		const Weapon& w = sim.GetUnit(u)->weapons[0];
		const int range = int(w.range * float(COBSCALE));
		const int reloadTime = w.reloadTime;
		const int accuracy = int(w.accuracyError * float(COBSCALE)), spray = int(w.sprayAngle * float(COBSCALE));
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADSTATE, 1, 0, 0, 0)) == (77));
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADTIME, 1, 0, 0, 0)) == (reloadTime));
		CHECK((s->GetUnitVal(cobval::WEAPON_RANGE, 1, 0, 0, 0)) == (range));
		CHECK((s->GetUnitVal(cobval::WEAPON_PROJECTILE_SPEED, 1, 0, 0, 0)) == (int(w.projectileSpeed * float(COBSCALE))));
		// a weapon the unit does not have
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADSTATE, 2, 0, 0, 0)) == (-1));
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADSTATE, 0, 0, 0, 0)) == (-1));
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADSTATE, -2, 9, 0, 0)) == (-1));
		// set: the old value back, the new one in the weapon
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADSTATE, -1, 123, 0, 0)) == (77));
		CHECK((sim.GetUnit(u)->weapons[0].reloadStatus) == (123));
		CHECK((s->GetUnitVal(cobval::WEAPON_RELOADTIME, -1, 45, 0, 0)) == (reloadTime));
		CHECK((sim.GetUnit(u)->weapons[0].reloadTime) == (45));
		CHECK((s->GetUnitVal(cobval::WEAPON_ACCURACY, -1, COBSCALE / 4, 0, 0)) == (accuracy));
		CHECK(sim.GetUnit(u)->weapons[0].accuracyError == 0.25f);
		CHECK((s->GetUnitVal(cobval::WEAPON_SPRAY, -1, COBSCALE / 8, 0, 0)) == (spray));
		CHECK(sim.GetUnit(u)->weapons[0].sprayAngle == 0.125f);
		CHECK((s->GetUnitVal(cobval::WEAPON_RANGE, -1, 200 * COBSCALE, 0, 0)) == (range));
		CHECK_NEAR(sim.GetUnit(u)->weapons[0].range, 200.0f, 1e-3);
	}
}

// A new ground unit's goal is where it stands, height and all (AMoveType's
// constructor).
void TestRecoilExactFirstGoal() {
	Sim sim;
	std::string error;
	CHECK(sim.Init(Map::Flat(128, 128, 30.0f), LoadTestDefs(), error));
	const int id = sim.CreateUnit(2, 0, 96.0f, 496.0f, 0, &error);
	CHECK(id >= 0);
	if (id < 0) return;
	const Unit* u = sim.GetUnit(id);
	CHECK(u->mover.goalPos.Same(u->pos));
	CHECK(u->pos.y > 1.0f);
}

// A floating structure in water sits at its waterline: Recoil moves it there
// by the difference (CStaticMoveType::SlowUpdate's relative Move), which for
// waterline 0 leaves its height +0.

void TestRecoilExactStaticFloat() {
	const char* defsJson = R"({
  "schema": "barsim.defs.v1",
  "unitDefs": [{"id": 1, "name": "floater", "health": 400, "xsize": 4, "zsize": 4, "floatOnWater": true, "waterline": 0}]
})";
	Sim sim;
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(defsJson, error));
	CHECK(sim.Init(Map::Flat(64, 64, -20.0f), std::move(defs), error));
	const int u = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(u >= 0);
	if (u < 0) return;
	for (int f = 0; f < 40; ++f) sim.Step();
	const float y = sim.GetUnit(u)->pos.y;
	CHECK(y == 0.0f && !std::signbit(y));
}

// XP-10: CUnit::PostInit moves what floats and is in water to its waterline
// (Move(UpVector * (max(ground, -waterline) - pos.y), true)) also for a unit
// put on the ground, at creation (wpn_torpedo's armtl, given on the sea floor)
void TestRecoilExactFloatPostInit() {
	const char* defsJson = R"({
  "schema": "barsim.defs.v1",
  "unitDefs": [{"id": 1, "name": "floater", "health": 400, "xsize": 4, "zsize": 4, "floatOnWater": true, "waterline": 0}]
})";
	Sim sim;
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(defsJson, error));
	CHECK(sim.Init(Map::Flat(64, 64, -20.0f), std::move(defs), error));
	const int u = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
	CHECK(u >= 0);
	if (u >= 0) CHECK(sim.GetUnit(u)->pos.y == 0.0f);
}

void TestWeapons() {
	// ---- a beam: target search on the slow update, aim, salvo of beam frames, reload ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(tower >= 0 && wall >= 0);
		const Weapon& w = sim.GetUnit(tower)->weapons[0];
		// CWeaponLoader::InitWeapon and CBeamLaser::Init
		CHECK(w.weaponNum == 0 && w.type == WeaponType::BeamLaser);
		CHECK(w.reloadTime == 30 && w.salvoSize == 3 && w.salvoDelay == 0);
		CHECK_NEAR(w.salvoDamageMult, 1.0f / 3.0f, 1e-6f);
		CHECK(w.range == 300.0f && w.fastAutoRetargeting && sim.GetUnit(tower)->ws.maxRange == 300.0f);
		CHECK(!w.HaveTarget());

		// nothing happens before the unit's slow update finds the target
		int firstFireFrame = -1, salvoFrames = 0;
		int beamsAlive = 0, maxBeamsAlive = 0;
		WeaponEventCount total;
		const uint64_t r0 = sim.SyncedRandomPosition();
		for (int i = 0; i < 20 && firstFireFrame < 0; ++i) {
			sim.Step();
			const WeaponEventCount c = CountWeaponEvents(sim);
			if (c.fired > 0) {
				firstFireFrame = sim.Frame();
				total = c;
			}
		}
		CHECK(firstFireFrame >= 0 && firstFireFrame <= 16);
		CHECK(w.HaveUnitTarget() && w.currentTarget.unitId == wall && !w.currentTarget.isUserTarget);
		CHECK(w.angleGood);
		// one beam frame so far: one WeaponFired, one BeamFired that names the wall, one explosion
		CHECK(total.fired == 1 && total.beams == 1 && total.explosions == 1 && total.lastBeamHitUnit == wall);
		CHECK(total.lastFireWeaponDef == 21);
		// the muzzle is one elmo above the unit (no script: CWeapon's default), the beam goes +z
		CHECK_NEAR(total.lastFirePos.y, 11.0f, 1e-3f);
		CHECK(total.lastFireDir.z > 0.99f);
		CHECK(w.reloadStatus == firstFireFrame + 30 && w.salvoLeft == 2);
		// a beam frame's damage: damage * (1 - length / (2 * range)) / salvo size;
		// the beam ends on the wall's hit sphere (radius 16 around its midpoint, 15 up)
		const float len = 200.0f - 16.0f;
		const float perFrame = 90.0f * (1.0f - len / 600.0f) / 3.0f;
		CHECK_NEAR(sim.GetUnit(wall)->health, 1000.0f - perFrame, 0.5f);
		// the beam is a projectile row with the engine's weapon definition id that lives beamTTL frames
		CHECK(sim.Projectiles().size() == 1);
		{
			const Projectile& p = sim.Projectiles()[0];
			CHECK(p.type == ProjectileType::BeamLaser && p.weapon && p.hitscan && !p.checkCol);
			// (created with TTL 2, and updated once in the frame it was fired)
			CHECK(p.weaponDef == 21 && p.ownerId == tower && p.targetUnitId == wall && p.ttl == 1);
			CHECK_NEAR(p.speed.z, len, 1.5f);          // "speed" of a beam: end - start
			CHECK_NEAR(p.targetPos.z, 500.0f - 16.0f, 1.0f);
		}
		// the salvo: two more beam frames on the next two frames, then nothing until the reload is over
		for (int i = 0; i < 29; ++i) {
			sim.Step();
			const WeaponEventCount c = CountWeaponEvents(sim);
			if (c.beams > 0) salvoFrames++;
			total.fired += c.fired; total.beams += c.beams;
			beamsAlive = int(sim.Projectiles().size());
			maxBeamsAlive = std::max(maxBeamsAlive, beamsAlive);
		}
		CHECK(salvoFrames == 2 && total.beams == 3 && total.fired == 3);
		CHECK(maxBeamsAlive == 2 && beamsAlive == 0);      // TTL 2: at most two rows at once
		CHECK_NEAR(sim.GetUnit(wall)->health, 1000.0f - 3.0f * perFrame, 1.5f);
		// the next salvo starts exactly one reload after the first
		sim.Step();
		{
			const WeaponEventCount c = CountWeaponEvents(sim);
			CHECK(c.beams == 1 && sim.Frame() == firstFireFrame + 30);
		}
		// the stream: per salvo one vector (salvo error), per beam frame one vector (spray) and one id
		CHECK(sim.SyncedRandomPosition() > r0);
		// the shot cost energy (10 per salvo, twice so far)
		CHECK_NEAR(sim.GetTeam(0)->res.energy, 100000.0f - 20.0f, 1e-2f);
	}

	// ---- what stops a weapon: fire state, no energy, range, an ally in the way, STOP ----
	{
		Sim hold, broke, far, blocked, open;
		for (Sim* s : {&hold, &broke, &far, &blocked, &open}) InitWeaponSim(*s, s == &broke ? 0.0f : 100000.0f);
		auto run = [](Sim& s, int frames) { int fired = 0; for (int i = 0; i < frames; ++i) { s.Step(); fired += CountWeaponEvents(s).fired; } return fired; };

		// hold fire given before the enemy is known: no target, no shot; fire at will: shots
		const int ht = hold.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		CHECK(hold.GiveOrder(ht, Command::FireState(FIRESTATE_HOLDFIRE)));
		const int hw = hold.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(run(hold, 40) == 0 && !hold.GetUnit(ht)->weapons[0].HaveTarget());
		CHECK(hold.GetUnit(hw)->health == 1000.0f);
		CHECK(hold.GiveOrder(ht, Command::FireState(FIRESTATE_FIREATWILL)));
		CHECK(run(hold, 40) > 0 && hold.GetUnit(ht)->weapons[0].currentTarget.unitId == hw);
		// CMD_FIRE_STATE only sets a number: a weapon keeps the target it has
		CHECK(hold.GiveOrder(ht, Command::FireState(FIRESTATE_HOLDFIRE)));
		CHECK(run(hold, 40) > 0 && hold.GetUnit(ht)->weapons[0].HaveTarget());
		// STOP drops it (CCommandAI::ExecuteStop), and on hold fire nothing picks a new one
		CHECK(hold.GiveOrder(ht, Command::Stop()));
		CHECK(!hold.GetUnit(ht)->weapons[0].HaveTarget());
		const float healthAfterStop = hold.GetUnit(hw)->health;
		CHECK(run(hold, 40) == 0 && hold.GetUnit(hw)->health == healthAfterStop);

		// no energy: a target, an aim, no shot
		const int bt = broke.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int bw = broke.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(run(broke, 40) == 0 && broke.GetUnit(bt)->weapons[0].HaveTarget() && broke.GetUnit(bw)->health == 1000.0f);
		// (the check for enough resources comes first: a shot that cannot be paid is not even asked for, so nothing is pulled)
		CHECK(broke.GetTeam(0)->resPull.energy == 0.0f && broke.GetTeam(0)->resPrevPull.energy == 0.0f);

		// out of range (range 300): never a target
		const int ft = far.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		far.CreateUnit(3, 1, 300.0f, 640.0f, 0);
		CHECK(run(far, 40) == 0 && !far.GetUnit(ft)->weapons[0].HaveTarget());

		// an ally in the line of fire (avoidFriendly): no target; without it: shots
		const int kt = blocked.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		blocked.CreateUnit(3, 0, 300.0f, 400.0f, 0);
		const int kw = blocked.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(run(blocked, 40) == 0 && !blocked.GetUnit(kt)->weapons[0].HaveTarget() && blocked.GetUnit(kw)->health == 1000.0f);
		open.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		open.CreateUnit(3, 0, 340.0f, 400.0f, 0);      // beside the line
		const int ow = open.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(run(open, 40) > 0 && open.GetUnit(ow)->health < 1000.0f);
	}

	// ---- TraceRay: the nearest thing on a ray, the bits that leave things out, the ground ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int tower = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int ally = sim.CreateUnit(3, 0, 300.0f, 400.0f, 0);
		const int foe = sim.CreateUnit(3, 1, 300.0f, 700.0f, 0);     // five quads away along the ray
		const Vec3 from(300.0f, 25.0f, 300.0f), dir(0.0f, 0.0f, 1.0f);
		int hu = -1, hf = -1;
		// everything scanned: the ally is nearer (its sphere, radius 16, around (300, 25, 400))
		CHECK_NEAR(sim.TraceRayFrom(tower, from, dir, 600.0f, 0, &hu, &hf), 84.0f, 0.1f);
		CHECK(hu == ally && hf == -1);
		// allies left out: the enemy, through the quads between
		CHECK_NEAR(sim.TraceRayFrom(tower, from, dir, 600.0f, COLLISION_NOFRIENDLIES, &hu, &hf), 384.0f, 0.1f);
		CHECK(hu == foe);
		// enemies and allies left out, or too short a ray: nothing, the full length
		CHECK(sim.TraceRayFrom(tower, from, dir, 600.0f, COLLISION_NOFRIENDLIES | COLLISION_NOENEMIES, &hu, &hf) == 600.0f && hu == -1);
		CHECK(sim.TraceRayFrom(tower, from, dir, 50.0f, 0, &hu, &hf) == 50.0f && hu == -1);
		// a ray that passes beside both
		CHECK(sim.TraceRayFrom(tower, Vec3(330.0f, 25.0f, 300.0f), dir, 600.0f, 0, &hu, &hf) == 600.0f && hu == -1);
		// down into the ground (height 10): 15 elmos along a ray that drops 0.6 per elmo is 25
		const Vec3 down = Vec3(0.8f, -0.6f, 0.0f);
		CHECK_NEAR(sim.TraceRayFrom(tower, from, down, 600.0f, COLLISION_NOUNITS | COLLISION_NOFEATURES, &hu, &hf), 25.0f, 0.5f);
		CHECK(hu == -1 && hf == -1);
		// with the ground bit set the ground is not there
		CHECK(sim.TraceRayFrom(tower, from, down, 600.0f, COLLISION_NOUNITS | COLLISION_NOFEATURES | COLLISION_NOGROUND, &hu, &hf) == 600.0f);
		// a diagonal ray crosses quads in both directions and still finds the enemy
		const Vec3 diagFrom(100.0f, 25.0f, 500.0f);
		const Vec3 diag = (Vec3(300.0f, 25.0f, 700.0f) - diagFrom).Normalized();
		CHECK(sim.TraceRayFrom(tower, diagFrom, diag, 600.0f, 0, &hu, &hf) < 300.0f && hu == foe);
	}

	// ---- a Cannon and the ATTACK order: walk into range, turn, shell, kill; craters ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int bot = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 700.0f, 300.0f, 0);       // 400 away: out of range 250, to the east
		CHECK(sim.GiveOrder(bot, Command::FireState(FIRESTATE_HOLDFIRE)));
		const Weapon& w = sim.GetUnit(bot)->weapons[0];
		CHECK(w.type == WeaponType::Cannon && w.reloadTime == 60);
		CHECK_NEAR(w.gravity, -0.12f, 1e-6f);
		// CCannon::UpdateRange: the range the shell's speed gives (8 * 8 / 0.12 = 533) is cut to the definition's 250
		CHECK_NEAR(w.rangeBoostFactor, 250.0f / (64.0f / 0.12f), 1e-3f);
		CHECK(w.heightBoostFactor > 1.0f);

		// an order on something that is not there, and on the ground off the map, is refused
		Command bad; bad.id = CMD_ATTACK; bad.PushParam(12345.0f);
		CHECK(!sim.GiveOrder(bot, bad));
		Command attack; attack.id = CMD_ATTACK; attack.PushParam(float(wall));
		CHECK(sim.GiveOrder(bot, attack));
		CHECK(sim.GetUnit(bot)->cai.orderTarget == wall && sim.GetUnit(bot)->ws.curTarget.unitId == wall && sim.GetUnit(bot)->ws.curTarget.isUserTarget);

		int firstFire = -1, shells = 0, explosions = 0;
		Vec3 firePos, fireDir;
		bool sawShell = false;
		float shellApex = 0.0f;
		float distWhenTaken = -1.0f, distBefore = -1.0f;
		for (int i = 0; i < 1000 && sim.GetUnit(wall) != nullptr && !sim.GetUnit(wall)->isDead; ++i) {
			const float distNow = 700.0f - sim.GetUnit(bot)->pos.x;
			sim.Step();
			if (distWhenTaken < 0.0f && sim.GetUnit(bot)->weapons[0].HaveTarget()) { distWhenTaken = 700.0f - sim.GetUnit(bot)->pos.x; distBefore = distNow; }
			const WeaponEventCount c = CountWeaponEvents(sim);
			if (c.fired > 0 && firstFire < 0) { firstFire = sim.Frame(); firePos = c.lastFirePos; fireDir = c.lastFireDir; }
			shells += c.fired;
			explosions += c.explosions;
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type != ProjectileType::Explosive) continue;
				sawShell = true;
				shellApex = std::max(shellApex, p.pos.y);
				CHECK(p.weaponDef == 22 && p.ownerId == bot && p.myGravity == -0.12f && p.targetUnitId == wall);
			}
		}
		CHECK(firstFire > 0 && sawShell);
		// CWeapon::Update takes the unit's ordered target every frame, not only on the
		// slow update: the weapon has it on the first frame the wall is in reach
		// (a frame's walk is 2 elmos; a slow update is 15 frames, 30 elmos, apart)
		// (in reach: 243 elmos, the range of 250 less what the weapon's height takes off)
		if (!(distWhenTaken > 241.0f)) std::printf("cannon: target taken at %f (the frame before: %f)\n", distWhenTaken, distBefore);
		CHECK(distWhenTaken > 241.0f && distBefore - distWhenTaken > 0.5f && distBefore - distWhenTaken <= 2.1f);
		// it walked east until the wall was in reach and stopped there, facing it
		const Unit* b = sim.GetUnit(bot);
		CHECK(b->pos.x > 400.0f && b->pos.x < 700.0f - 16.0f);
		CHECK(700.0f - b->pos.x <= 250.0f + 16.0f);
		CHECK(b->frontdir.x > 0.95f);
		// the shell left along +x, upwards (a low arc), and rose above the muzzle
		CHECK(fireDir.x > 0.9f && fireDir.y > 0.0f && fireDir.y < 0.5f);
		CHECK(shellApex > firePos.y + 1.0f);
		// ten shells of 100 kill 1000 health; the order ends with its target
		if (!(shells >= 10 && shells <= 12)) std::printf("cannon: shells %d explosions %d wall health %f bot x %f\n", shells, explosions, sim.GetUnit(wall) ? sim.GetUnit(wall)->health : -1.0f, b->pos.x);
		CHECK(shells >= 10 && shells <= 12 && explosions >= 10);
		CHECK(sim.GetUnit(wall) == nullptr || sim.GetUnit(wall)->isDead);
		for (int i = 0; i < 40; ++i) { sim.Step(); explosions += CountWeaponEvents(sim).explosions; }
		// a shell explodes once and is gone (CWeaponProjectile::Explode ends in CProjectile::Collision)
		CHECK(explosions == shells);
		for (const Projectile& p : sim.Projectiles()) CHECK(p.type != ProjectileType::Explosive);
		CHECK(sim.GetUnit(bot)->queue.empty() && sim.GetUnit(bot)->ws.curTarget.type == WeaponTarget::None);
		CHECK(!sim.GetUnit(bot)->weapons[0].HaveTarget());

		// ATTACK on the ground: shells land there and dig (craterMult 1)
		(void)sim.TakeCombatEvents();
		Command ground; ground.id = CMD_ATTACK; ground.PushParam(b->pos.x); ground.PushParam(10.0f); ground.PushParam(b->pos.z + 150.0f);
		const Vec3 spot(b->pos.x, 10.0f, b->pos.z + 150.0f);
		CHECK(sim.GiveOrder(bot, ground));
		int groundShells = 0, craters = 0;
		for (int i = 0; i < 200; ++i) {
			sim.Step();
			const WeaponEventCount c = CountWeaponEvents(sim);
			groundShells += c.fired;
			craters += c.craters;
		}
		CHECK(groundShells >= 2 && craters >= 1);
		CHECK(sim.GetUnit(bot)->weapons[0].HavePosTarget());
		CHECK(sim.GetMap().HeightReal(spot.x, spot.z) < 10.0f - 0.05f);
		// STOP: the weapon lets go, no more shells
		CHECK(sim.GiveOrder(bot, Command::Stop()));
		CHECK(!sim.GetUnit(bot)->weapons[0].HaveTarget() && sim.GetUnit(bot)->ws.curTarget.type == WeaponTarget::None);
		groundShells = 0;
		for (int i = 0; i < 150; ++i) { sim.Step(); groundShells += CountWeaponEvents(sim).fired; }
		CHECK(groundShells == 0);
	}

	// ---- the attack order an idle unit gives itself, and hold position ----
	{
		Sim roam, holdpos, holdfire;
		InitWeaponSim(roam);
		InitWeaponSim(holdpos);
		InitWeaponSim(holdfire);
		const int fb = holdfire.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		CHECK(holdfire.GiveOrder(fb, Command::FireState(FIRESTATE_HOLDFIRE)));
		const int fwall = holdfire.CreateUnit(3, 1, 300.0f, 600.0f, 0);
		// an enemy tower that shoots it (the order a unit gives itself when it is attacked is refused on hold fire too)
		holdfire.SetTeamResource(1, "es", 1000000.0f);
		holdfire.SetTeamResource(1, "e", 100000.0f);
		holdfire.CreateUnit(1, 1, 500.0f, 300.0f, 0);
		// 300 away: outside the gun's range (250), inside what a maneuvering unit looks at (range + 200)
		const int rb = roam.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const int rw = roam.CreateUnit(3, 1, 300.0f, 600.0f, 0);
		const int hb = holdpos.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const int hwall = holdpos.CreateUnit(3, 1, 300.0f, 600.0f, 0);
		CHECK(holdpos.GiveOrder(hb, Command::MoveState(MOVESTATE_HOLDPOS)));
		bool sawInternalAttack = false;
		float holdFireHealth = 400.0f, holdFireZ = 300.0f;
		for (int i = 0; i < 300; ++i) {
			roam.Step();
			holdpos.Step();
			holdfire.Step();
			// hold fire: CMobileCAI::GenerateAttackCmd gives no order
			if (holdfire.GetUnit(fb) != nullptr) {
				CHECK(holdfire.GetUnit(fb)->queue.empty());
				holdFireHealth = holdfire.GetUnit(fb)->health;
				holdFireZ = holdfire.GetUnit(fb)->pos.z;
			}
			const Unit* u = roam.GetUnit(rb);
			if (!u->queue.empty() && u->queue.front().id == CMD_ATTACK && u->queue.front().IsInternalOrder()) {
				sawInternalAttack = true;
				CHECK(u->cai.tempOrder && int(u->queue.front().params[0]) == rw);
			}
		}
		CHECK(sawInternalAttack);
		CHECK(roam.GetUnit(rb)->pos.z > 310.0f);                    // it closed in
		CHECK(roam.GetUnit(rw)->health < 1000.0f);                  // and fired
		CHECK(holdpos.GetUnit(hb)->pos.z < 301.0f);                 // hold position: it stays
		CHECK(holdpos.GetUnit(hwall)->health == 1000.0f);           // and what it cannot reach is left alone
		CHECK(holdFireHealth < 400.0f);                              // it was shot at
		CHECK(holdFireZ < 301.0f && holdfire.GetUnit(fwall)->health == 1000.0f);
	}

	// ---- a burst with spray (BAR's armpw): three shells per salvo, each with its own draw ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int pw = sim.CreateUnit(8, 0, 300.0f, 300.0f, 0);
		sim.CreateUnit(3, 1, 300.0f, 440.0f, 0);
		const Weapon& w = sim.GetUnit(pw)->weapons[0];
		CHECK(w.salvoSize == 3 && w.salvoDelay == 3 && w.reloadTime == 9 && w.ttl == 12);
		std::vector<int> fireFrames;
		std::set<int> ids;
		for (int i = 0; i < 60 && fireFrames.size() < 6; ++i) {
			sim.Step();
			if (CountWeaponEvents(sim).fired > 0) fireFrames.push_back(sim.Frame());
			for (const Projectile& p : sim.Projectiles()) if (p.type == ProjectileType::Explosive) ids.insert(p.id);
		}
		CHECK(fireFrames.size() == 6);
		// shots of a salvo are salvoDelay apart; the next salvo starts when the reload (9) and the salvo allow
		if (fireFrames.size() == 6) {
			CHECK(fireFrames[1] - fireFrames[0] == 3 && fireFrames[2] - fireFrames[1] == 3);
			CHECK(fireFrames[3] - fireFrames[0] == 9);
		}
		CHECK(ids.size() >= 3);
	}

	// ---- a LaserCannon bolt and a homing missile ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int lb = sim.CreateUnit(4, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 450.0f, 0);
		// CLaserCannon::UpdateRange: 200 is a whole number of frames of flight at 20 a frame
		CHECK(sim.GetUnit(lb)->weapons[0].range == 200.0f);
		bool sawBolt = false;
		int fired = 0;
		for (int i = 0; i < 60; ++i) {
			sim.Step();
			fired += CountWeaponEvents(sim).fired;
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type != ProjectileType::Laser) continue;
				sawBolt = true;
				CHECK(p.weaponDef == 23);
				CHECK_NEAR(p.speedf, 20.0f, 1e-3f);
			}
		}
		CHECK(sawBolt && fired >= 1);
		CHECK_NEAR(sim.GetUnit(wall)->health, 1000.0f - 50.0f * float(fired), 50.5f);
		CHECK(sim.GetUnit(wall)->health <= 950.0f);

		Sim chase;
		InitWeaponSim(chase);
		chase.CreateUnit(5, 0, 300.0f, 300.0f, 0);
		const int runner = chase.CreateUnit(7, 1, 500.0f, 480.0f, 0);
		CHECK(chase.GiveOrder(runner, Command::Move(100.0f, 10.0f, 480.0f)));      // across the launcher's front
		bool sawMissile = false, turned = false;
		Vec3 firstDir;
		std::map<int, Vec3> lastDir;
		int smallTurns = 0;
		for (int i = 0; i < 200; ++i) {
			chase.Step();
			(void)chase.TakeCombatEvents();
			for (const Projectile& p : chase.Projectiles()) {
				if (p.type != ProjectileType::Missile) continue;
				if (!sawMissile) firstDir = p.dir;
				sawMissile = true;
				CHECK(p.weaponDef == 24 && p.targetUnitId == runner);
				if (Fabs(p.dir.x - firstDir.x) > 0.2f) turned = true;       // it follows the runner
				// (turnRate 0.06 a frame: the heading creeps round, it does not jump)
				const auto it = lastDir.find(p.id);
				if (it != lastDir.end()) {
					const float step = (p.dir - it->second).Length();
					if (step > 1e-4f && step < 0.07f) ++smallTurns;
				}
				lastDir[p.id] = p.dir;
			}
		}
		CHECK(sawMissile && turned);
		CHECK(smallTurns >= 10);

		// a missile that can only turn 0.01 a frame cannot keep up with the runner: every frame it turns
		// by just that (CMissileProjectile::Update, the branch that adds turnRate along the difference)
		Sim lazy;
		InitWeaponSim(lazy);
		lazy.CreateUnit(9, 0, 300.0f, 300.0f, 0);
		const int lazyRunner = lazy.CreateUnit(7, 1, 500.0f, 480.0f, 0);
		CHECK(lazy.GiveOrder(lazyRunner, Command::Move(100.0f, 10.0f, 480.0f)));
		std::map<int, Vec3> lazyDir;
		int rateTurns = 0;
		for (int i = 0; i < 200; ++i) {
			lazy.Step();
			(void)lazy.TakeCombatEvents();
			for (const Projectile& p : lazy.Projectiles()) {
				if (p.type != ProjectileType::Missile) continue;
				const auto it = lazyDir.find(p.id);
				if (it != lazyDir.end()) {
					const float step = (p.dir - it->second).Length();
					CHECK(step < 0.0105f);
					if (step > 0.009f) ++rateTurns;
				}
				lazyDir[p.id] = p.dir;
			}
		}
		CHECK(rateTurns >= 10);
		CHECK(chase.GetUnit(runner)->health < 5000.0f);
	}

	// ---- a Rifle (SIM-WEAP; it was the class not ported here): a ray at once, damage, no projectile ----
	{
		Sim sim;
		InitWeaponSim(sim, 100000.0f, nullptr, true);
		const int fl = sim.CreateUnit(6, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(3, 1, 300.0f, 420.0f, 0);
		int fired = 0;
		for (int i = 0; i < 80; ++i) { sim.Step(); fired += CountWeaponEvents(sim).fired; }
		const Weapon& w = sim.GetUnit(fl)->weapons[0];
		CHECK(w.type == WeaponType::Rifle && w.HaveUnitTarget() && w.currentTarget.unitId == wall);
		CHECK(w.unportedSalvos == 0 && fired >= 2 && sim.GetUnit(wall)->health < 1000.0f);
		CHECK(sim.Projectiles().empty());
	}

	// ---- the two BAR weapon gadgets, weapon state by key, death of a target ----
	{
		BarFrameGadgets frameGadgets;
		frameGadgets.Enable("unit_preaim");
		frameGadgets.Enable("unit_continuous_aim");
		Sim plain, bar;
		InitWeaponSim(plain);
		InitWeaponSim(bar);
		bar.SetGameHooks(&frameGadgets);
		const int pt = plain.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int bt = bar.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int bpw = bar.CreateUnit(8, 0, 500.0f, 300.0f, 0);
		// unit_preaim: max(20, range / 10); unit_continuous_aim: armpw re-aims every 2 frames, the rest every 15
		CHECK(plain.GetUnit(pt)->weapons[0].autoTargetRangeBoost == 0.0f && plain.GetUnit(pt)->weapons[0].reaimTime == 15);
		CHECK(bar.GetUnit(bt)->weapons[0].autoTargetRangeBoost == 30.0f && bar.GetUnit(bt)->weapons[0].reaimTime == 15);
		CHECK(bar.GetUnit(bpw)->weapons[0].autoTargetRangeBoost == 20.0f && bar.GetUnit(bpw)->weapons[0].reaimTime == 2);
		// with the boost a target just outside the range is picked (and aimed at) but not fired on
		const int nearWall = bar.CreateUnit(3, 1, 300.0f, 620.0f, 0);      // 320 away, range 300, boost 30
		const int plainWall = plain.CreateUnit(3, 1, 300.0f, 620.0f, 0);
		int fired = 0;
		for (int i = 0; i < 40; ++i) { plain.Step(); bar.Step(); fired += CountWeaponEvents(bar).fired + CountWeaponEvents(plain).fired; }
		CHECK(fired == 0);
		CHECK(bar.GetUnit(bt)->weapons[0].currentTarget.unitId == nearWall && !plain.GetUnit(pt)->weapons[0].HaveTarget());
		(void)plainWall;

		// Spring.GetUnitWeaponState / SetUnitWeaponState
		float v = -1.0f;
		CHECK(bar.GetUnitWeaponState(bt, 0, "range", v) && v == 300.0f);
		CHECK(bar.GetUnitWeaponState(bt, 0, "reloadTime", v) && v == 1.0f);
		CHECK(bar.SetUnitWeaponState(bt, 0, "reaimTime", 5.0f) && bar.GetUnit(bt)->weapons[0].reaimTime == 5);
		CHECK(bar.SetUnitWeaponState(bt, 0, "range", 400.0f) && bar.GetUnit(bt)->weapons[0].range == 400.0f);
		CHECK(!bar.SetUnitWeaponState(bt, 3, "range", 400.0f) && !bar.SetUnitWeaponState(bt, 0, "nosuchkey", 1.0f));
		CHECK(!bar.GetUnitWeaponState(12345, 0, "range", v));
		// with the longer range the wall is fired on; when it dies the weapon lets go of it
		fired = 0;
		for (int i = 0; i < 800 && bar.GetUnit(nearWall) != nullptr; ++i) { bar.Step(); fired += CountWeaponEvents(bar).fired; }
		CHECK(fired > 0 && bar.GetUnit(nearWall) == nullptr);
		CHECK(!bar.GetUnit(bt)->weapons[0].HaveTarget());
		// experience from the kill shortens the reload (BAR's expReloadScale)
		CHECK(bar.GetUnit(bt)->ws.reloadSpeed > 1.0f);
	}

	// ---- a unit's midpoint and aim point are carried along, not recomputed (CSolidObject::Move) ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int bot = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const Unit* u = sim.GetUnit(bot);
		CHECK(u->cs.midPos.y == u->pos.y + 15.0f * u->updir.y && u->cs.midAimSyncPos.Same(u->pos));
		CHECK(sim.GiveOrder(bot, Command::Move(600.0f, 10.0f, 380.0f)));
		for (int i = 0; i < 120; ++i) sim.Step();
		u = sim.GetUnit(bot);
		CHECK(u->pos.x > 320.0f && u->cs.midAimSyncPos.Same(u->pos));
		CHECK(sim.GetUnitMidPos(bot).Same(u->cs.midPos));
		CHECK_NEAR(u->cs.midPos.x, u->pos.x, 1e-3f);
		CHECK_NEAR(u->cs.midPos.y, u->pos.y + 15.0f, 1e-3f);
	}

	// ---- the salvo's error, a shell's time to live, braking ----
	{
		// UpdateFire draws one error vector per salvo (accuracy): no two salvos leave alike
		Sim spread;
		InitWeaponSim(spread);
		const int sb = spread.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		spread.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		CHECK(spread.SetUnitWeaponState(sb, 0, "accuracy", 0.05f));
		std::vector<Vec3> dirs;
		const uint64_t drawsBefore = spread.SyncedRandomPosition();
		for (int i = 0; i < 400 && dirs.size() < 3; ++i) {
			spread.Step();
			const WeaponEventCount c = CountWeaponEvents(spread);
			if (c.fired > 0) dirs.push_back(c.lastFireDir);
		}
		CHECK(dirs.size() == 3);
		if (dirs.size() == 3) {
			CHECK(!dirs[0].Same(dirs[1]) && !dirs[1].Same(dirs[2]) && !dirs[0].Same(dirs[2]));
			for (const Vec3& d : dirs) CHECK(d.z > 0.8f);
		}
		CHECK(spread.SyncedRandomPosition() > drawsBefore);

		// a shell with a flight time (BAR's EMG: 12 frames) bursts in the air when the time is up:
		// with the range stretched past 12 frames of flight (240 elmos) it never reaches the wall
		Sim shortLived;
		InitWeaponSim(shortLived);
		const int pw = shortLived.CreateUnit(8, 0, 300.0f, 300.0f, 0);
		const int farWall = shortLived.CreateUnit(3, 1, 300.0f, 620.0f, 0);
		CHECK(shortLived.SetUnitWeaponState(pw, 0, "range", 400.0f));
		int fired = 0, explosions = 0, maxAlive = 0;
		for (int i = 0; i < 120; ++i) {
			shortLived.Step();
			const WeaponEventCount c = CountWeaponEvents(shortLived);
			fired += c.fired;
			explosions += c.explosions;
			for (const Projectile& p : shortLived.Projectiles()) {
				if (p.type != ProjectileType::Explosive) continue;
				CHECK(p.ttl >= 0 && p.ttl < 12);
				CHECK(p.pos.z < 300.0f + 12.0f * 20.0f + 1.0f);
			}
			maxAlive = std::max(maxAlive, int(shortLived.Projectiles().size()));
		}
		CHECK(fired >= 6 && explosions >= fired - 6 && maxAlive > 0);
		CHECK(shortLived.GetUnit(farWall)->health == 1000.0f);

		// braking: GMTDefaultPathController::GetDeltaSpeed is mix(acc, -dec, 1) = acc + (-dec - acc),
		// which in floats is not always -dec (0.12 and 0.4 here: one unit in the last place off)
		const float acc = 0.12f, dec = 0.4f;
		const float mixed = acc + (-dec - acc) * 1.0f;
		CHECK(mixed != -dec);
		Sim brake;
		InitWeaponSim(brake);
		const int runner = brake.CreateUnit(7, 0, 300.0f, 300.0f, 0);       // maxAcc 0.5, maxDec 0.4
		const float racc = 0.5f, rdec = 0.4f;
		const float rmixed = racc + (-rdec - racc) * 1.0f;
		CHECK(brake.GiveOrder(runner, Command::Move(300.0f, 10.0f, 900.0f)));
		for (int i = 0; i < 60; ++i) brake.Step();
		CHECK(brake.GetUnit(runner)->speedLen > 2.5f);
		CHECK(brake.GiveOrder(runner, Command::Stop()));
		int braked = 0, telling = 0;
		for (int i = 0; i < 12; ++i) {
			const float before = brake.GetUnit(runner)->speedLen;
			brake.Step();
			const Unit* u = brake.GetUnit(runner);
			if (before > rdec + 0.05f) {
				const float withMix = (u->frontdir * (before + rmixed)).Length();
				const float withDec = (u->frontdir * (before - rdec)).Length();
				CHECK(u->speedLen == withMix);
				if (withMix != withDec) ++telling;
				++braked;
			}
		}
		CHECK(braked >= 5 && telling >= 1);
	}

	// ---- all of it is in the state hash; two runs are identical ----
	{
		auto build = [](Sim& s) {
			InitWeaponSim(s);
			s.CreateUnit(1, 0, 300.0f, 300.0f, 0);
			s.CreateUnit(3, 1, 300.0f, 500.0f, 0);
			s.CreateUnit(2, 0, 500.0f, 300.0f, 0);
			s.CreateUnit(3, 1, 500.0f, 480.0f, 0);
		};
		Sim a, b, c;
		build(a); build(b); build(c);
		bool same = true;
		for (int i = 0; i < 200; ++i) {
			a.Step(); b.Step();
			same = same && (a.StateHash() == b.StateHash());
		}
		CHECK(same);
		std::printf("weapons: final state hash %016llx over 200 frames\n", static_cast<unsigned long long>(a.StateHash()));
		// a weapon's reload, its target, its aim, a unit's ordered target and a projectile each change the hash
		const uint64_t h0 = c.StateHash();
		CHECK(c.SetUnitWeaponState(0, 0, "reloadState", 77.0f) && c.StateHash() != h0);
		CHECK(c.SetUnitWeaponState(0, 0, "reloadState", 0.0f) && c.StateHash() == h0);
		CHECK(c.SetUnitWeaponState(0, 0, "aimReady", 1.0f) && c.StateHash() != h0);
		CHECK(c.SetUnitWeaponState(0, 0, "aimReady", 0.0f) && c.StateHash() == h0);
		CHECK(c.SetUnitWeaponState(0, 0, "autoTargetRangeBoost", 12.0f) && c.StateHash() != h0);
		CHECK(c.SetUnitWeaponState(0, 0, "autoTargetRangeBoost", 0.0f) && c.StateHash() == h0);
		CHECK(c.UnitAttackGround(0, Vec3(300.0f, 10.0f, 450.0f), true) && c.StateHash() != h0);
		const uint64_t h1 = c.StateHash();
		CHECK(c.UnitDropCurrentAttackTarget(0) && c.StateHash() != h1);
	}
}

// ---- line of sight, radar, cloak (los_map.cpp, los_handler.cpp, unit_los.cpp, cloak.cpp) ----

// The economy test units with made-up sensors: the bot sees 300 elmos, the
// "gen" is a radar tower, the "jammer" jams, the "solar" is a targeting
// facility, the "estor" is a stealthy structure that sees nothing.
void InitLosSim(Sim& sim, Map map, bool enable = true) {
	std::string error;
	CHECK(sim.Init(std::move(map), LoadEcoDefs(), error));
	SensorDef bot; bot.losRadius = 300.0f; bot.airLosRadius = 450.0f; bot.losHeight = bot.radarHeight = 20.0f; bot.canCloak = true; bot.decloakDistance = 60.0f;
	SensorDef radar; radar.losRadius = 200.0f; radar.airLosRadius = 300.0f; radar.radarRadius = 800; radar.losHeight = radar.radarHeight = 50.0f;
	SensorDef jammer; jammer.losRadius = 100.0f; jammer.airLosRadius = 150.0f; jammer.jammerRadius = 300;
	SensorDef targ; targ.losRadius = 100.0f; targ.airLosRadius = 150.0f; targ.targfac = true;
	SensorDef stealthy; stealthy.stealth = true;
	sim.SetSensorDef(1, bot);
	sim.SetSensorDef(14, radar);
	sim.SetSensorDef(13, jammer);
	sim.SetSensorDef(10, targ);
	sim.SetSensorDef(15, stealthy);
	if (enable) {
		LosConfig config;
		config.losMipLevel = 3; config.airMipLevel = 4; config.radarMipLevel = 3;   // BAR's
		config.numAllyTeams = 2;
		CHECK(sim.EnableLos(config));
		CHECK(!sim.EnableLos(config));
	}
}

#include "test_air.inc"   // aircraft
#include "test_transfer.inc"   // units changing hands, capture, what Lua sets
#include "test_lockstep.inc"   // the wire format, orders over it, sessions
#include "test_mutations.inc"  // what earlier mutation checks found untested
#include "test_mutations2.inc" // and the rest of them
#include "test_command_engine_rules.inc" // single rules of Recoil's
#include "test_state_hash.inc" // the state hash, its versions, every field of it
#include "test_weapons_lane_w.inc" // SIM-WEAP: Recoil weapon features BAR does not use
#include "test_sim_full_rules.inc" // Recoil rules BAR never switches on (SIM-FULL lane R)
#include "test_lane_move.inc"  // lane M: Recoil movement and transport features BAR does not use

void TestLineOfSight() {
	constexpr unsigned ALL = LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR;
	// --- CLosMap / ILosType on their own: the ray cast against a wall, shared
	// instances, the cache, and sight redone 2 seconds after the terrain changed
	{
		std::vector<float> center(64 * 64, 10.0f);
		std::array<std::vector<float>, 6> mips;
		for (int z = 0; z < 64; ++z) for (int x = 24; x < 28; ++x) center[size_t(z * 64 + x)] = 100.0f;
		UpdateMipHeightmaps(center, mips, 64, 64, 0, 0, 63, 63);
		CHECK(mips[0].size() == 32 * 32 && mips[5].size() == 1);
		CHECK(mips[0][size_t(16 * 32 + 12)] == 100.0f && mips[0][size_t(16 * 32 + 11)] == 10.0f);
		CHECK(mips[1][size_t(8 * 16 + 6)] == 100.0f && mips[1][size_t(8 * 16 + 5)] == 10.0f);
		ILosType lt;
		lt.Init(1, ILosType::LOS_TYPE_LOS, 64, 64, 1, &center, &mips[0]);
		CHECK(lt.sizeX == 32 && lt.mipDiv == 16 && lt.algoType == ILosType::LOS_ALGO_RAYCAST);
		const auto at = [&](int sx, int sz) { return lt.InSight(Vec3(float(sx * 16 + 8), 0.0f, float(sz * 16 + 8)), 0); };
		int a = -1, b = -1;
		lt.UpdateUnit(a, 0, 0, 8, 28.0f, 8, 16);
		CHECK(a >= 0 && !at(9, 16));                    // nothing until the type's Update
		lt.Update(0);
		CHECK(at(8, 16) && at(9, 16) && at(11, 16) && at(0, 16) && at(8, 8) && at(8, 24));
		CHECK(at(12, 16));                              // the wall's face
		CHECK(!at(13, 16) && !at(14, 16) && !at(16, 16));   // behind it
		CHECK(!at(17, 16) && !at(8, 25) && !at(8, 7));  // outside the radius
		CHECK(at(2, 11) && !at(1, 11) && at(6, 8) && !at(5, 8));   // the circle's rim
		int seen = 0;
		for (const uint16_t v : lt.losMaps[0].GetLosMap()) seen += (v != 0);
		CHECK(seen == 183);
		// a second unit with the same square, radius and height shares the instance
		lt.UpdateUnit(b, 0, 0, 8, 28.0f, 8, 16);
		CHECK(b == a && lt.NumInstances() == 1);
		lt.Update(1);
		CHECK(lt.losMaps[0].At(9, 16) == 1);            // one instance: counted once
		lt.RemoveUnit(b, false, 1);
		lt.Update(2);
		CHECK(b == -1 && at(9, 16));
		// a different height is a different instance; a unit below the ground sees nothing
		int c = -1;
		lt.UpdateUnit(c, 0, 0, 8, 4.0f, 8, 16);
		lt.Update(3);
		CHECK(c != a && lt.NumInstances() == 2 && lt.losMaps[0].At(8, 16) == 1 && lt.losMaps[0].At(9, 16) == 1);
		lt.RemoveUnit(c, false, 3);
		lt.Update(4);
		// the wall comes down: the instance keeps its old squares for 60 frames
		for (int z = 0; z < 64; ++z) for (int x = 24; x < 28; ++x) center[size_t(z * 64 + x)] = 10.0f;
		UpdateMipHeightmaps(center, mips, 64, 64, 23, 0, 28, 63);
		CHECK(mips[0][size_t(16 * 32 + 12)] == 10.0f);
		lt.UpdateHeightMapSynced(24, 0, 28, 64, 10);
		for (int f = 10; f <= 70; ++f) lt.Update(f);
		CHECK(!at(14, 16));
		lt.Update(71);
		CHECK(at(13, 16) && at(14, 16) && at(16, 16) && !at(17, 16));
		// the unit leaves: the instance is cached; coming back reactivates it
		int old = a;
		lt.RemoveUnit(a, false, 72);
		lt.Update(72);
		CHECK(!at(9, 16) && lt.NumInstances() == 1);    // (cached; the unused one went when the terrain under it changed)
		lt.UpdateUnit(a, 0, 0, 8, 28.0f, 8, 16);
		CHECK(a == old);
		lt.Update(73);
		CHECK(at(9, 16) && at(16, 16));
		// a dead unit's sight lingers 45 frames
		lt.RemoveUnit(a, true, 100);
		for (int f = 100; f <= 145; ++f) lt.Update(f);
		CHECK(at(9, 16));
		lt.Update(146);
		CHECK(!at(9, 16));
		// the height-blind kind fills a circle whatever the terrain
		ILosType air;
		air.Init(1, ILosType::LOS_TYPE_AIRLOS, 64, 64, 2, &center, &mips[0]);
		int d = -1;
		air.UpdateUnit(d, 1, 1, 3, 0.0f, 1, 1);
		air.Update(0);
		CHECK(air.InSight(Vec3(24.0f, 0.0f, 24.0f), 1) && air.InSight(Vec3(72.0f, 0.0f, 24.0f), 1) && !air.InSight(Vec3(88.0f, 0.0f, 24.0f), 1));
		CHECK(!air.InSight(Vec3(24.0f, 0.0f, 24.0f), 0) && air.InSight(Vec3(-50.0f, 0.0f, 24.0f), 1));   // (positions clamp to the map)
		// CReadMap's partial update: a level is redone only where the rectangle spans a block
		center[size_t(4 * 64 + 4)] = 410.0f;
		UpdateMipHeightmaps(center, mips, 64, 64, 4, 4, 4, 5);
		CHECK(mips[0][size_t(2 * 32 + 2)] == 10.0f);
		// walls on all four sides: every ray of every quadrant is cast
		std::vector<float> yard(64 * 64, 10.0f);
		for (int z = 0; z < 64; ++z) for (int x = 0; x < 64; ++x) {
			const int dx = std::abs(x / 2 - 16), dz = std::abs(z / 2 - 16);
			if (std::max(dx, dz) == 4) yard[size_t(z * 64 + x)] = 100.0f;
		}
		std::array<std::vector<float>, 6> yardMips;
		UpdateMipHeightmaps(yard, yardMips, 64, 64, 0, 0, 63, 63);
		ILosType box;
		box.Init(1, ILosType::LOS_TYPE_LOS, 64, 64, 1, &yard, &yardMips[0]);
		int e = -1;
		box.UpdateUnit(e, 0, 0, 8, 28.0f, 16, 16);
		box.Update(0);
		int inside = 0, outside = 0;
		for (int z = 0; z < 32; ++z) for (int x = 0; x < 32; ++x) {
			if (box.losMaps[0].At(x, z) == 0) continue;
			if (std::max(std::abs(x - 16), std::abs(z - 16)) <= 4) ++inside; else ++outside;
		}
		CHECK(inside == 81 && outside == 0);
		UpdateMipHeightmaps(center, mips, 64, 64, 4, 4, 5, 5);
		CHECK(mips[0][size_t(2 * 32 + 2)] == 110.0f);
	}
	// --- without EnableLos: everything is in sight, nothing is hashed
	{
		Sim off, plain;
		InitLosSim(off, Map::Flat(256, 256, 10.0f), false);
		std::string error;
		CHECK(plain.Init(Map::Flat(256, 256, 10.0f), LoadEcoDefs(), error));
		for (Sim* s : {&off, &plain}) {
			s->CreateUnit(1, 0, 500.0f, 500.0f, 0);
			s->CreateUnit(15, 1, 1900.0f, 1900.0f, 0);
			StepFrames(*s, 20);
		}
		CHECK(off.StateHash() == plain.StateHash() && !off.LosEnabled());
		CHECK(off.UnitLosStatus(*off.GetUnit(1), 0) == ALL && off.UnitVisibleTo(0, *off.GetUnit(1)));
		CHECK(off.IsPosInLos(Vec3(1900.0f, 10.0f, 1900.0f), 0) && off.IsPosInRadar(Vec3(1900.0f, 10.0f, 1900.0f), 0));
		CHECK(off.TakeLosEvents().empty() && !off.SetGlobalLos(0, true));
		CHECK(off.UnitErrorVector(*off.GetUnit(1), 0).Length() == 0.0f);
	}
	// --- sight on flat ground: Recoil's schedule, events, memory, a dead unit's lingering sight
	{
		Sim sim;
		InitLosSim(sim, Map::Flat(256, 256, 10.0f));
		const int a = sim.CreateUnit(1, 0, 500.0f, 500.0f, 0);
		const int b = sim.CreateUnit(15, 1, 700.0f, 500.0f, 0);
		const int c = sim.CreateUnit(15, 1, 1500.0f, 500.0f, 0);
		const auto st = [&](int unit, int at) { return sim.UnitLosStatus(*sim.GetUnit(unit), at); };
		CHECK(st(a, 0) == 255u && st(b, 1) == 255u && st(b, 0) == 0u && st(a, 1) == 0u);
		CHECK(sim.GetUnit(a)->los.losRadius == 300 && sim.GetUnit(a)->los.airLosRadius == 450);
		sim.Step();
		// frame 0: the states were computed before the maps had anything on them
		CHECK(st(b, 0) == 0u && sim.TakeLosEvents().empty());
		CHECK(sim.IsPosInLos(Vec3(720.0f, 10.0f, 500.0f), 0) && !sim.IsPosInLos(Vec3(780.0f, 10.0f, 500.0f), 0));
		CHECK(!sim.IsPosInLos(Vec3(720.0f, 10.0f, 500.0f), 1) && !sim.IsPosInLos(Vec3(720.0f, 10.0f, 500.0f), 7));
		CHECK(sim.IsPosInAirLos(Vec3(780.0f, 10.0f, 500.0f), 0) && !sim.IsPosInAirLos(Vec3(900.0f, 10.0f, 500.0f), 0));
		sim.Step();
		CHECK(st(b, 0) == ALL && st(c, 0) == 0u && st(a, 1) == 0u);
		CHECK(sim.UnitVisibleTo(0, *sim.GetUnit(b)) && !sim.UnitVisibleTo(0, *sim.GetUnit(c)) && sim.UnitVisibleTo(1, *sim.GetUnit(c)));
		std::vector<LosEvent> ev = sim.TakeLosEvents();
		CHECK(ev.size() == 2 && ev[0].type == LosEvent::EnteredLos && ev[1].type == LosEvent::EnteredRadar);
		CHECK(ev.size() == 2 && ev[0].unit == b && ev[0].allyTeam == 0 && ev[0].frame == 1 && ev[1].frame == 1);
		// what a client reads: the fog grid, its revision, a unit as the ally team knows it
		std::vector<uint8_t> grid;
		int gw = 0, gh = 0, sq = 0;
		CHECK(sim.LosGridSize(gw, gh, sq) && gw == 32 && gh == 32 && sq == 64);
		CHECK(sim.GetLosGrid(0, grid, gw, gh) && grid.size() == 32 * 32 && !sim.GetLosGrid(9, grid, gw, gh));
		CHECK((grid[7 * 32 + 7] & Sim::LOS_GRID_LOS) && (grid[7 * 32 + 11] & Sim::LOS_GRID_LOS) && !(grid[7 * 32 + 12] & Sim::LOS_GRID_LOS));
		CHECK((grid[7 * 32 + 12] & Sim::LOS_GRID_AIRLOS) && !(grid[7 * 32 + 20] & Sim::LOS_GRID_AIRLOS) && !(grid[7 * 32 + 7] & Sim::LOS_GRID_RADAR));
		const uint32_t gridRev = sim.LosGridRevision(0);
		Sim::UnitVisibility vis;
		CHECK(sim.GetUnitVisibility(b, 0, vis) && vis.inLos && vis.typed && !vis.ghost && vis.pos.x == sim.GetUnitMidPos(b).x);
		CHECK(sim.GetUnitVisibility(c, 0, vis) && !vis.inLos && !vis.inRadar && !vis.typed && vis.pos.x != sim.GetUnitMidPos(c).x);
		CHECK(sim.GetUnitVisibility(c, 1, vis) && vis.inLos && vis.pos.x == sim.GetUnitMidPos(c).x && !sim.GetUnitVisibility(999, 0, vis));
		// in sight: no error; the hash sees a unit's sensor flags
		CHECK(sim.UnitErrorVector(*sim.GetUnit(b), 0).Length() == 0.0f);
		const uint64_t h0 = sim.StateHash();
		CHECK(sim.SetUnitStealth(c, false) && sim.StateHash() != h0);
		CHECK(sim.SetUnitStealth(c, true) && sim.StateHash() == h0);
		// the bot walks off: seen before, nothing more
		CHECK(sim.GiveOrder(a, Command::Move(100.0f, 0.0f, 500.0f)));
		int lostFrame = -1;
		for (int i = 0; i < 400 && lostFrame < 0; ++i) {
			sim.Step();
			if (st(b, 0) != ALL) lostFrame = sim.Frame();
		}
		CHECK(lostFrame > 0 && st(b, 0) == unsigned(LOS_PREVLOS));
		CHECK(sim.LosGridRevision(0) != gridRev && sim.LosGridRevision(1) == 0);
		CHECK(sim.GetUnitVisibility(b, 0, vis) && !vis.inLos && vis.prevLos && !vis.typed);
		ev = sim.TakeLosEvents();
		CHECK(ev.size() == 2 && ev[0].type == LosEvent::LeftLos && ev[1].type == LosEvent::LeftRadar && ev[1].frame == lostFrame);
		// out of sight and off the radar: the error is twice the base size, unless it left a ghost
		const Vec3 pe = sim.GetUnit(b)->posErrorVector;
		CHECK(pe.Length() > 0.0f);
		CHECK(sim.UnitErrorVector(*sim.GetUnit(b), 0).x == pe.x * 96.0f * 2.0f);
		CHECK(sim.SetUnitLeavesGhost(b, true) && sim.UnitErrorVector(*sim.GetUnit(b), 0).Length() == 0.0f);
		CHECK(sim.SetUnitLeavesGhost(b, false));
		bool bit = false;
		CHECK(sim.SetUnitPosErrorParams(b, nullptr, nullptr, nullptr, 0, &bit) && sim.UnitErrorVector(*sim.GetUnit(b), 0).Length() == 0.0f);
		// the bot dies where it stands: its sight stays 45 frames
		StepFrames(sim, 300);
		const Vec3 near = sim.GetUnit(a)->pos + Vec3(60.0f, 0.0f, 0.0f);
		CHECK(sim.IsPosInLos(near, 0));
		CHECK(sim.KillUnit(a));
		StepFrames(sim, 40);
		CHECK(sim.GetUnit(a) == nullptr && sim.IsPosInLos(near, 0));
		StepFrames(sim, 10);
		CHECK(!sim.IsPosInLos(near, 0));
		// two runs, one hash
		Sim again;
		InitLosSim(again, Map::Flat(256, 256, 10.0f));
		again.CreateUnit(1, 0, 500.0f, 500.0f, 0);
		again.CreateUnit(15, 1, 700.0f, 500.0f, 0);
		again.CreateUnit(15, 1, 1500.0f, 500.0f, 0);
		StepFrames(again, 2);
		CHECK(again.StateHash() == h0);
	}
	// --- terrain: a ridge hides what stands behind it from LOS and radar, not from air LOS
	{
		std::vector<float> corners(257 * 257, 10.0f);
		for (int z = 0; z <= 256; ++z) for (int x = 88; x <= 96; ++x) corners[size_t(z) * 257 + x] = 150.0f;
		Map map;
		std::string error;
		CHECK(Map::FromCorners(256, 256, std::move(corners), map, error));
		Sim sim;
		InitLosSim(sim, std::move(map));
		SensorDef tall; tall.losRadius = 600.0f; tall.airLosRadius = 900.0f; tall.losHeight = tall.radarHeight = 400.0f;
		sim.SetSensorDef(16, tall);
		const int radar = sim.CreateUnit(14, 0, 500.0f, 500.0f, 0);
		const int behind = sim.CreateUnit(1, 1, 900.0f, 500.0f, 0);
		const int before = sim.CreateUnit(1, 1, 600.0f, 700.0f, 0);
		StepFrames(sim, 3);
		const auto st = [&](int unit, int at) { return sim.UnitLosStatus(*sim.GetUnit(unit), at); };
		CHECK(st(behind, 0) == 0u);                     // radar is ray cast too
		CHECK(st(before, 0) == unsigned(LOS_INRADAR));
		CHECK(sim.IsPosInRadar(Vec3(600.0f, 10.0f, 500.0f), 0) && !sim.IsPosInRadar(Vec3(900.0f, 10.0f, 500.0f), 0));
		CHECK(!sim.IsPosInRadar(Vec3(1200.0f, 10.0f, 500.0f), 0));
		// a tall one looks over the ridge
		const int tower = sim.CreateUnit(16, 0, 500.0f, 600.0f, 0);
		StepFrames(sim, 3);
		CHECK(st(behind, 0) == ALL && sim.IsPosInLos(Vec3(900.0f, 10.0f, 500.0f), 0));
		CHECK(sim.GetUnit(radar) != nullptr && sim.GetUnit(tower) != nullptr);
	}
	// --- radar, jammer, stealth, targeting facility, masks, global LOS, cloak
	{
		Sim sim;
		InitLosSim(sim, Map::Flat(256, 256, 10.0f));
		CHECK(sim.SetTeamResource(0, "e", 1000.0f) && sim.AddTeam(1) && sim.SetTeamResource(1, "e", 1000000.0f));
		const int radar = sim.CreateUnit(14, 0, 500.0f, 500.0f, 0);
		const int bot = sim.CreateUnit(1, 1, 1000.0f, 500.0f, 0);
		const int stealthy = sim.CreateUnit(15, 1, 1000.0f, 600.0f, 0);
		const auto st = [&](int unit, int at) { return sim.UnitLosStatus(*sim.GetUnit(unit), at); };
		StepFrames(sim, 2);
		CHECK(st(bot, 0) == unsigned(LOS_INRADAR) && st(stealthy, 0) == 0u && st(radar, 1) == 0u);
		std::vector<LosEvent> ev = sim.TakeLosEvents();
		CHECK(ev.size() == 1 && ev[0].type == LosEvent::EnteredRadar && ev[0].unit == bot);
		CHECK(sim.IsPosInRadar(Vec3(1000.0f, 10.0f, 500.0f), 0) && !sim.IsPosInRadar(Vec3(1400.0f, 10.0f, 500.0f), 0));
		CHECK(sim.IsUnitInRadar(*sim.GetUnit(bot), 0) && !sim.IsUnitInLos(*sim.GetUnit(bot), 0) && !sim.IsUnitInRadar(*sim.GetUnit(stealthy), 0));
		// on radar: where the ally team thinks it is, by its radar error size
		const Vec3 pe = sim.GetUnit(bot)->posErrorVector;
		CHECK(sim.GetAllyTeamRadarErrorSize(0) == 96.0f && sim.UnitErrorVector(*sim.GetUnit(bot), 0).x == pe.x * 96.0f);
		CHECK(sim.UnitErrorVector(*sim.GetUnit(bot), 1).Length() == 0.0f);          // its own side knows
		// a targeting facility halves it while it is on
		const int targ = sim.CreateUnit(10, 0, 300.0f, 300.0f, 0);
		CHECK(sim.GetAllyTeamRadarErrorSize(0) == 48.0f && sim.GetAllyTeamRadarErrorSize(1) == 96.0f);
		CHECK(sim.UnitErrorVector(*sim.GetUnit(bot), 0).x == pe.x * 48.0f);
		CHECK(sim.GiveOrder(targ, Command::OnOff(false)) && sim.GetAllyTeamRadarErrorSize(0) == 96.0f);
		CHECK(sim.GiveOrder(targ, Command::OnOff(true)) && sim.GetAllyTeamRadarErrorSize(0) == 48.0f);
		CHECK(sim.DestroyUnit(targ) && sim.GetAllyTeamRadarErrorSize(0) == 96.0f);
		// a jammer takes its own side's units off the enemy's radar; switched off it shows itself
		const int jam = sim.CreateUnit(13, 1, 1100.0f, 500.0f, 0);
		StepFrames(sim, 2);
		CHECK(st(bot, 0) == 0u && st(jam, 0) == 0u);
		CHECK(sim.IsPosInJammer(Vec3(1000.0f, 10.0f, 500.0f), 1) && !sim.IsPosInJammer(Vec3(1000.0f, 10.0f, 500.0f), 0));
		CHECK(sim.IsUnitInJammer(*sim.GetUnit(bot), 0) && !sim.IsUnitInJammer(*sim.GetUnit(bot), 1));
		// (the jammer itself was on the radar for the frame before its own cover existed)
		ev = sim.TakeLosEvents();
		CHECK(ev.size() == 3 && ev[0].type == LosEvent::EnteredRadar && ev[0].unit == jam && ev[1].type == LosEvent::LeftRadar && ev[2].type == LosEvent::LeftRadar);
		CHECK(ev.size() == 3 && ev[1].unit == bot && ev[2].unit == jam && ev[1].frame == ev[0].frame + 1);
		CHECK(sim.GiveOrder(jam, Command::OnOff(false)));
		StepFrames(sim, 2);
		CHECK(st(bot, 0) == unsigned(LOS_INRADAR) && st(jam, 0) == unsigned(LOS_INRADAR));
		// a switched-off radar sees nothing (its sight stays)
		CHECK(sim.DestroyUnit(jam));
		// stealth, by Lua
		CHECK(sim.SetUnitStealth(bot, true));
		sim.Step();
		CHECK(st(bot, 0) == 0u);
		CHECK(sim.SetUnitStealth(bot, false));
		sim.Step();
		CHECK(st(bot, 0) == unsigned(LOS_INRADAR));
		// a masked bit is Lua's to set: the engine leaves it alone
		CHECK(sim.SetUnitLosMask(stealthy, 0, LOS_INRADAR) && sim.SetUnitLosState(stealthy, 0, LOS_INRADAR));
		StepFrames(sim, 3);
		CHECK(st(stealthy, 0) == unsigned((LOS_INRADAR << 4) | LOS_INRADAR));
		CHECK(sim.SetUnitLosMask(stealthy, 0, 0) && st(stealthy, 0) == 0u);
		// sensor radius by Lua
		int radius = 100;
		CHECK(sim.SetUnitSensorRadius(radar, ILosType::LOS_TYPE_RADAR, radius) && radius == 100 && sim.GetUnitSensorRadius(radar, ILosType::LOS_TYPE_RADAR) == 100);
		StepFrames(sim, 2);
		CHECK(st(bot, 0) == 0u);
		radius = 100000;
		CHECK(sim.SetUnitSensorRadius(radar, ILosType::LOS_TYPE_RADAR, radius) && radius == MAX_UNIT_SENSOR_RADIUS);
		radius = 800;
		CHECK(sim.SetUnitSensorRadius(radar, ILosType::LOS_TYPE_RADAR, radius));
		StepFrames(sim, 2);
		CHECK(st(bot, 0) == unsigned(LOS_INRADAR));
		sim.TakeLosEvents();
		// global LOS: everything not cloaked, stealthy or not
		CHECK(sim.SetGlobalLos(0, true) && sim.GetGlobalLos(0) && !sim.GetGlobalLos(1) && !sim.SetGlobalLos(5, true));
		sim.Step();
		CHECK(st(bot, 0) == ALL && st(stealthy, 0) == ALL);
		// cloak: wanted now, cloaked at the unit's next slow update; out of sight even with global LOS, still on radar
		CHECK(sim.SetUnitCloak(bot, true) && !sim.GetUnit(bot)->los.isCloaked);
		StepFrames(sim, 16);
		CHECK(sim.GetUnit(bot)->los.isCloaked && st(bot, 0) == unsigned(LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR) && st(bot, 1) == 255u);
		bool cloaked = false;
		for (const LosEvent& e : sim.TakeLosEvents()) cloaked |= (e.type == LosEvent::Cloaked && e.unit == bot && e.allyTeam == -1);
		CHECK(cloaked);
		// firing or building decloaks it (CUnit::ScriptDecloak) until its next slow update
		CHECK(sim.UnitScriptDecloak(bot) && !sim.GetUnit(bot)->los.isCloaked && sim.GetUnit(bot)->los.wantCloak);
		ev = sim.TakeLosEvents();
		CHECK(ev.size() == 1 && ev[0].type == LosEvent::Decloaked);
		StepFrames(sim, 16);
		CHECK(sim.GetUnit(bot)->los.isCloaked);
		// the game decides (AllowUnitCloak): asked with the nearest enemy inside the decloak distance
		struct CloakRules : Sim::Listener {
			int asked = 0, lastEnemy = -2;
			bool allow = true;
			bool AllowUnitCloak(int, int enemyId) override { ++asked; lastEnemy = enemyId; return allow && enemyId < 0; }
		} rules;
		sim.SetListener(&rules);
		StepFrames(sim, 16);
		CHECK(rules.asked >= 1 && rules.lastEnemy == -1 && sim.GetUnit(bot)->los.isCloaked);
		const int scout = sim.CreateUnit(1, 0, 1030.0f, 500.0f, 0);
		StepFrames(sim, 16);
		CHECK(rules.lastEnemy == scout && !sim.GetUnit(bot)->los.isCloaked);
		CHECK(sim.SetUnitCloak(bot, false));
		const int asked = rules.asked;
		StepFrames(sim, 16);
		CHECK(rules.asked == asked);                    // not wanted: not asked
		sim.SetListener(nullptr);
		// seismic: a detector hears a moving unit with a signature, off by the radar error
		SensorDef ears; ears.seismicRadius = 2000;
		sim.SetSensorDef(12, ears);
		CHECK(sim.SetUnitSeismicSignature(bot, 3.0f));
		sim.TakeLosEvents();
		CHECK(sim.AddUnitSeismicPing(bot, 3.0f) && sim.TakeLosEvents().empty());   // nobody listens
		int rs = 2000;
		CHECK(sim.SetUnitSensorRadius(radar, ILosType::LOS_TYPE_SEISMIC, rs));
		StepFrames(sim, 2);
		const uint64_t before = sim.SyncedRandomPosition();
		CHECK(sim.AddUnitSeismicPing(bot, 3.0f) && sim.SyncedRandomPosition() == before + 2);
		ev = sim.TakeLosEvents();
		CHECK(ev.size() == 1 && ev[0].type == LosEvent::SeismicPing && ev[0].allyTeam == 0 && ev[0].strength == 3.0f);
		CHECK(ev.size() == 1 && std::fabs(ev[0].pos.x - sim.GetUnit(bot)->pos.x) <= 48.0f && ev[0].pos.y == sim.GetUnit(bot)->pos.y);
		CHECK(sim.SetAllyTeamRadarErrorSize(0, 0.0f) && sim.AddUnitSeismicPing(bot, 3.0f));
		ev = sim.TakeLosEvents();
		CHECK(ev.size() == 1 && ev[0].pos.x == sim.GetUnit(bot)->pos.x && ev[0].pos.z == sim.GetUnit(bot)->pos.z);
		// a moving unit pings on its slow updates
		CHECK(sim.GiveOrder(bot, Command::Move(1500.0f, 0.0f, 900.0f)));
		StepFrames(sim, 40);
		int pings = 0;
		for (const LosEvent& le : sim.TakeLosEvents()) pings += (le.type == LosEvent::SeismicPing && le.unit == bot && le.strength == 3.0f);
		CHECK(pings >= 2);
	}
	// --- the terrain changes under a builder: the heights line of sight reads follow
	{
		std::vector<float> corners(65 * 65, 10.0f);
		for (int z = 0; z <= 64; ++z) for (int x = 37; x <= 64; ++x) corners[size_t(z) * 65 + x] = 18.0f;
		Map map;
		std::string error;
		CHECK(Map::FromCorners(64, 64, std::move(corners), map, error));
		Sim sim;
		InitBuildSim(sim, std::move(map));
		LosConfig config;
		config.numAllyTeams = 1;
		CHECK(sim.EnableLos(config));
		const std::vector<float> before = sim.Los().mipCenterHeightMaps[0];
		CHECK(before.size() == 32 * 32);
		const int con = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0);
		CHECK(sim.GiveOrder(con, Command::Build(10, 300.0f, 10.0f, 204.0f, 0)));
		StepFrames(sim, 300);
		CHECK(sim.Los().mipCenterHeightMaps[0] != before);
	}
	std::printf("line of sight: ok\n");
}

#include "test_upstream_sync.inc"

int main() {
	std::setvbuf(stdout, nullptr, _IONBF, 0);       // zero size is valid for unbuffered output on MSVC too
	TestMath();
	TestJson();
	TestMap();
	TestSmf();
	TestDefs();
	TestPathFinder();
	TestUnitIds();
	TestUpstreamSync();
	TestStateHash();
	TestLaneMove();
	TestMoveDuringScriptControl();
	TestMoveArrives();
	TestRecoilExactZeroSign();
	TestRecoilExactScavData();
	TestRecoilExactWeaponValues();
	TestRecoilExactFloatPostInit();
	TestRecoilExactStaticFloat();
	TestRecoilExactFirstGoal();
	TestStopOrder();
	TestQueuedMoves();
	TestStructureDetour();
	TestCliffDetour();
	TestUnitCollisions();
	TestFeatures();
	TestTransfer();
	TestUncaughtMutations();
	TestUncaughtMutations2();
	TestLockstep();
	TestMatchStart();
	TestQtpfsNodes();
	TestQtpfsPoolNumbers();
	TestSearchQueueOrder();
	TestQtpfsSearch();
	TestQtpfsManager();
	TestResourcePack();
	TestTeamResources();
	TestEconomyDefs();
	TestUnitIncome();
	TestUpkeepAndStall();
	TestStorage();
	TestSharing();
	TestExtractors();
	TestWindAndTidal();
	TestRecoilRules();
	TestKillAndOnOff();
	TestResourceOrder();
	TestEconomyHash();
	TestUnitIdPool();
	TestYardmaps();
	TestBuildPlacement();
	TestBuildOrder();
	TestBuildStall();
	TestBuildAssist();
	TestStaticBuilder();
	TestAreaOrders();
	TestQueueOrders();
	TestConstructionDecay();
	TestBuildSiteOccupied();
	TestReclaim();
	TestTerraform();
	TestConstructionHash();
	TestFactoryQueue();
	TestFacingHeadings();
	TestAllowUnitCreation();
	TestFactoryProduction();
	TestFactoryStall();
	TestFactoryRepeatAndRally();
	TestFactoryStop();
	TestFactoryLimitsAndBlocking();
	TestUnitLimits();
	TestFactoryImmobileBuildee();
	TestExitOnlyAndAir();
	TestFactoryHash();
	TestSyncedRandom();
	TestCombatDefs();
	TestDamageAndDeath();
	TestProjectileHits();
	TestWeapons();
	TestDGun();
	TestWeapons3();
	lanew::TestLaneW();
	TestLineOfSight();
	TestAircraft();
	TestSimFullRules();
	TestDataFiles();
	TestDeterminism();
	std::printf("BARSIM_TESTS %s checks=%d failures=%d\n", gFailures == 0 ? "PASS" : "FAIL", gChecks, gFailures);
	return gFailures == 0 ? 0 : 1;
}
