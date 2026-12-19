// BAR native simulation core (GPL v2 or later). The planet game for Godot.
#include <algorithm>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <vector>

#include "barsim/command_units.h"
#include "barsim/planet_sim.h"
#include "barsim/worker_pool.h"

using namespace godot;

namespace {

Vector3 V(const barsim::DVec3& d) { return Vector3(real_t(d.x), real_t(d.y), real_t(d.z)); }
barsim::DVec3 D(const Vector3& v) { return {double(v.x), double(v.y), double(v.z)}; }
std::string S(const String& s) { const CharString u = s.utf8(); return std::string(u.get_data(), size_t(u.length())); }

}  // namespace

class BarPlanetSim : public RefCounted {
	GDCLASS(BarPlanetSim, RefCounted)
	bool workersStarted = false;
	barsim::WorkerPool workers;
	barsim::PlanetSim match;
	const barsim::PlanetSim& sim = match;
	int64_t viewRevision = 0;

	// A same-frame order, restore, or change of vision also invalidates rendered unit rows.
	barsim::PlanetSim& edit() { ++viewRevision; return match; }
	int64_t view_revision() const { return viewRevision; }

protected:
	static void _bind_methods() {
		ClassDB::bind_static_method("BarPlanetSim", D_METHOD("unplane", "data", "bytes_a_sample", "columns", "rows", "floats"), &BarPlanetSim::unplane);
		ClassDB::bind_method(D_METHOD("load_defs", "defs", "combat", "features", "sensors", "planet_units"), &BarPlanetSim::load_defs, DEFVAL(String()), DEFVAL(String()), DEFVAL(String()));
		ClassDB::bind_method(D_METHOD("add_planet", "description", "heights", "metal", "classes"), &BarPlanetSim::add_planet);
		ClassDB::bind_method(D_METHOD("add_gate", "gate"), &BarPlanetSim::add_gate);
		ClassDB::bind_method(D_METHOD("set_teams", "ai"), &BarPlanetSim::set_teams);
		ClassDB::bind_method(D_METHOD("start_with_commander_storage", "team"), &BarPlanetSim::start_with_commander_storage);
		ClassDB::bind_method(D_METHOD("set_seed", "seed"), &BarPlanetSim::set_seed);
		ClassDB::bind_method(D_METHOD("spawn", "def", "team", "planet", "direction", "facing"), &BarPlanetSim::spawn, DEFVAL(Vector3(0, 0, 1)));
		ClassDB::bind_method(D_METHOD("land_unit", "def", "team", "planet", "landing", "position"), &BarPlanetSim::land_unit, DEFVAL(Variant()));
		ClassDB::bind_method(D_METHOD("spawn_at_position", "def", "team", "planet", "position", "facing"), &BarPlanetSim::spawn_at_position, DEFVAL(Vector3(0, 0, 1)));
		ClassDB::bind_method(D_METHOD("step", "count", "viewer"), &BarPlanetSim::step, DEFVAL(-1));
		ClassDB::bind_method(D_METHOD("view_revision"), &BarPlanetSim::view_revision);
		ClassDB::bind_method(D_METHOD("frame"), &BarPlanetSim::frame);
		ClassDB::bind_method(D_METHOD("winner"), &BarPlanetSim::winner);
		ClassDB::bind_method(D_METHOD("units", "viewer"), &BarPlanetSim::units, DEFVAL(-1));
		// the system (PA-PORT-2): orbits, orders to other planets, strategic missiles
		ClassDB::bind_method(D_METHOD("set_target_search_seed", "seed"), &BarPlanetSim::set_target_search_seed);
		ClassDB::bind_method(D_METHOD("set_celestial_attitude","planet","initial_attitude","local_thrust_direction","spin_period","precession_period"), &BarPlanetSim::set_celestial_attitude);
		ClassDB::bind_method(D_METHOD("celestial_orientation","planet"), &BarPlanetSim::celestial_orientation);
		ClassDB::bind_method(D_METHOD("set_celestial_orbit", "planet", "initial", "semimajor", "eccentricity", "signed_mean_motion", "epoch_offset", "periapsis_angle", "clock", "parent", "gravity", "mass"), &BarPlanetSim::set_celestial_orbit, DEFVAL(0.0), DEFVAL(0.0));
		ClassDB::bind_method(D_METHOD("set_command_engine_orbit", "planet", "initial", "focus", "tangent", "period_frames", "eccentricity", "parent", "epoch_mean_anomaly"), &BarPlanetSim::set_command_engine_orbit, DEFVAL(-1), DEFVAL(0.0));
		ClassDB::bind_method(D_METHOD("worldbreaker_fire_frame", "unit"), &BarPlanetSim::worldbreaker_fire_frame);
		ClassDB::bind_method(D_METHOD("sightings", "team"), &BarPlanetSim::sightings);
		ClassDB::bind_method(D_METHOD("planet_center", "planet"), &BarPlanetSim::planet_center);
		ClassDB::bind_method(D_METHOD("planet_destruction_time_us", "planet"), &BarPlanetSim::planet_destruction_time_us);
		ClassDB::bind_method(D_METHOD("planet_destruction_frame", "planet"), &BarPlanetSim::planet_destruction_frame);
		ClassDB::bind_method(D_METHOD("world_order", "team", "unit", "planet", "kind", "direction", "target", "queued", "local_goal"), &BarPlanetSim::world_order, DEFVAL(Vector3()));
		ClassDB::bind_method(D_METHOD("queue_missile", "team", "unit"), &BarPlanetSim::queue_missile);
		ClassDB::bind_method(D_METHOD("launch_missile", "team", "unit", "planet", "direction"), &BarPlanetSim::launch_missile);
		ClassDB::bind_method(D_METHOD("missile_positions", "viewer"), &BarPlanetSim::missile_positions, DEFVAL(-1));
		ClassDB::bind_method(D_METHOD("load_planet_rules", "rules"), &BarPlanetSim::load_planet_rules);
		ClassDB::bind_method(D_METHOD("set_alliance", "first", "second"), &BarPlanetSim::set_alliance);
		ClassDB::bind_method(D_METHOD("allied", "first", "second"), &BarPlanetSim::allied);
		ClassDB::bind_method(D_METHOD("set_eradication_rules", "rules"), &BarPlanetSim::set_eradication_rules);
		ClassDB::bind_method(D_METHOD("has_won", "team"), &BarPlanetSim::has_won);
		ClassDB::bind_method(D_METHOD("impact_credit", "planet"), &BarPlanetSim::impact_credit);
		ClassDB::bind_method(D_METHOD("cancel_queue", "team", "factory", "def", "count"), &BarPlanetSim::cancel_queue);
		ClassDB::bind_method(D_METHOD("cancel_waiting", "team", "factory", "def", "count"), &BarPlanetSim::cancel_waiting);
		ClassDB::bind_method(D_METHOD("set_required_thrust", "planet", "power"), &BarPlanetSim::set_required_thrust);
		ClassDB::bind_method(D_METHOD("thrust_controller", "planet"), &BarPlanetSim::thrust_controller);
		ClassDB::bind_method(D_METHOD("order_planet_smash", "team", "engine", "planet"), &BarPlanetSim::order_planet_smash);
		ClassDB::bind_method(D_METHOD("smash_target", "planet"), &BarPlanetSim::smash_target);
		ClassDB::bind_method(D_METHOD("smash_phase", "planet"), &BarPlanetSim::smash_phase);
		ClassDB::bind_method(D_METHOD("units_for", "team"), &BarPlanetSim::units_for);
		ClassDB::bind_method(D_METHOD("wrecks"), &BarPlanetSim::wrecks);
		ClassDB::bind_method(D_METHOD("rules_version"), &BarPlanetSim::rules_version);
		ClassDB::bind_method(D_METHOD("resign", "team"), &BarPlanetSim::resign);
		ClassDB::bind_method(D_METHOD("set_fog", "on"), &BarPlanetSim::set_fog);
		ClassDB::bind_method(D_METHOD("sees_place", "team", "planet", "direction"), &BarPlanetSim::sees_place);
		ClassDB::bind_method(D_METHOD("fog_layer", "team", "planet", "size", "layer"), &BarPlanetSim::fog_layer);
		ClassDB::bind_method(D_METHOD("explored", "team"), &BarPlanetSim::explored);
		ClassDB::bind_method(D_METHOD("set_explored", "team", "data"), &BarPlanetSim::set_explored);
		ClassDB::bind_method(D_METHOD("unit", "id"), &BarPlanetSim::unit);
		ClassDB::bind_method(D_METHOD("team", "index"), &BarPlanetSim::team);
		ClassDB::bind_method(D_METHOD("events"), &BarPlanetSim::events);
		ClassDB::bind_method(D_METHOD("shots"), &BarPlanetSim::shots);
		ClassDB::bind_method(D_METHOD("order", "team", "unit", "kind", "direction", "target", "def", "queued", "local_goal"), &BarPlanetSim::order, DEFVAL(Vector3()));
		ClassDB::bind_method(D_METHOD("queue", "team", "factory", "def", "count"), &BarPlanetSim::queue);
		ClassDB::bind_method(D_METHOD("build_error", "def", "planet", "direction"), &BarPlanetSim::build_error);
		ClassDB::bind_method(D_METHOD("definition", "name", "builder"), &BarPlanetSim::definition, DEFVAL(String()));
		ClassDB::bind_method(D_METHOD("height", "planet", "direction"), &BarPlanetSim::height);
		ClassDB::bind_method(D_METHOD("tile_heights", "planet", "face", "i", "j", "step"), &BarPlanetSim::tile_heights);
		ClassDB::bind_method(D_METHOD("pick", "planet", "from", "along"), &BarPlanetSim::pick);
		ClassDB::bind_method(D_METHOD("metal_around", "planet", "direction"), &BarPlanetSim::metal_around);
		ClassDB::bind_method(D_METHOD("state_hash"), &BarPlanetSim::state_hash);
		ClassDB::bind_method(D_METHOD("save_state"), &BarPlanetSim::save_state);
		ClassDB::bind_method(D_METHOD("load_state", "data"), &BarPlanetSim::load_state);
	}

public:
	// tools/mapbundle/chunks.py "zstd_frame_plane": byte planes of zigzag-coded differences from the
	// plane through three neighbours, wrapping, back to the samples. Empty when the size is wrong.
	static PackedByteArray unplane(const PackedByteArray& data, int bytes, int columns, int rows, bool floats) {
		PackedByteArray out;
		if ((bytes != 2 && bytes != 4) || columns < 1 || rows < 1 || columns > 4096 || rows > 4096 || int64_t(data.size()) != int64_t(bytes) * columns * rows) return out;
		const int64_t count = int64_t(columns) * rows;
		const uint32_t mask = bytes == 2 ? 0xFFFFu : 0xFFFFFFFFu;
		std::vector<uint32_t> v(static_cast<size_t>(count), 0u);
		const uint8_t* in = data.ptr();
		for (int64_t k = 0; k < count; ++k) {
			uint32_t z = 0;
			for (int b = 0; b < bytes; ++b) z |= uint32_t(in[b * count + k]) << (8 * b);
			const uint32_t r = ((z >> 1) ^ (0u - (z & 1u))) & mask;
			const int64_t x = k % columns, y = k / columns;
			uint32_t s = r;
			if (x > 0) s += v[size_t(k - 1)];
			if (y > 0) s += v[size_t(k - columns)];
			if (x > 0 && y > 0) s -= v[size_t(k - columns - 1)];
			v[size_t(k)] = s & mask;
		}
		out.resize(int64_t(count) * bytes);
		uint8_t* to = out.ptrw();
		for (int64_t k = 0; k < count; ++k) {
			uint32_t s = v[size_t(k)];
			if (floats) s = (s >> 31) ? (s ^ 0x80000000u) : (s ^ 0xFFFFFFFFu);
			for (int b = 0; b < bytes; ++b) to[k * bytes + b] = uint8_t(s >> (8 * b));
		}
		return out;
	}

	String load_defs(const String& defs, const String& combat, const String& features, const String& sensors, const String& planetUnits) {
		std::string error;
		match.game = barsim::CommandPlanetGame();
		return edit().LoadDefs(S(defs), S(combat), error, S(features), S(sensors), S(planetUnits)) ? String() : String(error.c_str());
	}

	// description: {cells, radius, water, metal_scale, blocked: PackedByteArray(256), bridges: [{id, width, points: [{direction: [x, y, z], altitude}]}]}
	String add_planet(const Dictionary& d, const Array& heights, const Array& metal, const Array& classes) {
		barsim::Planet p;
		p.n = int(d.get("cells", 0));
		p.radius = double(d.get("radius", 0.0));
		p.water = double(d.get("water", 0.0));
		p.minimumGroundRadius = double(d.get("minimum_ground_radius",0.0));
		if (!(p.minimumGroundRadius >= 0) || !std::isfinite(p.minimumGroundRadius)) return "invalid minimum ground radius";
		const Dictionary probe = d.get("air_placement_probe",Dictionary{});
		if (!probe.is_empty()) {
			p.airProbeLift = float(probe.get("lift",0.0));
			p.airProbeEndRadius = float(probe.get("end_radius",0.0));
			if (!(p.airProbeLift > 0 && p.airProbeEndRadius > 0) || !std::isfinite(p.airProbeLift) ||
			    !std::isfinite(p.airProbeEndRadius)) return "invalid aircraft placement probe";
		}
		const double tidal = double(d.get("tidal", 0.0));
		p.metalScale = float(double(d.get("metal_scale", 1.0)));
		if (p.n < 32 || p.n > 8192 || (p.n & (p.n - 1)) != 0 || !(p.radius > 0.0) || heights.size() != 6 || metal.size() != 6 || classes.size() != 6) return "planet out of range";
		const PackedByteArray blocked = d.get("blocked", PackedByteArray());
		for (int k = 0; k < 256 && k < blocked.size(); ++k) p.classBlocked[size_t(k)] = blocked[k];
		for (int f = 0; f < 6; ++f) {
			const PackedByteArray h = heights[f], m = metal[f], c = classes[f];
			const size_t corners = size_t(p.n + 1) * size_t(p.n + 1), cells = size_t(p.n / 2) * size_t(p.n / 2);
			if (size_t(h.size()) != corners * 4 || size_t(m.size()) != cells || size_t(c.size()) != cells) return "planet layers have the wrong size";
			p.height[size_t(f)].resize(corners);
			memcpy(p.height[size_t(f)].data(), h.ptr(), corners * 4);
			p.metal[size_t(f)].assign(m.ptr(), m.ptr() + cells);
			p.terrainClass[size_t(f)].assign(c.ptr(), c.ptr() + cells);
		}
		const Array bridges = d.get("bridges", Array());
		for (int k = 0; k < bridges.size(); ++k) {
			const Dictionary b = bridges[k];
			barsim::PlanetBridge bridge;
			bridge.id = S(b["id"]);
			bridge.width = double(b["width"]);
			const Array points = b["points"];
			for (int q = 0; q < points.size(); ++q) {
				const Dictionary point = points[q];
				const Array at = point["direction"];
				bridge.points.push_back({double(at[0]), double(at[1]), double(at[2])});
				bridge.altitude.push_back(double(point["altitude"]));
			}
			if (bridge.points.size() < 2) return "a bridge without a deck";
			p.bridges.push_back(bridge);
		}
		const PackedByteArray detail = d.get("contact_detail", PackedByteArray());
		std::string error;
		if (!p.LoadContactDetail(detail.ptr(), size_t(detail.size()), error)) return String(error.c_str());
		const PackedByteArray voxels = d.get("navigation_voxels", PackedByteArray());
		const PackedByteArray sectors = d.get("navigation_sectors", PackedByteArray());
		if (!p.LoadNavigationVoxels(voxels.ptr(),size_t(voxels.size()),error,sectors.ptr(),size_t(sectors.size()))) return String(error.c_str());
		const PackedByteArray triangles = d.get("contact_triangles", PackedByteArray());
		if (!p.LoadContactTriangles(triangles.ptr(), size_t(triangles.size()), error)) return String(error.c_str());
		if (!p.SeamsAgree()) return "planet seams disagree";
		edit().tidal.resize(sim.planets.size(), 0.0);
		edit().tidal.push_back(tidal);
		edit().planets.push_back(std::move(p));
		return "";
	}

	void add_gate(const Dictionary& g) {
		const Array a = g["entry"], b = g["exit"];
		edit().gates.push_back({S(g["id"]), int(g["from"]), int(g["to"]), {double(a[0]), double(a[1]), double(a[2])}, {double(b[0]), double(b[1]), double(b[2])}, double(g.get("reach", 64.0)), int(g.get("frames", 300))});
	}
	void set_teams(const PackedByteArray& ai) {
		auto& teams = edit().teams;
		teams.assign(size_t(std::min<int64_t>(ai.size(), 32)), {});
		for (size_t k = 0; k < teams.size(); ++k) teams[k].ai = ai[int64_t(k)] != 0;
	}
	bool start_with_commander_storage(int team) { return edit().StartWithCommanderStorage(team); }
	void set_seed(int64_t seed) { edit().rng = uint64_t(seed) * 2685821657736338717ull + 1ull; }
	int spawn(const String& def, int team, int planet, const Vector3& at, const Vector3& facing) { return edit().Spawn(S(def), team, planet, D(at), true, D(facing)); }
	int land_unit(const String& def, int team, int planet, const Vector3& landing, const Variant& position) {
		if (position.get_type() == Variant::NIL) return edit().LandUnit(S(def), team, planet, D(landing));
		if (position.get_type() != Variant::VECTOR3) return -1;
		const auto at = D(Vector3(position));
		return edit().LandUnit(S(def), team, planet, D(landing), &at);
	}
	int spawn_at_position(const String& def, int team, int planet, const Vector3& at, const Vector3& facing) {
		return edit().Spawn(S(def), team, planet, D(at), true, D(facing), barsim::PlanetSim::SpawnSpace::LocalPosition);
	}
	// viewer: the team the events are for (-1: all of them). A team gets what happens to its own and
	// its allies' units, what happens where it sees, and what every team learns (craters, planets meeting
	// and breaking, teams lost, the end).
	void step(int count, int viewer) {
		if (sim.planets.size() > 1 && sim.units.size() >= 64 && !workersStarted) {
			workers.SetThreads(barsim::StepThreadsFor(barsim::FastCores()));
			edit().SetWorkers(&workers);
			workersStarted = true;
		}
		std::vector<barsim::PlanetEvent> all;
		for (int k = 0; k < count; ++k) {
			edit().Step();
			for (const auto& e : sim.events)
				if (viewer < 0 || visible_event(viewer, e)) all.push_back(e);
		}
		edit().events = std::move(all);
	}
	bool visible_event(int viewer, const barsim::PlanetEvent& e) const {
		using E = barsim::PlanetEvent;
		if (e.kind == E::Crater || e.kind == E::PlanetContact || e.kind == E::PlanetDestroyed || e.kind == E::PlanetWeaponFired || e.kind == E::TeamLost || e.kind == E::GameOver) return true;
		const auto u = sim.units.find(e.unit);
		if (e.kind != E::Wrecked && u != sim.units.end() && sim.Allied(u->second.team, viewer)) return true;
		if (e.planet < 0 || size_t(e.planet) >= sim.planets.size()) return false;
		if (e.kind == E::Shot && (u == sim.units.end() || !sim.Seen(u->second, viewer)) && !sees_place(viewer, e.planet, V(e.from))) return false;
		return sees_place(viewer, e.planet, V(e.at));
	}
	int frame() const { return sim.frame; }
	int winner() const { return sim.winner; }

	Dictionary row(const barsim::PlanetUnit& u) const {
		Dictionary d;
		const double r = sim.planets[size_t(u.planet)].radius + u.altitude;
		d["id"] = u.id;
		d["def"] = String(u.def->name.c_str());
		d["team"] = u.team;
		d["planet"] = u.planet;
		d["direction"] = V(u.dir);
		d["position"] = Vector3(real_t(u.dir.x * r), real_t(u.dir.y * r), real_t(u.dir.z * r));
		d["front"] = V(u.front);
		if (u.attitude) {
			const auto& q = *u.attitude;
			const Quaternion rotation(q.x, q.y, q.z, q.r);
			d["orientation"] = rotation;
			d["front"] = rotation.normalized().xform(Vector3(0, -1, 0));
			d["body_up"] = rotation.normalized().xform(Vector3(0, 0, 1));
		}
		d["health"] = u.health;
		d["max_health"] = u.def->health;
		d["progress"] = u.progress;
		d["orders"] = int(u.orders.size());
		d["transit"] = u.transitUntil >= 0;
		d["on_deck"] = u.onDeck;
		d["immobile"] = u.def->isImmobile;
		d["factory"] = u.def->isFactory;
		d["builder"] = u.def->buildSpeed > 0.0f && !u.def->buildOptions.empty();
		d["queue"] = int(u.queue.size());
		if (u.def->isFactory) d["cooldown_frames"] = std::max<int64_t>(0, u.factoryReadyFrame - sim.frame);
		d["radius"] = u.def->radius;
		d["speed"] = u.speed;
		d["shield"] = u.shieldDown ? 0.0 : u.shield;
		d["cloaked"] = u.cloaked;
		d["target"] = u.target;
		int stock = 0;
		for (int s : u.stock) stock += s;
		d["stock"] = stock;
		d["sight"] = sim.SightOf(u);
		d["system_position"] = V(sim.SystemPosition(u));
		d["flight"] = u.flight.Active();                      // (between planets without a gate)
		d["destination_planet"] = u.flight.Active() ? u.flight.to : u.planet;
		d["carrier"] = u.carrier;
		d["passenger"] = u.passenger;
		d["transport"] = barsim::PlanetSim::FliesBetweenPlanets(*u.def);
		// a launcher's missiles: ready, and being built (a launcher builds them by itself)
		bool launcher = false, interceptor = false;
		int building = 0;
		if (const barsim::CombatUnitDef* c = sim.defs.CombatOf(*u.def); c != nullptr && !u.stock.empty())
			for (size_t k = 0; k < c->weapons.size() && k < u.stock.size(); ++k) {
				const int w = c->weapons[k].def;
				if (w < 0 || !sim.defs.combat.weaponDefs[size_t(w)].stockpile) continue;
				launcher = true;
				interceptor |= sim.defs.combat.weaponDefs[size_t(w)].interceptor != 0;
				building += u.stocking[k] > 0.0;
			}
		d["strategic_launcher"] = launcher;
		d["weapon_fire_frame"] = u.firesAt;
		d["interceptor"] = interceptor;
		d["missiles_ready"] = stock;
		d["missiles_queued"] = building;
		return d;
	}
	// every unit (viewer -1), or a team's own and those it sees
	Array units(int viewer) const {
		Array out;
		for (const auto& [id, u] : sim.units)
			if (viewer < 0 || sim.Seen(u, viewer)) out.push_back(row(u));
		return out;
	}
	// The enemy buildings a team saw and has not seen gone: {"unit", "def", "planet", "direction", "front", "position"}.
	Array sightings(int team) const {
		Array out;
		for (const auto& [key, k] : sim.Sightings()) {
			if (key.first != team) continue;
			const barsim::UnitDef* d = sim.defs.Find(k.def);
			Dictionary row;
			row["unit"] = key.second;
			row["def"] = String(d != nullptr ? d->name.c_str() : "");
			row["planet"] = k.planet;
			row["direction"] = V(k.dir);
			row["front"] = V(k.front);
			const double r = sim.planets[size_t(k.planet)].radius + sim.planets[size_t(k.planet)].HeightAt(k.dir);
			row["position"] = V(k.dir) * real_t(r);
			out.push_back(row);
		}
		return out;
	}
	// the frame a planet weapon's charge breaks its planet (-1: none charging)
	int worldbreaker_fire_frame(int unit) const { const auto it = sim.units.find(unit); return it == sim.units.end() ? -1 : it->second.firesAt; }
	bool set_target_search_seed(int64_t seed) {
		return seed > 0 && seed <= UINT32_MAX && edit().SetTargetSearchSeed(uint32_t(seed));
	}
	bool set_celestial_attitude(int planet, Quaternion q, Vector3 thrust, double spinPeriod, double precessionPeriod) {
		return edit().SetCelestialAttitude(planet,{q.x,q.y,q.z,q.w},D(thrust),float(spinPeriod),float(precessionPeriod));
	}
	Quaternion celestial_orientation(int planet) const {
		const auto q=sim.CelestialOrientation(planet);
		return {q.x,q.y,q.z,q.r};
	}
	bool set_celestial_orbit(int planet, const Vector3& initial, double axis, double e, double motion, double offset, double apsis, double clock, int parent, double gravity, double mass) {
		barsim::CelestialElements elements{float(axis), float(motion), float(offset), float(apsis), float(clock), sim.frame, float(gravity), float(mass)};
		return edit().SetCelestialOrbit(planet, D(initial), elements, float(e), parent);
	}
	bool set_command_engine_orbit(int planet, const Vector3& initial, const Vector3& focus, const Vector3& tangent, double period, double eccentricity, int parent, double epochMeanAnomaly) {
		barsim::PlanetOrbit o;
		o.parent = parent;
		o.initial = D(initial);
		o.focus = D(focus);
		o.tangent = D(tangent);
		o.periodFrames = period;
		o.eccentricity = eccentricity;
		o.epochMeanAnomaly = epochMeanAnomaly;
		return edit().SetOrbit(planet, o);
	}
	Vector3 planet_center(int planet) const { return V(sim.PlanetCenter(planet)); }
	int64_t planet_destruction_time_us(int planet) const { return sim.DestructionTimeUs(planet); }
	int planet_destruction_frame(int planet) const { return sim.DestructionFrame(planet); }
	String world_order(int team, int unit, int planet, const String& kind, const Vector3& at, int target, bool queued, const Vector3& localGoal) {
		barsim::PlanetOrder o;
		if (kind == "move") o.kind = barsim::PlanetOrder::Move;
		else if (kind == "attack") o.kind = barsim::PlanetOrder::Attack;
		else if (kind == "fight") o.kind = barsim::PlanetOrder::Fight;
		else if (kind == "unload") o.kind = barsim::PlanetOrder::Unload;
		else if (kind == "patrol") o.kind = barsim::PlanetOrder::Patrol;
		else if (kind == "attack_ground") o.kind = barsim::PlanetOrder::AttackGround;
		else return "not an order for another planet";
		o.localGoal = D(localGoal);
		o.at = localGoal == Vector3() ? D(at) : o.localGoal;
		o.target = target;
		return String(edit().WorldOrder(team, unit, planet, o, queued).c_str());
	}
	// planet engines: {"engines": [{"unit", "thrust"}], "required_thrust": [{"planet", "power"}]}
	String load_planet_rules(const String& rules) {
		std::string error;
		return edit().LoadPlanetRules(S(rules), error) ? String() : String(error.c_str());
	}
	bool set_required_thrust(int planet, double power) { return edit().SetRequiredThrust(planet, power); }
	bool set_alliance(int first, int second) { return edit().SetAlliance(first, second); }
	bool allied(int first, int second) const { return sim.Allied(first, second); }
	bool set_eradication_rules(int rules) { return edit().SetEradicationRules(rules); }
	bool has_won(int team) const { return sim.HasWon(team); }
	int impact_credit(int planet) const { return sim.ImpactCredit(planet); }
	String cancel_queue(int team, int factory, const String& def, int count) { return String(edit().CancelProduction(team, factory, S(def), count, true).c_str()); }
	String cancel_waiting(int team, int factory, const String& def, int count) { return String(edit().CancelProduction(team, factory, S(def), count, false).c_str()); }
	int thrust_controller(int planet) const { return sim.ThrustController(planet); }
	String order_planet_smash(int team, int engine, int planet) { return String(edit().OrderPlanetSmash(team, engine, planet).c_str()); }
	int smash_target(int planet) const { return sim.SmashTarget(planet); }
	// "" in its orbit, "moving" on its way to another planet, "stopped" out of its orbit where its push was lost
	String smash_phase(int planet) const { return sim.SmashTarget(planet) >= 0 ? "moving" : (sim.SmashStopped(planet) ? "stopped" : ""); }
	String queue_missile(int team, int unit) const { return String(sim.QueueMissile(team, unit).c_str()); }
	String launch_missile(int team, int unit, int planet, const Vector3& at) { return String(edit().LaunchMissile(team, unit, planet, D(at)).c_str()); }
	// Where the missiles between planets are (system space): a team's own, and others' once they come
	// down on a planet where it has a unit.
	PackedVector3Array missile_positions(int viewer) const {
		PackedVector3Array out;
		for (const auto& s : sim.shots) {
			if (s.fromPlanet < 0) continue;
			bool shown = viewer < 0 || s.team == viewer;
			if (!shown && sim.frame >= barsim::PlanetSim::Descending(s))
				for (const auto& [id, u] : sim.units)
					if (u.team == viewer && u.planet == s.planet && u.transitUntil < 0) { shown = true; break; }
			if (shown) out.push_back(V(sim.ShotPosition(s)));
		}
		return out;
	}
	// what a team knows of: its own units, those it sees, and for those only its radar has, where they are
	Array units_for(int team) const {
		Array out;
		for (const auto& [id, u] : sim.units) {
			if (!sim.Known(u, team)) continue;
			Dictionary d = row(u);
			d["radar"] = !sim.Seen(u, team);
			if (d["radar"]) {
				d["def"] = String();
				d["health"] = d["max_health"] = 1.0;
				d["shield"] = 0.0;
				d["orders"] = d["queue"] = 0;
			}
			out.push_back(d);
		}
		return out;
	}
	Array wrecks() const {
		Array out;
		for (const auto& [id, w] : sim.wrecks) {
			const barsim::FeatureDef& f = sim.defs.featureDefs[size_t(w.def)];
			Dictionary d;
			const double r = sim.planets[size_t(w.planet)].radius + w.altitude;
			d["id"] = id;
			d["def"] = String(f.name.c_str());
			d["model"] = String(f.model.c_str());
			d["planet"] = w.planet;
			d["direction"] = V(w.dir);
			d["position"] = Vector3(real_t(w.dir.x * r), real_t(w.dir.y * r), real_t(w.dir.z * r));
			d["front"] = V(w.front);
			d["metal"] = f.metal * w.left;
			d["energy"] = f.energy * w.left;
			d["radius"] = f.radius;
			d["height"] = f.height;
			out.push_back(d);
		}
		return out;
	}
	// raised whenever the same orders give other frames than before
	String rules_version() const { return "planet rules 2"; }
	void resign(int team) { edit().Resign(team); }
	void set_fog(bool on) { edit().fog = on; }
	bool sees_place(int team, int planet, const Vector3& direction) const {
		if (!sim.fog) return true;
		const barsim::DVec3 at = D(direction.normalized());
		for (const auto& [id, u] : sim.units)
			if (sim.Allied(u.team, team) && u.planet == planet && !u.dead && u.transitUntil < 0 && Covers(u, at)) return true;
		return false;
	}
	// how far from a unit a place is, in its sight, squared
	double Away(const barsim::PlanetUnit& u, const barsim::DVec3& at) const {
		const double x = u.dir.x - at.x, y = u.dir.y - at.y, z = u.dir.z - at.z;
		const double reach = std::max(sim.SightOf(u) * (u.progress >= 1.0 ? 1.0 : 0.3), 1.0) / sim.planets[size_t(u.planet)].radius;
		return (x * x + y * y + z * z) / (reach * reach);
	}
	bool Covers(const barsim::PlanetUnit& u, const barsim::DVec3& at) const { return Away(u, at) <= 1.0; }
	// A layer of a cubemap (+x -x +y -y +z -z): 255 in sight now, 120 seen once, 0 never. What has been seen
	// is kept here (it is what the player knows, no part of the match).
	std::map<std::pair<int, int>, std::vector<uint8_t>> explored_;
	PackedByteArray fog_layer(int team, int planet, int size, int layer) {
		PackedByteArray data;
		if (planet < 0 || size_t(planet) >= sim.planets.size() || size < 8 || size > 256 || layer < 0 || layer > 5) return data;
		auto& known = explored_[{team, planet}];
		if (known.size() != size_t(size) * size_t(size) * 6) known.assign(size_t(size) * size_t(size) * 6, 0);
		std::vector<const barsim::PlanetUnit*> eyes;
		for (const auto& [id, u] : sim.units)
			if (u.team == team && u.planet == planet && !u.dead && u.transitUntil < 0) eyes.push_back(&u);
		data.resize(int64_t(size) * size);
		uint8_t* to = data.ptrw();
		for (int y = 0; y < size; ++y)
			for (int x = 0; x < size; ++x) {
				const double u = (x + 0.5) / size * 2.0 - 1.0, v = (y + 0.5) / size * 2.0 - 1.0;
				const barsim::DVec3 q = layer == 0 ? barsim::DVec3{1, -v, -u} : layer == 1 ? barsim::DVec3{-1, -v, u} : layer == 2 ? barsim::DVec3{u, 1, v} : layer == 3 ? barsim::DVec3{u, -1, -v} : layer == 4 ? barsim::DVec3{u, -v, 1} : barsim::DVec3{-u, -v, -1};
				const double l = 1.0 / std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
				const barsim::DVec3 at{q.x * l, q.y * l, q.z * l};
				bool seen = !sim.fog;
				double away = seen ? 0.0 : 2.0;
				for (size_t k = 0; k < eyes.size() && away > 0.75; ++k) away = std::min(away, Away(*eyes[k], at));
				seen = away <= 1.0;
				uint8_t& once = known[size_t(layer) * size_t(size) * size_t(size) + size_t(y) * size_t(size) + size_t(x)];
				if (seen) once = 1;
				to[y * size + x] = seen ? uint8_t(255.0 - std::max(0.0, away - 0.75) * 540.0) : (once ? 120 : 0);
			}
		return data;
	}
	Dictionary explored(int team) const {
		Dictionary out;
		for (const auto& [key, data] : explored_) {
			if (key.first != team) continue;
			PackedByteArray b;
			b.resize(int64_t(data.size()));
			memcpy(b.ptrw(), data.data(), data.size());
			out[key.second] = b;
		}
		return out;
	}
	void set_explored(int team, const Dictionary& from) {
		const Array keys = from.keys();
		for (int k = 0; k < keys.size(); ++k) {
			const PackedByteArray b = from[keys[k]];
			explored_[{team, int(keys[k])}].assign(b.ptr(), b.ptr() + b.size());
		}
	}
	Dictionary unit(int id) const {
		const auto it = sim.units.find(id);
		return it == sim.units.end() ? Dictionary() : row(it->second);
	}
	Dictionary team(int index) const {
		Dictionary d;
		if (index < 0 || size_t(index) >= sim.teams.size()) return d;
		const auto& t = sim.teams[size_t(index)];
		d["metal"] = t.metal;
		d["energy"] = t.energy;
		d["metal_storage"] = t.metalStorage;
		d["energy_storage"] = t.energyStorage;
		d["metal_income"] = t.metalIncome;
		d["energy_income"] = t.energyIncome;
		d["metal_use"] = t.metalUse;
		d["energy_use"] = t.energyUse;
		d["lost"] = t.lost;
		return d;
	}
	// The shots on their way (presentation): {"planet", "owner", "team", "weapon", "weapon_name",
	// "from", "to" (planet-centred positions), "arrives" (the frame it lands)}.
	Array shots() const {
		Array out;
		for (const auto& s : sim.shots) {
			if (s.planet < 0 || size_t(s.planet) >= sim.planets.size()) continue;
			Dictionary d;
			const double r = sim.planets[size_t(s.planet)].radius;
			d["planet"] = s.planet;
			d["owner"] = s.owner;
			d["team"] = s.team;
			d["arrives"] = s.arrives;
			d["from"] = V(s.from) * real_t(r + s.fromAltitude);
			d["to"] = V(s.to) * real_t(r + s.toAltitude);
			if (s.weapon >= 0 && size_t(s.weapon) < sim.defs.combat.weaponDefs.size()) {
				d["weapon"] = String(sim.defs.combat.weaponDefs[size_t(s.weapon)].typeName.c_str());
				d["weapon_name"] = String(sim.defs.combat.weaponDefs[size_t(s.weapon)].name.c_str());
			}
			out.push_back(d);
		}
		return out;
	}
	Array events() const {
		static const char* NAMES[] = {"shot", "hit", "death", "crater", "created", "finished", "departed", "arrived", "team_lost", "game_over", "shield", "wrecked", "intercepted", "unload_blocked", "planet_contact", "planet_destroyed", "planet_weapon_fired"};
		Array out;
		for (const auto& e : sim.events) {
			Dictionary d;
			d["kind"] = NAMES[int(e.kind)];
			d["frame"] = e.frame;
			if (e.timeUs >= 0) d["time_us"] = e.timeUs;
			d["planet"] = e.planet;
			d["unit"] = e.unit;
			const double r = sim.planets.empty() ? 0.0 : sim.planets[size_t(e.planet)].radius;
			const double radius = r + e.altitude;
			d["at"] = V({e.at.x*radius,e.at.y*radius,e.at.z*radius});
			d["size"] = e.size;
			d["from"] = V(e.from) * real_t(r + e.fromAltitude);
			if (e.assignedTarget >= 0) d["assigned_target"] = e.assignedTarget;
			if (e.struckUnit >= 0) d["hit_unit"] = e.struckUnit;
			if (e.kind == barsim::PlanetEvent::PlanetContact) d["other_planet"] = e.otherPlanet;
			if (e.weapon >= 0 && size_t(e.weapon) < sim.defs.combat.weaponDefs.size()) {
				d["weapon"] = String(sim.defs.combat.weaponDefs[size_t(e.weapon)].typeName.c_str());
				d["weapon_name"] = String(sim.defs.combat.weaponDefs[size_t(e.weapon)].name.c_str());
			}
			out.push_back(d);
		}
		return out;
	}
	String order(int team, int unit, const String& kind, const Vector3& at, int target, const String& def, bool queued, const Vector3& localGoal) {
		static const char* NAMES[] = {"stop", "move", "attack", "fight", "build", "transfer", "repair", "reclaim", "resurrect", "cloak", "load", "unload", "fly", "patrol", "attack_ground", "assist", "board"};
		barsim::PlanetOrder o;
		bool known = false;
		for (int k = 0; k < 17; ++k)
			if (kind == String(NAMES[k])) { o.kind = barsim::PlanetOrder::Kind(k); known = true; }
		if (!known) return "no such order";
		o.localGoal = D(localGoal);
		o.at = localGoal == Vector3() ? D(at) : o.localGoal;
		o.target = target;
		if (o.kind == barsim::PlanetOrder::Build) {
			const barsim::UnitDef* d = sim.defs.FindByName(S(def));
			if (d == nullptr) return "no such unit";
			o.def = d->id;
		}
		return String(edit().Give(team, unit, o, queued).c_str());
	}
	String queue(int team, int factory, const String& def, int count) { return String(edit().Queue(team, factory, S(def), count).c_str()); }
	String build_error(const String& def, int planet, const Vector3& at) const {
		const barsim::UnitDef* d = sim.defs.FindByName(S(def));
		return d == nullptr ? String("no such unit") : String(sim.BuildError(*d, planet, D(at)).c_str());
	}
	Dictionary definition(const String& name, const String& builder) const {
		Dictionary d;
		const barsim::UnitDef* u = sim.defs.FindByName(S(name));
		if (u == nullptr) return d;
		d["name"] = name;
		d["metal"] = u->metalCost;
		const auto* tool = builder.is_empty() ? nullptr : sim.defs.FindByName(S(builder));
		d["energy"] = tool == nullptr ? u->energyCost : sim.BuildCost(*tool, *u).energy;
		d["model"] = String(u->modelName.c_str());
		d["footprint"] = Vector2i(u->xsize, u->zsize);
		d["radius"] = u->radius;
		d["height"] = u->height;
		d["immobile"] = u->isImmobile;
		d["sight"] = u->sightDistance;
		d["can_cloak"] = sim.SensorOf(*u).canCloak;
		d["can_resurrect"] = u->canResurrect && u->resurrectSpeed > 0.0f;
		d["jammer"] = sim.SensorOf(*u).jammer;
		d["speed"] = u->speed;
		if (const barsim::WeaponDef* s = sim.ShieldOf(*u)) {
			d["shield_radius"] = s->shieldRadius;
			d["shield_power"] = s->shieldPower;
		}
		Array can;
		for (const auto& n : u->buildOptionNames) can.push_back(String(n.c_str()));
		d["build_options"] = can;
		// what it blows up as when it dies (the weapon's name; "" when none)
		const barsim::CombatUnitDef* combat = sim.defs.CombatOf(*u);
		d["death_explosion"] = combat != nullptr && combat->deathExplosionDef >= 0 && size_t(combat->deathExplosionDef) < sim.defs.combat.weaponDefs.size() ? String(sim.defs.combat.weaponDefs[size_t(combat->deathExplosionDef)].name.c_str()) : String();
		return d;
	}
	double height(int planet, const Vector3& direction) const { return size_t(planet) < sim.planets.size() ? sim.planets[size_t(planet)].HeightAt(D(direction.normalized())) : 0.0; }

	// 35 x 35 heights of a tile and its border (clamped to the face), and 33 x 33 normals as Vector3.
	// How much of the sky a place sees (1: all of it), from the ground round it in eight ways out
	// to 300 elmos, the planet's curve counted (as horizon maps do, Timonen 2010): for drawing only.
	static double Sky(const barsim::Planet& p, const barsim::DVec3& d, double here) {
		static constexpr double FAR[5] = {12.0, 30.0, 70.0, 150.0, 300.0};
		const barsim::DVec3 helper = std::fabs(d.y) < 0.9 ? barsim::DVec3{0, 1, 0} : barsim::DVec3{1, 0, 0};
		barsim::DVec3 e1{d.y * helper.z - d.z * helper.y, d.z * helper.x - d.x * helper.z, d.x * helper.y - d.y * helper.x};
		const double l1 = std::sqrt(e1.x * e1.x + e1.y * e1.y + e1.z * e1.z);
		e1 = {e1.x / l1, e1.y / l1, e1.z / l1};
		const barsim::DVec3 e2{d.y * e1.z - d.z * e1.y, d.z * e1.x - d.x * e1.z, d.x * e1.y - d.y * e1.x};
		const double top = here + std::max(0.0, p.water - here) ;
		double hidden = 0.0;
		for (int k = 0; k < 8; ++k) {
			const double c = std::cos(k * 0.7853981633974483), s = std::sin(k * 0.7853981633974483);
			double most = 0.0;
			for (double far : FAR) {
				const double t = far / p.radius;
				barsim::DVec3 q{d.x + (e1.x * c + e2.x * s) * t, d.y + (e1.y * c + e2.y * s) * t, d.z + (e1.z * c + e2.z * s) * t};
				const double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
				q = {q.x / l, q.y / l, q.z / l};
				const double rise = std::max(p.HeightAt(q), p.water) - top - far * far / (2.0 * p.radius);
				most = std::max(most, rise / std::sqrt(rise * rise + far * far));
			}
			hidden += most;
		}
		return 1.0 - hidden / 8.0;
	}

	Dictionary tile_heights(int planet, int face, int i, int j, int step) const {
		Dictionary out;
		if (planet < 0 || size_t(planet) >= sim.planets.size() || face < 0 || face > 5 || step < 1) return out;
		const barsim::Planet& p = sim.planets[size_t(planet)];
		if (i < 0 || j < 0 || i + 32 * step > p.n || j + 32 * step > p.n) return out;
		PackedFloat32Array h;
		PackedVector3Array normals;
		h.resize(33 * 33);
		normals.resize(33 * 33);
		PackedFloat32Array sky;
		sky.resize(33 * 33);
		float* hp = h.ptrw();
		Vector3* np = normals.ptrw();
		float* sp = sky.ptrw();
		for (int y = 0; y <= 32; ++y)
			for (int x = 0; x <= 32; ++x) {
				const int a = i + x * step, b = j + y * step;
				hp[y * 33 + x] = p.height[size_t(face)][size_t(b) * size_t(p.n + 1) + size_t(a)];
				// from the four cells round the corner (over a seam, the cells beyond it)
				barsim::DVec3 n{0, 0, 0};
				std::array<barsim::PlanetCell, 3> all;
				const int copies = p.Copies(face, a, b, all);
				for (int c = 0; c < copies; ++c)
					for (int q = 0; q < 4; ++q) {
						const barsim::PlanetCell cell{all[size_t(c)].face, all[size_t(c)].i - (q & 1), all[size_t(c)].j - (q >> 1)};
						if (cell.i < 0 || cell.j < 0 || cell.i >= p.n || cell.j >= p.n) continue;
						const barsim::DVec3 m = p.CellNormal(cell);
						n = {n.x + m.x, n.y + m.y, n.z + m.z};
					}
				np[y * 33 + x] = V(n).normalized();
				sp[y * 33 + x] = float(Sky(p, p.Direction(face, a, b), hp[y * 33 + x]));
			}
		out["heights"] = h;
		out["normals"] = normals;
		out["sky"] = sky;
		return out;
	}

	// Where a ray meets the ground: {"hit", "direction", "position"}.
	Dictionary pick(int planet, const Vector3& from, const Vector3& along) const {
		Dictionary out;
		out["hit"] = false;
		if (planet < 0 || size_t(planet) >= sim.planets.size()) return out;
		const barsim::Planet& p = sim.planets[size_t(planet)];
		double highest = 0.0;
		for (const auto& f : p.height) for (float h : f) highest = std::max(highest, double(h));
		const barsim::DVec3 o = D(from), d = D(along.normalized());
		const double R = p.radius + highest + 1.0;
		const double b = o.x * d.x + o.y * d.y + o.z * d.z, c = o.x * o.x + o.y * o.y + o.z * o.z - R * R;
		const double disc = b * b - c;
		if (disc < 0.0) return out;
		double t = std::max(0.0, -b - std::sqrt(disc));
		const double end = -b + std::sqrt(disc);
		const auto above = [&](double at) {
			const barsim::DVec3 q{o.x + d.x * at, o.y + d.y * at, o.z + d.z * at};
			const double r = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
			return r - p.radius - std::max(p.HeightAt({q.x / r, q.y / r, q.z / r}), p.water);
		};
		for (double step = 6.0; t < end; t += step) {
			const double gap = above(t);
			if (gap <= 0.0) {
				double lo = t - step, hi = t;
				for (int k = 0; k < 16; ++k) { const double mid = (lo + hi) * 0.5; (above(mid) > 0.0 ? lo : hi) = mid; }
				const Vector3 at = from + along.normalized() * real_t(hi);
				out["hit"] = true;
				out["position"] = at;
				out["direction"] = at.normalized();
				return out;
			}
			step = std::clamp(gap * 0.4, 2.0, 200.0);
		}
		return out;
	}
	double metal_around(int planet, const Vector3& direction) const { return size_t(planet) < sim.planets.size() ? sim.planets[size_t(planet)].MetalAround(D(direction.normalized()), sim.extractorRadius) : 0.0; }
	String state_hash() const { return String::num_uint64(sim.StateHash(), 16).lpad(16, "0"); }
	PackedByteArray save_state() const {
		const std::string s = sim.Save();
		PackedByteArray out;
		out.resize(int64_t(s.size()));
		memcpy(out.ptrw(), s.data(), s.size());
		return out;
	}
	String load_state(const PackedByteArray& data) {
		std::string error;
		return edit().Load(std::string(reinterpret_cast<const char*>(data.ptr()), size_t(data.size())), error) ? String() : String(error.c_str());
	}
};

// The name Command's deck (godot/deck) asks for: the same class.
class CommandPlanetSim : public BarPlanetSim {
	GDCLASS(CommandPlanetSim, BarPlanetSim)

protected:
	static void _bind_methods() {}
};

extern "C" {

GDExtensionBool GDE_EXPORT barplanet_library_init(GDExtensionInterfaceGetProcAddress get_proc_address, GDExtensionClassLibraryPtr library, GDExtensionInitialization* initialization) {
	GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
	init.register_initializer([](ModuleInitializationLevel level) { if (level == MODULE_INITIALIZATION_LEVEL_SCENE) { ClassDB::register_class<BarPlanetSim>(); ClassDB::register_class<CommandPlanetSim>(); } });
	init.register_terminator([](ModuleInitializationLevel) {});
	init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}

}
