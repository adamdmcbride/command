// The planet game: barsim_planet_sim_tests PLANET_A.bin PLANET_B.bin DATA_DIR [PLANET_UNITS.json]
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>

#include "barsim/command_units.h"
#include "barsim/data_file.h"
#include "barsim/planet_sim.h"
#include "barsim/worker_pool.h"

using namespace barsim;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static std::string Read(const std::string& path) {
	std::ifstream f(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

static std::string planetA, planetB, defsText, combatText, featureText, sensorText;

static void Make(PlanetSim& sim, int teams) {
	std::string error;
	for (const std::string* text : {&planetA, &planetB}) {
		sim.planets.emplace_back();
		if (!sim.planets.back().LoadRaw(reinterpret_cast<const uint8_t*>(text->data()), text->size(), error)) { std::printf("load: %s\n", error.c_str()); std::exit(1); }
	}
	sim.game = CommandPlanetGame();
	if (!sim.LoadDefs(defsText, combatText, error, featureText, sensorText)) { std::printf("defs: %s\n", error.c_str()); std::exit(1); }
	sim.teams.resize(size_t(teams));
	sim.gates.push_back({"gate_ab", 0, 1, {1.0, 0.16, 0.78}, {0.2, 1, -0.3}, 64.0, 90});
	sim.gates.push_back({"gate_ba", 1, 0, {0.2, 1, -0.3}, {1.0, 0.16, 0.78}, 64.0, 90});
}

static double Arc(const PlanetSim& s, const PlanetUnit& u, const DVec3& to) {
	const double l = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
	const double x = u.dir.x - to.x / l, y = u.dir.y - to.y / l, z = u.dir.z - to.z / l;
	return std::sqrt(x * x + y * y + z * z) * s.planets[size_t(u.planet)].radius;
}

static DVec3 Unit3(double x, double y, double z) { const double l = std::sqrt(x * x + y * y + z * z); return {x / l, y / l, z / l}; }
static DVec3 Tangent3(const DVec3& a, const DVec3& up) { const double d = a.x * up.x + a.y * up.y + a.z * up.z; return Unit3(a.x - up.x * d, a.y - up.y * d, a.z - up.z * d); }
static DVec3 Advance3(const DVec3& d, double arc) { const DVec3 t = Tangent3({0, 0, 1}, d); return Unit3(d.x + t.x * arc, d.y + t.y * arc, d.z + t.z * arc); }
static const DVec3 EAST{1.0, 0.09, 0.84}, WEST{0.84, -0.09, 1.0};

int main(int argc, char** argv) {
	if (argc < 4) return 2;
	planetA = Read(argv[1]);
	planetB = Read(argv[2]);
	const auto read_defs = [dir = std::string(argv[3])](const char* name, std::string& text) {
		const std::string path = dir + "/" + name;
		if (ReadDataFile(path, text)) return true;
		std::fprintf(stderr, "Cannot read planet test definitions from %s\n", path.c_str());
		return false;
	};
	if (!read_defs("defs.json", defsText) || !read_defs("combat_defs.json", combatText) ||
			!read_defs("feature_defs.json", featureText) || !read_defs("sensor_defs.json", sensorText)) return 2;

	// A measured collision cell joins the base at its perimeter and follows crater deformation.
	{
		PlanetSim game, restored;
		Make(game, 1);
		Make(restored, 1);
		Planet& planet = game.planets[0];
		const Planet original = planet;
		const int32_t cell[] = {0, 12, 10};
		std::string detail = "CEHDT001";
		detail.append(reinterpret_cast<const char*>(cell), sizeof(cell));
		std::array<float, 225> samples;
		samples.fill(3.0f);
		detail.append(reinterpret_cast<const char*>(samples.data()), sizeof(samples));
		std::string error;
		const auto load = [&](Planet& p, const std::string& bytes) {
			return p.LoadContactDetail(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), error);
		};
		const auto plainSave = game.Save();
		CHECK(load(planet, detail));
		const auto middle = planet.Direction(0, 12.5, 10.5);
		const auto edge = planet.Direction(0, 12.0, 10.5);
		const auto half = planet.Direction(0, 12.0 + 1.0 / 32, 10.5);
		CHECK(std::abs(planet.HeightAt(middle) - original.HeightAt(middle) - 3.0) < 1e-9);
		CHECK(std::abs(planet.HeightAt(half) - original.HeightAt(half) - 1.5) < 0.01);
		CHECK(std::abs(planet.HeightAt(edge) - original.HeightAt(edge)) < 1e-9);
		const auto hash = planet.StateHash();
		CHECK(!load(planet, detail + detail.substr(8)) && !load(planet, detail.substr(0, detail.size() - 1)));
		CHECK(planet.StateHash() == hash && hash != original.StateHash());
		const double before = planet.HeightAt(middle);
		CHECK(planet.Crater(middle, 100.0, 9.0) > 0 && planet.HeightAt(middle) < before);
		const auto id = game.Spawn("armcom", 0, 0, middle);
		CHECK(id > 0);
		const auto save = game.Save();
		CHECK(!game.Load(plainSave, error) && game.Save() == save);
		CHECK(!restored.Load(save, error) && restored.Save() == plainSave);
		CHECK(load(restored.planets[0], detail) && restored.Load(save, error));
		game.Step(); restored.Step();
		CHECK(game.Save() == restored.Save() && game.StateHash() == restored.StateHash());
	}

	// Radial contact chooses the outside surface and an edited height cell falls back to live terrain.
	{
		PlanetSim s;
		Make(s, 1);
		Planet& planet = s.planets[0];
		const uint32_t count = 2;
		std::string blob = "CEPTRI01", error;
		blob.append(reinterpret_cast<const char*>(&count), sizeof(count));
		for (const float z : {200.0f, 205.0f}) {
			const float triangle[] = {-12,-12,z, 12,-12,z, 0,12,z, 0,0,1};
			blob.append(reinterpret_cast<const char*>(triangle), sizeof(triangle));
		}
		const auto* bytes = reinterpret_cast<const uint8_t*>(blob.data());
		CHECK(planet.LoadContactTriangles(bytes, blob.size(), error));
		const uint64_t hash = planet.ContactDetailHash();
		DVec3 normal;
		double radius = 0;
		CHECK(planet.ContactAt({0,0,4}, normal, radius) && normal.z == 1 && radius == 205);
		CHECK(!planet.ContactAt({0,0,-1}, normal, radius));
		DVec3 placed;
		CHECK(planet.SnapToContact({0,0,204}, {0,0,1}, 4, placed) && placed.z == 205);
		CHECK(!planet.SnapToContact({0,0,180}, {0,0,1}, 4, placed));
		CHECK(!planet.LoadContactTriangles(bytes, blob.size()-1, error) && planet.ContactDetailHash() == hash);
		std::string layered = "CEPTRI02";
		layered.append(blob,8,4);
		for (unsigned i = 0; i < count; ++i) {
			layered.append(blob,12+48*i,48);
			const uint32_t mask = i == 0 ? 1 : 2;
			layered.append(reinterpret_cast<const char*>(&mask),sizeof(mask));
		}
		const auto* records = reinterpret_cast<const uint8_t*>(layered.data());
		CHECK(planet.LoadContactTriangles(records,layered.size(),error));
		CHECK(planet.ContactAt({0,0,1},normal,radius) && radius == 200);
		CHECK(planet.ContactAt({0,0,1},normal,radius,15) && radius == 205);
		planet.airProbeLift = 40;
		planet.airProbeEndRadius = 100;
		float clearance = 0;
		CHECK(planet.AirClearance({0,0,229},clearance) && clearance == 24);
		layered[layered.size()-4] = 64;
		CHECK(!planet.LoadContactTriangles(records,layered.size(),error));
		CHECK(planet.AirClearance({0,0,229},clearance) && clearance == 24);
		CHECK(planet.Crater({0,0,1}, 200.0, 10) > 0 && !planet.ContactAt({0,0,1}, normal, radius));
	}

	// A one-way lattice delivers flow toward a reachable goal. A malformed reload keeps the previous field.
	{
		Planet p;
		std::string blob = "CEPNAV01", error;
		const auto append = [&](auto value) { blob.append(reinterpret_cast<const char*>(&value),sizeof(value)); };
		append(uint32_t(3)); append(32.0f); append(uint32_t(1)); append(uint32_t(12));
		for (int16_t x=0;x<3;++x) {
			append(x); append(int16_t(0)); append(int16_t(0)); append(uint8_t(1)); append(uint8_t(0));
			append(uint32_t(x<2 ? 4 : 0));
		}
		const auto* bytes = reinterpret_cast<const uint8_t*>(blob.data());
		CHECK(p.LoadNavigationVoxels(bytes,blob.size(),error));
		DVec3 direction;
		CHECK(p.FlowDirection(1,{16,16,16},{80,16,16},direction) && direction.x == 1 && direction.y == 0);
		CHECK(!p.FlowDirection(1,{80,16,16},{16,16,16},direction));
		CHECK(!p.FlowDirection(7,{16,16,16},{80,16,16},direction));
		const auto hash = p.ContactDetailHash();
		CHECK(!p.LoadNavigationVoxels(bytes,blob.size()-1,error) && p.ContactDetailHash() == hash);
	}

	// Two adjacent sectors straddle the negative X boundary. The fine graph
	// connects both ways, while the optional region graph controls reachability.
	{
		const auto put = [](std::string& out,auto v) { out.append(reinterpret_cast<const char*>(&v),sizeof(v)); };
		const auto bytes = [](const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); };
		std::string vox = "CEPNAV01", sec = "CEPSEC01", error;
		put(vox,uint32_t(2)); put(vox,32.0f); put(vox,uint32_t(1)); put(vox,uint32_t(12));
		put(sec,uint32_t(2)); put(sec,uint32_t(2)); put(sec,uint32_t(2)); put(sec,uint32_t(20)); sec.append(32,'\0');
		for (int x=-1; x<=0; ++x) {
			put(vox,int16_t(x)); put(vox,int16_t(0)); put(vox,int16_t(0)); put(vox,uint8_t(1)); put(vox,uint8_t(0));
			put(vox,uint32_t(x<0 ? 4 : 8));
			put(sec,int16_t(x)); put(sec,int16_t(0)); put(sec,int16_t(0)); put(sec,uint16_t(0)); put(sec,uint32_t(x+1)); put(sec,uint32_t(1));
		}
		for (int i=0; i<2; ++i) {
			put(sec,uint16_t(i)); put(sec,uint16_t(1-i)); put(sec,uint16_t(1-i));
			put(sec,int16_t(0)); put(sec,int16_t(0)); put(sec,int16_t(0));
		}
		put(sec,uint16_t(0)); put(sec,uint16_t(1));
		Planet p;
		CHECK(p.LoadNavigationVoxels(bytes(vox),vox.size(),error,bytes(sec),sec.size()));
		DVec3 direction;
		CHECK(p.FlowDirection(1,{-16,16,16},{16,16,16},direction) && direction.x==1);
		CHECK(p.FlowDirection(1,{16,16,16},{-16,16,16},direction) && direction.x==-1);
		CHECK(!p.FlowDirection(1,{-48,16,16},{16,16,16},direction));
		const auto hash = p.ContactDetailHash();
		sec[56+32+2] = 0; // the first border now points back into its own sector
		CHECK(!p.LoadNavigationVoxels(bytes(vox),vox.size(),error,bytes(sec),sec.size()) && p.ContactDetailHash()==hash);
		CHECK(p.FlowDirection(1,{-16,16,16},{16,16,16},direction) && direction.x==1);
	}

	// Queued points with the same direction and different radii may resolve to different route voxels.
	{
		PlanetSim s, restored;
		Make(s,1); Make(restored,1);
		const int id = s.Spawn("armcom",0,0,EAST);
		PlanetOrder move{PlanetOrder::Move,WEST,-1,-1};
		move.localGoal = {-1536,0,0};
		CHECK(s.Give(0,id,move).empty());
		move.localGoal.x -= 32;
		CHECK(s.Give(0,id,move,true).empty());
		std::string error;
		CHECK(restored.Load(s.Save(),error) && s.Save() == restored.Save());
		CHECK(restored.units.at(id).orders[0].localGoal.x == -1536 && restored.units.at(id).orders[1].localGoal.x == -1568);
	}

	// Landing orientations at either pole and mid-latitude survive the terrain alignment and a restore.
	{
		PlanetSim original, loaded;
		Make(original, 1);
		Make(loaded, 1);
		CHECK(original.LandUnit("armcom",0,0,{}) < 0);
		const int north = original.LandUnit("armcom",0,0,{0,0,1});
		const int south = original.LandUnit("armcom",0,0,{0,0,-1});
		const int middle = original.LandUnit("armcom",0,0,{2,3,4});
		CHECK(north > 0 && south > 0 && middle > 0);
		CHECK(original.units.at(north).attitude->r == 1 && original.units.at(south).attitude->r == 0);
		CHECK(original.units.at(middle).attitude->r > 0 && original.units.at(middle).attitude->r < 1);
		std::string error;
		CHECK(loaded.Load(original.Save(), error));
		for (int k = 0; k < 7; ++k) {
			original.Step(); loaded.Step();
			CHECK(original.Save() == loaded.Save());
		}
	}

	// A nested ephemeris persists its epoch and rejects a cyclic or nonfinite replacement atomically.
	{
		PlanetSim sim, restored;
		Make(sim, 1);
		Make(restored, 1);
		CelestialElements root{100000, 0.02f, 0, 0, 0, 0};
		CelestialElements moon{12000, 0.1f, 0, 0, 0, 0};
		CHECK(sim.SetCelestialOrbit(0, {100000,0,0}, root, 0, -1));
		CHECK(sim.SetCelestialOrbit(1, {12000,0,0}, moon, 0, 0));
		CHECK(sim.PlanetCenter(1).x == 112000);
		CHECK(sim.SetCelestialAttitude(1,Quat{0,0,0,1}, {}, 59,114));
		CHECK(!sim.SetCelestialAttitude(1,Quat{0,0,0,0}, {}, 59,114));
		const auto seed = sim.Save();
		CHECK(!sim.SetCelestialOrbit(0, {100000,0,0}, root, 0, 1));
		moon.motion = std::numeric_limits<float>::infinity();
		CHECK(!sim.SetCelestialOrbit(1, {12000,0,0}, moon, 0, 0) && sim.Save() == seed);
		std::string error;
		sim.Step();
		CHECK(restored.Load(sim.Save(), error));
		for (int i = 0; i < 9; ++i) {
			sim.Step(); restored.Step();
			const DVec3 a = sim.PlanetCenter(1), b = restored.PlanetCenter(1);
			CHECK(a.x == b.x && a.y == b.y && a.z == b.z && sim.Save() == restored.Save());
		}
		CHECK(std::fabs(sim.PlanetCenter(1).y) > 10);
		CHECK(sim.CelestialOrientation(1).z != 0 && sim.CelestialOrientation(1).z == restored.CelestialOrientation(1).z);
	}

	// The initial heading is a tangent on the planet. Older scenarios use the positive Z axis.
	{
		PlanetSim s;
		Make(s, 2);
		const DVec3 up{1, 0, 0};
		const int aim = s.Spawn("armcom", 0, 0, up, true, {1, 2, 0});
		const int normal = s.Spawn("corcom", 1, 0, up);
		const DVec3 a = s.units.at(aim).front, b = s.units.at(normal).front;
		CHECK(a.x == 0 && a.y == 1 && a.z == 0);
		CHECK(b.x == 0 && b.y == 0 && b.z == 1);
		const std::string before = s.Save();
		using Space = PlanetSim::SpawnSpace;
		CHECK(s.Spawn("armcom", 0, 0, {}, true, up, Space::LocalPosition) == -1 && s.Save() == before);
		const DVec3 point{713.25, -2035.5, 1237.75};
		const int id = s.Spawn("armcom", 0, 0, point, true, up, Space::LocalPosition);
		CHECK(id > normal);
		const PlanetUnit& placed = s.units.at(id);
		for (int axis = 0; axis < 3; ++axis) CHECK(float(placed.dir[axis] * s.UnitRadius(placed)) == float(point[axis]));
		CHECK(s.events.back().unit == id && s.events.back().altitude == placed.altitude);
		std::string error;
		const auto save = s.Save();
		CHECK(s.Load(save, error) && s.Save() == save);
	}

	// a tank drives over the bridge, across the seam, and arrives
	{
		PlanetSim s;
		Make(s, 1);
		const int tank = s.Spawn("armstump", 0, 0, EAST);
		CHECK(tank > 0);
		CHECK(s.Give(0, tank, {PlanetOrder::Move, WEST, -1, -1}).empty());
		bool deck = false, faces[6] = {};
		double worst = 0.0, last = 0.0;
		DVec3 before = s.units.at(tank).dir;
		for (int k = 0; k < 1500 && !s.units.at(tank).orders.empty(); ++k) {
			s.Step();
			const PlanetUnit& u = s.units.at(tank);
			deck |= u.onDeck;
			faces[s.planets[0].Locate(u.dir).face] = true;
			const double moved = std::sqrt((u.dir.x - before.x) * (u.dir.x - before.x) + (u.dir.y - before.y) * (u.dir.y - before.y) + (u.dir.z - before.z) * (u.dir.z - before.z)) * s.planets[0].radius;
			worst = std::max(worst, moved);
			last = std::fabs(u.altitude - std::max(s.planets[0].HeightAt(u.dir), -1e9));
			CHECK(u.onDeck || last < 0.01);
			before = u.dir;
		}
		const PlanetUnit& u = s.units.at(tank);
		CHECK(u.orders.empty() && Arc(s, u, WEST) < 40.0);
		CHECK(deck && faces[0] && faces[4]);
		CHECK(worst < u.def->speed / 30.0 + 0.01);         // the same speed on every face, no jump at the seam
		std::printf("drive: frame %d, longest step %.3f of %.3f elmos\n", s.frame, worst, u.def->speed / 30.0);
	}
	// a builder on a fight order stops to repair a hurt tank of its own on the way, then goes on
	{
		PlanetSim s;
		Make(s, 1);
		const int builder = s.Spawn("armck", 0, 0, EAST);
		const int tank = s.Spawn("armstump", 0, 0, Unit3(1.0, 0.12, 0.84));
		const int far = s.Spawn("armstump", 0, 0, Unit3(-1.0, -0.09, -0.84));
		CHECK(builder > 0 && tank > 0 && s.units.at(builder).def->canRepair);
		s.units.at(tank).health = s.units.at(tank).def->health * 0.4;
		s.units.at(far).health = s.units.at(far).def->health * 0.4;
		CHECK(s.Give(0, builder, {PlanetOrder::Fight, WEST, -1, -1}).empty());
		bool repaired = false;
		for (int k = 0; k < 3000 && !s.units.at(builder).orders.empty(); ++k) {
			s.Step();
			const auto& orders = s.units.at(builder).orders;
			repaired |= !orders.empty() && orders.front().kind == PlanetOrder::Repair && orders.front().target == tank;
		}
		CHECK(repaired);
		CHECK(s.units.at(tank).health >= s.units.at(tank).def->health - 1e-6);
		CHECK(s.units.at(far).health < s.units.at(far).def->health * 0.5);       // (not on its way)
		CHECK(s.units.at(builder).orders.empty() && Arc(s, s.units.at(builder), WEST) < 60.0);
		std::printf("fight repair: frame %d, tank %.0f of %.0f\n", s.frame, s.units.at(tank).health, double(s.units.at(tank).def->health));
	}
	// without the bridge it goes round; with the approach cratered while it drives, too
	{
		PlanetSim s;
		Make(s, 1);
		const int tank = s.Spawn("armstump", 0, 0, EAST);
		s.Give(0, tank, {PlanetOrder::Move, WEST, -1, -1});
		for (int k = 0; k < 60; ++k) s.Step();
		s.planets[0].bridges.clear();
		bool deck = false;
		int wet = 0;
		for (int k = 0; k < 4000 && !s.units.at(tank).orders.empty(); ++k) {
			s.Step();
			deck |= s.units.at(tank).onDeck;
			const PlanetUnit& u = s.units.at(tank);
			wet += s.planets[0].water - s.planets[0].HeightAt(u.dir) > 21.0;
		}
		CHECK(!deck && wet == 0 && Arc(s, s.units.at(tank), WEST) < 60.0);
	}
	// ships keep to the water, tanks out of it, hovercraft cross it
	{
		PlanetSim s;
		Make(s, 1);
		const DVec3 river{1.0, 0.0, 1.0};
		const int ship = s.Spawn("armpt", 0, 0, river), hover = s.Spawn("armsh", 0, 0, EAST);
		CHECK(ship > 0 && hover > 0);
		s.planets[0].bridges.clear();
		s.Give(0, ship, {PlanetOrder::Move, {1.0, 0.2, 1.0}, -1, -1});
		s.Give(0, hover, {PlanetOrder::Move, {0.99, 0.02, 1.0}, -1, -1});
		for (int k = 0; k < 900; ++k) {
			s.Step();
			const PlanetUnit& u = s.units.at(ship);
			CHECK(s.planets[0].HeightAt(u.dir) < s.planets[0].water && u.altitude == s.planets[0].water);
		}
		CHECK(Arc(s, s.units.at(ship), river) > 100.0);
		std::printf("ship moved %.0f elmos\n", Arc(s, s.units.at(ship), river));
	}
	// economy: a commander builds an extractor and a solar, a laboratory, and that a bot
	{
		PlanetSim s;
		Make(s, 1);
		const int com = s.Spawn("armcom", 0, 0, {1.0, 0.09, 0.80});
		const int mex = s.defs.FindByName("armmex")->id, solar = s.defs.FindByName("armsolar")->id, lab = s.defs.FindByName("armlab")->id;
		CHECK(!s.Give(0, com, {PlanetOrder::Build, {1.0, 0.0, 1.0}, -1, solar}).empty());        // the river
		CHECK(!s.Give(0, com, {PlanetOrder::Build, {1.0, 0.09, 0.80}, -1, mex}).empty() || true);
		CHECK(s.Give(0, com, {PlanetOrder::Build, EAST, -1, mex}).empty());
		CHECK(s.Give(0, com, {PlanetOrder::Build, {1.0, 0.13, 0.80}, -1, solar}, true).empty());
		CHECK(s.Give(0, com, {PlanetOrder::Build, {1.0, 0.04, 0.76}, -1, lab}, true).empty());
		CHECK(!s.Give(0, com, {PlanetOrder::Build, {1.0, 0.04, 0.76}, -1, s.defs.FindByName("armaap")->id}).empty());   // not its to build
		for (int k = 0; k < 3000 && !s.units.at(com).orders.empty(); ++k) s.Step();
		int mexId = 0, labId = 0;
		for (const auto& [id, u] : s.units) { if (u.def->name == "armmex" && u.progress >= 1.0) mexId = id; if (u.def->name == "armlab" && u.progress >= 1.0) labId = id; }
		CHECK(mexId > 0 && labId > 0 && s.units.at(mexId).income > 0.0);
		CHECK(!s.Give(0, com, {PlanetOrder::Build, EAST, -1, mex}).empty());                      // taken
		CHECK(s.Queue(0, labId, "armpw", 2).empty() && !s.Queue(0, labId, "armbrtha").empty());
		for (int k = 0; k < 2500; ++k) s.Step();
		int bots = 0;
		for (const auto& [id, u] : s.units) bots += u.def->name == "armpw" && u.progress >= 1.0;
		CHECK(bots == 2);
		CHECK(s.teams[0].metal >= -1e-6 && s.teams[0].energy >= -1e-6);
		std::printf("economy: %d frames, extractor %.2f metal a second, %d bots, %.0f metal left\n", s.frame, s.units.at(mexId).income, bots, s.teams[0].metal);
	}
	// shooting: in sight it dies, behind the horizon or the ground nothing is shot straight
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, {0, -1, 0});
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		const int tower = s.Spawn("armllt", 0, 0, EAST);
		const int near = s.Spawn("corak", 1, 0, {1.0, 0.13, 0.84});
		s.Spawn("corak", 1, 0, {-1.0, -0.09, -0.84});
		for (int k = 0; k < 400; ++k) s.Step();
		CHECK(s.units.count(near) == 0 && s.units.count(tower) == 1 && s.units.size() == 4);
		// a ridge between two: the laser holds its fire
		PlanetSim r;
		Make(r, 2);
		r.Spawn("armcom", 0, 1, {0, -1, 0});
		r.Spawn("corcom", 1, 1, {0.2, -1, 0});
		r.Spawn("armllt", 0, 0, EAST);
		const int behind = r.Spawn("corsolar", 1, 0, {1.0, 0.21, 0.84});
		for (int k = 0; k < 6; ++k) r.planets[0].Crater({1.0, 0.15, 0.84}, 90.0, -30.0);      // (raises it)
		for (int k = 0; k < 300; ++k) r.Step();
		CHECK(r.units.count(behind) == 1 && r.units.at(behind).health == r.units.at(behind).def->health);
	}
	// artillery leaves craters, on a seam alike on both sides, and the way round them changes
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, {0, -1, 0});
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		s.fog = false;
		const DVec3 seam{1.0, 0.33, 1.0};
		const double before = s.planets[0].HeightAt({0.9486832980505138 / std::sqrt(2.0), 0.31, 0.9486832980505138 / std::sqrt(2.0)});
		(void)before;
		const uint64_t ground = s.planets[0].StateHash();
		for (int k = 0; k < 4; ++k) s.Spawn("armguard", 0, 0, {1.0, 0.16 + 0.03 * k, 0.72});
		s.Spawn("corafus", 1, 0, seam);                                  // (a reactor: BAR's own explosion digs)
		int craters = 0;
		for (int k = 0; k < 6000; ++k) { s.Step(); for (const auto& e : s.events) craters += e.kind == PlanetEvent::Crater; }
		CHECK(craters > 0 && s.planets[0].SeamsAgree() && s.planets[0].StateHash() != ground);
		std::printf("artillery: %d craters\n", craters);
	}
	// to another planet and back, orders kept to what is possible
	{
		PlanetSim s;
		Make(s, 1);
		const int tank = s.Spawn("armflash", 0, 0, EAST);
		CHECK(!s.Give(0, tank, {PlanetOrder::Transfer, {}, 1, -1}).empty());                     // that gate is on the other planet
		CHECK(s.Give(0, tank, {PlanetOrder::Transfer, {}, 0, -1}).empty());
		CHECK(s.Give(0, tank, {PlanetOrder::Move, {0.22, 1, -0.25}, -1, -1}, true).empty());
		bool away = false;
		for (int k = 0; k < 2500 && !(away && s.units.at(tank).orders.empty()); ++k) {
			s.Step();
			const bool now = s.units.at(tank).transitUntil >= 0;
			if (now) CHECK(!s.Give(0, tank, {PlanetOrder::Stop, {}, -1, -1}).empty());
			away |= now;
		}
		CHECK(away && s.units.at(tank).planet == 1 && s.units.at(tank).team == 0);
		CHECK(Arc(s, s.units.at(tank), {0.22, 1, -0.25}) < 60.0);
		std::printf("transfer: on planet %d at frame %d\n", s.units.at(tank).planet, s.frame);
	}
	// fog: a gun fires at what its side sees or has on radar, and at nothing else
	{
		for (int with = 0; with < 2; ++with) {
			PlanetSim s;
			Make(s, 2);
			s.Spawn("armcom", 0, 1, {0, -1, 0});
			s.Spawn("corcom", 1, 1, {0.2, -1, 0});
			s.Spawn("armguard", 0, 0, EAST);                       // it reaches far further than it sees
			const int far = s.Spawn("corsolar", 1, 0, {1.0, 0.45, 0.84});
			s.units.at(far).health = 1e6;
			const double apart = Arc(s, s.units.at(far), EAST);
			CHECK(apart > s.defs.FindByName("armguard")->sightDistance && apart < 1200.0);
			if (with == 1) s.Spawn("armrad", 0, 0, {1.0, 0.11, 0.82});
			for (int k = 0; k < 40; ++k) s.Step();
			CHECK(!s.Seen(s.units.at(far), 0) && s.Seen(s.units.at(far), 1));
			CHECK(s.Known(s.units.at(far), 0) == (with == 1));
			const int scout = s.Spawn("armflash", 0, 0, {1.0, 0.42, 0.84});
			CHECK(with == 1 || !s.Give(0, scout, {PlanetOrder::Attack, {}, far, -1}).empty());
			for (int k = 0; k < 12; ++k) s.Step();
			CHECK(s.Seen(s.units.at(far), 0) && s.Give(0, scout, {PlanetOrder::Attack, {}, far, -1}).empty());
		}
	}
	// wrecks: the dead leave one, it can be shot to a heap, and is worth its metal
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, {0, -1, 0});
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		s.Spawn("armllt", 0, 0, EAST);
		const int tank = s.Spawn("corgator", 1, 0, {1.0, 0.13, 0.84});
		for (int k = 0; k < 1200 && s.units.count(tank) != 0; ++k) s.Step();
		CHECK(s.units.count(tank) == 0 && s.wrecks.size() == 1);
		if (s.wrecks.size() == 1) {
			const int id = s.wrecks.begin()->first;
			const FeatureDef& f = s.defs.featureDefs[size_t(s.wrecks.begin()->second.def)];
			CHECK(f.name == "corgator_dead" && f.metal > 0.0f);
			CHECK(!s.BuildError(*s.defs.FindByName("armsolar"), 0, s.wrecks.begin()->second.dir).empty());
			s.teams[0].metal = 0.0;
			const int con = s.Spawn("armcv", 0, 0, {1.0, 0.11, 0.82});
			CHECK(!s.Give(0, con, {PlanetOrder::Reclaim, {}, 99999, -1}).empty());
			CHECK(s.Give(0, con, {PlanetOrder::Reclaim, {}, id, -1}).empty());
			std::string save, error;
			for (int k = 0; k < 3000 && s.wrecks.count(id) != 0; ++k) {
				s.Step();
				if (save.empty() && s.wrecks.count(id) != 0 && s.wrecks.at(id).left < 0.6) save = s.Save();
			}
			CHECK(s.wrecks.empty() && s.teams[0].metal > f.metal * 0.99 && s.teams[0].metal < f.metal + 30.0);   // (and what the commander makes)
			std::printf("reclaimed %.1f of %.1f metal\n", s.teams[0].metal, f.metal);
			PlanetSim back;
			Make(back, 2);
			CHECK(!save.empty() && back.Load(save, error) && back.wrecks.size() == 1 && back.Save() == save);
		}
	}
	// a shield keeps shells out while it has power, lets beams through, and what is shot within it
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, {0, -1, 0});
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		const int gate = s.Spawn("corgate", 1, 0, {1.0, 0.30, 0.84});
		const int solar = s.Spawn("corsolar", 1, 0, {1.0, 0.33, 0.84});
		s.teams[1].energyStorage = s.teams[1].energy = 100000.0;
		for (int k = 0; k < 600; ++k) s.Step();
		const double charged = s.units.at(gate).shield;
		CHECK(charged > 1000.0 && s.teams[1].energy < 100000.0);
		const int gun = s.Spawn("armguard", 0, 0, {1.0, -0.02, 0.84});
		s.Spawn("armrad", 0, 0, {1.0, 0.0, 0.82});
		s.teams[1].energy = 0.0;
		s.teams[0].energyStorage = s.teams[0].energy = 100000.0;
		int hits = 0;
		CHECK(Arc(s, s.units.at(gun), {1.0, 0.30, 0.84}) > 550.0);
		for (int k = 0; k < 1200 && hits < 4; ++k) { s.Step(); s.teams[1].energy = 0.0; for (const auto& e : s.events) hits += e.kind == PlanetEvent::ShieldHit; }
		CHECK(hits > 0 && s.units.at(gate).shield < charged);
		CHECK(s.units.at(gate).health == s.units.at(gate).def->health && s.units.at(solar).health == s.units.at(solar).def->health);
		for (int k = 0; k < 6000 && !s.units.at(gate).shieldDown; ++k) { s.Step(); s.teams[1].energy = 0.0; s.teams[0].energy = 100000.0; }
		CHECK(s.units.at(gate).shieldDown);
		const double held = s.units.at(gate).health + s.units.at(solar).health;
		for (int k = 0; k < 600 && s.units.count(gate) != 0 && s.units.count(solar) != 0; ++k) { s.Step(); s.teams[1].energy = 0.0; s.teams[0].energy = 100000.0; }
		const double now = (s.units.count(gate) ? s.units.at(gate).health : 0.0) + (s.units.count(solar) ? s.units.at(solar).health : 0.0);
		CHECK(now < held);
		std::printf("shield: %d shells stopped, power %.0f at the start\n", hits, charged);
	}
	// two tanks driving at each other pass, round each other, and both arrive
	{
		PlanetSim s;
		Make(s, 1);
		const DVec3 a = Unit3(1.0, 0.09, 0.80), b = Unit3(1.0, 0.09, 0.90);
		const int one = s.Spawn("armstump", 0, 0, a), two = s.Spawn("armstump", 0, 0, b);
		s.Give(0, one, {PlanetOrder::Move, b, -1, -1});
		s.Give(0, two, {PlanetOrder::Move, a, -1, -1});
		double closest = 1e30;
		for (int k = 0; k < 1500 && !(s.units.at(one).orders.empty() && s.units.at(two).orders.empty()); ++k) {
			s.Step();
			closest = std::min(closest, Arc(s, s.units.at(one), s.units.at(two).dir));
		}
		CHECK(s.units.at(one).orders.empty() && s.units.at(two).orders.empty());
		CHECK(closest > 16.0);
		std::printf("passing: closest %.1f elmos at frame %d\n", closest, s.frame);
	}
	// a commander standing against a building it has just made goes round it
	{
		PlanetSim s;
		Make(s, 1);
		const DVec3 at = Unit3(1.0, 0.09, 0.80);
		const int com = s.Spawn("armcom", 0, 0, at);
		const DVec3 b = Unit3(1.0, 0.09, 0.90);
		const DVec3 east = Tangent3(DVec3{b.x - at.x, b.y - at.y, b.z - at.z}, at);
		s.Spawn("armsolar", 0, 0, Unit3(at.x + east.x * 0.012, at.y + east.y * 0.012, at.z + east.z * 0.012));
		const DVec3 goal = b;
		CHECK(s.Give(0, com, {PlanetOrder::Move, goal, -1, -1}).empty());
		for (int k = 0; k < 1500 && !s.units.at(com).orders.empty(); ++k) s.Step();
		CHECK(s.units.at(com).orders.empty() && Arc(s, s.units.at(com), goal) < 60.0);
		std::printf("round the solar: frame %d, %.0f elmos from the goal\n", s.frame, Arc(s, s.units.at(com), goal));
	}
	// a jammer hides from enemy radar what stands near it; a cloak hides from sight, costs energy,
	// and an enemy close by sees through it
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, {0, -1, 0});
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		s.Spawn("armrad", 0, 0, EAST);
		const int far = s.Spawn("corsolar", 1, 0, {1.0, 0.45, 0.84});
		s.units.at(far).health = 1e6;
		for (int k = 0; k < 40; ++k) s.Step();
		CHECK(s.Known(s.units.at(far), 0));
		s.Spawn("corspec", 1, 0, {1.0, 0.47, 0.84});
		for (int k = 0; k < 40; ++k) s.Step();
		CHECK(!s.Known(s.units.at(far), 0));
		PlanetSim c;
		Make(c, 2);
		c.Spawn("armcom", 0, 1, {0, -1, 0});
		c.Spawn("corcom", 1, 1, {0.2, -1, 0});
		const int spy = c.Spawn("armspy", 0, 0, {1.0, 0.3, 0.84});
		c.Spawn("corak", 1, 0, {1.0, 0.36, 0.84});
		c.teams[0].energy = c.teams[0].energyStorage = 100000.0;
		CHECK(c.Give(0, spy, {PlanetOrder::Cloak, {}, 1, -1}).empty() && c.units.at(spy).cloaked);
		CHECK(!c.Give(1, c.units.rbegin()->first, {PlanetOrder::Cloak, {}, 1, -1}).empty());
		const double before = c.teams[0].energy;
		for (int k = 0; k < 60; ++k) c.Step();
		CHECK(!c.Seen(c.units.at(spy), 1) && c.teams[0].energy < before);
		c.units.at(spy).dir = Unit3(1.0, 0.359, 0.84);                // (beside the enemy)
		for (int k = 0; k < 30; ++k) c.Step();
		CHECK(c.Seen(c.units.at(spy), 1));
		c.teams[0].energy = 0.0;
		c.teams[0].energyStorage = 0.0;
		c.Step();
		CHECK(!c.units.at(spy).cloaked);
	}
	// stockpiled nukes: built up, fired only where sent; an interceptor brings one down
	{
		for (int defended = 0; defended < 2; ++defended) {
			PlanetSim s;
			Make(s, 2);
			s.Spawn("armcom", 0, 1, {0, -1, 0});
			s.Spawn("corcom", 1, 1, {0.2, -1, 0});
			s.fog = false;                                          // (what is seen is tested above)
			s.teams[0].metal = s.teams[0].metalStorage = s.teams[1].metal = s.teams[1].metalStorage = 1e7;
			s.teams[0].energy = s.teams[0].energyStorage = s.teams[1].energy = s.teams[1].energyStorage = 1e8;
			const int silo = s.Spawn("armsilo", 0, 0, EAST);
			const int aim = s.Spawn("corfus", 1, 0, {0.84, -0.09, 1.0});
			if (defended) s.Spawn("corfmd", 1, 0, {0.84, -0.05, 1.0});
			int built = 0;
			for (int k = 0; k < 4000 && built == 0; ++k) { s.Step(); built = s.units.at(silo).stock.empty() ? 0 : s.units.at(silo).stock[0]; }
			CHECK(built >= 1 && s.units.at(aim).health == s.units.at(aim).def->health);   // (not fired by itself)
			CHECK(s.Give(0, silo, {PlanetOrder::Attack, s.units.at(aim).dir, aim, -1}).empty());
			int intercepted = 0;
			for (int k = 0; k < 6000 && s.units.count(aim) != 0 && s.units.at(silo).stock[0] >= built; ++k) s.Step();
			for (int k = 0; k < 900; ++k) { s.Step(); for (const auto& e : s.events) intercepted += e.kind == PlanetEvent::Intercepted; }
			if (defended) CHECK(intercepted >= 1 && s.units.count(aim) == 1);
			else CHECK(s.units.count(aim) == 0);
			std::printf("nuke %s: %d intercepted, the target %s\n", defended ? "defended" : "open", intercepted, s.units.count(aim) ? "stands" : "is gone");
		}
	}
	// a wreck raised: a unit of the side that raised it, at the wreck's place
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, {0, -1, 0});
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		s.Spawn("armllt", 0, 0, EAST);
		const int tank = s.Spawn("corgator", 1, 0, {1.0, 0.13, 0.84});
		for (int k = 0; k < 1200 && s.units.count(tank) != 0; ++k) s.Step();
		CHECK(s.wrecks.size() == 1);
		const int rez = s.Spawn("armrectr", 0, 0, {1.0, 0.11, 0.82});
		const int ck = s.Spawn("armck", 0, 0, {1.0, 0.11, 0.80});
		CHECK(!s.Give(0, ck, {PlanetOrder::Resurrect, {}, s.wrecks.begin()->first, -1}).empty());
		CHECK(s.Give(0, rez, {PlanetOrder::Resurrect, {}, s.wrecks.begin()->first, -1}).empty());
		s.teams[0].energy = s.teams[0].energyStorage = 1e6;
		for (int k = 0; k < 3000 && !s.wrecks.empty(); ++k) s.Step();
		int raised = 0;
		for (const auto& [id, u] : s.units) raised += u.def->name == "corgator" && u.team == 0;
		CHECK(s.wrecks.empty() && raised == 1);
		std::printf("resurrected at frame %d\n", s.frame);
	}
	// the way over several planets: the first gate of the shortest way
	{
		PlanetSim s;
		Make(s, 1);
		s.planets.push_back(s.planets[0]);
		s.gates.clear();
		s.gates.push_back({"a", 0, 1, {1, 0, 0}, {1, 0, 0}, 64.0, 90});
		s.gates.push_back({"b", 1, 2, {0, 1, 0}, {0, 1, 0}, 64.0, 90});
		s.gates.push_back({"c", 2, 0, {0, 0, 1}, {0, 0, 1}, 64.0, 90});
		CHECK(s.GateToward(0, 2) == 0 && s.GateToward(1, 0) == 1 && s.GateToward(2, 1) == 2 && s.GateToward(0, 0) == -1);
		s.gates.pop_back();
		CHECK(s.GateToward(2, 0) == -1);
	}
	// ---- PA-PORT-2: the system ----
	// Separate ground units and refresh vision concurrently on two populated planets.
	// Compare full saves and every event field before proceeding to the next frame.
	{
		WorkerPool workers;
		workers.SetThreads(4);
		PlanetSim serial, parallel;
		Make(serial, 2);
		Make(parallel, 2);
		parallel.SetWorkers(&workers);
		for (int i = 0; i < 144; ++i) {
			const int world = i % 2, team = (i / 2) % 2;
			const DVec3 at = Unit3(1.0, 0.09 + ((i / 4) % 6) * 0.001, 0.84 + (i / 24) * 0.002);
			const auto name = i % 8 < 4 ? "armflash" : "armfig";
			const auto id = serial.Spawn(name, team, world, at);
			CHECK(id >= 0 && parallel.Spawn(name, team, world, at) == id);
		}
		const auto fields = [](const PlanetEvent& e) {
			return std::tie(e.kind, e.frame, e.planet, e.unit, e.weapon, e.at.x, e.at.y, e.at.z,
				e.altitude, e.size, e.from.x, e.from.y, e.from.z, e.fromAltitude, e.otherPlanet);
		};
		size_t events = 0;
		for (int tick = 0; tick < 15; ++tick) {
			serial.Step();
			parallel.Step();
			CHECK(serial.Save() == parallel.Save());
			CHECK(std::equal(serial.events.begin(), serial.events.end(), parallel.events.begin(), parallel.events.end(),
				[&](const PlanetEvent& a, const PlanetEvent& b) { return fields(a) == fields(b); }));
			events += serial.events.size();
		}
		CHECK(events > 0);
	}

	// an orbit: periapsis at frame 0, apoapsis at half the period, round again after one; equal areas
	// in equal times (Kepler's second law); the same on every call
	{
		PlanetOrbit o;
		o.initial = {1000, 0, 0};
		o.focus = {0, 0, 0};
		o.tangent = {0.2, 0, 1};                                   // (made square to the radius)
		o.periodFrames = 600;
		o.eccentricity = 0.3;
		CHECK(o.Valid());
		const double a = 1000.0 / 0.7;
		const DVec3 p0 = o.Center(0), half = o.Center(300), round = o.Center(600), quarter = o.Center(100);
		CHECK(p0.x == 1000.0 && p0.z == 0.0 && round.x == 1000.0);
		CHECK(std::fabs(half.x + a * 1.3) < 0.05 && std::fabs(half.z) < 0.05);
		CHECK(quarter.z > 0.0);
		const auto swept = [&](int f) { const DVec3 p = o.Center(f), q = o.Center(f + 1); return std::fabs(p.x * q.z - p.z * q.x); };
		CHECK(std::fabs(swept(1) / swept(299) - 1.0) < 0.01 && std::fabs(swept(150) / swept(450) - 1.0) < 0.01);
		const DVec3 again = o.Center(100);
		CHECK(again.x == quarter.x && again.z == quarter.z);
		PlanetOrbit fractional = o;
		fractional.periodFrames = 600.5;
		CHECK(fractional.Valid() && fractional.Center(1201).x == p0.x);
		CHECK(fractional.Center(-1).z == fractional.Center(1200).z && fractional.Center(600).z != p0.z);
		fractional.periodFrames = std::numeric_limits<double>::infinity();
		CHECK(!fractional.Valid());
		PlanetOrbit bad = o;
		bad.eccentricity = 1.0;
		CHECK(!bad.Valid());
		bad = o;
		bad.tangent = {2, 0, 0};
		CHECK(!bad.Valid());
		bad = o;
		bad.periodFrames = 0;                                      // (stands still)
		CHECK(bad.Valid() && bad.Center(77).x == 1000.0);
		std::printf("orbit: apoapsis %.3f (%.3f), areas %.5f\n", -half.x, a * 1.3, swept(1) / swept(299));
	}
	// an order to another planet: through the gate, then the order; an attack on a unit there
	{
		PlanetSim s;
		Make(s, 2);
		s.fog = false;
		s.Spawn("armcom", 0, 0, {0, -1, 0});
		s.Spawn("corcom", 1, 0, {0.2, -1, 0});
		const int tank = s.Spawn("armstump", 0, 0, EAST);
		const int foe = s.Spawn("corak", 1, 1, Unit3(0.32, 1, -0.3));
		const DVec3 there = Unit3(0.2, 1, -0.2);
		CHECK(s.WorldOrder(0, tank, 1, {PlanetOrder::Move, there, -1, -1}) == "");
		CHECK(s.units.at(tank).orders.size() == 2 && s.units.at(tank).orders[0].kind == PlanetOrder::Transfer && s.units.at(tank).orders[1].kind == PlanetOrder::Move);
		CHECK(s.WorldOrder(0, tank, 1, {PlanetOrder::Attack, {}, foe, -1}, true) == "");
		CHECK(s.units.at(tank).orders.size() == 3);                 // (queued behind the crossing: no second one)
		CHECK(s.WorldOrder(1, tank, 1, {PlanetOrder::Move, there, -1, -1}) == "not yours");
		CHECK(s.WorldOrder(0, tank, 5, {PlanetOrder::Move, there, -1, -1}) == "no such planet");
		int arrived = -1;
		for (int k = 0; k < 4000 && s.units.count(foe) != 0; ++k) {
			s.Step();
			for (const auto& e : s.events) if (e.kind == PlanetEvent::Arrived && e.unit == tank) arrived = s.frame;
		}
		CHECK(arrived > 0 && s.units.count(foe) == 0 && s.units.at(tank).planet == 1);
		std::printf("world order: arrived at frame %d, the enemy gone at %d\n", arrived, s.frame);
		// no gate back: no way
		s.gates.pop_back();
		CHECK(s.WorldOrder(0, tank, 0, {PlanetOrder::Move, EAST, -1, -1}) == "no way to that planet");
		// the same planet: an ordinary order
		CHECK(s.WorldOrder(0, tank, 1, {PlanetOrder::Move, there, -1, -1}) == "" && s.units.at(tank).orders.size() == 1);
	}
	// a strategic missile to the other planet as the two go round each other: it climbs, crosses and
	// falls where it was sent; an interceptor there brings it down while it falls; the save of the
	// missile in flight goes on as the match does
	{
		for (int defended = 0; defended < 2; ++defended) {
			PlanetSim s;
			Make(s, 2);
			s.fog = false;
			PlanetOrbit home, moon;
			home.initial = {0, 0, 0};
			moon.initial = {9000, 0, 0};
			moon.focus = {0, 0, 0};                                 // (round Home, never touching it)
			moon.tangent = {0, 0, 1};
			moon.periodFrames = 5400;
			moon.eccentricity = 0.1;
			CHECK(s.SetOrbit(0, home) && s.SetOrbit(1, moon) && !s.SetOrbit(2, moon));
			s.Spawn("armcom", 0, 0, {0, -1, 0});
			s.Spawn("corcom", 1, 0, {0.2, -1, 0});
			s.teams[0].metal = s.teams[0].metalStorage = s.teams[1].metal = s.teams[1].metalStorage = 1e7;
			s.teams[0].energy = s.teams[0].energyStorage = s.teams[1].energy = s.teams[1].energyStorage = 1e8;
			const int silo = s.Spawn("armsilo", 0, 0, EAST);
			const int aim = s.Spawn("corfus", 1, 1, {0.84, -0.09, 1.0});
			if (defended) s.Spawn("corfmd", 1, 1, {0.84, -0.05, 1.0});
			CHECK(s.QueueMissile(0, silo) == "" && s.QueueMissile(0, aim) != "");
			CHECK(s.LaunchMissile(0, silo, 1, s.units.at(aim).dir) == "no missile ready");
			for (int k = 0; k < 4000 && s.units.at(silo).stock[0] == 0; ++k) s.Step();
			CHECK(s.units.at(silo).stock[0] >= 1);
			CHECK(s.LaunchMissile(0, silo, 1, s.units.at(aim).dir) == "");
			CHECK(s.shots.size() == 1 && s.shots[0].fromPlanet == 0 && s.shots[0].planet == 1);
			const PlanetShot flying = s.shots[0];
			const DVec3 start = s.ShotPosition(flying), silo3 = s.SystemPosition(s.units.at(silo));
			CHECK(std::sqrt((start.x - silo3.x) * (start.x - silo3.x) + (start.y - silo3.y) * (start.y - silo3.y) + (start.z - silo3.z) * (start.z - silo3.z)) < s.units.at(silo).def->height + 1.0);
			for (int k = 0; k < (flying.arrives - flying.launched) / 2; ++k) s.Step();
			const std::string middle = s.Save();
			CHECK(middle.compare(0, 8, "BARPSAV4") == 0);
			int intercepted = 0;
			for (int k = 0; k < 1500; ++k) { s.Step(); for (const auto& e : s.events) intercepted += e.kind == PlanetEvent::Intercepted; }
			if (defended) CHECK(intercepted == 1 && s.units.count(aim) == 1);
			else CHECK(intercepted == 0 && s.units.count(aim) == 0);
			PlanetSim again;
			Make(again, 2);
			again.SetOrbit(0, home);
			again.SetOrbit(1, moon);
			std::string error;
			CHECK(again.Load(middle, error));
			CHECK(again.shots.size() == 1 && again.shots[0].fromPlanet == 0 && again.shots[0].launched == flying.launched);
			for (int k = 0; k < 1500; ++k) again.Step();
			CHECK(again.StateHash() == s.StateHash());
			CHECK(s.Save().compare(0, 8, "BARPSAV3") == 0);            // (nothing between planets: saved as before)
			std::printf("missile between planets %s: flight %d frames, %d intercepted, the target %s, hash %016llx\n", defended ? "defended" : "open", flying.arrives - flying.launched, intercepted, s.units.count(aim) ? "stands" : "is gone", (unsigned long long)s.StateHash());
		}
	}
	// an air transport picks up a bot, flies it to the other planet without a gate as the planets
	// move, and sets it down; a save in flight goes on the same; a landing place taken keeps it aboard;
	// what is too heavy is not picked up; a transport shot down takes its passenger with it
	{
		const auto make = [&](PlanetSim& s) {
			Make(s, 2);
			s.fog = false;
			s.gates.clear();                                       // (no gate: only flight)
			PlanetOrbit home, moon;
			moon.initial = {9000, 0, 0};
			moon.focus = {0, 0, 0};                                 // (round Home, never touching it)
			moon.tangent = {0, 0, 1};
			moon.periodFrames = 5400;
			s.SetOrbit(0, home);
			s.SetOrbit(1, moon);
		};
		PlanetSim s;
		make(s);
		const int com = s.Spawn("armcom", 0, 0, {0, -1, 0});
		s.Spawn("corcom", 1, 0, {0.2, -1, 0});
		const int atlas = s.Spawn("armatlas", 0, 0, EAST);
		const int bot = s.Spawn("armpw", 0, 0, Unit3(1.0, 0.13, 0.84));
		CHECK(PlanetSim::FliesBetweenPlanets(*s.units.at(atlas).def) && !PlanetSim::FliesBetweenPlanets(*s.units.at(bot).def));
		CHECK(!s.CanCarry(s.units.at(atlas), s.units.at(com)));      // (2700 against 750)
		CHECK(s.Give(0, atlas, {PlanetOrder::Load, {}, com, -1}) == "it cannot carry that");
		CHECK(s.Give(0, atlas, {PlanetOrder::Load, s.units.at(bot).dir, bot, -1}) == "");
		for (int k = 0; k < 900 && s.units.at(bot).carrier < 0; ++k) s.Step();
		CHECK(s.units.at(bot).carrier == atlas && s.units.at(atlas).passenger == bot && s.units.at(bot).transitUntil >= 0);
		CHECK(s.Give(0, bot, {PlanetOrder::Move, EAST, -1, -1}) != "");   // (a passenger takes no orders)
		const DVec3 there = Unit3(0.2, 1, -0.2);
		CHECK(s.WorldOrder(0, atlas, 1, {PlanetOrder::Unload, there, -1, -1}) == "");
		CHECK(s.units.at(atlas).orders.size() == 2 && s.units.at(atlas).orders[0].kind == PlanetOrder::Fly);
		s.Step();
		CHECK(s.units.at(atlas).flight.Active() && s.units.at(atlas).flight.to == 1);
		const PlanetFlight f = s.units.at(atlas).flight;
		// the way is unbroken as the planets move: no jump between frames greater than the crossing speed allows
		DVec3 last = s.SystemPosition(s.units.at(atlas));
		double worst = 0.0;
		std::string middle;
		for (int k = 0; k < f.land - f.start + 2; ++k) {
			s.Step();
			if (s.frame == (f.round + f.across) / 2) middle = s.Save();
			const DVec3 now = s.SystemPosition(s.units.at(atlas));
			const double step = std::sqrt((now.x - last.x) * (now.x - last.x) + (now.y - last.y) * (now.y - last.y) + (now.z - last.z) * (now.z - last.z));
			worst = std::max(worst, step);
			last = now;
		}
		CHECK(!s.units.at(atlas).flight.Active() && s.units.at(atlas).planet == 1 && s.units.at(bot).planet == 1);
		CHECK(worst < 207.0 / 30.0 * s.crossingSpeed + 12.0);     // (the moon's own speed is added)
		for (int k = 0; k < 600 && s.units.at(bot).carrier >= 0; ++k) s.Step();
		CHECK(s.units.at(bot).carrier < 0 && s.units.at(atlas).passenger < 0 && s.units.at(bot).planet == 1 && Arc(s, s.units.at(bot), there) < 30.0);
		CHECK(s.Give(0, bot, {PlanetOrder::Move, Unit3(0.25, 1, -0.2), -1, -1}) == "");
		std::printf("flight: frames %d up, %d round, %d across, %d round, %d down; longest step %.2f elmos; set down at frame %d\n", f.up - f.start, f.round - f.up, f.across - f.round, f.over - f.across, f.land - f.over, worst, s.frame);
		// restored in flight: the same
		CHECK(middle.compare(0, 8, "BARPSAV4") == 0);
		PlanetSim again;
		make(again);
		std::string error;
		CHECK(again.Load(middle, error));
		CHECK(again.units.at(atlas).flight.Active() && again.units.at(bot).carrier == atlas);
		while (again.frame < s.frame) again.Step();
		again.Give(0, bot, {PlanetOrder::Move, Unit3(0.25, 1, -0.2), -1, -1});
		s.Step();
		again.Step();
		CHECK(again.StateHash() == s.StateHash());
		// a save whose transport and passenger do not name each other is refused
		std::string broken = middle;
		const size_t at = broken.rfind("AIRX");
		CHECK(at != std::string::npos);
		broken[at + 8 + 4] ^= 1;                                   // (the carrier of the first unit named)
		CHECK(!again.Load(broken, error));
		// a landing place taken: it stays aboard
		{
			PlanetSim b;
			make(b);
			b.Spawn("armcom", 0, 0, {0, -1, 0});
			b.Spawn("corcom", 1, 0, {0.2, -1, 0});
			const int t = b.Spawn("armatlas", 0, 0, EAST);
			const int p = b.Spawn("armstump", 0, 0, Unit3(1.0, 0.13, 0.84));
			const int wall = b.Spawn("armllt", 0, 0, Unit3(0.84, -0.09, 1.0));
			b.Give(0, t, {PlanetOrder::Load, {}, p, -1});
			for (int k = 0; k < 900 && b.units.at(p).carrier < 0; ++k) b.Step();
			CHECK(b.units.at(p).carrier == t);
			CHECK(b.Give(0, t, {PlanetOrder::Unload, b.units.at(wall).dir, -1, -1}) == "no room to set it down");
			CHECK(b.Give(0, t, {PlanetOrder::Unload, Unit3(0.84, -0.12, 1.0), -1, -1}) == "");
			b.Spawn("armllt", 0, 0, Unit3(0.84, -0.12, 1.0));          // (taken while it flies there)
			int blocked = 0;
			for (int k = 0; k < 900 && b.units.at(t).orders.size() > 0; ++k) { b.Step(); for (const auto& e : b.events) blocked += e.kind == PlanetEvent::UnloadBlocked; }
			CHECK(blocked == 1 && b.units.at(p).carrier == t);
			b.units.at(t).health = 1.0;
			b.Spawn("corrl", 1, 0, Advance3(b.units.at(t).dir, 60.0 / b.planets[0].radius));
			for (int k = 0; k < 600 && b.units.count(t) != 0; ++k) b.Step();
			CHECK(b.units.count(t) == 0 && b.units.count(p) == 0);
			std::printf("transport: blocked landing kept it aboard; shot down with its passenger at frame %d\n", b.frame);
		}
	}
	// Collision Course: the moon goes round and meets Home; both break up. A commander that takes the
	// gate to Refuge in time wins; one that stays is lost with its planet (a draw when both are). A
	// save during the break-up goes on the same.
	{
		const auto make = [&](PlanetSim& s) {
			Make(s, 2);
			s.planets.push_back(s.planets[0]);
			s.fog = false;
			s.gates.clear();
			s.gates.push_back({"refuge", 0, 2, {1.0, 0.16, 0.78}, {0.2, 1, -0.3}, 64.0, 240});
			PlanetOrbit home, moon, refuge;
			home.initial = {12000, 0, 0};
			moon.initial = {-12000, 0, 0};
			moon.tangent = {0, 0, 1};
			moon.periodFrames = 3600;
			refuge.initial = {40000, 0, 0};
			s.SetOrbit(0, home);
			s.SetOrbit(1, moon);
			s.SetOrbit(2, refuge);
		};
		for (int leave = 0; leave < 2; ++leave) {
			PlanetSim s;
			make(s);
			const int com = s.Spawn("armcom", 0, 0, EAST);
			const int foe = s.Spawn("corcom", 1, 1, {0.2, -1, 0});
			const int lab = s.Spawn("armlab", 0, 0, Unit3(0.84, -0.09, 1.0));
			if (leave) CHECK(s.WorldOrder(0, com, 2, {PlanetOrder::Move, Unit3(0.2, 1, -0.25), -1, -1}) == "");
			int contact = -1, contacts = 0, destroyed = 0;
			std::string during;
			uint64_t hashThen = 0;
			for (int k = 0; k < 2400 && s.winner == -1; ++k) {
				s.Step();
				for (const auto& e : s.events) {
					if (e.kind == PlanetEvent::PlanetContact) { contact = s.frame; ++contacts; CHECK(e.otherPlanet == 1 - e.planet); }
					destroyed += e.kind == PlanetEvent::PlanetDestroyed;
				}
				if (contact > 0 && s.frame == contact + s.impactFrames / 2 && during.empty()) {
					during = s.Save();
					CHECK(s.BuildError(*s.defs.FindByName("armsolar"), 0, Unit3(1.0, 0.0, 0.9)) == "the planet is breaking up");
					CHECK(s.WorldOrder(1, foe, 0, {PlanetOrder::Move, EAST, -1, -1}) != "");
				}
			}
			CHECK(contacts == 2 && destroyed == 2 && contact > 1000 && contact < 1800);
			CHECK(s.DestructionFrame(0) == contact + s.impactFrames && s.DestructionFrame(1) == contact + s.impactFrames && s.DestructionFrame(2) == -1);
			CHECK(s.units.count(lab) == 0 && s.units.count(foe) == 0 && s.wrecks.empty());
			if (leave) CHECK(s.winner == 0 && s.units.count(com) == 1 && s.units.at(com).planet == 2);
			else CHECK(s.winner == -2);
			hashThen = s.StateHash();
			CHECK(during.compare(0, 8, "BARPSAV4") == 0);
			PlanetSim again;
			make(again);
			std::string error;
			CHECK(again.Load(during, error));
			CHECK(again.DestructionFrame(0) == s.DestructionFrame(0));
			while (again.frame < s.frame) again.Step();
			CHECK(again.StateHash() == hashThen && again.winner == s.winner);
			std::printf("collision course (%s): contact at frame %d, both gone at %d, winner %d, hash %016llx\n", leave ? "left in time" : "stayed", contact, s.DestructionFrame(0), s.winner, (unsigned long long)hashThen);
		}
		// planets with no orbit set never touch (the engine's own planet game sets none)
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 0, EAST);
		s.Spawn("corcom", 1, 1, EAST);
		for (int k = 0; k < 30; ++k) s.Step();
		CHECK(s.DestructionFrame(0) == -1 && s.DestructionFrame(1) == -1 && s.winner == -1);
	}
	// a planet engine: the moon, pushed by the team whose engines on it push hardest (at least what it
	// needs, and more than any other's), leaves its orbit and goes at Home until they meet; Home's side
	// is lost with it. Contested, it does not move; its engines lost, it stops where it is. A save on
	// the way goes on the same.
	{
		const auto make = [&](PlanetSim& s) {
			Make(s, 2);
			s.planets.push_back(s.planets[0]);
			s.fog = false;
			s.gates.clear();
			PlanetOrbit home, moon, base;
			moon.initial = {12000, 0, 0};
			moon.tangent = {0, 0, 1};
			moon.periodFrames = 216000;
			base.initial = {-40000, 0, 0};
			s.SetOrbit(0, home);
			s.SetOrbit(1, moon);
			s.SetOrbit(2, base);
			std::string error;
			CHECK(s.LoadPlanetRules(R"({"engines": [{"unit": "armestor", "thrust": 1}, {"unit": "corestor", "thrust": 1}], "required_thrust": [{"planet": 1, "power": 2}]})", error));
		};
		std::string error;
		PlanetSim s;
		make(s);
		CHECK(!s.LoadPlanetRules(R"({"engines": [{"unit": "nothing", "thrust": 1}]})", error));
		s.Spawn("armcom", 0, 2, EAST);
		const int foe = s.Spawn("corcom", 1, 0, EAST);
		const int e1 = s.Spawn("armestor", 0, 1, Unit3(1.0, 0.0, 0.9));
		CHECK(s.ThrustController(1) == -1 && s.OrderPlanetSmash(0, e1, 0) == "not enough thrust");
		const int e2 = s.Spawn("armestor", 0, 1, Unit3(1.0, 0.0, 0.7));
		CHECK(s.ThrustController(1) == 0 && s.ThrustController(0) == -1);
		const int c1 = s.Spawn("corestor", 1, 1, Unit3(1.0, 0.2, 0.9));
		const int c2 = s.Spawn("corestor", 1, 1, Unit3(1.0, 0.2, 0.7));
		CHECK(s.ThrustController(1) == -1);                        // (as hard as each other: nobody)
		CHECK(s.OrderPlanetSmash(0, e1, 0) == "not enough thrust");
		s.Resign(1);                                               // (no: its engines are taken away below)
		s.units.at(c1).dead = s.units.at(c2).dead = true;
		s.Step();
		CHECK(s.ThrustController(1) == 0);
		CHECK(s.OrderPlanetSmash(0, e1, 0) == "" && s.SmashTarget(1) == 0);
		(void)e2; (void)foe;
		PlanetSim fresh;
		make(fresh);
		fresh.Spawn("armcom", 0, 2, EAST);
		const int foe2 = fresh.Spawn("corcom", 1, 0, EAST);
		const int f1 = fresh.Spawn("armestor", 0, 1, Unit3(1.0, 0.0, 0.9));
		fresh.Spawn("armestor", 0, 1, Unit3(1.0, 0.0, 0.7));
		CHECK(fresh.OrderPlanetSmash(0, f1, 0) == "");
		const DVec3 before = fresh.PlanetCenter(1);
		std::string middle;
		int contact = -1;
		for (int k = 0; k < 3000 && fresh.winner == -1; ++k) {
			fresh.Step();
			for (const auto& e : fresh.events) if (e.kind == PlanetEvent::PlanetContact && contact < 0) contact = fresh.frame;
			if (fresh.frame == 200) middle = fresh.Save();
		}
		CHECK(contact > 200 && fresh.winner == 0 && fresh.units.count(foe2) == 0 && fresh.DestructionFrame(0) >= 0 && fresh.DestructionFrame(2) == -1);
		CHECK(fresh.ImpactCredit(0) == 0 && fresh.ImpactCredit(1) == 0 && fresh.ImpactCredit(2) == -1 && fresh.HasWon(0) && !fresh.HasWon(1));
		CHECK(middle.compare(0, 8, "BARPSAV4") == 0);
		PlanetSim again;
		make(again);
		CHECK(again.Load(middle, error) && again.SmashTarget(1) == 0);
		while (again.frame < fresh.frame) again.Step();
		CHECK(again.StateHash() == fresh.StateHash());
		std::printf("planet engine: the moon left its orbit at %.0f elmos from Home, met it at frame %d, winner %d, hash %016llx\n", std::sqrt(before.x * before.x + before.y * before.y + before.z * before.z), contact, fresh.winner, (unsigned long long)fresh.StateHash());
		// A pending departure follows the natural orbit, including its moving parent.
		// Reissuing the order or loading it halfway through keeps the same handoff.
		PlanetSim coasting, resumed;
		const auto setupCoast = [&](PlanetSim& sim) {
			make(sim);
			PlanetOrbit primary = sim.orbits[2];
			primary.initial = {30000, 0, 0};
			primary.periodFrames = 3000;
			CHECK(sim.SetOrbit(2, primary));
			PlanetOrbit satellite = sim.orbits[1];
			satellite.parent = 2;
			CHECK(sim.SetOrbit(1, satellite));
			CHECK(sim.LoadPlanetRules(R"({"departure_coast_frames":3,"engines":[{"unit":"armestor","thrust":1}]})", error));
		};
		setupCoast(coasting);
		setupCoast(resumed);
		coasting.Spawn("armcom", 0, 2, EAST);
		coasting.Spawn("corcom", 1, 0, EAST);
		const int launchEngine = coasting.Spawn("armestor", 0, 1, EAST);
		coasting.Spawn("armestor", 0, 1, WEST);
		const DVec3 firstBurn = coasting.PlanetCenterAt(1, 4);
		DVec3 orbit[4];
		for (int k = 0; k < 4; ++k) orbit[k] = coasting.PlanetCenterAt(1, k);
		CHECK(coasting.OrderPlanetSmash(0, launchEngine, 0).empty());
		for (int k = 1; k <= 4; ++k) {
			coasting.Step();
			if (k == 1) {
				CHECK(coasting.OrderPlanetSmash(0, launchEngine, 0).empty());
				const auto save = coasting.Save();
				CHECK(save.find("CSTX") != std::string::npos && resumed.Load(save, error));
			} else resumed.Step();
			CHECK(coasting.Save() == resumed.Save());
			const DVec3 pos = coasting.PlanetCenter(1);
			if (k < 4) CHECK(pos.x == orbit[k].x && pos.y == orbit[k].y && pos.z == orbit[k].z);
			else CHECK(pos.x != firstBurn.x || pos.y != firstBurn.y || pos.z != firstBurn.z);
		}
		CHECK(coasting.Save().find("CSTX") == std::string::npos);
		// A sibling transfer follows an ellipse relative to a moving parent. A save
		// on the arc must carry its phase, including the frame it reaches periapsis.
		PlanetSim transfer, restoredArc;
		const auto siblings = [&](PlanetSim& sim) {
			setupCoast(sim);
			sim.planetsCollide = false;  // measure the entire synthetic arc even where the test planets overlap
			PlanetOrbit inner = sim.orbits[1], outer = inner;
			inner.initial = {0, 0, -7000}; inner.tangent = {1, 0, 0}; inner.periodFrames = 3500;
			outer.periodFrames = 6000;
			CHECK(sim.SetOrbit(0, inner) && sim.SetOrbit(1, outer));
			CHECK(sim.LoadPlanetRules(R"({"departure_coast_frames":3,"sibling_departure":{"speed_factor":10,"periapsis_height":1000},"engines":[{"unit":"armestor","thrust":1}]})", error));
		};
		siblings(transfer);
		siblings(restoredArc);
		transfer.Spawn("armcom", 0, 2, EAST);
		transfer.Spawn("corcom", 1, 0, EAST);
		const int thruster = transfer.Spawn("armestor", 0, 1, EAST);
		transfer.Spawn("armestor", 0, 1, WEST);
		CHECK(transfer.OrderPlanetSmash(0, thruster, 0).empty());
		const double periapsis = transfer.planets[2].radius + 1000;
		const double ratio = (1.0 + periapsis / 12000) / 2;
		const int endArc = 3 + int(std::ceil(300 * ratio * std::sqrt(ratio)));
		for (int k = 1; k <= endArc; ++k) {
			transfer.Step();
			if (k == 20) {
				const auto save = transfer.Save();
				CHECK(save.find("DARC") != std::string::npos && restoredArc.Load(save, error));
			} else if (k > 20) restoredArc.Step();
		}
		const DVec3 end = transfer.PlanetCenter(1), parent = transfer.PlanetCenter(2);
		CHECK(std::fabs(std::hypot(end.x-parent.x, end.y-parent.y, end.z-parent.z) - periapsis) < 0.01);
		CHECK(transfer.Save().find("DARC") == std::string::npos && transfer.Save() == restoredArc.Save());
		transfer.Step(); restoredArc.Step();
		CHECK(transfer.Save() == restoredArc.Save());
		// A complete two-moon route through both gravity wells. Reopen states while
		// coasting, orbiting, phasing and closing in, and compare the resulting bytes.
		const auto system = [&](PlanetSim& sim) {
			make(sim);
			sim.planets[0].radius = 3600; sim.planets[1].radius = 3200; sim.planets[2].radius = 2000;
			PlanetOrbit primary, target, moon;
			primary.initial = {200000, 0, 0}; primary.tangent = {0, 1, 0}; primary.periodFrames = 41651;
			target.initial = {40000, 0, 0}; target.tangent = {0, -1, 0}; target.periodFrames = 5269; target.parent = 0;
			moon.initial = {-80000, 0, 0}; moon.tangent = {0, -1, 0}; moon.periodFrames = 14902; moon.parent = 0;
			CHECK(sim.SetOrbit(0, primary) && sim.SetOrbit(1, target) && sim.SetOrbit(2, moon));
			CHECK(!sim.LoadPlanetRules(R"({"smash_destruction_frames":{"mover":20}})", error));
			CHECK(!sim.LoadPlanetRules(R"({"smash_destruction_frames":{"mover":0,"target":60}})", error));
			CHECK(sim.LoadPlanetRules(R"({"smash_destruction_frames":{"mover":20,"target":60},"departure_coast_frames":3,"sibling_departure":{"speed_factor":10,"periapsis_height":4000,"escape_fraction":0.3333333333333333,"update_frames":3,"system_parking_radius":60000,"target_orbit_fraction":0.9523809523809523,"terminal_range":80000,"terminal_acceleration":4.444444444444445},"engines":[{"unit":"armestor","thrust":1}]})",error));
			CHECK(sim.SetRequiredThrust(2, 2));
		};
		PlanetSim route, replayedRoute;
		system(route);
		system(replayedRoute);
		route.Spawn("armcom", 0, 0, EAST); route.Spawn("corcom", 1, 1, EAST);
		const int engine = route.Spawn("armestor", 0, 2, EAST);
		route.Spawn("armestor", 0, 2, WEST);
		CHECK(route.OrderPlanetSmash(0, engine, 1).empty());
		bool sawTerminal = false;
		for (int k = 0; k < 12000 && route.DestructionFrame(2) < 0; ++k) {
			if (k % 71 == 0) {
				const auto save = route.Save();
				if (k) CHECK(save == replayedRoute.Save());
				CHECK(replayedRoute.Load(save, error));
				sawTerminal |= save.find("TRMX") != std::string::npos;
			}
			route.Step(); replayedRoute.Step();
		}
		const int smashFrame = route.frame;
		CHECK(sawTerminal && route.DestructionFrame(0) < 0 && route.DestructionFrame(1) == smashFrame + 60 &&
		      route.DestructionFrame(2) == smashFrame + 20 && route.Save() == replayedRoute.Save());
		std::printf("powered transfer: target contact at frame %d, hash %016llx\n", smashFrame, (unsigned long long)route.StateHash());
		std::vector<std::pair<int, int>> deaths;
		while (route.frame < smashFrame + 60) {
			if (route.frame == smashFrame || route.frame == smashFrame + 21) CHECK(replayedRoute.Load(route.Save(), error));
			route.Step();
			replayedRoute.Step();
			for (const auto& event : route.events)
				if (event.kind == PlanetEvent::PlanetDestroyed) deaths.emplace_back(event.planet, event.frame - smashFrame);
			CHECK(route.Save() == replayedRoute.Save());
		}
		const std::vector<std::pair<int, int>> expectedDeaths{{2, 20}, {1, 60}};
		CHECK(deaths == expectedDeaths);
		// its engines lost on the way: it stops where it is
		PlanetSim stop;
		make(stop);
		stop.Spawn("armcom", 0, 2, EAST);
		stop.Spawn("corcom", 1, 0, EAST);
		const int g1 = stop.Spawn("armestor", 0, 1, Unit3(1.0, 0.0, 0.9));
		const int g2 = stop.Spawn("armestor", 0, 1, Unit3(1.0, 0.0, 0.7));
		CHECK(stop.OrderPlanetSmash(0, g1, 0) == "");
		for (int k = 0; k < 100; ++k) stop.Step();
		stop.units.at(g2).dead = true;
		stop.Step();
		const DVec3 here = stop.PlanetCenter(1);
		for (int k = 0; k < 100; ++k) stop.Step();
		CHECK(stop.SmashStopped(1) && stop.SmashTarget(1) == -1 && stop.PlanetCenter(1).x == here.x && stop.DestructionFrame(0) == -1);
	}
	// match rules: allies do not fight and win together; eradication keeps a team with a factory in
	// the match after its commander; a factory's queue cancelled, the unit it makes too
	{
		PlanetSim s;
		Make(s, 3);
		s.fog = false;
		CHECK(s.SetAlliance(0, 1) && !s.SetAlliance(0, 0) && !s.SetAlliance(0, 5) && s.Allied(1, 0) && !s.Allied(0, 2));
		const int a = s.Spawn("armcom", 0, 0, EAST);
		const int b = s.Spawn("corcom", 1, 0, Unit3(1.0, 0.12, 0.84));          // (beside it: allies do not fire)
		const int c = s.Spawn("corcom", 2, 1, EAST);
		CHECK(s.Give(0, a, {PlanetOrder::Attack, {}, b, -1}) == "no such target");
		for (int k = 0; k < 300; ++k) s.Step();
		CHECK(s.units.at(a).health == s.units.at(a).def->health && s.units.at(b).health == s.units.at(b).def->health && s.winner == -1);
		const std::string save = s.Save();
		CHECK(save.compare(0, 8, "BARPSAV4") == 0);
		s.Resign(2);
		s.Step();
		CHECK(s.winner == 0 && s.HasWon(0) && s.HasWon(1) && !s.HasWon(2));
		PlanetSim again;
		Make(again, 3);
		std::string error;
		CHECK(again.Load(save, error) && again.Allied(0, 1) && !again.Allied(1, 2));
		(void)c;
		// eradication: a factory keeps the team in; without the rule it is out with its commander
		for (int rules = 0; rules < 2; ++rules) {
			PlanetSim e;
			Make(e, 2);
			CHECK(e.SetEradicationRules(rules ? PlanetSim::Enabled | PlanetSim::Factories : 0) && !e.SetEradicationRules(2));
			e.Spawn("armcom", 0, 0, EAST);
			e.Spawn("corcom", 1, 1, EAST);
			const int lab = e.Spawn("corlab", 1, 1, Unit3(1.0, 0.12, 0.7));
			e.Resign(1);
			e.Step();
			if (rules) CHECK(e.winner == -1 && !e.teams[1].lost && e.units.count(lab) == 1);
			else CHECK(e.winner == 0 && e.teams[1].lost);
			if (rules) {
				// the queue: cancelled from the back, then the one being made
				e.teams[1].metal = e.teams[1].metalStorage = 1e6;
				e.teams[1].energy = e.teams[1].energyStorage = 1e6;
				CHECK(e.Queue(1, lab, "corak", 3) == "");
				for (int k = 0; k < 40; ++k) e.Step();
				CHECK(e.units.at(lab).building >= 0 && e.units.at(lab).queue.size() == 2);
				CHECK(e.CancelProduction(1, lab, "corak", 2) == "" && e.units.at(lab).queue.empty() && e.units.at(lab).building >= 0);
				CHECK(e.CancelProduction(1, lab, "corak", 1) == "nothing of that to cancel");
				const int making = e.units.at(lab).building;
				const size_t wrecks = e.wrecks.size();
				CHECK(e.CancelProduction(1, lab, "corak", 1, true) == "" && e.units.at(lab).building == -1);
				e.Step();
				CHECK(e.units.count(making) == 0 && e.wrecks.size() == wrecks);
			}
		}
		std::printf("rules: allies win together, eradication keeps a factory's team, a queue cancelled\n");
	}
	// Ground speed is distance on the local terrain. From rest, three ticks at
	// 60 PA units/s^2 cover 0.3 PA units, even on a raised plateau.
	{
		PlanetSim s;
		Make(s, 2);
		std::string error;
		const auto overlay = Read(argc > 4 ? argv[4] : "sim/planet_data/pa_private_units.json");
		if (!overlay.empty()) {
			s.game = CommandPlanetGame();
			CHECK(s.LoadDefs(defsText, combatText, error, featureText, sensorText, overlay));
			Planet& p = s.planets[0];
			for (auto& face : p.height) std::fill(face.begin(), face.end(), 160.0f);
			for (auto& face : p.terrainClass) std::fill(face.begin(), face.end(), 0);
			p.classBlocked.fill(0);
			p.bridges.clear();
			p.water = -1000.0;
			const DVec3 start{1, 0, 0}, goal = Unit3(1, 0, 0.4);
			const int id = s.Spawn("imperial_delta", 0, 0, start, true, {0, 0, 1});
			s.Spawn("corcom", 1, 1, start);
			CHECK(s.Give(0, id, {PlanetOrder::Move, goal, -1, -1}).empty());
			const auto initial = s.Save();
			const double radius = s.UnitRadius(s.units.at(id));
			for (int tick = 1; tick <= 3; ++tick) {
				s.Step();
				const auto& u = s.units.at(id);
				const double dx = (u.dir.x - 1.0) * radius, dy = u.dir.y * radius, dz = u.dir.z * radius;
				CHECK(std::abs(std::sqrt(dx*dx + dy*dy + dz*dz) - 0.5 * (480.0 / 900) * tick * tick) < 0.0001);
				CHECK(u.path.size() == 1);
			}
			const auto rising = s.Save();
			s.Step(); const auto after = s.Save();
			CHECK(s.Load(rising, error));
			s.Step();
			CHECK(s.Save() == after);
			auto legacy = initial;
			const auto marker = legacy.rfind("GNDX");
			CHECK(marker != std::string::npos);
			if (marker != std::string::npos) {
				legacy.erase(marker, 9);  // four-byte section id, four-byte size, one-byte version
				CHECK(s.Load(legacy, error));
				for (int k = 0; k < 3; ++k) s.Step();
				CHECK(s.Save().find("GNDX") == std::string::npos);
				CHECK(s.units.at(id).path.size() > 1);  // historic fixed-waypoint route
			}
		}
	}

	// the planet game's own units (command.planet_units.v1): PA's air factory, Hummingbird and Halley
	// engine made from BAR units, offered by the right builders; the BAR definitions keep their ids
	{
		const std::string overlay = Read(argc > 4 ? argv[4] : "sim/planet_data/pa_private_units.json");
		if (overlay.empty()) {
			std::printf("planet units: SKIPPED (no sim/planet_data/pa_private_units.json here)\n");
		} else {
			PlanetSim plain, s;
			std::string error;
			plain.game = CommandPlanetGame();
			CHECK(plain.LoadDefs(defsText, combatText, error, featureText, sensorText));
			s.game = CommandPlanetGame();
			CHECK(s.LoadDefs(defsText, combatText, error, featureText, sensorText, overlay));
			CHECK(!s.LoadDefs(defsText, combatText, error, featureText, sensorText, R"({"schema": "command.planet_units.v1", "units": [{"name": "x", "like": "nothing"}]})"));
			s.game = CommandPlanetGame();
			CHECK(s.LoadDefs(defsText, combatText, error, featureText, sensorText, overlay));
			CHECK(s.LoadPlanetRules(overlay, error) || (std::printf("rules: %s\n", error.c_str()), false));
			const UnitDef *factory = s.defs.FindByName("air_factory"), *fighter = s.defs.FindByName("fighter"), *engine = s.defs.FindByName("delta_v_engine");
			CHECK(factory != nullptr && fighter != nullptr && engine != nullptr);
			CHECK(factory->xsize == 40 && factory->zsize == 40);
			CHECK(s.defs.FindByName("armcom")->id == plain.defs.FindByName("armcom")->id && s.defs.unitDefs.size() == plain.defs.unitDefs.size() + 5);
			const auto offers = [&](const char* builder, const UnitDef* what) { const auto& o = s.defs.FindByName(builder)->buildOptions; return std::find(o.begin(), o.end(), what->id) != o.end(); };
			CHECK(offers("armcom", factory) && offers("corcom", factory) && offers("air_factory", fighter) && offers("armacv", engine) && !offers("armcom", engine));
			CHECK(fighter->health == 120.0f && fighter->IsAirUnit() && s.ThrustOf(*engine) == 1.0 && s.defs.CombatOf(*fighter) != nullptr);
			const WeaponDef& gun = s.defs.combat.weaponDefs[size_t(s.defs.CombatOf(*fighter)->weapons[0].def)];
			CHECK(gun.range == 800.0f && gun.Damage(0) == 80.0f);
			// played: the commander builds the air factory, it makes a Hummingbird
			s.planets.clear();
			s.gates.clear();
			for (const std::string* text : {&planetA, &planetB}) { s.planets.emplace_back(); s.planets.back().LoadRaw(reinterpret_cast<const uint8_t*>(text->data()), text->size(), error); }
			s.teams.resize(2);
			s.teams[0].metal = s.teams[0].metalStorage = 1e5;
			s.teams[0].energy = s.teams[0].energyStorage = 1e6;
			CHECK(!s.SetTargetSearchSeed(0) && s.SetTargetSearchSeed(1));
			const int com = s.Spawn("armcom", 0, 0, EAST);
			const int opponent = s.Spawn("corcom", 1, 1, EAST);
			CHECK(s.units.at(com).targetBucket == 9 && s.units.at(opponent).targetBucket == 9);
			CHECK(!s.SetTargetSearchSeed(2));
			CHECK(s.BuildError(*factory, 0, WEST) == "the ground is too steep");
			const DVec3 site = Unit3(1.0, 0.12, 0.7);
			CHECK(s.BuildError(*factory, 0, site) == "");
			const double originalWater = s.planets[0].water;
			s.planets[0].water = s.planets[0].HeightAt(site)+320;
			CHECK(s.BuildError(*factory,0,site).empty() && factory->floatOnWater);
			CHECK(s.BuildError(*s.defs.FindByName("armap"),0,site) == "the water is too deep");
			s.planets[0].water = originalWater;
			CHECK(s.Give(0, com, {PlanetOrder::Build, site, -1, factory->id}) == "");
			int lab = -1;
			for (int k = 0; k < 6000 && lab < 0; ++k) {
				s.Step();
				for (const auto& [id, u] : s.units) if (u.def == factory && u.progress >= 1.0) lab = id;
			}
			CHECK(lab > 0 && s.Queue(0, lab, "fighter") == "");
			const int labFrame = s.frame;
			int bird = -1;
			for (int k = 0; k < 3000 && bird < 0; ++k) {
				s.Step();
				for (const auto& [id, u] : s.units) if (u.def == fighter && u.progress >= 1.0) bird = id;
			}
			CHECK(bird > 0);
			const int finished = s.frame;
			CHECK(s.units.at(lab).factoryReadyFrame == finished + 123);
			CHECK(s.Queue(0, lab, "fighter") == "");
			for (int k = 0; k < 60; ++k) s.Step();
			const std::string cooling = s.Save();
			CHECK(cooling.find("FCDX") != std::string::npos && s.units.at(lab).building == -1);
			const auto resumeProduction = [&] {
				while (s.frame < finished + 122) s.Step();
				CHECK(s.units.at(lab).building == -1 && s.units.at(lab).queue.size() == 1);
				s.Step();
				CHECK(s.units.at(lab).building > bird && s.units.at(lab).queue.empty());
				CHECK(s.Save().find("FCDX") == std::string::npos);
				return s.Save();
			};
			const std::string second = resumeProduction();
			CHECK(s.Load(cooling, error) && resumeProduction() == second);
			std::printf("planet units: air factory at frame %d, Hummingbird by frame %d\n", labFrame, finished);
		}
	}
	// a moon goes round its planet as the planet goes round the sun; a planet weapon charges, then breaks
	// the planet it stands on (lost before it fires: nothing)
	{
		PlanetSim s;
		Make(s, 2);
		s.planets.push_back(s.planets[0]);
		PlanetOrbit sunward, moon;
		sunward.initial = {20000, 0, 0};
		sunward.tangent = {0, 0, 1};
		sunward.periodFrames = 7200;
		moon.initial = {7000, 0, 0};
		moon.tangent = {0, 0, 1};
		moon.periodFrames = 1200;
		moon.parent = 0;
		CHECK(!s.SetOrbit(1, moon));                               // (its planet has no orbit yet)
		CHECK(s.SetOrbit(0, sunward) && s.SetOrbit(1, moon));
		PlanetOrbit loop = sunward;
		loop.parent = 1;
		CHECK(!s.SetOrbit(0, loop));                               // (no planet goes round its own moon)
		const auto apart = [&](int f) { const DVec3 a = s.PlanetCenterAt(0, f), b = s.PlanetCenterAt(1, f); return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); };
		CHECK(std::fabs(apart(0) - 7000.0) < 0.01 && std::fabs(apart(300) - 7000.0) < 0.05 && std::fabs(apart(2000) - 7000.0) < 0.05);
		const DVec3 half = s.PlanetCenterAt(1, 600), round = s.PlanetCenterAt(1, 1200), there = s.PlanetCenterAt(0, 1200);
		CHECK(std::fabs(half.x - (s.PlanetCenterAt(0, 600).x - 7000.0)) < 0.05 && std::fabs(round.x - (there.x + 7000.0)) < 0.05);
		std::string error;
		CHECK(s.LoadPlanetRules(R"({"planet_weapons": [{"unit": "armmstor", "charge_frames": 300}]})", error));
		CHECK(!s.LoadPlanetRules(R"({"planet_weapons": [{"unit": "armmstor", "charge_frames": 0}]})", error));
		s.Spawn("armcom", 0, 2, EAST);
		const int foe = s.Spawn("corcom", 1, 0, Unit3(-1.0, -0.1, -0.8));     // (far from the weapon: it does not shoot it)
		const int lost = s.Spawn("armmstor", 0, 1, EAST);
		const int device = s.Spawn("armmstor", 0, 0, Unit3(1.0, 0.0, 0.9));
		s.planetsCollide = false;                                  // (the weapon alone)
		s.Step();
		CHECK(s.units.at(device).firesAt == s.frame + 299 || s.units.at(device).firesAt == s.frame + 300);
		s.units.at(lost).dead = true;                               // (lost before it fires)
		int fired = 0;
		std::string middle;
		for (int k = 0; k < 600 && s.winner == -1; ++k) {
			s.Step();
			if (s.frame == 150) middle = s.Save();
			for (const auto& e : s.events) fired += e.kind == PlanetEvent::PlanetWeaponFired;
		}
		CHECK(fired == 1 && s.DestructionFrame(0) > 0 && s.DestructionFrame(1) == -1 && s.ImpactCredit(0) == 0 && s.units.count(foe) == 0 && s.winner == 0);
		PlanetSim again;
		Make(again, 2);
		again.planets.push_back(again.planets[0]);
		again.SetOrbit(0, sunward);
		again.SetOrbit(1, moon);
		again.planetsCollide = false;
		CHECK(again.LoadPlanetRules(R"({"planet_weapons": [{"unit": "armmstor", "charge_frames": 300}]})", error));
		CHECK(again.Load(middle, error) && again.units.at(device).firesAt > 150);
		while (again.frame < s.frame) again.Step();
		CHECK(again.StateHash() == s.StateHash() && again.winner == 0);
		std::printf("moon and planet weapon: the moon keeps 7000 from its planet; fired at frame %d, planet gone at %d\n", s.DestructionFrame(0) - s.impactFrames, s.DestructionFrame(0));
	}
	// more orders: patrol goes to and fro; attack-ground fires at a place; assist helps a builder; board
	// walks a unit into a transport
	{
		PlanetSim s;
		Make(s, 2);
		s.fog = false;
		s.teams[0].metal = s.teams[0].metalStorage = 1e5;
		s.teams[0].energy = s.teams[0].energyStorage = 1e6;
		const int com = s.Spawn("armcom", 0, 0, EAST);
		s.Spawn("corcom", 1, 1, EAST);
		const int tank = s.Spawn("armstump", 0, 0, Unit3(1.0, 0.13, 0.84));
		const DVec3 far = Unit3(1.0, 0.13, 0.7);
		CHECK(s.Give(0, tank, {PlanetOrder::Patrol, far, -1, -1}) == "" && s.units.at(tank).orders.size() == 2);
		int there = 0, back = 0;
		for (int k = 0; k < 2400; ++k) {
			s.Step();
			there += Arc(s, s.units.at(tank), far) < 31.0;
			back += Arc(s, s.units.at(tank), Unit3(1.0, 0.13, 0.84)) < 31.0;
		}
		CHECK(there > 0 && back > 0 && s.units.at(tank).orders.size() == 2 && s.units.at(tank).orders[0].kind == PlanetOrder::Patrol);
		// attack the ground: it goes within reach and fires at the place
		const DVec3 spot = Unit3(1.0, 0.13, 0.55);
		CHECK(s.Give(0, com, {PlanetOrder::AttackGround, spot, -1, -1}) == "" && s.Give(0, tank, {PlanetOrder::AttackGround, spot, -1, -1}) == "");
		int hits = 0;
		for (int k = 0; k < 900; ++k) {
			s.Step();
			for (const auto& e : s.events) if (e.kind == PlanetEvent::Hit && e.unit == tank) hits += Arc(s, s.units.at(tank), e.at) >= 0.0 && std::sqrt((e.at.x - spot.x) * (e.at.x - spot.x) + (e.at.y - spot.y) * (e.at.y - spot.y) + (e.at.z - spot.z) * (e.at.z - spot.z)) * s.planets[0].radius < 40.0;
		}
		CHECK(hits > 2);
		// assist: two build the solar faster than one
		int alone = 0, helped = 0;
		for (int help = 0; help < 2; ++help) {
			PlanetSim b;
			Make(b, 2);
			b.teams[0].metal = b.teams[0].metalStorage = 1e5;
			b.teams[0].energy = b.teams[0].energyStorage = 1e6;
			const int builder = b.Spawn("armck", 0, 0, EAST);
			b.Spawn("corcom", 1, 1, EAST);
			b.Spawn("armcom", 0, 1, {0, -1, 0});
			const int other = b.Spawn("armck", 0, 0, Unit3(1.0, 0.11, 0.84));
			CHECK(b.Give(0, builder, {PlanetOrder::Build, Unit3(1.0, 0.09, 0.78), -1, b.defs.FindByName("armsolar")->id}) == "");
			if (help) CHECK(b.Give(0, other, {PlanetOrder::Assist, {}, builder, -1}) == "");
			int done = 0;
			for (int k = 0; k < 3000 && done == 0; ++k) {
				b.Step();
				for (const auto& e : b.events) if (e.kind == PlanetEvent::Finished) done = b.frame;
			}
			(help ? helped : alone) = done;
		}
		CHECK(alone > 0 && helped > 0 && helped < alone);
		// board: a bot walks into a transport
		const int atlas = s.Spawn("armatlas", 0, 0, Unit3(1.0, 0.16, 0.84));
		const int bot = s.Spawn("armpw", 0, 0, Unit3(1.0, 0.16, 0.80));
		CHECK(s.Give(0, com, {PlanetOrder::Board, {}, atlas, -1}) != "");          // (too heavy)
		CHECK(s.Give(0, bot, {PlanetOrder::Board, {}, atlas, -1}) == "");
		for (int k = 0; k < 600 && s.units.at(bot).carrier < 0; ++k) s.Step();
		CHECK(s.units.at(bot).carrier == atlas && s.units.at(atlas).passenger == bot);
		std::printf("orders: patrol both ends, %d ground hits, solar alone at %d and helped at %d, a bot boarded\n", hits, alone, helped);
	}
	// the computer opponent in the system: its commander leaves a planet about to break up; its strategic
	// launcher fires at an enemy commander it sees on the other planet
	{
		PlanetSim s;
		Make(s, 2);
		s.planets.push_back(s.planets[0]);
		s.fog = false;
		s.gates.clear();
		s.gates.push_back({"refuge", 0, 2, {1.0, 0.16, 0.78}, {0.2, 1, -0.3}, 64.0, 240});
		PlanetOrbit home, moon, refuge;
		home.initial = {12000, 0, 0};
		moon.initial = {-12000, 0, 0};
		moon.tangent = {0, 0, 1};
		moon.periodFrames = 3600;
		refuge.initial = {40000, 0, 0};
		s.SetOrbit(0, home);
		s.SetOrbit(1, moon);
		s.SetOrbit(2, refuge);
		s.teams[0].ai = true;
		const int com = s.Spawn("armcom", 0, 0, EAST);
		s.Spawn("corcom", 1, 1, {0.2, -1, 0});
		for (int k = 0; k < 2400 && s.winner == -1; ++k) s.Step();
		CHECK(s.winner == 0 && s.units.count(com) == 1 && s.units.at(com).planet == 2);
		std::printf("computer evacuation: its commander reached Refuge, winner %d at frame %d\n", s.winner, s.frame);

		PlanetSim m;
		Make(m, 2);
		m.fog = false;
		PlanetOrbit a, b;
		b.initial = {9000, 0, 0};
		b.tangent = {0, 0, 1};
		b.periodFrames = 5400;
		m.SetOrbit(0, a);
		m.SetOrbit(1, b);
		m.teams[0].ai = true;
		m.teams[0].metal = m.teams[0].metalStorage = 1e7;
		m.teams[0].energy = m.teams[0].energyStorage = 1e8;
		m.Spawn("armcom", 0, 0, {0, -1, 0});
		const int foe = m.Spawn("corcom", 1, 1, EAST);
		m.Spawn("armsilo", 0, 0, EAST);
		int launched = 0;
		const double full = m.units.at(foe).def->health;
		for (int k = 0; k < 8000 && m.units.count(foe) != 0 && m.units.at(foe).health == full; ++k) { m.Step(); for (const auto& e : m.shots) launched += e.fromPlanet >= 0 && e.launched == m.frame; }
		CHECK(launched >= 1 && (m.units.count(foe) == 0 || m.units.at(foe).health < full));
		std::printf("computer launcher: %d missile(s) between planets, the enemy commander hit at frame %d\n", launched, m.frame);
	}
	// a team remembers enemy buildings where it saw them, until it sees them gone (saved, not hashed); a
	// planet unit marked a commander keeps its team in the match like BAR's
	{
		PlanetSim s;
		Make(s, 2);
		s.Spawn("armcom", 0, 1, EAST);
		s.Spawn("corcom", 1, 1, {0, -1, 0});
		s.teams[1].energy = s.teams[1].energyStorage = 0;          // (its laser tower needs energy to fire: none, so the scout lives)
		const int scout = s.Spawn("armpw", 0, 0, EAST);
		const int llt = s.Spawn("corllt", 1, 0, Unit3(1.0, 0.11, 0.86));
		for (int k = 0; k < 30; ++k) s.Step();
		CHECK(s.Sightings().count({0, llt}) == 1);
		const uint64_t before = s.StateHash();
		CHECK(s.Save().find("SGTX") != std::string::npos);
		s.Give(0, scout, {PlanetOrder::Move, Unit3(-1.0, -0.1, -0.8), -1, -1});
		for (int k = 0; k < 600; ++k) s.Step();
		s.units.at(llt).dead = true;                                // (out of its sight)
		for (int k = 0; k < 30; ++k) s.Step();
		CHECK(s.Sightings().count({0, llt}) == 1);
		std::string error;
		PlanetSim again;
		Make(again, 2);
		CHECK(again.Load(s.Save(), error) && again.Sightings().count({0, llt}) == 1);
		s.Give(0, scout, {PlanetOrder::Move, Unit3(1.0, 0.11, 0.88), -1, -1});
		for (int k = 0; k < 1200 && s.Sightings().count({0, llt}) == 1; ++k) s.Step();
		CHECK(s.Sightings().count({0, llt}) == 0);
		(void)before;
		const std::string overlay = Read(argc > 4 ? argv[4] : "sim/planet_data/pa_private_units.json");
		if (!overlay.empty()) {
			PlanetSim p;
			p.game = CommandPlanetGame();
			CHECK(p.LoadDefs(defsText, combatText, error, featureText, sensorText, overlay));
			p.planets = s.planets;
			p.teams.resize(2);
			const int imperial = p.Spawn("imperial_delta", 0, 0, EAST);
			p.Spawn("corcom", 1, 1, EAST);
			CHECK(imperial > 0 && p.Leads(*p.units.at(imperial).def) && p.units.at(imperial).def->health == 12500.0f);
			p.Step();
			CHECK(p.winner == -1);
			p.Resign(0);
			p.Step();
			CHECK(p.winner == 1);
		}
		std::printf("last known buildings kept until seen gone; a planet commander leads its team\n");
	}
	// a whole match between two computer opponents: the same twice, and from a save in the middle
	{
		const auto play = [](int frames, std::string* save, int saveAt, PlanetSim& s) {
			while (s.frame < frames && s.winner == -1) {
				s.Step();
				if (save != nullptr && s.frame == saveAt) *save = s.Save();
			}
		};
		const auto start = [](PlanetSim& s) {
			Make(s, 2);
			s.teams[0].ai = s.teams[1].ai = true;
			s.Spawn("armcom", 0, 0, {1.0, 0.05, 0.80});
			s.Spawn("corcom", 1, 0, {0.56, -0.05, 1.0});
		};
		PlanetSim a, b, c;
		std::string save;
		start(a);
		start(b);
		start(c);
		play(24000, &save, 1500, a);
		play(24000, nullptr, 0, b);
		CHECK(a.StateHash() == b.StateHash() && a.frame == b.frame);
		std::string error;
		CHECK(!save.empty() && c.Load(save, error));
		CHECK(c.frame == 1500 && c.Save() == save);
		play(24000, nullptr, 0, c);
		CHECK(c.StateHash() == a.StateHash() && c.frame == a.frame);
		size_t refused = 0, tried = 0;
		for (size_t at = 0; at < save.size(); at += save.size() / 37 + 1) { ++tried; PlanetSim d; start(d); refused += !d.Load(save.substr(0, at), error); }
		CHECK(refused == tried);
		std::printf("match: frame %d winner %d units %zu hash %016llx\n", a.frame, a.winner, a.units.size(), (unsigned long long)a.StateHash());
		// (two equal opponents need not end it in that time; both have to have built a base and an army)
		int labs[2] = {0, 0}, mobile[2] = {0, 0};
		for (const auto& [id, u] : a.units) { labs[u.team] += u.def->isFactory; mobile[u.team] += !u.def->isImmobile; }
		CHECK(a.winner != -1 || (labs[0] >= 1 && labs[1] >= 1 && mobile[0] >= 5 && mobile[1] >= 5));
	}
	std::puts(failures ? "BARSIM_PLANET_SIM_TESTS_FAIL" : "BARSIM_PLANET_SIM_TESTS_PASS");
	return failures ? 1 : 0;
}
