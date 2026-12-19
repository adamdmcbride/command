// BAR native simulation core (GPL v2 or later).
#include "barsim/planet_sim.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>

#include "barsim/fmath.h"
#include "barsim/json.h"
#include "barsim/worker_pool.h"
#include "celestial_math.h"
#include "planet_spatial_order.h"

namespace barsim {
namespace {

constexpr double STEP = 1.0 / 30.0;
constexpr int ROUTES_PER_FRAME = 2;

bool Finite(const DVec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
double Dot(const DVec3& a, const DVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
DVec3 Add(const DVec3& a, const DVec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
DVec3 Sub(const DVec3& a, const DVec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec3 Mul(const DVec3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
DVec3 Cross(const DVec3& a, const DVec3& b) { return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}; }
double Length(const DVec3& a) { return std::sqrt(Dot(a, a)); }
DVec3 Unit(const DVec3& a) { const double l = Length(a); return l > 0.0 ? Mul(a, 1.0 / l) : DVec3{0, 1, 0}; }
// `a` without its part along `up`, unit length (any tangent when there is none)
DVec3 Tangent(const DVec3& a, const DVec3& up) {
	DVec3 t = Sub(a, Mul(up, Dot(a, up)));
	if (Dot(t, t) < 1e-18) {
		const DVec3 other = std::fabs(up.x) < 0.9 ? DVec3{1, 0, 0} : DVec3{0, 1, 0};
		t = Sub(other, Mul(up, Dot(other, up)));
	}
	return Unit(t);
}
// Moves along the sphere by `arc` radians (small): the chord step, put back on it.
DVec3 Advance(const DVec3& dir, const DVec3& tangent, double arc) { return Unit(Add(dir, Mul(tangent, arc))); }

bool Straight(WeaponType t) { return t != WeaponType::Cannon && t != WeaponType::StarburstLauncher && t != WeaponType::AircraftBomb && t != WeaponType::MissileLauncher; }

struct Writer {
	std::string out;
	template <class T> void Put(const T& v) { out.append(reinterpret_cast<const char*>(&v), sizeof(T)); }
	void Vec(const DVec3& v) { Put(v.x); Put(v.y); Put(v.z); }
	void Text(const std::string& s) { Put(uint32_t(s.size())); out += s; }
};
struct Reader {
	const std::string& in;
	size_t at = 0;
	bool ok = true;
	template <class T> T Get() {
		T v{};
		if (at + sizeof(T) > in.size()) { ok = false; return v; }
		std::memcpy(&v, in.data() + at, sizeof(T));
		at += sizeof(T);
		return v;
	}
	DVec3 Vec() { const double x = Get<double>(), y = Get<double>(), z = Get<double>(); return {x, y, z}; }
	std::string Text() {
		const uint32_t n = Get<uint32_t>();
		if (!ok || n > in.size() - at) { ok = false; return {}; }
		std::string s = in.substr(at, n);
		at += n;
		return s;
	}
	uint32_t Count(uint32_t limit) { const uint32_t n = Get<uint32_t>(); if (n > limit) ok = false; return ok ? n : 0; }
};

}  // namespace

uint32_t PlanetSim::Random() {
	rng = rng * 6364136223846793005ull + 1442695040888963407ull;
	return uint32_t(rng >> 33);
}

double PlanetSim::ArcDistance(const DVec3& a, const DVec3& b, double radius) const {
	// (the chord: within 0.1 % of the arc below 400 elmos on the smallest planet, and monotone)
	return Length(Sub(a, b)) * radius;
}

namespace {
Json* Named(Json& list, std::string_view name) {
	for (Json& e : list.array) if (e.Str("name", "") == name) return &e;
	return nullptr;
}
void Put(Json& object, const std::string& key, const Json& value) {
	for (auto& [k, v] : object.object) if (k == key) { v = value; return; }
	object.object.emplace_back(key, value);
}
Json Text(const std::string& s) { Json j; j.type = Json::Type::String; j.string = s; return j; }
Json Number(double d) { Json j; j.type = Json::Type::Number; j.number = d; return j; }
int Largest(const Json& list) { int most = -1; for (const Json& e : list.array) most = std::max(most, e.Int("id", -1)); return most; }
bool Offers(const Json& unit, std::string_view name) {
	for (const Json& o : unit["buildOptions"].array) if (o.string == name) return true;
	return false;
}
void Offer(Json& unit, const std::string& name) {
	if (Offers(unit, name)) return;
	Json options = unit["buildOptions"];
	if (!options.IsArray()) options.type = Json::Type::Array;
	options.array.push_back(Text(name));
	Put(unit, "buildOptions", options);
}

// The planet game's own units (command.planet_units.v1) into the parsed definitions.
bool ApplyPlanetUnits(Json& root, Json& combat, std::string_view text, std::string& error) {
	Json overlay;
	if (!Json::Parse(text, overlay, error)) return false;
	if (overlay.Str("schema", "") != "command.planet_units.v1") { error = "planet units: expected schema command.planet_units.v1"; return false; }
	if (!root["unitDefs"].IsArray() || (combat.IsObject() && (!combat["units"].IsArray() || !combat["weaponDefs"].IsArray()))) { error = "planet units: the definitions have no units"; return false; }
	Json& list = const_cast<Json&>(root["unitDefs"]);           // (an array of root: not the shared null)
	for (const Json& entry : overlay["units"].array) {
		const std::string name = entry.Str("name", ""), like = entry.Str("like", "");
		const Json* base = Named(list, like);
		if (name.empty() || base == nullptr || Named(list, name) != nullptr) { error = "planet units: " + name + " is made like no unit, or is one already"; return false; }
		Json unit = *base;
		Put(unit, "name", Text(name));
		Put(unit, "id", Number(Largest(list) + 1));
		for (const auto& [key, value] : entry["set"].object) {
			if (key == "id" || key == "name") { error = "planet units: " + name + " may not set " + key; return false; }
			Put(unit, key, value);
		}
		if (entry.Has("build_options")) Put(unit, "buildOptions", entry["build_options"]);
		// its weapons: the base unit's, under names of its own, with what it sets
		if (combat.IsObject()) {
			Json& units = const_cast<Json&>(combat["units"]);
			Json& weapons = const_cast<Json&>(combat["weaponDefs"]);
			if (const Json* fighting = Named(units, like)) {
				Json mine = *fighting;
				Put(mine, "name", Text(name));
				Put(mine, "id", unit["id"]);
				Json mounts = mine["weapons"];
				for (size_t k = 0; k < mounts.array.size(); ++k) {
					Json& mount = mounts.array[k];
					const Json* weapon = Named(weapons, mount.Str("def", ""));
					if (weapon == nullptr) continue;
					Json copy = *weapon;
					const std::string weaponName = name + "_weapon" + std::to_string(k);
					Put(copy, "name", Text(weaponName));
					Put(copy, "id", Number(Largest(weapons) + 1));
					const Json& set = k < entry["weapons"].array.size() ? entry["weapons"].array[k] : Json();
					for (const auto& [key, value] : set.object) {
						if (key == "damage") {                               // (every armour class alike)
							Json damages = copy["damages"];
							for (Json& d : damages.array) d = value;
							Put(copy, "damages", damages);
						} else {
							Put(copy, key, value);
						}
					}
					weapons.array.push_back(copy);
					Put(mount, "def", Text(weaponName));
				}
				Put(mine, "weapons", mounts);
				units.array.push_back(mine);
			}
		}
		list.array.push_back(unit);
		// who builds it
		for (const Json& b : entry["built_by"].array)
			if (Json* builder = Named(list, b.string)) Offer(*builder, name);
		for (const Json& b : entry["built_by_like"].array)
			for (Json& builder : list.array)
				if (builder.Str("name", "") != name && Offers(builder, b.string)) Offer(builder, name);
	}
	return true;
}
}  // namespace

bool PlanetSim::LoadDefs(std::string_view defsText, std::string_view combatText, std::string& error, std::string_view featureText, std::string_view sensorText, std::string_view planetUnits) {
	Json root, combat;                                          // (the flat game has its radar from a file of its own)
	if (!Json::Parse(defsText, root, error) || (!combatText.empty() && !Json::Parse(combatText, combat, error))) return false;
	if (!planetUnits.empty() && !ApplyPlanetUnits(root, combat, planetUnits, error)) return false;
	if (!defs.LoadJson(root, error) || (!combatText.empty() && !defs.LoadCombatDefsJson(combat, error)) || (!featureText.empty() && !defs.LoadFeatureDefsJsonText(featureText, error))) return false;
	heights_.assign(defs.moveDefs.size(), 0.0);
	for (const auto& unit : defs.unitDefs)
		if (unit.moveDef >= 0) heights_[size_t(unit.moveDef)] = std::max(heights_[size_t(unit.moveDef)], double(unit.height));
	commander_.clear();
	const auto leads = [this](int id) {
		if (commander_.size() <= size_t(id)) commander_.resize(size_t(id) + 1, 0);
		commander_[size_t(id)] = 1;
	};
	for (const std::string& name : game.leaders)
		if (const UnitDef* d = defs.FindByName(name)) leads(d->id);
	surfaceAcceleration_.clear();
	surfaceTurnRate_.clear();
	groundProbeSpan_.clear();
	navigationClasses_.clear();
	fixedWing_.clear();
	fixedWingActive_ = false;
	bucketSearchActive_ = false;
	surfaceNavigationActive_ = false;
	constructionEnergyPerMetal_.clear();
	factoryCooldownFrames_.clear();
	if (!planetUnits.empty()) {
		Json overlay;
		Json::Parse(planetUnits, overlay, error);                   // (parsed above already)
		for (const Json& entry : overlay["units"].array) {
			const UnitDef* d = defs.FindByName(entry.Str("name", ""));
			if (d == nullptr) continue;
			if (entry.Has("air_fire_control")) {
				const Json& j = entry["air_fire_control"];
				const double climb = j.Float("vertical_speed",0), turn = j.Float("aim_speed_deg",0), arc = j.Float("fire_arc_deg",0);
				if (!d->IsAirUnit() || !(climb > 0 && turn > 0 && arc > 0 && arc <= 180)) {
					error = "invalid aircraft flight profile for " + d->name; return false;
				}
				float sinArc, cosArc;
				SinCos(float(arc) * (PI / 180.0f), sinArc, cosArc);
				const double tracking = j.Float("missile_turn_deg",0), radius = j.Float("missile_radius",0);
				const double splash = j.Float("splash_damage",0), lifetime = j.Float("missile_lifetime",0);
				if (!(tracking > 0 && tracking <= 5400 && radius > 0 && splash >= 0 && lifetime >= STEP && lifetime <= 600)) {
					error = "invalid aircraft missile profile"; return false;
				}
				const double cruise = j.Float("cruise_height", 0), brake = j.Float("vertical_brake", 0);
				const double band = j.Float("cruise_tolerance", 0), settle = j.Float("settle_speed", 0);
				if (!(cruise > 0 && brake > 0 && band > 0 && settle > 0 && settle <= climb)) {
					error = "invalid aircraft altitude profile"; return false;
				}
				const Json& box = j["bounds"];
				const DVec3 bounds{box.Float("width",0),box.Float("length",0),box.Float("height",0)};
				const double aggressiveDistance = j.Float("aggressive_distance",0);
				const float bank = j.Float("bank_factor",1);
				if (!(bounds.x > 0 && bounds.y > 0 && bounds.z > 0 && aggressiveDistance > 0 && bank > 0)) { error = "invalid aircraft model bounds"; return false; }
				fixedWing_[d->id] = {cruise, brake, band, settle, climb, turn * (PI / 180.0f), cosArc, tracking*(PI/180.0f), radius, splash, int(std::lround(lifetime/STEP)), Mul(bounds,0.5), aggressiveDistance, bank};
				fixedWingActive_ = true;
				bucketSearchActive_ = true;
			}
			if (entry.Has("ground_acceleration")) {
				const Json& acceleration = entry["ground_acceleration"];
				if (!acceleration.IsNumber() || !std::isfinite(acceleration.number) || !(acceleration.number > 0.0) ||
				    d->IsAirUnit() || d->isImmobile) { error = "invalid ground acceleration for " + d->name; return false; }
				if (surfaceAcceleration_.size() <= size_t(d->id)) surfaceAcceleration_.resize(size_t(d->id) + 1, 0.0);
				surfaceAcceleration_[size_t(d->id)] = acceleration.number * STEP * STEP;
				const double turn = entry.Float("ground_turn_degrees_per_second", d->turnRate * 10800.0 / 65536.0);
				if (!(turn > 0 && std::isfinite(turn))) { error = "invalid ground turn rate"; return false; }
				surfaceTurnRate_[d->id] = turn * (3.14159265358979323846 / 180.0);
				if (entry.Has("navigation_class")) {
					const int movement = entry.Int("navigation_class",-1);
					if (movement < 0) { error = "invalid navigation movement class"; return false; }
					navigationClasses_[d->id] = uint32_t(movement);
				}
				if (entry.Has("ground_footprint")) {
					const Json& footprint = entry["ground_footprint"];
					const float width = footprint.Float("width",0), length = footprint.Float("length",0);
					const float span = std::sqrt(width*width + length*length);
					if (!(width > 0 && length > 0 && std::isfinite(span))) { error = "invalid ground footprint"; return false; }
					groundProbeSpan_[d->id] = span;
				}
				surfaceNavigationActive_ = true;
			}
			if (entry.Bool("commander", false)) leads(d->id);
			if (entry.Has("factory_restart_ms")) {
				const double milliseconds = entry["factory_restart_ms"].number;
				const double frames = std::ceil(milliseconds * 30.0 / 1000.0);
				if (!d->isFactory || !entry["factory_restart_ms"].IsNumber() || !std::isfinite(frames) || frames < 0 || milliseconds < 0 || frames > std::numeric_limits<int>::max()) {
					error = "planet units: invalid factory cooldown for " + d->name;
					return false;
				}
				if (frames > 0) factoryCooldownFrames_[d->id] = int(frames);
			}
			if (entry.Has("construction_energy_demand")) {
				const double energy = entry.Float("construction_energy_demand", -1);
				if (!entry["construction_energy_demand"].IsNumber() || !std::isfinite(energy) || energy < 0 || !std::isfinite(d->buildSpeed) || !(d->buildSpeed > 0)) {
					error = "planet units: invalid construction demand for " + d->name;
					return false;
				}
				constructionEnergyPerMetal_[d->id] = energy / d->buildSpeed;
			}
		}
		error.clear();
	}
	radar_.clear();
	for (const Json& entry : root["unitDefs"].array)
		if (const double far = entry.Float("radarDistance", 0.0f); far > 0.0) radar_.push_back({entry.Int("id", -1), far});
	std::sort(radar_.begin(), radar_.end());
	int most = 0;                                               // (by id: ids run from 1, need not be dense)
	for (const UnitDef& d : defs.unitDefs) most = std::max(most, d.id);
	sensors_.assign(size_t(most) + 1, Sensor{});
	if (!sensorText.empty()) {
		Json sensors;
		if (!Json::Parse(sensorText, sensors, error)) return false;
		for (const Json& entry : sensors["units"].array) {
			const UnitDef* def = defs.FindByName(entry.Str("name", ""));
			if (def == nullptr || size_t(def->id) >= sensors_.size()) continue;
			Sensor& s = sensors_[size_t(def->id)];
			s.jammer = entry.Float("jammerRadius", 0.0f);
			s.decloak = entry.Float("decloakDistance", 0.0f);
			s.cloakCost = entry.Float("cloakCost", 0.0f);
			s.cloakCostMoving = entry.Float("cloakCostMoving", 0.0f);
			s.canCloak = entry.Bool("canCloak", false);
			s.stealth = entry.Bool("stealth", false);
			s.decloakOnFire = entry.Bool("decloakOnFire", true);
		}
	}
	return true;
}

const UnitDef* PlanetSim::RisesAs(const PlanetWreck& w) const {
	const std::string& name = defs.featureDefs[size_t(w.def)].name;
	if (name.size() < 6 || name.compare(name.size() - 5, 5, "_dead") != 0) return nullptr;
	return defs.FindByName(std::string_view(name).substr(0, name.size() - 5));
}

const WeaponDef* PlanetSim::ShieldOf(const UnitDef& def) const {
	const CombatUnitDef* c = defs.CombatOf(def);
	const WeaponDef* best = nullptr;
	if (c != nullptr)
		for (const auto& w : c->weapons) {
			if (w.def < 0 || size_t(w.def) >= defs.combat.weaponDefs.size()) continue;
			const WeaponDef& d = defs.combat.weaponDefs[size_t(w.def)];
			// (only those that cover ground: a commander's own is 30 elmos, within its body)
			if (d.isShield && d.shieldRadius >= 100.0f && (best == nullptr || d.shieldRadius > best->shieldRadius)) best = &d;
		}
	return best;
}

PlanetMoveRules PlanetSim::RulesOf(const UnitDef& def) const {
	PlanetMoveRules r;
	if (def.moveDef < 0) return r;
	const MoveDef& m = defs.moveDefs[size_t(def.moveDef)];
	// (one answer for a move class, as its cache is: the tallest of those that move so)
	r.height = std::min(heights_[size_t(def.moveDef)], 60.0);
	r.maxSlope = m.maxSlope;
	if (m.speedModClass == MoveDef::Ship) {
		r.minWaterDepth = std::max(1.0, double(m.depth));
		r.maxWaterDepth = 1e30;
		r.maxSlope = 1e30;
	} else if (m.speedModClass == MoveDef::Hover) {
		r.maxWaterDepth = 1e30;
	} else {
		r.maxWaterDepth = m.depth;
	}
	return r;
}

PlanetPathCache& PlanetSim::CacheOf(int planet, const UnitDef& def) {
	passable_.resize(planets.size());
	auto& of = passable_[size_t(planet)];
	of.resize(defs.moveDefs.size() + 1);
	return of[size_t(std::max(def.moveDef, -1) + 1)];
}

double PlanetSim::Ground(const PlanetUnit& u, const DVec3& direction) const {
	const Planet& p = planets[size_t(u.planet)];
	const double h = p.HeightAt(direction);
	const bool floats = u.def->moveDef >= 0 ? defs.moveDefs[size_t(u.def->moveDef)].FloatOnWater() : u.def->floatOnWater;
	return floats ? std::max(h, p.water) : h;
}

int PlanetSim::Spawn(std::string_view name, int team, int planet, const DVec3& at, bool finished, const DVec3& front, SpawnSpace space) {
	if (!std::isfinite(front.x) || !std::isfinite(front.y) || !std::isfinite(front.z)) return -1;
	const UnitDef* def = defs.FindByName(name);
	if (def == nullptr || planet < 0 || size_t(planet) >= planets.size() || team < 0 || size_t(team) >= teams.size()) return -1;
	double radialDistance = 0.0;
	if (space == SpawnSpace::LocalPosition) {
		radialDistance = Length(at);
		if (!(radialDistance > 0.0) || !std::isfinite(radialDistance)) return -1;
	}
	PlanetUnit u;
	u.id = nextId_++;
	u.team = team;
	u.planet = planet;
	u.def = def;
	u.dir = Unit(at);
	u.front = Tangent(front, u.dir);
	u.altitude = space == SpawnSpace::LocalPosition ? radialDistance - planets[size_t(planet)].radius : Ground(u) + (def->IsAirUnit() ? 80.0 : 0.0);
	u.health = finished ? def->health : 0.1 * def->health;
	u.progress = finished ? 1.0 : 0.0;
	if (const CombatUnitDef* c = defs.CombatOf(*def)) {
		u.reload.assign(c->weapons.size(), 0);
		if (bucketSearchActive_ && !c->weapons.empty()) {
			targetSearchRandom_ ^= targetSearchRandom_ << 13;
			targetSearchRandom_ ^= targetSearchRandom_ >> 17;
			targetSearchRandom_ ^= targetSearchRandom_ << 5;
			u.targetBucket = int(targetSearchRandom_ % 10);
		}
		bool stockpiles = false;
		for (const auto& w : c->weapons) stockpiles |= w.def >= 0 && defs.combat.weaponDefs[size_t(w.def)].stockpile;
		if (stockpiles) {
			u.stock.assign(c->weapons.size(), 0);
			u.stocking.assign(c->weapons.size(), 0.0);
		}
	}
	if (def->extractsMetal > 0.0f) u.income = def->extractsMetal * planets[size_t(planet)].MetalAround(u.dir, extractorRadius);
	const int id = u.id;
	events.push_back({PlanetEvent::Created, frame, planet, id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
	units.emplace(id, std::move(u));
	if (finished) {
		teams[size_t(team)].metalStorage += def->storage.metal;
		teams[size_t(team)].energyStorage += def->storage.energy;
	}
	return id;
}

namespace {
Vec3 AxisUnit(Vec3 v) {
	return v * (1.0f / std::sqrt(v.SqLength()));
}
Quat RotationBetween(Vec3 a, Vec3 b) {
	a = AxisUnit(a);
	b = AxisUnit(b);
	Vec3 axis = a.Cross(b);
	const float w = 1.0f + a.Dot(b);
	if (w < 5.e-7f) {
		axis = AxisUnit(a.Cross(std::fabs(a.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0}));
		return {axis.x, axis.y, axis.z, 0};
	}
	const float scale = 1.0f / std::sqrt(axis.SqLength() + w * w);
	return {axis.x * scale, axis.y * scale, axis.z * scale, w * scale};
}
Quat UnitRotation(Quat q) {
	const float inv = 1.0f / std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.r*q.r);
	return {q.x*inv, q.y*inv, q.z*inv, q.r*inv};
}
Quat ComposeRotation(Quat a, Quat b) {
	return UnitRotation({a.r*b.x + a.x*b.r + a.y*b.z - a.z*b.y,
	                     a.r*b.y - a.x*b.z + a.y*b.r + a.z*b.x,
	                     a.r*b.z + a.x*b.y - a.y*b.x + a.z*b.r,
	                     a.r*b.r - (a.x*b.x + a.y*b.y + a.z*b.z)});
}
Quat TransportRotation(Vec3 from, Vec3 to) {
	const Vec3 a = AxisUnit(from), b = AxisUnit(to);
	if ((a+b).SqLength() < 1e-10f) return RotationBetween(a,b);
	const Vec3 half = AxisUnit(a+b);
	const Vec3 cross = a.Cross(half);
	return {cross.x,cross.y,cross.z,a.Dot(half)};
}
Vec3 AxisOf(Quat q, Vec3 axis) {
	const float n = std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.r*q.r);
	const Vec3 v{q.x/n, q.y/n, q.z/n};
	const Vec3 t = v.Cross(axis);
	return axis + (t * (q.r/n) + v.Cross(t)) * 2.0f;
}
Vec3 RotateAxes(const Quat& q, Vec3 v) {
	const float x=q.x, y=q.y, z=q.z, w=q.r;
	return {(1-2*(y*y+z*z))*v.x + 2*(x*y-w*z)*v.y + 2*(x*z+w*y)*v.z,
	        2*(x*y+w*z)*v.x + (1-2*(x*x+z*z))*v.y + 2*(y*z-w*x)*v.z,
	        2*(x*z-w*y)*v.x + 2*(y*z+w*x)*v.y + (1-2*(x*x+y*y))*v.z};
}
Quat AxesRotation(Vec3 x, Vec3 y, Vec3 z) {
	const float m[3][3] = {{x.x,y.x,z.x},{x.y,y.y,z.y},{x.z,y.z,z.z}};
	const float diagonal[] = {x.x,y.y,z.z};
	const float trace = x.x+y.y+z.z;
	if (trace > 0) {
		const float root = std::sqrt(trace+1), scale = 0.5f/root;
		return {(y.z-z.y)*scale,(z.x-x.z)*scale,(x.y-y.x)*scale,root*0.5f};
	}
	const int i = int(std::max_element(diagonal, diagonal+3)-diagonal);
	const int j = (i+1)%3, k = (i+2)%3;
	const float root = std::sqrt(1+diagonal[i]-diagonal[std::min(j,k)]-diagonal[std::max(j,k)]);
	const float scale = 0.5f/root;
	float v[3];
	v[i] = root*0.5f; v[j] = (m[i][j]+m[j][i])*scale; v[k] = (m[i][k]+m[k][i])*scale;
	return {v[0],v[1],v[2],(m[k][j]-m[j][k])*scale};
}
Quat SurfaceBasis(Vec3 front, Vec3 normal) {
	return AxesRotation(-AxisUnit(front.Cross(normal)),-front,normal);
}
// Resolve yaw in the same tangent frame for ground steering and flight. At a
// half-turn the sign depends on the two headings in this frame.
Vec3 TurnOnSurface(Vec3 previous, Vec3 desired, Vec3 normal, float limit, bool* aligned = nullptr, float* bank = nullptr) {
	const Vec3 globalUp{0,0,1};
	Quat flat = RotationBetween(normal,globalUp);
	if (normal.z > -0.9999995f) {
		const Vec3 half = AxisUnit(normal+globalUp), axis = normal.Cross(half);
		flat = {axis.x,axis.y,axis.z,normal.Dot(half)};
	}
	const Vec3 tangent = desired-normal*desired.Dot(normal);
	if (tangent.SqLength() == 0) {
		if (aligned) *aligned = true;
		if (bank) *bank = 0;
		return previous;
	}
	const Vec3 target = RotateAxes(flat,AxisUnit(tangent));
	Vec3 facing = RotateAxes(flat,AxisUnit(previous-normal*previous.Dot(normal)));
	const float old = celestial_math::Atan2(facing.x,facing.y);
	float diff = celestial_math::Atan2(target.x,target.y)-old;
	const float opposite = TWOPI-std::fabs(diff);
	if (opposite < std::fabs(diff)) diff = std::copysign(opposite,-diff);
	if (aligned) *aligned = std::fabs(diff) <= limit;
	float next = std::fmod(old + std::clamp(diff,-limit,limit) + PI, TWOPI);
	if (next < 0) next += TWOPI;
	celestial_math::SinCos(next-PI,facing.x,facing.y);
	if (bank) {
		const float side = facing.y*target.x-facing.x*target.y;
		*bank = std::copysign(1.0f-std::clamp(facing.Dot(target),0.0f,1.0f),side);
	}
	return RotateAxes({-flat.x,-flat.y,-flat.z,flat.r},facing);
}
Vec3 ApproachNormal(Vec3 previous, Vec3 desired, float fraction) {
	if (previous.Same(desired)) return previous;
	const float cosine = std::clamp(previous.Dot(desired),-1.0f,1.0f);
	const Vec3 difference = desired-previous*cosine;
	if (difference.SqLength() == 0 || cosine >= 1.0f) return previous;
	float sine,cos;
	celestial_math::SinCos(celestial_math::Acos(cosine)*fraction,sine,cos);
	return AxisUnit(previous*cos+AxisUnit(difference)*sine);
}
Vec3 Single(DVec3 v) { return {float(v.x), float(v.y), float(v.z)}; }
DVec3 Wide(Vec3 v) { return {v.x, v.y, v.z}; }
}

void PlanetSim::UpdateBodyAttitudes() {
	for (auto& [id, u] : units) {
		if (!u.attitude || u.dead || u.transitUntil >= 0) continue;
		if (bucketSearchActive_ && Wing(*u.def)) {
			if (Dot(u.landingRay,u.landingRay) > 0) {
				const Vec3 forward = RotateAxes(*u.attitude,{0,-1,0});
				const Vec3 up = RotateAxes(*u.attitude,{0,0,1});
				u.attitude = UnitRotation(UnitRotation(SurfaceBasis(forward,up)));
				u.front = u.attitudeHeading = Wide(forward);
				u.supportNormal = Wide(up);
				u.landingRay = {};
				continue;
			}
			if (u.front.x == u.attitudeHeading.x && u.front.y == u.attitudeHeading.y && u.front.z == u.attitudeHeading.z) continue;
		}
		const Planet& p = planets[size_t(u.planet)];
		const Vec3 heading = Single(Tangent(u.front, u.dir));
		DVec3 normal = u.dir;
		double hitDistance = 0;
		if (!u.onDeck && Dot(u.groundContact,u.groundContact)>0) continue;
		const bool contact = !u.def->IsAirUnit() && !u.onDeck &&
			p.ContactAt(Dot(u.landingRay,u.landingRay)>0 ? u.landingRay : u.dir, normal, hitDistance);
		if (contact && p.HasNavigation() && SurfaceAcceleration(*u.def)>0) u.groundContact = normal;
		if (!u.def->IsAirUnit() && !u.onDeck && !contact) {
			const DVec3 right = Unit(Cross(u.dir, Wide(heading)));
			const auto chord = [&](DVec3 axis) {
				const double step = 0.125 / (p.radius + u.altitude);
				const DVec3 a = Unit(Sub(u.dir, Mul(axis, step)));
				const DVec3 b = Unit(Add(u.dir, Mul(axis, step)));
				return Sub(Mul(b, p.radius + Ground(u, b)), Mul(a, p.radius + Ground(u, a)));
			};
			normal = Unit(Cross(chord(Wide(heading)), chord(right)));
		}
		u.landingRay = {};
		if (normal.x == u.supportNormal.x && normal.y == u.supportNormal.y && normal.z == u.supportNormal.z &&
		    u.attitudeHeading.x == u.front.x && u.attitudeHeading.y == u.front.y && u.attitudeHeading.z == u.front.z) continue;
		u.keepSteeringHeading = false;
		u.supportNormal = normal;
		const Quat old = *u.attitude;
		const Vec3 oldUp{2.0f*(old.x*old.z + old.y*old.r), 2.0f*(old.y*old.z - old.x*old.r),
		                 1.0f - 2.0f*(old.x*old.x + old.y*old.y)};
		Quat aligned = ComposeRotation(TransportRotation(oldUp, Single(normal)), old);
		if (u.attitudeHeading.x != u.front.x || u.attitudeHeading.y != u.front.y || u.attitudeHeading.z != u.front.z) {
			const DVec3 previous = Tangent(u.attitudeHeading, u.dir);
			const double cosine = std::clamp(Dot(previous, Wide(heading)), -1.0, 1.0);
			const double sine = Dot(u.dir, Cross(previous, Wide(heading)));
			const float halfCos = float(std::sqrt(0.5*(1.0 + cosine)));
			const float halfSin = float(std::copysign(std::sqrt(0.5*(1.0 - cosine)), sine));
			const Vec3 axis = AxisUnit(Single(normal));
			aligned = ComposeRotation({axis.x*halfSin, axis.y*halfSin, axis.z*halfSin, halfCos}, aligned);
		}
		u.attitude = UnitRotation(aligned);
		u.attitudeHeading = u.front;
	}
}

int PlanetSim::LandUnit(std::string_view name, int team, int planet, const DVec3& landing, const DVec3* position) {
	const Vec3 ray = Single(landing);
	if (!(ray.SqLength() > 0.0f) || !std::isfinite(ray.SqLength())) return -1;
	const Vec3 radial = AxisUnit(ray);
	const Quat rotation = RotationBetween({0, 0, 1}, radial);
	const DVec3 front = Wide(AxisOf(rotation, {0, -1, 0}));
	const int id = Spawn(name, team, planet, position ? *position : landing, true, front,
	                     position ? SpawnSpace::LocalPosition : SpawnSpace::SurfaceDirection);
	if (id >= 0) {
		PlanetUnit& unit = units.at(id);
		unit.attitude = rotation;
		unit.front = front;
		unit.landingRay = landing;
		unit.attitudeHeading = front;
	}
	return id;
}

bool PlanetSim::StartWithCommanderStorage(int team) {
	if (frame != 0 || team < 0 || size_t(team) >= teams.size()) return false;
	double metal = 0, energy = 0, metalCapacity = 0, energyCapacity = 0;
	bool hasCommander = false;
	for (const auto& [id, u] : units) {
		if (u.team != team || u.dead || u.progress < 1.0) continue;
		const auto& storage = u.def->storage;
		metalCapacity += storage.metal;
		energyCapacity += storage.energy;
		if (Leads(*u.def)) {
			hasCommander = true;
			metal += storage.metal;
			energy += storage.energy;
		}
	}
	if (!hasCommander) return false;
	PlanetTeam& t = teams[size_t(team)];
	t.metalStorage = metalCapacity;
	t.energyStorage = energyCapacity;
	t.metal = metal;
	t.energy = energy;
	return true;
}

std::string PlanetSim::BuildError(const UnitDef& def, int planet, const DVec3& at) const {
	if (planet < 0 || size_t(planet) >= planets.size()) return "no such planet";
	if (DestructionFrame(planet) >= 0) return "the planet is breaking up";
	const Planet& p = planets[size_t(planet)];
	const DVec3 d = Unit(at);
	const double reach = std::max(def.xsize, def.zsize) * 4.0;
	const bool sea = def.minWaterDepth > 0.0f;
	// BAR's maxHeightDif is over a building's footprint: the same height over its reach
	const double run = std::max(reach, 8.0);
	const double tilt = def.maxHeightDif / std::sqrt(double(def.maxHeightDif) * def.maxHeightDif + run * run);
	const double slope = def.maxHeightDif > 0.0f ? 1.0 - std::sqrt(std::max(0.0, 1.0 - tilt * tilt)) : 0.3;
	const PlanetPlacement place = p.CanBuild(d, reach, sea ? 1e30 : std::max(slope, 0.02), 1e30);
	if (place.blockedClass) return "the ground is blocked";
	if (!place.ok) return "the ground is too steep";
	if (place.waterDepth > def.maxWaterDepth && !sea) return "the water is too deep";
	if (p.water - p.HeightAt(d) < def.minWaterDepth) return "the water is too shallow";
	if (def.extractsMetal > 0.0f && p.MetalAround(d, extractorRadius) <= 0.0) return "there is no metal";
	if (def.needGeo) return "there is no vent";
	for (const auto& [id, u] : units) {
		if (u.planet != planet || u.dead || u.transitUntil >= 0) continue;
		const double apart = ArcDistance(u.dir, d, p.radius);
		if (u.def->isImmobile && apart < reach + std::max(u.def->xsize, u.def->zsize) * 4.0) return "something stands there";
		if (def.extractsMetal > 0.0f && u.def->extractsMetal > 0.0f && apart < extractorRadius) return "the metal is taken";
	}
	for (const auto& [id, w] : wrecks)
		if (w.planet == planet && ArcDistance(w.dir, d, p.radius) < reach + defs.featureDefs[size_t(w.def)].radius * 0.5) return "a wreck lies there";
	for (const auto& b : p.bridges)
		for (const auto& q : b.points)
			if (ArcDistance(q, d, p.radius) < reach + b.width) return "a bridge is in the way";
	return "";
}

std::string PlanetSim::Give(int team, int unit, const PlanetOrder& order, bool queued) {
	if (!Finite(order.localGoal)) return "no such place";
	const auto it = units.find(unit);
	if (it == units.end() || it->second.dead) return "no such unit";
	PlanetUnit& u = it->second;
	if (u.team != team) return "not yours";
	if (u.progress < 1.0) {
		// A factory aircraft may receive its departure destination before it takes off.
		if (order.kind != PlanetOrder::Move || !u.def->IsAirUnit()) return "not finished";
		const bool inFactory = std::any_of(units.begin(), units.end(), [&](const auto& row) {
			const PlanetUnit& factory = row.second;
			return !factory.dead && factory.team == team && factory.def->isFactory && factory.building == unit;
		});
		if (!inFactory) return "not finished";
	}
	if (u.transitUntil >= 0) return "on its way to another planet";
	if (order.kind == PlanetOrder::Build) {
		const UnitDef* def = defs.Find(order.def);
		if (def == nullptr || std::find(u.def->buildOptions.begin(), u.def->buildOptions.end(), order.def) == u.def->buildOptions.end()) return "it cannot build that";
		if (u.def->isFactory) return "a factory takes a queue";
		const std::string why = BuildError(*def, u.planet, order.at);
		if (!why.empty()) return why;
	}
	if (order.kind == PlanetOrder::Transfer && (order.target < 0 || size_t(order.target) >= gates.size() || gates[size_t(order.target)].from != u.planet)) return "no such gate here";
	if (order.kind == PlanetOrder::Load) {
		if (!u.def->IsAirUnit() || !u.def->IsTransportUnit()) return "it is no transport";
		if (u.passenger >= 0) return "it carries one already";
		const auto t = units.find(order.target);
		if (t == units.end() || t->second.dead || t->second.planet != u.planet || t->second.transitUntil >= 0 || !CanCarry(u, t->second)) return "it cannot carry that";
	}
	if (order.kind == PlanetOrder::Unload) {
		if (u.passenger < 0) return "it carries nothing";
		if (!CanSetDown(u.planet, units.at(u.passenger), Unit(order.at))) return "no room to set it down";
	}
	if (order.kind == PlanetOrder::Patrol && (u.def->isImmobile || u.def->speed <= 0.0f)) return "it cannot move";
	if (order.kind == PlanetOrder::AttackGround && GroundRange(*u.def) <= 0.0) return "it has no weapon for the ground";
	if (order.kind == PlanetOrder::Assist) {
		const auto t = units.find(order.target);
		if (u.def->buildSpeed <= 0.0f || u.def->isFactory || t == units.end() || t->second.dead || t->second.team != team || t->second.id == u.id) return "it cannot help that";
	}
	if (order.kind == PlanetOrder::Board) {
		const auto t = units.find(order.target);
		if (t == units.end() || t->second.dead || t->second.planet != u.planet || t->second.transitUntil >= 0 || !CanCarry(t->second, u)) return "it cannot board that";
	}
	if (order.kind == PlanetOrder::Fly && (!FliesBetweenPlanets(*u.def) || order.target < 0 || size_t(order.target) >= planets.size() || order.target == u.planet || DestructionFrame(order.target) >= 0)) return "it cannot fly there";
	if ((order.kind == PlanetOrder::Move || order.kind == PlanetOrder::Fight || order.kind == PlanetOrder::Transfer) && (u.def->isImmobile || u.def->speed <= 0.0f)) return "it cannot move";
	if ((order.kind == PlanetOrder::Attack || order.kind == PlanetOrder::Repair) && units.find(order.target) == units.end()) return "no such target";
	if (order.kind == PlanetOrder::Attack && (!Known(units.at(order.target), team) || Allied(units.at(order.target).team, team))) return "no such target";
	if (order.kind == PlanetOrder::Reclaim) {
		if (u.def->buildSpeed <= 0.0f || u.def->isFactory) return "it cannot reclaim";
		if (wrecks.find(order.target) == wrecks.end()) return "no such wreck";
	}
	if (order.kind == PlanetOrder::Resurrect) {
		if (!u.def->canResurrect || u.def->resurrectSpeed <= 0.0f) return "it cannot resurrect";
		const auto w = wrecks.find(order.target);
		if (w == wrecks.end()) return "no such wreck";
		if (RisesAs(w->second) == nullptr) return "nothing rises from that";
	}
	if (order.kind == PlanetOrder::Cloak) {                       // (at once, and the orders go on)
		if (!SensorOf(*u.def).canCloak) return "it cannot cloak";
		u.cloaked = order.target != 0;
		return "";
	}
	if (!queued) {
		u.orders.clear();
		u.path.clear();
		u.routing = false;
		u.blocked = u.since = 0;
		u.nearest = 1e30;
		u.building = u.def->isFactory ? u.building : -1;
	}
	if (order.kind != PlanetOrder::Stop) {
		// a patrol goes to and fro: back to where it was given, the first of a round
		const bool round = order.kind == PlanetOrder::Patrol && std::none_of(u.orders.begin(), u.orders.end(), [](const PlanetOrder& o) { return o.kind == PlanetOrder::Patrol; });
		const DVec3 from = u.dir;
		u.orders.push_back(order);
		u.orders.back().at = Unit(order.at);
		if (round) u.orders.push_back({PlanetOrder::Patrol, from, -1, -1});
	}
	return "";
}

std::string PlanetSim::Queue(int team, int factory, std::string_view name, int count) {
	const auto it = units.find(factory);
	if (it == units.end() || it->second.dead || it->second.team != team || it->second.progress < 1.0 || !it->second.def->isFactory) return "no such factory";
	const UnitDef* def = defs.FindByName(name);
	const auto& can = it->second.def->buildOptions;
	if (def == nullptr || std::find(can.begin(), can.end(), def->id) == can.end()) return "it cannot build that";
	for (int k = 0; k < std::clamp(count, 1, 100) && it->second.queue.size() < 200; ++k) it->second.queue.push_back(def->id);
	return "";
}

void PlanetSim::Resign(int team) {
	std::vector<int> ids;
	for (const auto& [id, u] : units) if (u.team == team && Leads(*u.def)) ids.push_back(id);
	for (int id : ids) Kill(units.at(id));
}

// ---- economy and construction ----

void PlanetSim::Economy() {
	for (auto& t : teams) t.metalIncome = t.energyIncome = t.metalUse = t.energyUse = 0.0;
	for (auto& [id, u] : units) {
		if (u.dead || u.progress < 1.0) continue;
		PlanetTeam& t = teams[size_t(u.team)];
		const UnitDef& d = *u.def;
		t.metalIncome += u.income + d.resourceMake.metal + std::max(0.0f, -d.upkeep.metal);
		t.energyIncome += d.resourceMake.energy + std::max(0.0f, -d.upkeep.energy) + std::min(double(d.windGenerator.energy), wind);
		if (size_t(u.planet) < tidal.size()) t.energyIncome += double(d.tidalGenerator.energy) * tidal[size_t(u.planet)];
		const double use = std::max(0.0f, d.upkeep.energy) * STEP;
		if (use > 0.0) {
			if (t.energy >= use) {
				t.energy -= use;
				t.energyUse += use / STEP;
				t.metalIncome += d.makesResources.metal;
			} else if (u.income > 0.0) {
				t.metalIncome -= u.income;                   // an extractor without energy stands still
			}
		} else {
			t.metalIncome += d.makesResources.metal;
		}
	}
	for (auto& t : teams) {
		t.metal += t.metalIncome * STEP;
		t.energy += t.energyIncome * STEP;
	}
}

PlanetBuildCost PlanetSim::BuildCost(const UnitDef& builder, const UnitDef& product) const {
	const auto rate = constructionEnergyPerMetal_.find(builder.id);
	if (rate == constructionEnergyPerMetal_.end()) return {product.buildTime, product.energyCost};
	return {product.metalCost, product.metalCost * rate->second};
}

void PlanetSim::Construct(PlanetUnit& builder, PlanetUnit& what) {
	if (what.progress >= 1.0) return;
	const UnitDef& d = *what.def;
	PlanetTeam& t = teams[size_t(builder.team)];
	const PlanetBuildCost cost = BuildCost(*builder.def, d);
	const double part = std::min(builder.def->buildSpeed * STEP / std::max(1.0, cost.work), 1.0 - what.progress);
	const double metal = d.metalCost * part, energy = cost.energy * part;
	if (t.metal < metal || t.energy < energy) return;        // it waits for resources
	t.metal -= metal;
	t.energy -= energy;
	t.metalUse += metal / STEP;
	t.energyUse += energy / STEP;
	what.progress += part;
	what.health = std::min(double(d.health), what.health + 0.9 * d.health * part);
	if (what.progress >= 1.0 - 1e-9) {
		what.progress = 1.0;
		const auto finishProduction = [&](PlanetUnit& factory) {
			const auto delay = factoryCooldownFrames_.find(factory.def->id);
			if (delay != factoryCooldownFrames_.end()) factory.factoryReadyFrame = int64_t(frame) + delay->second;
		};
		if (builder.def->isFactory && builder.building == what.id) finishProduction(builder);
		else if (!factoryCooldownFrames_.empty() && !what.def->isImmobile) {
			// An assistant can finish the aircraft after its factory has stepped.
			for (auto& [id, unit] : units)
				if (unit.def->isFactory && unit.building == what.id) { finishProduction(unit); break; }
		}
		t.metalStorage += d.storage.metal;
		t.energyStorage += d.storage.energy;
		events.push_back({PlanetEvent::Finished, frame, what.planet, what.id, -1, what.dir, what.altitude, 0.0, {}, 0.0});
	}
}

void PlanetSim::Factory(PlanetUnit& u) {
	if (u.building >= 0) {
		const auto it = units.find(u.building);
		if (it == units.end() || it->second.dead) {
			u.building = -1;
			return;
		}
		Construct(u, it->second);
		if (it->second.progress >= 1.0) {
			u.building = -1;
			PlanetUnit& made = it->second;
			if (made.orders.empty()) {
				const double out = (u.def->zsize * 4.0 + 70.0) / planets[size_t(u.planet)].radius;
				made.orders.push_back({PlanetOrder::Move, Advance(u.dir, u.front, out), -1, -1});
				for (const PlanetOrder& o : u.orders) made.orders.push_back(o);    // the rally orders
			}
		}
		return;
	}
	if (u.queue.empty() || frame < u.factoryReadyFrame) return;
	const UnitDef* def = defs.Find(u.queue.front());
	u.queue.erase(u.queue.begin());
	if (def == nullptr) return;
	u.building = Spawn(def->name, u.team, u.planet, u.dir, false);
	if (u.building >= 0 && Wing(*def)) {
		auto& aircraft = units.at(u.building);
		aircraft.front = u.front;
		aircraft.attitudeHeading = u.front;
		aircraft.supportNormal = u.dir;
		aircraft.attitude = UnitRotation(SurfaceBasis(Single(u.front), Single(u.dir)));
	}
}

// ---- movement ----

void PlanetSim::Walk(PlanetUnit& u, const DVec3& goal, double near) {
	const Planet& p = planets[size_t(u.planet)];
	if (u.def->isImmobile || u.def->speed <= 0.0f) return;
	if (ArcDistance(u.dir, goal, p.radius) <= near) {
		u.path.clear();
		u.routing = false;
		return;
	}
	if (u.def->IsAirUnit()) {
		u.path.assign(1, goal);
		u.decks.assign(1, -1e30);
		u.pathAt = 0;
		return;
	}
	if (!u.path.empty() && u.pathAt < u.path.size() && ArcDistance(u.path.back(), goal, p.radius) < 24.0) return;
	if (!u.routing) {
		u.routing = true;
		routeQueue_.push_back(u.id);
	}
	u.path.assign(1, goal);                                     // what the search is for
	u.decks.assign(1, -1e30);
	u.pathAt = u.path.size();
}

// The deck of a bridge at a place: between the deck points on either side.
bool PlanetSim::DeckUnder(int planet, const DVec3& at, double& altitude) const {
	const Planet& p = planets[size_t(planet)];
	double best = 1e30;
	for (const auto& b : p.bridges)
		for (size_t k = 0; k + 1 < b.points.size(); ++k) {
			const DVec3 along = Sub(b.points[k + 1], b.points[k]);
			const double t = std::clamp(Dot(Sub(at, b.points[k]), along) / Dot(along, along), 0.0, 1.0);
			const double off = Length(Sub(at, Add(b.points[k], Mul(along, t)))) * p.radius;
			if (off < best && off < b.width) {
				best = off;
				altitude = b.altitude[k] + (b.altitude[k + 1] - b.altitude[k]) * t;
			}
		}
	return best < 1e29;
}

double PlanetSim::FlightSurface(const PlanetUnit& u) const {
	const Planet& world = planets[u.planet];
	double radius = 0.0;
	DVec3 normal;
	if (!world.ContactAt(u.dir,normal,radius,15)) radius = world.radius+world.HeightAt(u.dir);
	return std::max(radius,world.radius+world.water);
}

void PlanetSim::FlightAltitude(PlanetUnit& u, const FlightProfile& profile) {
	const double remaining = FlightSurface(u)+profile.cruise - UnitRadius(u);
	const double requested = std::fabs(remaining) <= profile.band ? -profile.settle
		: std::copysign(std::min(profile.climb,std::sqrt(2.0*profile.brake*std::fabs(remaining))),remaining);
	const double speed = 0.90*u.climbRate + 0.09*requested;
	u.altitude += (u.climbRate+speed)*0.05;
	u.climbRate = speed;
}

void PlanetSim::FlyAircraft(PlanetUnit& u) {
	const Planet& world = planets[u.planet];
	const DVec3 previous = u.airVelocity;
	const auto& profile = *Wing(*u.def);
	const Vec3 position = Single(Mul(u.dir,UnitRadius(u)));
	const float radius = std::sqrt(position.SqLength());
	const Vec3 normal = position * (1.0f / radius);
	std::optional<float> liftRadius;
	float clearance;
	if (!world.AirClearance(Wide(position),clearance)) clearance = radius - float(FlightSurface(u));
	const int request = u.orders.empty() ? u.trackedAircraft : -1;
	if (request != u.maneuverTarget && (request < 0 || frame-u.acquiredFrame > 3)) {
		u.maneuverTarget = request;
		u.verticalTakeoff = request >= 0 && clearance < profile.cruise*0.5;
	}
	const bool maneuverReady = !u.orders.empty() || u.trackedAircraft < 0 || frame-u.acquiredFrame > 3;
	const bool navigating = maneuverReady && !u.path.empty() && u.pathAt < u.path.size();
	const bool takeoff = navigating && u.verticalTakeoff;
	if (navigating) {
		const DVec3 destination = u.path[u.pathAt];
		Vec3 goal = Single(Mul(destination,radius));
		float goalRadius = radius;
		const auto target = flightTargets_.find(request);
		if (target != flightTargets_.end()) {
			goal = target->second;
			goalRadius = std::sqrt(goal.SqLength());
			if ((goal-position).SqLength() > profile.aggressiveDistance*profile.aggressiveDistance) {
				const float cruiseRadius = (radius-clearance)+float(profile.cruise);
				goal = goal*(cruiseRadius/goalRadius);
				goalRadius = cruiseRadius;
			}
			liftRadius = goalRadius;
		}
		const Vec3 delta = goal-position;
		const Vec3 desired = delta.SqLength() > 0 ? AxisUnit(delta) : Single(u.front);
		const float turn = float((u.verticalTakeoff ? 6.0 : 3.0)*u.def->turnRate*(TWOPI/65536.0));
		bool aligned;
		float bank;
		const Vec3 forward = TurnOnSurface(Single(u.front),desired,normal,turn,&aligned,&bank);
		const float speedFraction = std::min(1.0f,float(Length(previous))/u.def->speed);
		const float weight = (bank*(0.6f+0.4f*speedFraction))*(takeoff ? 1.0f : profile.bankFactor);
		const Vec3 oldUp = Dot(u.supportNormal,u.supportNormal)>0 ? Single(u.supportNormal) : normal;
		const Vec3 up = ApproachNormal(oldUp,AxisUnit(normal+forward.Cross(normal)*weight),0.3f);
		u.front = u.attitudeHeading = Wide(forward);
		u.supportNormal = Wide(up);
		u.attitude = UnitRotation(UnitRotation(AxesRotation(-forward.Cross(up),-forward,up)));
		if (u.verticalTakeoff) {
			liftRadius = goalRadius;
			if (UnitRadius(u) >= goalRadius-0.008 && aligned) u.verticalTakeoff=false;
			u.airVelocity = {};
		} else {
			const double speed = std::min(double(u.def->speed),Length(previous)+double(u.def->maxAcc)*90.0);
			u.airVelocity = Mul(u.front,speed);
		}
	} else u.airVelocity = Mul(previous,0.9);
	// Lift, gravity and drag act separately in local Cartesian coordinates.
	// A scalar change in altitude loses components even on the first air step.
	const float remaining = liftRadius ? float(*liftRadius) - radius : float(profile.cruise) - clearance;
	const Vec3 oldLift = u.liftVelocity ? Single(*u.liftVelocity) : normal * float(u.climbRate);
	Vec3 lift = oldLift;
	const float gravity = float(profile.settle);
	if (std::fabs(remaining) > float(profile.band)) {
		const float braking = std::sqrt((2.0f*std::fabs(remaining))*float(profile.brake));
		const float demand = takeoff ? float(profile.climb) : std::min(float(profile.climb),braking);
		lift += normal*((gravity+std::copysign(demand,remaining))*0.1f);
	}
	lift += normal*(-gravity*0.1f);
	lift = lift-lift*0.1f;
	const Vec3 before = Single(previous)+oldLift, after = Single(u.airVelocity)+lift;
	const DVec3 next = Wide(position+(before+after)*0.05f);
	const double nextRadius = Length(next);
	u.dir = Mul(next,1.0/nextRadius);
	u.altitude = nextRadius-world.radius;
	u.liftVelocity = Wide(lift);
	u.climbRate = lift.Dot(normal);
	if (navigating && ArcDistance(u.dir,u.path[u.pathAt],nextRadius) <= 8.0) u.path.clear();
	u.speed = Length(u.airVelocity)*STEP;
}

void PlanetSim::FollowPath(PlanetUnit& u) {
	const Planet& p = planets[size_t(u.planet)];
	const UnitDef& d = *u.def;
	const double top = d.speed * STEP;
	const bool air = d.IsAirUnit();
	if (bucketSearchActive_ && Wing(d)) {
		if (frame % 3 == 0) FlyAircraft(u);
		return;
	}
	std::optional<double> planeAltitude;
	const int ticks = u.attitude && !u.onDeck && SurfaceAcceleration(d) > 0 ? 3 : 1;
	if (frame % ticks != 0) return;
	if (ticks == 3 && Dot(u.groundContact,u.groundContact)>0) {
		const Vec3 old = Single(u.supportNormal);
		const Vec3 smooth = ApproachNormal(old,Single(u.groundContact),0.1f);
		if (!smooth.Same(old)) {
			u.attitude = ComposeRotation(TransportRotation(old,smooth),*u.attitude);
			u.supportNormal = Wide(smooth);
		}
	}
	if (u.routing || u.path.empty() || u.pathAt >= u.path.size()) {
		u.turningToPath = false;
		u.flowGoal = {};
		u.speed = std::max(0.0, u.speed - ticks * std::max(0.05, double(d.maxDec)));
	} else {
		const bool last = u.pathAt + 1 == u.path.size();
		const DVec3 to = u.path[u.pathAt];
		const double left = ArcDistance(u.dir, to, p.radius);
		if (left < (last ? 6.0 : 14.0)) {
			u.onDeck = u.decks[u.pathAt] > -1e29;
			++u.pathAt;
			u.nearest = 1e30;
			u.since = 0;
			if (last) {
				u.path.clear();
				u.blocked = 0;
			}
		} else {
			DVec3 wanted = air ? Tangent(Sub(to, u.dir), u.dir) : Steer(u, Tangent(Sub(to, u.dir), u.dir));
			if (ticks == 3 && p.HasNavigation()) {
				const auto movement = navigationClasses_.find(d.id);
				const DVec3 goal = u.path.back();
				DVec3 goalPoint = Mul(goal,p.radius+Ground(u,goal));
				if (!u.orders.empty()) {
					const auto& order = u.orders.front();
					if (order.at.x == goal.x && order.at.y == goal.y && order.at.z == goal.z && Dot(order.localGoal,order.localGoal)>0)
						goalPoint = order.localGoal;
				}
				if (movement != navigationClasses_.end()) {
					DVec3 flow;
					if (u.flowGoal.x == goal.x && u.flowGoal.y == goal.y && u.flowGoal.z == goal.z &&
					    p.FlowDirection(movement->second, Mul(u.dir,UnitRadius(u)),goalPoint,flow)) {
						const Vec3 field = Single(flow), normal = Single(u.supportNormal);
						const Vec3 tangent = field - normal*field.Dot(normal);
						if (tangent.SqLength() > 0) wanted = Wide(AxisUnit(tangent));
					} else wanted = Tangent(Sub(goal,u.dir),u.dir);
					u.flowGoal = goal;
				}
			}
			// turn rate: heading units of 1/65536 of a turn a frame
			const double turn = std::min(1.0, double(d.turnRate) * ticks / 65536.0 * 6.283185307179586);
			const DVec3 previousHeading = u.front;
			const double off = 1.0 - Dot(previousHeading, wanted);
			const double groundAcceleration = u.onDeck ? 0.0 : SurfaceAcceleration(d);
			const bool surfaceNavigation = groundAcceleration > 0.0;
			if (ticks == 3 && Dot(u.supportNormal,u.supportNormal) > 0) {
				const Vec3 prior = u.keepSteeringHeading ? Single(u.front) : RotateAxes(*u.attitude,{0,-1,0});
				const Vec3 normal = Single(u.supportNormal);
				const Vec3 forward = TurnOnSurface(prior,Single(wanted),normal,float(surfaceTurnRate_.at(d.id) * STEP * ticks));
				const Vec3 contact = Dot(u.groundContact,u.groundContact)>0 ? Single(u.groundContact) : normal;
				Quat basis = SurfaceBasis(forward,contact);
				if (!normal.Same(contact)) {
					const Vec3 half = AxisUnit(contact+normal), axis = contact.Cross(half);
					const float scalar = contact.Dot(half);
					const Vec3 vector{basis.x,basis.y,basis.z};
					const Vec3 rotated = (vector*scalar+axis*basis.r)+axis.Cross(vector);
					basis = {rotated.x,rotated.y,rotated.z,scalar*basis.r-axis.Dot(vector)};
				}
				u.attitude = UnitRotation(UnitRotation(basis));
				u.keepSteeringHeading = true;
				u.front = Wide(forward);
				u.attitudeHeading = u.front;
			} else if (surfaceNavigation) {
				const DVec3 side = Cross(u.dir, u.front);
				float sine, cosine;
				SinCos(float(turn), sine, cosine);
				const double sign = Dot(side, wanted) < 0.0 ? -1.0 : 1.0;
				u.front = Dot(u.front, wanted) >= cosine ? wanted
				        : Tangent(Add(Mul(u.front, cosine), Mul(side, sign * sine)), u.dir);
			} else {
				u.front = Tangent(Add(u.front, Mul(wanted, off < 1.9 ? std::max(turn * 1.2, 0.02) : 1.0)), u.dir);
			}
			const double facing = Dot(u.front, wanted);
			bool canAdvance = facing > 0.7;
			if (ticks == 3) {
				if (u.speed == 0 && Dot(previousHeading, wanted) <= 0.1) u.turningToPath = true;
				canAdvance = !u.turningToPath;
				// Complete this turn-in-place update before applying acceleration on the next one.
				if (facing > 0.8660254037844386) u.turningToPath = false;
			}
			const double aim = canAdvance ? (surfaceNavigation ? top : top * facing) : (d.turnInPlace ? 0.0 : top * 0.3);
			const double oldSpeed = u.speed;
			const double acceleration = surfaceNavigation ? groundAcceleration * ticks : std::max(0.02, double(d.maxAcc));
			u.speed = u.speed < aim ? std::min(aim, u.speed + acceleration) : std::max(aim, u.speed - ticks * std::max(0.05, double(d.maxDec)));
			const double distance = surfaceNavigation ? (oldSpeed + u.speed) * (0.5 * ticks) : u.speed;
			if (distance > 0.0) {
				const double step = std::min(distance, left);
				const double uphill = air ? 1.0 : 1.0 / std::sqrt(1.0 + 4.0 * p.CellSlope(p.CellAt(u.dir)));
				const DVec3 heading = !surfaceNavigation && facing > 0.7 ? wanted : u.front;
				double arc = step * uphill / p.radius;
				DVec3 next = Advance(u.dir, heading, arc);
				if (surfaceNavigation) {
					// Speed is measured along the ground, including local elevation and slope.
					const DVec3 end = Mul(next, p.radius + Ground(u, next));
					const double chord = Length(Sub(end, Mul(u.dir, UnitRadius(u))));
					if (chord > 0.0) {
						arc *= step / chord;
						next = Advance(u.dir, heading, arc);
					}
				}
				std::optional<double> supportHeight;
				DVec3 nextContact;
				if (ticks == 3 && Dot(u.supportNormal,u.supportNormal) > 0) {
					const Vec3 at = Single(Mul(u.dir, UnitRadius(u)));
					const Vec3 velocities = Single(previousHeading)*float(oldSpeed) + Single(u.front)*float(u.speed);
					const DVec3 candidate = Wide(at + velocities*float(0.5 * ticks * (step / distance)));
					DVec3 placed;
					const auto span = groundProbeSpan_.find(d.id);
					if (span != groundProbeSpan_.end() && p.SnapToContact(candidate, Wide(RotateAxes(*u.attitude,{0,0,1})), span->second, placed, &nextContact)) {
						next = Unit(placed);
						supportHeight = Length(placed) - p.radius;
					}
				}
				double under = 0.0;
				const bool deck = u.decks[u.pathAt] > -1e29 && (u.onDeck || left < 24.0) && DeckUnder(u.planet, next, under);
				bool open = air || deck || (u.onDeck && DeckUnder(u.planet, next, under));
				if (!open) {
					const PlanetCell cell = p.CellAt(next);
					open = p.PassableCached(cell, RulesOf(d), CacheOf(u.planet, d)) || [&] { const PlanetCell here = p.CellAt(u.dir); return !p.Passable(here, RulesOf(d)); }();   // (out of a hole it may)
				}
				const bool direct = open;
				if (!open) {                                     // past a corner: along what is in the way
					const DVec3 side{u.dir.y * wanted.z - u.dir.z * wanted.y, u.dir.z * wanted.x - u.dir.x * wanted.z, u.dir.x * wanted.y - u.dir.y * wanted.x};
					static constexpr double WAYS[4][2] = {{0.7071067811865476, 0.7071067811865476}, {0.7071067811865476, -0.7071067811865476}, {0.0, 1.0}, {0.0, -1.0}};
					for (size_t k = 0; k < 4 && !open; ++k) {
						const DVec3 round = Advance(u.dir, Add(Mul(wanted, WAYS[k][0]), Mul(side, WAYS[k][1])), arc);
						// (nearer than before, or it would go to and fro)
						if (k >= 2 && ArcDistance(round, to, p.radius) > left + 0.2 * step) continue;
						if (p.PassableCached(p.CellAt(round), RulesOf(d), CacheOf(u.planet, d))) { next = round; open = true; }
					}
				}
				if (open) {
					if (supportHeight && direct) {
						planeAltitude = *supportHeight;
						if (p.HasNavigation()) u.groundContact = nextContact;
					} else u.groundContact = {};
					u.dir = next;
					u.keepSteeringHeading = false;
					if (!planeAltitude) u.front = Tangent(u.front, u.dir);
					if (deck) u.onDeck = true;
				} else {
					u.speed = 0.0;
				}
				// (sliding along something counts as well, or it would go to and fro before it)
				u.stuck = direct ? std::max(0, u.stuck - 1) : u.stuck + (open ? 2 : 3);
				if (left < u.nearest - 1.0) {
					u.nearest = left;
					u.since = 0;
				} else if (++u.since > 150) {                    // (round and round)
					u.stuck = 31;
				}
				if (u.stuck > 30) {                              // the ground has changed: another way
					const DVec3 goal = u.path.back();
					u.stuck = u.since = 0;
					u.nearest = 1e30;
					u.path.clear();
					if (++u.blocked > 12) {                       // and no other one works
						u.blocked = 0;
						u.stuck = -1;
					} else {
						Walk(u, goal, 8.0);
					}
				}
			} else if (++u.since > 300) {                        // (standing, turning to and fro)
				u.since = 0;
				u.stuck = 31;
			}
		}
	}
	double height = planeAltitude.value_or(Ground(u));
	if (u.onDeck) {
		double deck = 0.0;
		if (!DeckUnder(u.planet, u.dir, deck) || deck < height - 1.0) u.onDeck = false;
		else height = std::max(deck, height);
	}
	if (air) {
		const double cruise = std::max(height, p.water) + std::max(60.0, double(d.air.wantedHeight));
		if (const auto* profile = Wing(d)) {
			if (frame % 3 == 0) FlightAltitude(u,*profile);
			return;
		}
		const double want = u.path.empty() && u.orders.empty() ? std::max(height, p.water) + 4.0 : cruise;
		u.altitude += std::clamp(want - u.altitude, -2.0, 2.0);
	} else {
		u.altitude = height;
	}
}

// A way round what stands close ahead: away to the side it is not on, the more the nearer it is.
DVec3 PlanetSim::Steer(const PlanetUnit& u, const DVec3& wanted) const {
	const Planet& p = planets[size_t(u.planet)];
	const PlanetCell cell = p.CellAt(u.dir);
	const DVec3 left{u.dir.y * wanted.z - u.dir.z * wanted.y, u.dir.z * wanted.x - u.dir.x * wanted.z, u.dir.x * wanted.y - u.dir.y * wanted.x};
	const double own = std::max(u.def->xsize, u.def->zsize) * 4.0;
	double turn = 0.0;
	DVec3 slide = wanted;                                          // (along what it touches)
	bool touching = false;
	for (int a = -1; a <= 1; ++a)
		for (int b = -1; b <= 1; ++b) {
			const auto bucket = near_.find({u.planet, cell.face, (cell.i >> 3) + a, (cell.j >> 3) + b});
			if (bucket == near_.end()) continue;
			for (int id : bucket->second) {
				if (id == u.id) continue;
				const PlanetUnit& e = units.at(id);
				// (buildings are in the ground the way is found on already: steering off them as well keeps it off the way)
				if (e.def->isImmobile) continue;
				const double reach = own + std::max(e.def->xsize, e.def->zsize) * 4.0 + 12.0;
				const double far = ArcDistance(e.dir, u.dir, p.radius);
				if (far >= reach * 1.6 || far < 1e-6) continue;
				const DVec3 to = Tangent(Sub(e.dir, u.dir), u.dir);
				const double ahead = Dot(to, wanted);
				if (ahead < 0.35) continue;
				// (the one in its way is passed on the side it is not on; straight ahead: to the left)
				const double side = Dot(to, left);
				turn += (side > 0.0 ? -1.0 : 1.0) * ahead * (1.0 - far / (reach * 1.6));
				if (far < reach) {                                     // touching it: no part of the way into it
					touching = true;
					slide = Sub(slide, Mul(to, Dot(slide, to) * 1.1));
					slide = Add(slide, Mul(left, side > 0.0 ? -0.3 : 0.3));
				}
			}
		}
	if (touching) return Tangent(slide, u.dir);
	if (turn == 0.0) return wanted;
	turn = std::clamp(turn, -1.2, 1.2);
	return Tangent(Add(wanted, Mul(left, turn)), u.dir);
}

// Units on one planet keep out of each other; buildings do not give way.
void PlanetSim::Separate(const std::vector<PlanetUnit*>& list) {
	for (size_t a = 0; a < list.size(); ++a)
		for (size_t b = a + 1; b < list.size(); ++b) {
			PlanetUnit &x = *list[a], &y = *list[b];
			if (x.def->isImmobile && y.def->isImmobile) continue;
			if (x.building == y.id || y.building == x.id) continue;
			const bool mobileX = !x.def->isImmobile && x.progress >= 1.0, mobileY = !y.def->isImmobile && y.progress >= 1.0;
			if (!mobileX && !mobileY) continue;
			const Planet& p = planets[size_t(x.planet)];
			// a factory lets out what it has made
			const double own = 4.0 * (std::max(x.def->xsize, x.def->zsize) * (x.def->isFactory ? 0.2 : 0.9) + std::max(y.def->xsize, y.def->zsize) * (y.def->isFactory ? 0.2 : 0.9));
			if (Dot(x.dir, y.dir) < 1.0 - own * own / (p.radius * p.radius)) continue;
			const double apart = ArcDistance(x.dir, y.dir, p.radius);
			if (apart >= own) continue;
			const DVec3 away = apart > 1e-6 ? Tangent(Sub(x.dir, y.dir), x.dir) : x.front;
			const double push = std::min(1.5, (own - apart) * 0.25) / p.radius / (mobileX && mobileY ? 2.0 : 1.0);
			const auto shift = [&](PlanetUnit& u, const DVec3& along) {
				const DVec3 next = Advance(u.dir, along, push);
				if (u.onDeck) return;
				if (p.Passable(p.CellAt(next), RulesOf(*u.def))) u.dir = next;
			};
			if (mobileX) shift(x, away);
			if (mobileY) shift(y, Mul(away, -1.0));
		}
}

// ---- combat ----

bool PlanetSim::Sees(const PlanetUnit& from, const PlanetUnit& to, double lift) const {
	const Planet& p = planets[size_t(from.planet)];
	const DVec3 a = Mul(from.dir, p.radius + from.altitude + lift), b = Mul(to.dir, p.radius + to.altitude + 10.0);
	const double far = Length(Sub(b, a));
	const int steps = std::clamp(int(far / 16.0), 1, 64);
	for (int k = 1; k < steps; ++k) {                            // (the horizon is ground like any other)
		const DVec3 at = Add(a, Mul(Sub(b, a), double(k) / steps));
		const double r = Length(at);
		if (r < p.radius + p.HeightAt(Mul(at, 1.0 / r))) return false;
	}
	return true;
}

// Who sees whom, three times a second: within sight (BAR's sightDistance) and in the line of
// sight of one of a team's units; within radar of one, only where it is (radar follows the
// ground: behind a small planet's near horizon it would be of no use). Aircraft are seen over
// the ground in the way.
// What each team knows of enemy buildings: where it saw them last, until it sees the place empty.
void PlanetSim::Remember() {
	if (!fog) return;
	for (const auto& [id, u] : units) {
		if (u.dead || !u.def->isImmobile || u.transitUntil >= 0) continue;
		for (int t = 0; t < int(teams.size()) && t < 32; ++t)
			if (!Allied(u.team, t) && ((u.seenBy >> t) & 1u) != 0) sightings_[{t, id}] = {u.planet, u.def->id, u.dir, u.front};
	}
	for (auto it = sightings_.begin(); it != sightings_.end();) {
		const auto [team, id] = it->first;
		const auto u = units.find(id);
		bool gone = u == units.end() || u->second.dead || DestructionFrame(it->second.planet) >= 0;
		if (gone && DestructionFrame(it->second.planet) < 0) {      // (it knows only when it looks there again)
			gone = false;
			for (const auto& [other, e] : units)
				if (!e.dead && Allied(e.team, team) && e.planet == it->second.planet && e.transitUntil < 0 && e.progress >= 1.0 && ArcDistance(e.dir, it->second.dir, planets[size_t(e.planet)].radius) <= SightOf(e)) { gone = true; break; }
		}
		it = gone ? sightings_.erase(it) : std::next(it);
	}
}

void PlanetSim::CombatWorld::Prepare(double radius) {
	byAxis.clear();
	if (members.size() < 64) return;
	DVec3 low, high;
	blastPadding = 0.0;
	for (PlanetUnit* u : members) {
		const DVec3 pos = Mul(u->dir, radius + u->altitude);
		if (byAxis.empty()) low = high = pos;
		for (int a = 0; a < 3; ++a) {
			low[a] = std::min(low[a], pos[a]);
			high[a] = std::max(high[a], pos[a]);
		}
		blastPadding = std::max(blastPadding, std::max({std::fabs(u->dir.x), std::fabs(u->dir.y), std::fabs(u->dir.z)}) * std::fabs(u->def->height * 0.5) + u->def->radius);
		byAxis.push_back({u, pos});
	}
	axis = 0;
	for (int a = 1; a < 3; ++a)
		if (high[a] - low[a] > high[axis] - low[axis]) axis = a;
	std::sort(byAxis.begin(), byAxis.end(), [this](const Entry& a, const Entry& b) {
		return a.position[axis] < b.position[axis];
	});
}

void PlanetSim::PrepareCombat(bool refreshSight) {
	combatIndexActive_ = units.size() >= 64;
	const bool separate = frame % 2 == 0;
	if (!combatIndexActive_ && !refreshSight && !separate) return;
	combatWorlds_.resize(planets.size());
	for (auto& world : combatWorlds_) { world.members.clear(); world.ground.clear(); }
	for (auto& [id, u] : units) {
		if (refreshSight) u.seenBy = u.radarBy = 0;
		if (u.dead || u.transitUntil >= 0) continue;
		auto& world = combatWorlds_[size_t(u.planet)];
		world.members.push_back(&u);
		if (separate && !u.def->IsAirUnit()) world.ground.push_back(&u);
	}
	const auto prepare = [&](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			auto& world = combatWorlds_[i];
			if (separate) Separate(world.ground);
			if (combatIndexActive_) world.Prepare(planets[i].radius);
			if (refreshSight) LookOnPlanet(world);
		}
	};
	// Workers own disjoint planets. Finish before firing, damage or shared team spending.
	if (workers_ && combatIndexActive_) workers_->Run(planets.size(), 1, 2, prepare);
	else prepare(0, 0, planets.size());
}

template<class F>
void PlanetSim::CombatCandidates(int planet, DVec3 center, double reach, bool blast, F&& visit) {
	if (!combatIndexActive_) {
		for (auto& [id, unit] : units) if (unit.planet == planet) visit(unit);
		return;
	}
	const CombatWorld& world = combatWorlds_[size_t(planet)];
	if (world.byAxis.empty()) {
		for (PlanetUnit* u : world.members) visit(*u);
		return;
	}
	const double extent = reach + (blast ? world.blastPadding : 0.0);
	const double origin = center[world.axis];
	// Round the broad bound outwards. The original three-dimensional test decides each hit.
	const double margin = 16 * std::numeric_limits<double>::epsilon() * (1 + std::fabs(origin) + extent + planets[size_t(planet)].radius);
	const double lower = origin - extent - margin, upper = origin + extent + margin;
	auto it = std::lower_bound(world.byAxis.begin(), world.byAxis.end(), lower,
		[&](const CombatWorld::Entry& e, double x) { return e.position[world.axis] < x; });
	for (; it != world.byAxis.end() && it->position[world.axis] <= upper; ++it) visit(*it->unit);
}

bool PlanetSim::SetTargetSearchSeed(uint32_t seed) {
	if (!seed || frame != 0 || !units.empty()) return false;
	targetSearchRandom_ = seed;
	return true;
}

// Update one group per planetary physics tick. Candidate IDs persist across ticks,
// while range, visibility, teams and damage eligibility are checked when firing.
void PlanetSim::RefreshAircraftTargets() {
	const int bucket = (frame/3 - 1) % 10;
	std::vector<PlanetSpatialOrder> trees(planets.size());
	for (const auto& [id,u] : units) {
		if (!u.dead && u.transitUntil < 0) trees[u.planet].Insert(id,Single(Mul(u.dir,UnitRadius(u)/SQUARE_SIZE)));
	}
	std::map<int,int> ranks;
	int rank = 0;
	for (const auto& tree : trees) tree.Visit([&](int id) { ranks.emplace(id,rank++); });
	for (auto& [id, u] : units) {
		if (u.targetBucket != bucket || !Wing(*u.def) || u.dead || u.transitUntil >= 0) continue;
		u.nearbyAircraft.clear();
		const double radius = planets[u.planet].radius;
		const auto at = Mul(u.dir, radius+u.altitude);
		double range = SightOf(u);
		const auto* weapons = defs.CombatOf(*u.def);
		for (const auto& slot : weapons->weapons)
			if (slot.def >= 0) range = std::max(range, double(defs.combat.weaponDefs[size_t(slot.def)].range));
		CombatCandidates(u.planet, at, range, false, [&](PlanetUnit& other) {
			if (other.dead || other.transitUntil >= 0 || !other.def->IsAirUnit() || Allied(u.team, other.team)) return;
			const auto delta = Sub(Mul(other.dir, radius+other.altitude), at);
			if (Dot(delta,delta) <= range*range) u.nearbyAircraft.push_back(other.id);
		});
		std::sort(u.nearbyAircraft.begin(), u.nearbyAircraft.end(),[&](int a,int b) { return ranks.at(a)<ranks.at(b); });
	}
}

void PlanetSim::LookOnPlanet(const CombatWorld& world) {
	// jammers: what stands within one of its own side's hides from enemy radar
	std::vector<const PlanetUnit*> jammers;
	for (const PlanetUnit* u : world.members)
		if (u->progress >= 1.0 && SensorOf(*u->def).jammer > 0.0) jammers.push_back(u);
	const auto jammed = [&](const PlanetUnit& e) {
		for (const PlanetUnit* j : jammers)
			if (j->team == e.team && j->planet == e.planet && ArcDistance(j->dir, e.dir, planets[size_t(e.planet)].radius) <= SensorOf(*j->def).jammer) return true;
		return false;
	};
	for (const PlanetUnit* observer : world.members) {
		const PlanetUnit& u = *observer;
		const Planet& p = planets[size_t(u.planet)];
		const uint32_t bit = 1u << u.team;
		const bool works = u.progress >= 1.0;
		const double sight = SightOf(u) * (works ? 1.0 : 0.3);
		double radar = 0.0;
		const auto r = std::lower_bound(radar_.begin(), radar_.end(), std::pair<int, double>(u.def->id, -1.0));
		if (works && r != radar_.end() && r->first == u.def->id) radar = r->second;
		const double eye = std::max(20.0, u.def->height * 0.9);
		for (PlanetUnit* target : world.members) {
			PlanetUnit& e = *target;
			if (Allied(e.team, u.team) || (e.seenBy & bit) != 0) continue;
			const double far = ArcDistance(u.dir, e.dir, p.radius);
			const bool inSight = far <= sight, inRadar = far <= radar;
			if (!inSight && (!inRadar || (e.radarBy & bit) != 0)) continue;
			const bool open = e.def->IsAirUnit() || u.def->IsAirUnit() || far <= 60.0;
			if (inSight && !Hidden(e) && (open || Sees(u, e, eye))) e.seenBy |= bit;
			else if (inRadar && !(Hidden(e) && SensorOf(*e.def).stealth) && !jammed(e)) e.radarBy |= bit;
		}
	}
}

// A cloak costs energy every frame, more while the unit moves; without it the cloak falls. An enemy
// within the decloak distance sees through it for a second.
void PlanetSim::Cloaks() {
	for (auto& [id, u] : units) {
		if (!u.cloaked || u.dead) continue;
		const Sensor& s = SensorOf(*u.def);
		const double cost = (u.speed > 0.01 ? s.cloakCostMoving : s.cloakCost) * STEP;
		PlanetTeam& t = teams[size_t(u.team)];
		if (!s.canCloak || u.progress < 1.0 || t.energy < cost) {
			u.cloaked = false;
			continue;
		}
		t.energy -= cost;
		t.energyUse += cost / STEP;
		if ((frame + id) % 10 != 0 || u.transitUntil >= 0) continue;
		const double reach = std::max(s.decloak, double(u.def->radius));
		for (const auto& [other, e] : units)
			if (!e.dead && e.team != u.team && e.planet == u.planet && e.transitUntil < 0 && ArcDistance(e.dir, u.dir, planets[size_t(u.planet)].radius) <= reach) {
				u.decloakedUntil = std::max(u.decloakedUntil, frame + 30);
				break;
			}
	}
}

// Stockpile weapons build up their shots one after the other, each for its cost spread over its time.
void PlanetSim::Stockpiles() {
	for (auto& [id, u] : units) {
		if (u.dead || u.progress < 1.0 || u.stock.empty()) continue;
		const CombatUnitDef* c = defs.CombatOf(*u.def);
		PlanetTeam& t = teams[size_t(u.team)];
		for (size_t k = 0; k < u.stock.size() && k < c->weapons.size(); ++k) {
			const int index = c->weapons[k].def;
			if (index < 0) continue;
			const WeaponDef& w = defs.combat.weaponDefs[size_t(index)];
			if (!w.stockpile || u.stock[k] >= 10) continue;
			const double part = 1.0 / std::max(1.0f, w.stockpileTime);
			const double metal = w.metalCost * part, energy = w.energyCost * part;
			if (t.metal < metal || t.energy < energy) continue;
			t.metal -= metal;
			t.energy -= energy;
			t.metalUse += metal / STEP;
			t.energyUse += energy / STEP;
			u.stocking[k] += part;
			if (u.stocking[k] >= 1.0 - 1e-9) {
				u.stocking[k] = 0.0;
				++u.stock[k];
			}
		}
	}
}

// An interceptor with a shot in stock brings down an enemy's targetable shot (a missile) that is to
// come down within its coverage.
void PlanetSim::Intercept() {
	for (auto& [id, u] : units) {
		if (u.dead || u.progress < 1.0 || u.stock.empty() || u.transitUntil >= 0) continue;
		const CombatUnitDef* c = defs.CombatOf(*u.def);
		for (size_t k = 0; k < u.stock.size() && k < c->weapons.size(); ++k) {
			const int index = c->weapons[k].def;
			if (index < 0 || u.stock[k] <= 0 || frame < u.reload[k]) continue;
			const WeaponDef& w = defs.combat.weaponDefs[size_t(index)];
			if (w.interceptor == 0) continue;
			const Planet& p = planets[size_t(u.planet)];
			for (size_t s = 0; s < shots.size(); ++s) {
				const PlanetShot& shot = shots[s];
				if (shot.planet != u.planet || Allied(shot.team, u.team) || shot.arrives <= frame + 1) continue;
				if (shot.fromPlanet >= 0 && frame < Descending(shot)) continue;          // (still on its way between the planets)
				const WeaponDef& incoming = defs.combat.weaponDefs[size_t(shot.weapon)];
				if ((incoming.targetable & w.interceptor) == 0 || ArcDistance(shot.to, u.dir, p.radius) > w.coverageRange) continue;
				--u.stock[k];
				u.reload[k] = frame + std::max(1, int(w.reload * 30.0f));
				events.push_back({PlanetEvent::Intercepted, frame, u.planet, u.id, index, shot.to, shot.toAltitude + 600.0, 80.0, u.dir, u.altitude});
				shots.erase(shots.begin() + long(s));
				break;
			}
		}
	}
}

// Shields gather power for energy; a broken one comes back with a tenth of it.
void PlanetSim::Shields() {
	for (auto& [id, u] : units) {
		if (u.dead || u.progress < 1.0 || u.transitUntil >= 0) continue;
		const WeaponDef* s = ShieldOf(*u.def);
		if (s == nullptr) continue;
		PlanetTeam& t = teams[size_t(u.team)];
		const double cost = s->shieldPowerRegenEnergy * STEP;
		if (u.shield < s->shieldPower && t.energy >= cost) {
			t.energy -= cost;
			t.energyUse += s->shieldPowerRegenEnergy;
			u.shield = std::min(double(s->shieldPower), u.shield + s->shieldPowerRegen * STEP);
		}
		if (u.shieldDown && u.shield >= 0.1 * s->shieldPower) u.shieldDown = false;
	}
}

// A shot that comes from outside an enemy's shield and would strike within it ends on it.
// (A shot's way is not followed: what only passes through a shield is not stopped by it.)
bool PlanetSim::Intercepted(const PlanetShot& shot, const DVec3& at, double altitude) {
	const WeaponDef& w = defs.combat.weaponDefs[size_t(shot.weapon)];
	if (w.interceptedByShieldType == 0) return false;
	const Planet& p = planets[size_t(shot.planet)];
	// (a missile from another planet comes down from above)
	const DVec3 end = Mul(at, p.radius + altitude), start = shot.fromPlanet >= 0 ? Mul(at, p.radius + altitude + 4000.0) : Mul(shot.from, p.radius + shot.fromAltitude);
	for (auto& [id, u] : units) {
		if (u.dead || u.planet != shot.planet || Allied(u.team, shot.team) || u.progress < 1.0 || u.transitUntil >= 0 || u.shieldDown || u.shield <= 0.0) continue;
		const WeaponDef* s = ShieldOf(*u.def);
		if (s == nullptr || (s->shieldInterceptType & w.interceptedByShieldType) == 0) continue;
		const DVec3 center = Mul(u.dir, p.radius + u.altitude + u.def->height * 0.5);
		if (Length(Sub(end, center)) > s->shieldRadius || Length(Sub(start, center)) <= s->shieldRadius) continue;
		u.shield -= std::max(1.0, double(w.Damage(0)));
		if (u.shield <= 0.0) {
			u.shield = 0.0;
			u.shieldDown = true;
		}
		// where the line to the target enters the sphere
		const DVec3 way = Sub(start, end), off = Sub(end, center);
		const double a = Dot(way, way), b = Dot(way, off), q = Dot(off, off) - double(s->shieldRadius) * s->shieldRadius;
		const double k = a > 0.0 ? (-b + std::sqrt(std::max(0.0, b * b - a * q))) / a : 0.0;
		const DVec3 hit = Add(end, Mul(way, std::clamp(k, 0.0, 1.0)));
		events.push_back({PlanetEvent::ShieldHit, frame, shot.planet, u.id, shot.weapon, Unit(hit), Length(hit) - p.radius, double(s->shieldRadius), u.dir, u.altitude});
		return true;
	}
	return false;
}

void PlanetSim::Leave(int planet, const DVec3& dir, const DVec3& front, double altitude, int featureDef, double left) {
	if (featureDef < 0 || size_t(featureDef) >= defs.featureDefs.size() || left <= 0.0) return;
	const Planet& p = planets[size_t(planet)];
	const double ground = p.HeightAt(dir);
	if (defs.featureDefs[size_t(featureDef)].floating ? false : altitude > ground + 200.0) return;
	PlanetWreck w;
	w.id = nextId_++;
	w.planet = planet;
	w.def = featureDef;
	w.dir = dir;
	w.front = front;
	w.altitude = ground;
	w.health = defs.featureDefs[size_t(featureDef)].health;
	w.left = left;
	events.push_back({PlanetEvent::Wrecked, frame, planet, w.id, -1, dir, ground, 0.0, {}, 0.0});
	wrecks.emplace(w.id, w);
}

// Target velocity is the displacement over the last complete flight step.
Vec3 PlanetSim::AircraftAimPoint(const PlanetUnit& target, Vec3 origin, float speed, float tolerance) const {
	const Vec3 position = Single(Mul(target.dir,UnitRadius(target)));
	const auto* hull = Wing(*target.def);
	if (!hull || !bucketSearchActive_) return position;
	const Quat orientation = target.attitude.value_or(SurfaceBasis(Single(target.front),Single(target.dir)));
	const Vec3 center = position+RotateAxes(orientation,{0,0,1})*float(hull->halfBounds.z);
	const auto previous = flightTargets_.find(target.id);
	if (previous == flightTargets_.end() || speed <= 0) return center;
	const Vec3 velocity = (position-previous->second)*10.0f;
	if (velocity.SqLength() <= 0.0001f*SQUARE_SIZE*SQUARE_SIZE) return center;
	float time = 0, priorTime = 0;
	Vec3 predicted = center;
	for (int attempt = 0; attempt < 11; ++attempt) {
		predicted = center+velocity*time;
		const Vec3 displacement = predicted-origin;
		const float nextTime = std::sqrt(displacement.z*displacement.z + displacement.x*displacement.x + displacement.y*displacement.y)/speed;
		if (std::fabs(nextTime-time) <= tolerance || std::fabs(nextTime-priorTime) <= tolerance) break;
		priorTime = time;
		time = nextTime;
	}
	return predicted;
}

// A surface-angle rejection precedes the three-dimensional firing envelope.
double PlanetSim::AircraftRangeTop(const PlanetUnit& shooter) const {
	const double distance = UnitRadius(shooter);
	const double clearance = distance-FlightSurface(shooter);
	return std::max(planets[shooter.planet].minimumGroundRadius,distance+std::fabs(Wing(*shooter.def)->cruise-clearance));
}

bool PlanetSim::InAircraftRange(const PlanetUnit& shooter, const PlanetUnit& target, double reach, double top) const {
	const Planet& world = planets[shooter.planet];
	const double distance = UnitRadius(shooter);
	const auto* other = Wing(*target.def);
	if (!other) return Length(Sub(Mul(shooter.dir,distance),Mul(target.dir,UnitRadius(target)))) <= reach;
	const DVec3 half = other->halfBounds;
	const double surfaceAngle = LibmAcos(float(std::clamp(Dot(shooter.dir,target.dir),-1.0,1.0)));
	if (surfaceAngle * world.radius > reach + std::sqrt(half.x*half.x+half.y*half.y)) return false;
	const Quat orientation = target.attitude.value_or(SurfaceBasis(Single(target.front),Single(target.dir)));
	const DVec3 up = Wide(RotateAxes(orientation,{0,0,1}));
	const DVec3 center = Add(Mul(target.dir,UnitRadius(target)),Mul(up,half.z));
	const double axial = std::clamp(Dot(center,shooter.dir), world.minimumGroundRadius, top);
	const auto offset = Single(Sub(Mul(shooter.dir,axial),center));
	const Vec3 local = RotateAxes({-orientation.x,-orientation.y,-orientation.z,orientation.r},offset);
	const double x = std::max(0.0,std::fabs(local.x)-half.x), y = std::max(0.0,std::fabs(local.y)-half.y);
	const double z = std::max(0.0,std::fabs(local.z)-half.z);
	return x*x + y*y + z*z <= reach*reach;
}

// Decide next step's target after this step's projectiles and damage are known.
// A closer candidate can replace the incumbent. A less heavily reserved target
// can also replace an incumbent whose expected damage exceeds 150% of max HP.
void PlanetSim::PlanAircraftTargets() {
	std::map<std::pair<int,int>,float> incoming;
	for (const auto& s : shots) {
		if (!s.missile) continue;
		const auto target = units.find(s.target);
		if (target == units.end() || target->second.dead) continue;
		const auto* combat = defs.CombatOf(*target->second.def);
		incoming[{s.team,s.target}] += defs.combat.weaponDefs[s.weapon].Damage(combat ? combat->armorType : 0);
	}
	for (auto& [id,u] : units) {
		if (!Wing(*u.def) || u.dead || u.transitUntil >= 0 || u.progress < 1 || u.nearbyAircraft.empty()) continue;
		if (u.reviewFrame ? frame < u.reviewFrame : frame%6 != 0) continue;
		const auto* combat = defs.CombatOf(*u.def);
		if (!combat || combat->weapons.empty() || combat->weapons.front().def < 0) continue;
		const auto& w = defs.combat.weaponDefs[combat->weapons.front().def];
		const Vec3 position = Single(Mul(u.dir,UnitRadius(u)));
		const double top = AircraftRangeTop(u);
		int best = -1;
		float bestDistance = 0, bestRatio = 0;
		bool bestInRange = false;
		const auto consider = [&](int target) {
			auto it = units.find(target);
			if (it == units.end()) return;
			const auto& e = it->second;
			if (e.dead || e.transitUntil >= 0 || e.planet != u.planet || !Known(e,u.team) || Allied(e.team,u.team)) return;
			const bool inRange = InAircraftRange(u,e,w.range,top);
			if (bestInRange && !inRange) return;
			const float dist = (Single(Mul(e.dir,UnitRadius(e)))-position).SqLength();
			const auto reservations = incoming.find({u.team,target});
			const float damage = reservations == incoming.end() ? 0.0f : reservations->second;
			const float ratio = ((e.def->health-float(e.health))+damage)/e.def->health;
			if (best >= 0 && inRange == bestInRange && dist > bestDistance && !(bestRatio > 1.5f && ratio < bestRatio)) return;
			best=target; bestDistance=dist; bestRatio=ratio; bestInRange=inRange;
		};
		consider(u.trackedAircraft);
		for (int target : u.nearbyAircraft) consider(target);
		u.plannedAircraft = best;
		u.reviewFrame = best < 0 ? 0 : frame+9;
	}
}

void PlanetSim::Weapons(PlanetUnit& u) {
	const CombatUnitDef* c = defs.CombatOf(*u.def);
	if (c == nullptr || c->weapons.empty() || u.progress < 1.0) return;
	const auto* wing = Wing(*u.def);
	const Planet& p = planets[size_t(u.planet)];
	const DVec3 at = Mul(u.dir, p.radius + u.altitude);
	for (size_t k = 0; k < c->weapons.size(); ++k) {
		const int index = c->weapons[k].def;
		if (index < 0 || size_t(index) >= defs.combat.weaponDefs.size() || (!wing && frame < u.reload[k])) continue;
		const WeaponDef& w = defs.combat.weaponDefs[size_t(index)];
		if (w.isShield || w.interceptor != 0 || w.range < 1.0f || w.noExplode) continue;
		if (w.stockpile && (k >= u.stock.size() || u.stock[k] <= 0)) continue;
		if (wing ? frame % 3 != 0 : (frame + u.id) % 5 != 0) continue;                   // looks for a target six times a second
		const bool straight = Straight(w.type);
		int wanted = -1;
		if (!u.orders.empty() && u.orders.front().kind == PlanetOrder::Attack) wanted = u.orders.front().target;
		PlanetUnit* best = nullptr;
		double bestAt = 1e30;
		bool onlyAir = false, notAir = false;
		for (const auto& n : c->weapons[k].onlyTargetNames) {
			onlyAir |= n == "vtol";
			notAir |= n == "notair" || n == "surface" || n == "noweapon";
		}
		const double searchRange = wing ? std::max(double(w.range), SightOf(u)) : double(w.range);
		const auto consider = [&](PlanetUnit& e) {
			if (e.dead || e.planet != u.planet || e.transitUntil >= 0 || Allied(e.team, u.team) || !Known(e, u.team)) return;
			const bool flies = e.def->IsAirUnit();
			if ((wing || onlyAir) && !flies) return;
			if (flies && (notAir || w.type == WeaponType::Cannon)) return;
			const double far = Length(Sub(Mul(e.dir, p.radius + e.altitude), at));
			if (far > searchRange) return;
			if (w.manualFire && e.id != wanted) return;                  // (a nuke goes only where it is sent)
			const double rank = (e.id == wanted ? -2e6 : (wing && e.id == u.trackedAircraft ? -1e6 : 0.0)) + far;
			if (rank > bestAt || (rank == bestAt && (!best || e.id >= best->id))) return;
			if (straight && !Sees(u, e, std::max(8.0, u.def->height * 0.7))) return;
			best = &e;
			bestAt = rank;
		};
		if (wing && bucketSearchActive_) {
			const int automatic = u.plannedAircraft == -2 ? u.trackedAircraft : u.plannedAircraft;
			u.plannedAircraft = -2;
			for (int id : {wanted, automatic}) {
				const auto target = units.find(id);
				if (target != units.end()) consider(target->second);
			}
		} else CombatCandidates(u.planet, at, searchRange, false, consider);
		if (wing) {
			if (best == nullptr) {
				u.trackedAircraft = -1; u.turretAim = {};
				continue;
			}
			if (u.trackedAircraft != best->id) {
				if (u.trackedAircraft == -1) u.turretAim = u.front;
				u.trackedAircraft = best->id;
				u.acquiredFrame = frame;
			}
			if (!bucketSearchActive_ && frame - u.acquiredFrame < 6) continue;
			const Vec3 aimPoint = AircraftAimPoint(*best,Single(at),w.projectileSpeed*30.0f,0.15f);
			const DVec3 target = Unit(Sub(Wide(aimPoint),at));
			const double cosine = std::clamp(Dot(u.turretAim, target), -1.0, 1.0);
			const double turn = wing->turn * 0.1;
			const double angle = LibmAcos(float(cosine));
			if (angle <= turn) u.turretAim = target;
			else {
				float sinTurn, cosTurn;
				SinCos(float(turn), sinTurn, cosTurn);
				u.turretAim = Unit(Add(Mul(u.turretAim, cosTurn), Mul(Tangent(target, u.turretAim), sinTurn)));
			}
			const double fireAngle = bucketSearchActive_ ? Dot(u.turretAim, target) : cosine;
			if (fireAngle < wing->arcCos || frame < u.reload[k] || !InAircraftRange(u,*best,w.range,AircraftRangeTop(u))) continue;
		}
		// (nothing to shoot at: a place on the ground it was told to fire at, in range)
		DVec3 ground{};
		bool atGround = false;
		if (best == nullptr) {
			if (u.orders.empty() || u.orders.front().kind != PlanetOrder::AttackGround || w.stockpile || w.manualFire) continue;
			ground = u.orders.front().at;
			if (Length(Sub(Mul(ground, p.radius + p.HeightAt(ground)), at)) > w.range) continue;
			atGround = true;
		}
		PlanetTeam& t = teams[size_t(u.team)];
		if (w.stockpile) {
			--u.stock[k];                                            // (paid for while it was built up)
		} else {
			if (t.energy < w.energyCost || t.metal < w.metalCost) continue;
			t.energy -= w.energyCost;
			t.metal -= w.metalCost;
		}
		if (SensorOf(*u.def).decloakOnFire) u.decloakedUntil = std::max(u.decloakedUntil, frame + 150);
		u.target = atGround ? -1 : best->id;
		u.reload[k] = frame + std::max(1, int(w.reload * 30.0f));
		// a unit standing still turns to what it fires at; a building never turns (as in BAR: its turret
		// does, which the client draws from the aim)
		const DVec3 aim = atGround ? ground : best->dir;
		const double aimAltitude = atGround ? std::max(p.HeightAt(ground), p.water) + 4.0 : best->altitude + std::max(4.0, best->def->height * 0.5);
		if (!(wing && bucketSearchActive_) && !u.def->isImmobile && u.path.empty()) u.front = Tangent(Sub(aim, u.dir), u.dir);
		const double far = Length(Sub(Mul(aim, p.radius + (atGround ? aimAltitude : best->altitude)), at));
		PlanetShot s;
		s.planet = u.planet;
		s.weapon = index;
		s.team = u.team;
		s.owner = u.id;
		s.target = atGround ? -1 : best->id;
		s.from = u.dir;
		s.fromAltitude = wing ? u.altitude : u.altitude + u.def->height * 0.7;
		s.to = aim;
		s.toAltitude = aimAltitude;
		s.arrives = frame + (w.projectileSpeed > 0.1f ? std::min(300, int(far / w.projectileSpeed)) : 0) + 1;
		if (wing && best != nullptr) {
			s.missile = AirMissile{at, u.turretAim, wing->missileTurn, wing->missileRadius, wing->splashDamage, frame};
			s.arrives = frame + wing->missileFrames;
		}
		for (int n = 0; n < std::clamp(w.salvoSize * w.projectilesPerShot, 1, 40); ++n) {
			shots.push_back(s);
			shots.back().arrives += n * int(w.salvoDelay * 30.0f / std::max(1, w.projectilesPerShot));
		}
		events.push_back({PlanetEvent::Shot, frame, u.planet, u.id, index, s.to, s.toAltitude, double(s.arrives - frame), s.from, s.fromAltitude,-1,s.target});
	}
}

void PlanetSim::Damage(PlanetUnit& u, double amount, int, int64_t timeUs) {
	if (u.dead || amount <= 0.0) return;
	u.health -= amount;
	if (u.health <= 0.0) Kill(u,timeUs);
}

void PlanetSim::Kill(PlanetUnit& u, int64_t timeUs) {
	if (u.dead) return;
	u.dead = true;
	if (u.carrier >= 0)                                          // (its transport is empty again)
		if (const auto c = units.find(u.carrier); c != units.end() && c->second.passenger == u.id) c->second.passenger = -1;
	if (u.passenger >= 0)                                        // (what it carries goes down with it)
		if (const auto p = units.find(u.passenger); p != units.end()) Kill(p->second,timeUs);
	events.push_back({PlanetEvent::Death, frame, u.planet, u.id, -1, u.dir, u.altitude, double(u.def->radius), {}, 0.0});
	events.back().timeUs = timeUs;
	if (u.progress >= 1.0) {
		PlanetTeam& t = teams[size_t(u.team)];
		t.metalStorage -= u.def->storage.metal;
		t.energyStorage -= u.def->storage.energy;
	}
	const CombatUnitDef* c = quietDeath_ ? nullptr : defs.CombatOf(*u.def);
	if (c != nullptr && c->deathExplosionDef >= 0 && u.progress >= 1.0) Explode(u.planet, u.dir, u.altitude, c->deathExplosionDef, u.team, u.id);
	if (c != nullptr && !c->corpse.empty() && u.progress >= 1.0) Leave(u.planet, u.dir, u.front, u.altitude, defs.FindFeatureDef(c->corpse), 1.0);
}

void PlanetSim::Explode(int planet, const DVec3& at, double altitude, int weapon, int team, int owner) {
	const WeaponDef& w = defs.combat.weaponDefs[size_t(weapon)];
	Planet& p = planets[size_t(planet)];
	const DVec3 center = Mul(at, p.radius + altitude);
	std::vector<std::pair<int, double>> hurt;
	CombatCandidates(planet, center, w.damageAreaOfEffect, true, [&](PlanetUnit& e) {
		if (e.dead || e.planet != planet || e.transitUntil >= 0 || (e.id == owner && w.noSelfDamage)) return;
		const double far = std::max(0.0, Length(Sub(Mul(e.dir, p.radius + e.altitude + e.def->height * 0.5), center)) - e.def->radius);
		if (far > w.damageAreaOfEffect) return;
		const double edge = w.damageAreaOfEffect > 0.0f ? (w.damageAreaOfEffect - far) / (w.damageAreaOfEffect - far * std::min(0.999, double(w.edgeEffectiveness))) : 1.0;
		const CombatUnitDef* c = defs.CombatOf(*e.def);
		hurt.push_back({e.id, w.Damage(c != nullptr ? c->armorType : 0) * edge});
	});
	if (combatIndexActive_) std::sort(hurt.begin(), hurt.end()); // recursive deaths resolve in original ID order
	events.push_back({PlanetEvent::Hit, frame, planet, owner, weapon, at, altitude, double(w.damageAreaOfEffect), {}, 0.0});
	std::vector<PlanetWreck> broken;
	for (auto it = wrecks.begin(); it != wrecks.end();) {
		PlanetWreck& r = it->second;
		const FeatureDef& f = defs.featureDefs[size_t(r.def)];
		const double far = std::max(0.0, Length(Sub(Mul(r.dir, p.radius + r.altitude + f.height * 0.5), center)) - f.radius);
		if (r.planet == planet && f.destructable && far <= w.damageAreaOfEffect) {
			const double edge = w.damageAreaOfEffect > 0.0f ? (w.damageAreaOfEffect - far) / (w.damageAreaOfEffect - far * std::min(0.999, double(w.edgeEffectiveness))) : 1.0;
			r.health -= w.Damage(0) * edge;
		}
		if (r.health <= 0.0) {
			broken.push_back(r);
			it = wrecks.erase(it);
		} else {
			++it;
		}
	}
	for (const PlanetWreck& r : broken) Leave(planet, r.dir, r.front, r.altitude, defs.featureDefs[size_t(r.def)].deathFeature, r.left);
	// the ground: BAR's crater radius, a depth that grows with the damage
	const double ground = p.HeightAt(at);
	if (w.craterMult > 0.0f && w.craterAreaOfEffect >= 24.0f && altitude - ground < w.craterAreaOfEffect && ground > p.water - 40.0) {
		const double depth = std::min(12.0, std::sqrt(std::max(0.0f, w.Damage(0))) * w.craterMult * 0.5);
		if (depth > 0.05) {
			const double reach = std::min(200.0, double(w.craterAreaOfEffect) * 0.6);
			if (p.Crater(at, reach, depth) > 0) {
				passable_.resize(planets.size());
				for (auto& cache : passable_[size_t(planet)]) p.Forget(cache, at, reach);
				events.push_back({PlanetEvent::Crater, frame, planet, owner, weapon, at, ground, reach, {depth, 0, 0}, 0.0});
			}
		}
	}
	for (const auto& [id, amount] : hurt) {
		const auto it = units.find(id);
		if (it != units.end()) Damage(it->second, amount, team);
	}
}

namespace {
// The moving body's box is centered in world coordinates before the ray is
// transformed into the three model axes. Entry and exit are distances along
// a unit ray. A segment starting inside still intersects its entry plane.
bool ModelBoxEntry(Vec3 origin, Vec3 direction, DVec3 half, float reach, float& distance) {
	const float from[] = {origin.x,origin.y,origin.z};
	const float step[] = {direction.x,direction.y,direction.z};
	float enter = -std::numeric_limits<float>::infinity(), leave = reach;
	for (int axis=0; axis<3; ++axis) {
		const float extent = float(half[axis]);
		if (step[axis] == 0) {
			if (std::fabs(from[axis]) > extent) return false;
			continue;
		}
		float lo = (-extent-from[axis])/step[axis], hi = (extent-from[axis])/step[axis];
		if (lo>hi) std::swap(lo,hi);
		enter = std::max(enter,lo); leave = std::min(leave,hi);
		if (enter>leave || leave<0) return false;
	}
	distance = enter;
	return std::isfinite(enter);
}
}

bool PlanetSim::AdvanceAirMissile(PlanetShot& s,std::vector<AirImpact>& impacts) {
	auto& missile = *s.missile;
	const int ticks = bucketSearchActive_ ? 3 : 1;
	if (missile.launchFrame == frame || frame%ticks) return false;
	const Planet& planet = planets[size_t(s.planet)];
	const auto center = [&](const PlanetUnit& u) { return Mul(u.dir,planet.radius+u.altitude); };
	const WeaponDef& weapon = defs.combat.weaponDefs[size_t(s.weapon)];
	const double travel = weapon.projectileSpeed*ticks;
	const DVec3 previous = missile.heading;
	const Vec3 start = Single(missile.position);
	const Vec3 velocity = Single(previous)*(weapon.projectileSpeed*30.0f);
	const Vec3 nextPosition = start+velocity*0.1f;
	const auto target = units.find(s.target);
	if (target != units.end() && !target->second.dead && target->second.planet == s.planet && target->second.transitUntil < 0) {
		// A seeking missile finishes the old velocity segment before steering the next one.
		const DVec3 origin = bucketSearchActive_ ? Wide(nextPosition) : missile.position;
		const DVec3 lead = bucketSearchActive_
			? Wide(AircraftAimPoint(target->second,Single(origin),weapon.projectileSpeed*30.0f,0.025f))
			: center(target->second);
		const DVec3 aim = Unit(Sub(lead,origin));
		const float turn = float(missile.turnRate*(ticks*STEP));
		float sine,cosine;
		celestial_math::SinCos(turn,sine,cosine);
		missile.heading = Dot(previous,aim)>=cosine ? aim : Unit(Add(Mul(previous,cosine),Mul(Tangent(aim,previous),sine)));
	}
	const DVec3 heading = bucketSearchActive_ ? previous : missile.heading;
	const DVec3 delta = Mul(heading,travel), mid = Add(missile.position,Mul(delta,0.5));
	const Vec3 segment = nextPosition-start;
	const float segmentLength = std::sqrt(segment.SqLength());
	const Vec3 ray = segmentLength > 0 ? segment/segmentLength : Vec3{};
	Vec3 hitPosition = nextPosition;
	double fraction = 1.0;
	int struck = -1;
	const auto local = [&](const PlanetUnit& u,DVec3 v) {
		const Quat q = u.attitude.value_or(SurfaceBasis(Single(u.front),Single(u.dir)));
		return RotateAxes({-q.x,-q.y,-q.z,q.r},Single(v));
	};
	CombatCandidates(s.planet,mid,travel*0.5+missile.radius,true,[&](PlanetUnit& u) {
		if (u.dead || u.planet != s.planet || u.transitUntil>=0 || Allied(u.team,s.team) || !u.def->IsAirUnit()) return;
		const DVec3 offset = Sub(missile.position,center(u));
		double hit = 0;
		Vec3 point;
		if (const auto* hull = Wing(*u.def); bucketSearchActive_ && hull) {
			float entry;
			const Quat q = u.attitude.value_or(SurfaceBasis(Single(u.front),Single(u.dir)));
			const Quat inverse{-q.x,-q.y,-q.z,q.r};
			const Vec3 boxCenter = Single(center(u)) + RotateAxes(q,{0,0,1})*float(hull->halfBounds.z);
			if (!ModelBoxEntry(RotateAxes(inverse,start-boxCenter),RotateAxes(inverse,ray),
			                   hull->halfBounds,segmentLength,entry)) return;
			hit = entry/segmentLength;
			point = start+ray*entry;
		} else {
			const double along = -Dot(offset,heading), radius = missile.radius+u.def->radius;
			const double disc = radius*radius-Dot(offset,offset)+along*along;
			if (disc<0 || along+std::sqrt(disc)<0) return;
			hit = std::max(0.0,along-std::sqrt(disc))/travel;
			point = Single(Add(missile.position,Mul(delta,hit)));
		}
		if (hit>fraction || (hit==fraction && struck>=0 && u.id>=struck)) return;
		fraction=hit; struck=u.id; hitPosition=point;
	});
	missile.position = bucketSearchActive_ ? Wide(hitPosition) : Add(missile.position,Mul(delta,fraction));
	if (struck<0) return frame>=s.arrives;
	const auto* def = defs.CombatOf(*units.at(struck).def);
	// Planetary impacts have an integer millisecond clock. Even an overlap at
	// the segment origin is delivered at least one millisecond after its start.
	const int64_t timeUs = bucketSearchActive_
		? (int64_t(frame-ticks)*1000/30 + std::max(1,int(0.1f*float(fraction)*1000.0f)))*1000
		: std::llround(((frame-ticks)+ticks*fraction)*(1000000.0/30.0));
	AirImpact impact{{PlanetEvent::Hit,frame,s.planet,s.owner,s.weapon,Unit(missile.position),Length(missile.position)-planet.radius,
	                  weapon.damageAreaOfEffect,{},0.0,-1,s.target,struck,timeUs},
	                 s.team,weapon.Damage(def ? def->armorType : 0),missile.splashDamage,{}};
	CombatCandidates(s.planet,missile.position,weapon.damageAreaOfEffect,true,[&](PlanetUnit& u) {
		if (u.id==struck || u.dead || u.transitUntil>=0 || u.planet != s.planet || Allied(s.team,u.team) || !u.def->IsAirUnit()) return;
		const DVec3 offset = Sub(missile.position,center(u));
		if (const auto* hull = Wing(*u.def); bucketSearchActive_ && hull) {
			const Vec3 v = local(u,offset);
			const DVec3 half = hull->halfBounds;
			const double x=std::max(0.0,std::fabs(v.x)-half.x), y=std::max(0.0,std::fabs(v.y)-half.y);
			const double z=std::max(0.0,std::fabs(v.z-half.z)-half.z);
			if (x*x+y*y+z*z>weapon.damageAreaOfEffect*weapon.damageAreaOfEffect) return;
		} else if (Length(offset)>u.def->radius+weapon.damageAreaOfEffect) return;
		impact.neighbors.push_back(u.id);
	});
	std::sort(impact.neighbors.begin(),impact.neighbors.end());
	impacts.push_back(std::move(impact));
	return true;
}

void PlanetSim::Land(const PlanetShot& s) {
	const WeaponDef& w = defs.combat.weaponDefs[size_t(s.weapon)];
	DVec3 at = s.to;
	double altitude = s.toAltitude;
	const auto it = units.find(s.target);
	const bool there = it != units.end() && !it->second.dead && it->second.planet == s.planet && it->second.transitUntil < 0;
	if (there && (Straight(w.type) || w.tracks)) {              // beams and guided missiles find it where it is
		at = it->second.dir;
		altitude = it->second.altitude + it->second.def->height * 0.5;
	}
	if (Intercepted(s, at, altitude)) return;
	Explode(s.planet, at, altitude, s.weapon, s.team, s.owner);
	// a small shot hits what it was aimed at, when that is still there
	if (there && w.damageAreaOfEffect < 24.0f && Length(Sub(it->second.dir, at)) * planets[size_t(s.planet)].radius < it->second.def->radius + w.damageAreaOfEffect && !it->second.dead) {
		const double far = Length(Sub(Mul(it->second.dir, planets[size_t(s.planet)].radius + it->second.altitude + it->second.def->height * 0.5), Mul(at, planets[size_t(s.planet)].radius + altitude))) - it->second.def->radius;
		if (far > w.damageAreaOfEffect) {
			const CombatUnitDef* c = defs.CombatOf(*it->second.def);
			Damage(it->second, w.Damage(c != nullptr ? c->armorType : 0), s.team);
		}
	}
}

// ---- orders ----

void PlanetSim::Think(PlanetUnit& u) {
	if (u.progress < 1.0) return;
	if (u.def->isFactory) {
		Factory(u);
		return;
	}
	const Planet& p = planets[size_t(u.planet)];
	if (u.orders.empty()) {
		if (Wing(*u.def) && u.trackedAircraft >= 0 && (frame-u.acquiredFrame >= (bucketSearchActive_ ? 3 : 6))) {
			const auto enemy = units.find(u.trackedAircraft);
			if (enemy != units.end() && !enemy->second.dead && enemy->second.planet == u.planet) {
				Walk(u,enemy->second.dir,0);
				return;
			}
		}
		u.path.clear();
		u.routing = false;
		return;
	}
	PlanetOrder& o = u.orders.front();
	const auto done = [&] { u.orders.erase(u.orders.begin()); u.path.clear(); u.routing = false; u.building = -1; u.blocked = u.since = 0; u.nearest = 1e30; };
	switch (o.kind) {
		case PlanetOrder::Stop: done(); break;
		case PlanetOrder::Move:
			if (ArcDistance(u.dir, o.at, p.radius) < 12.0 + u.def->xsize * 2.0 || (u.path.empty() && u.stuck == -1)) { u.stuck = 0; done(); break; }
			Walk(u, o.at, 8.0);
			break;
		case PlanetOrder::Fight: {
			if (ArcDistance(u.dir, o.at, p.radius) < 40.0 || u.stuck == -1) { u.stuck = 0; done(); break; }
			// stops for what it can shoot at
			bool busy = false;
			const auto t = units.find(u.target);
			const CombatUnitDef* c = defs.CombatOf(*u.def);
			if (t != units.end() && !t->second.dead && t->second.planet == u.planet && c != nullptr && Length(Sub(Mul(t->second.dir, p.radius + t->second.altitude), Mul(u.dir, p.radius + u.altitude))) < c->maxWeaponRange * 0.95) busy = !u.def->IsAirUnit();
			if (busy) { u.path.clear(); break; }
			// a builder on its way repairs what of its own team is hurt or unfinished near it, and goes
			// on (Recoil's CBuilderCAI on a fight order: FindRepairTargetAndRepair); the nearest, by id
			// when as near
			if (u.def->canRepair && u.def->buildSpeed > 0.0f) {
				const double around = u.def->buildDistance * 2.0 + 100.0;
				int best = -1;
				double nearest = around;
				for (const auto& [id, other] : units) {
					if (id == u.id || other.dead || other.team != u.team || other.planet != u.planet) continue;
					if (other.progress >= 1.0 && other.health >= other.def->health) continue;
					if (other.progress < 1.0 && !u.def->canAssist) continue;
					const double d = ArcDistance(u.dir, other.dir, p.radius) - other.def->radius;
					if (d < nearest) { nearest = d; best = id; }
				}
				if (best >= 0) {
					u.path.clear();
					u.routing = false;
					u.orders.insert(u.orders.begin(), PlanetOrder{PlanetOrder::Repair, units.at(best).dir, best, -1});
					break;
				}
			}
			Walk(u, o.at, 30.0);
			break;
		}
		case PlanetOrder::Attack: {
			const auto t = units.find(o.target);
			if (t == units.end() || t->second.dead || t->second.planet != u.planet || !Known(t->second, u.team)) { done(); break; }
			const CombatUnitDef* c = defs.CombatOf(*u.def);
			const double reach = c != nullptr ? c->maxWeaponRange * 0.85 : 0.0;
			if (reach <= 0.0) { done(); break; }
			if (ArcDistance(u.dir, t->second.dir, p.radius) > reach || !Sees(u, t->second, std::max(8.0, u.def->height * 0.7))) Walk(u, t->second.dir, reach * 0.6);
			else u.path.clear();
			break;
		}
		case PlanetOrder::Build: {
			const UnitDef* def = defs.Find(o.def);
			if (def == nullptr) { done(); break; }
			const auto b = units.find(u.building);
			if (u.building >= 0 && (b == units.end() || b->second.dead || b->second.progress >= 1.0)) { done(); break; }
			const double reach = u.def->buildDistance + std::max(def->xsize, def->zsize) * 4.0;
			if (ArcDistance(u.dir, o.at, p.radius) > reach) {
				if (u.stuck == -1) { u.stuck = 0; done(); break; }
				Walk(u, o.at, reach * 0.8);
				break;
			}
			u.path.clear();
			if (u.building < 0) {
				if (!BuildError(*def, u.planet, o.at).empty()) { done(); break; }
				const int made = Spawn(def->name, u.team, u.planet, o.at, false);
				if (made < 0) { done(); break; }
				u.building = made;
				const auto it = units.find(made);
				it->second.front = Tangent(Sub(u.dir, it->second.dir), it->second.dir);
				break;
			}
			u.front = Tangent(Sub(b->second.dir, u.dir), u.dir);
			Construct(u, b->second);
			break;
		}
		case PlanetOrder::Repair: {
			const auto t = units.find(o.target);
			if (t == units.end() || t->second.dead || t->second.planet != u.planet || u.def->buildSpeed <= 0.0f || (t->second.progress >= 1.0 && t->second.health >= t->second.def->health)) { done(); break; }
			const double reach = u.def->buildDistance + t->second.def->radius;
			if (ArcDistance(u.dir, t->second.dir, p.radius) > reach) { Walk(u, t->second.dir, reach * 0.8); break; }
			u.path.clear();
			if (t->second.progress < 1.0) Construct(u, t->second);
			else t->second.health = std::min(double(t->second.def->health), t->second.health + t->second.def->health * u.def->buildSpeed * STEP / std::max(1.0f, t->second.def->buildTime));
			break;
		}
		case PlanetOrder::Resurrect: {
			const auto t = wrecks.find(o.target);
			if (t == wrecks.end() || t->second.planet != u.planet || u.stuck == -1) { if (u.stuck == -1) u.stuck = 0; done(); break; }
			PlanetWreck& w = t->second;
			const UnitDef* rises = RisesAs(w);
			if (rises == nullptr) { done(); break; }
			const double reach = u.def->buildDistance + defs.featureDefs[size_t(w.def)].radius;
			if (ArcDistance(u.dir, w.dir, p.radius) > reach) { Walk(u, w.dir, reach * 0.8); break; }
			u.path.clear();
			u.front = Tangent(Sub(w.dir, u.dir), u.dir);
			// (as Recoil: build time over resurrect speed, half the unit's energy)
			const double part = std::min(1.0 - w.rising, u.def->resurrectSpeed * STEP / std::max(1.0f, rises->buildTime));
			const double energy = rises->energyCost * defs.modRules.resurrectEnergyCostFactor * part;
			PlanetTeam& team = teams[size_t(u.team)];
			if (team.energy < energy) break;
			team.energy -= energy;
			team.energyUse += energy / STEP;
			w.rising += part;
			if (w.rising >= 1.0 - 1e-9) {
				const DVec3 at = w.dir;
				const DVec3 front = w.front;
				const int planet = w.planet;
				wrecks.erase(t);
				const int made = Spawn(rises->name, u.team, planet, at);
				if (made >= 0) {
					units.at(made).front = front;
					units.at(made).health = 0.05 * rises->health;
				}
				done();
			}
			break;
		}
		case PlanetOrder::Reclaim: {
			const auto t = wrecks.find(o.target);
			if (t == wrecks.end() || t->second.planet != u.planet || u.stuck == -1) { if (u.stuck == -1) u.stuck = 0; done(); break; }
			PlanetWreck& w = t->second;
			const FeatureDef& f = defs.featureDefs[size_t(w.def)];
			const double reach = u.def->buildDistance + f.radius;
			if (ArcDistance(u.dir, w.dir, p.radius) > reach) { Walk(u, w.dir, reach * 0.8); break; }
			u.path.clear();
			u.front = Tangent(Sub(w.dir, u.dir), u.dir);
			const double speed = u.def->reclaimSpeed > 0.0f ? double(u.def->reclaimSpeed) : double(u.def->buildSpeed);
			const double part = std::min(w.left, speed * STEP / std::max(1.0f, f.reclaimTime));
			PlanetTeam& team = teams[size_t(u.team)];
			team.metal += f.metal * part;
			team.energy += f.energy * part;
			team.metalIncome += f.metal * part / STEP;
			team.energyIncome += f.energy * part / STEP;
			w.left -= part;
			if (w.left <= 1e-9) { wrecks.erase(t); done(); }
			break;
		}
		case PlanetOrder::Transfer: {
			const PlanetGate& g = gates[size_t(o.target)];
			if (g.from != u.planet || DestructionFrame(g.to) >= 0) { done(); break; }      // (not from here, or to nowhere)
			if (ArcDistance(u.dir, Unit(g.entry), p.radius) > g.reach) {
				if (u.stuck == -1) { u.stuck = 0; done(); break; }
				Walk(u, Unit(g.entry), g.reach * 0.7);
				break;
			}
			u.transitUntil = frame + g.frames;
			u.transitGate = o.target;
			u.speed = 0.0;
			events.push_back({PlanetEvent::Departed, frame, u.planet, u.id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
			done();
			break;
		}
		case PlanetOrder::Load: {
			const auto t = units.find(o.target);
			if (t == units.end() || t->second.dead || t->second.planet != u.planet || t->second.transitUntil >= 0 || u.passenger >= 0 || !CanCarry(u, t->second)) { done(); break; }
			const double reach = u.def->radius + t->second.def->radius + 40.0;
			if (ArcDistance(u.dir, t->second.dir, p.radius) > reach) { Walk(u, t->second.dir, reach * 0.5); break; }
			Board(u, t->second);
			done();
			break;
		}
		case PlanetOrder::Unload: {
			if (u.passenger < 0) { done(); break; }
			if (ArcDistance(u.dir, o.at, p.radius) > 20.0) { Walk(u, o.at, 8.0); break; }
			PlanetUnit& passenger = units.at(u.passenger);
			if (CanSetDown(u.planet, passenger, o.at)) SetDown(u, passenger, o.at);
			else events.push_back({PlanetEvent::UnloadBlocked, frame, u.planet, u.id, -1, o.at, u.altitude, 0.0, {}, 0.0});
			done();
			break;
		}
		case PlanetOrder::Fly: {
			const int to = o.target;
			const DVec3 at = o.at;
			done();
			if (size_t(to) < planets.size() && to != u.planet && DestructionFrame(to) < 0) Fly(u, to, at);
			break;
		}
		case PlanetOrder::Cloak: done(); break;           // (Give does it at once: never queued)
		case PlanetOrder::Patrol: {
			// round and round, stopping for what it can shoot at
			if (ArcDistance(u.dir, o.at, p.radius) < 30.0 || u.stuck == -1) {
				const PlanetOrder visited = o;
				u.stuck = 0;
				done();
				if (std::all_of(u.orders.begin(), u.orders.end(), [](const PlanetOrder& n) { return n.kind == PlanetOrder::Patrol; })) u.orders.push_back(visited);
				break;
			}
			const auto t = units.find(u.target);
			const CombatUnitDef* c = defs.CombatOf(*u.def);
			if (t != units.end() && !t->second.dead && t->second.planet == u.planet && c != nullptr && !u.def->IsAirUnit() && Length(Sub(Mul(t->second.dir, p.radius + t->second.altitude), Mul(u.dir, p.radius + u.altitude))) < c->maxWeaponRange * 0.95) { u.path.clear(); break; }
			Walk(u, o.at, 20.0);
			break;
		}
		case PlanetOrder::AttackGround: {
			const double range = GroundRange(*u.def);
			if (range <= 0.0 || u.stuck == -1) { u.stuck = 0; done(); break; }
			if (ArcDistance(u.dir, o.at, p.radius) > range * 0.9) Walk(u, o.at, range * 0.75);
			else u.path.clear();                              // (Weapons fires at the place; it stays on it until told otherwise)
			break;
		}
		case PlanetOrder::Assist: {
			// what it helps: the unit itself while unfinished, else what that one builds, else its repair; it follows
			const auto b = units.find(o.target);
			if (b == units.end() || b->second.dead || b->second.planet != u.planet || b->second.transitUntil >= 0) { done(); break; }
			PlanetUnit* what = &b->second;
			if (what->progress >= 1.0 && what->building >= 0)
				if (const auto m = units.find(what->building); m != units.end() && !m->second.dead && m->second.progress < 1.0) what = &m->second;
			const double reach = u.def->buildDistance + what->def->radius;
			if (ArcDistance(u.dir, what->dir, p.radius) > reach) { Walk(u, what->dir, reach * 0.8); break; }
			u.path.clear();
			u.front = Tangent(Sub(what->dir, u.dir), u.dir);
			if (what->progress < 1.0) Construct(u, *what);
			else if (what->health < what->def->health) what->health = std::min(double(what->def->health), what->health + what->def->health * u.def->buildSpeed * STEP / std::max(1.0f, what->def->buildTime));
			break;
		}
		case PlanetOrder::Board: {
			const auto t = units.find(o.target);
			if (t == units.end() || t->second.dead || t->second.planet != u.planet || t->second.transitUntil >= 0 || !CanCarry(t->second, u) || u.stuck == -1) { u.stuck = 0; done(); break; }
			const double reach = u.def->radius + t->second.def->radius + 40.0;
			if (ArcDistance(u.dir, t->second.dir, p.radius) > reach) { Walk(u, t->second.dir, reach * 0.5); break; }
			done();
			Board(t->second, u);
			break;
		}
	}
}

// ---- the simple opponent ----

void PlanetSim::Ai(int team) {
	PlanetUnit* commander = nullptr;
	std::vector<PlanetUnit*> army, labs, builders, enemies;
	int mexes = 0, power = 0, guns = 0, constructors = 0;
	for (auto& [id, u] : units) {
		if (u.dead) continue;
		const CombatUnitDef* c = defs.CombatOf(*u.def);
		const bool com = Leads(*u.def) || (c != nullptr && c->HasCategory("commander"));
		if (u.team != team) {
			if (!teams[size_t(u.team)].lost && !Allied(u.team, team) && u.transitUntil < 0) enemies.push_back(&u);
			continue;
		}
		if (com) commander = &u;
		else if (u.def->extractsMetal > 0.0f) ++mexes;
		else if (u.def->windGenerator.energy > 0.0f || u.def->tidalGenerator.energy > 0.0f || u.def->upkeep.energy < 0.0f) ++power;
		else if (u.def->isFactory) labs.push_back(&u);
		else if (u.def->isImmobile && c != nullptr && !c->weapons.empty()) ++guns;
		else if (!u.def->isImmobile && u.def->buildSpeed > 0.0f && !u.def->buildOptions.empty()) { ++constructors; if (u.progress >= 1.0 && u.transitUntil < 0) builders.push_back(&u); }
		else if (!u.def->isImmobile && u.progress >= 1.0 && u.transitUntil < 0 && c != nullptr && !c->weapons.empty()) army.push_back(&u);
	}
	if (commander == nullptr) return;
	// (PA-PORT-2) the system: a commander leaves a planet that is breaking up, about to be hit by a
	// planet sent at it, or under a charging planet weapon, through a gate to a planet that is not
	if (commander->transitUntil < 0 && commander->carrier < 0) {
		const int here = commander->planet;
		bool danger = DestructionFrame(here) >= 0;
		// (a planet whose orbit will cross this one's within 20 s: sampled every second along both orbits)
		if (planetsCollide && size_t(here) < orbitSet_.size() && orbitSet_[size_t(here)] && courses_.count(here) == 0)
			for (size_t o = 0; o < planets.size() && !danger; ++o) {
				if (int(o) == here || o >= orbitSet_.size() || !orbitSet_[o] || DestructionFrame(int(o)) >= 0 || courses_.count(int(o)) != 0) continue;
				const double reach = planets[size_t(here)].radius + planets[o].radius;
				for (int f = frame; f <= frame + 600 && !danger; f += 30) {
					const DVec3 d = Sub(PlanetCenterAt(int(o), f), PlanetCenterAt(here, f));
					danger = Dot(d, d) < reach * reach;
				}
			}
		for (const auto& [planet, c] : courses_) danger |= c.moving && c.target == here;
		for (const auto& [id, u] : units) danger |= !u.dead && u.planet == here && u.firesAt >= 0 && ChargeOf(*u.def) > 0;
		const bool leaving = !commander->orders.empty() && commander->orders.front().kind == PlanetOrder::Transfer;
		if (danger && !leaving) {
			int best = -1;
			for (size_t g = 0; g < gates.size(); ++g)
				if (gates[g].from == here && gates[g].to != here && DestructionFrame(gates[g].to) < 0 && (best < 0 || ArcDistance(commander->dir, Unit(gates[g].entry), planets[size_t(here)].radius) < ArcDistance(commander->dir, Unit(gates[best].entry), planets[size_t(here)].radius))) best = int(g);
			if (best >= 0) Give(team, commander->id, {PlanetOrder::Transfer, gates[size_t(best)].entry, best, -1});
		}
		if (danger) return;                                       // (no building on a planet about to go)
	}
	// strategic launchers fire their missiles at an enemy commander they know of, on any planet in reach
	for (auto& [id, u] : units) {
		if (u.dead || u.team != team || u.stock.empty() || u.progress < 1.0) continue;
		for (const auto& [other, e] : units) {
			if (e.dead || Allied(e.team, team) || !Leads(*e.def) || e.transitUntil >= 0 || !Seen(e, team) || DestructionFrame(e.planet) >= 0) continue;
			if (LaunchMissile(team, u.id, e.planet, e.dir).empty()) break;
		}
	}
	if (commander->transitUntil < 0) builders.insert(builders.begin(), commander);
	if (game.sides.empty()) return;
	const auto sideOf = [this](const UnitDef& def, std::string PlanetGame::Side::*start) -> const PlanetGame::Side& {
		for (const PlanetGame::Side& s : game.sides) if (def.name.compare(0, (s.*start).size(), s.*start) == 0) return s;
		return game.sides.back();
	};
	const PlanetGame::Side& side = sideOf(*commander->def, &PlanetGame::Side::leader);
	// what an economy of this size wants next: more metal as the match goes on, power after it,
	// a second factory once there is metal for it, and a few guns
	const int wantMetal = std::min(4 + frame / 1800, 14);
	const bool rich = teams[size_t(team)].metal > 0.6 * teams[size_t(team)].metalStorage;
	for (PlanetUnit* b : builders) {
		if (!b->orders.empty()) continue;
		if (b->stuck == -2 && frame % 3000 < 30) b->stuck = 0;          // (metal lost may be won back)
		const bool home = b == commander;
		const Planet& p = planets[size_t(b->planet)];
		const bool metal = mexes < wantMetal && b->stuck != -2 && (frame < 600 || mexes + power > 0) && (!home || mexes < 4);
		std::string what;
		if (metal && mexes < 2) what = side.extractor;
		else if (power < 2) what = side.power;
		else if (labs.empty()) what = side.lab;
		else if (metal) what = side.extractor;
		else if (power < mexes * 3 / 2 + 2 + int(labs.size()) * 2) what = side.power;
		else if (labs.size() < (rich ? 3u : 2u) && frame > 6000 && (mexes >= 6 || rich)) what = labs.size() == 1 ? side.vehicles : side.lab;
		else if (guns < std::min(3 + mexes / 3, 8)) what = side.gun;
		else continue;                                                // (then its metal is the army's)
		// (at sea: what floats in place of it)
		const std::string afloat = what == side.lab || what == side.vehicles ? side.shipyard : what == side.power ? side.seaPower : what == side.gun ? side.seaGun : std::string();
		for (int kind = 0; kind < 2; ++kind) {
			const UnitDef* def = defs.FindByName(kind == 0 ? what : afloat);
			if (def == nullptr) continue;
			DVec3 best;
			double bestAt = 1e30;
			// (longer and further where it has found nothing for a while; constructors go further for metal)
			const int more = mexes + power == 0 ? std::min(frame / 10, 300) : 0;
			const double reach = def->extractsMetal > 0.0f ? (home ? 700.0 : 1400.0) : 260.0 + more;
			for (int tries = 0; tries < (def->extractsMetal > 0.0f ? 160 : 24 + more); ++tries) {
				const double a = (Random() % 2001) / 1000.0 - 1.0, c2 = (Random() % 2001) / 1000.0 - 1.0;
				const DVec3 around = def->extractsMetal > 0.0f ? b->dir : commander->dir;   // (the base grows round the commander)
				const DVec3 side1 = Tangent({0.31, 0.7, 0.2}, around);
				const DVec3 side2{around.y * side1.z - around.z * side1.y, around.z * side1.x - around.x * side1.z, around.x * side1.y - around.y * side1.x};
				DVec3 at = Unit(Add(around, Add(Mul(side1, a * reach / p.radius), Mul(side2, c2 * reach / p.radius))));
				if (!BuildError(*def, b->planet, at).empty()) continue;
				double rank = ArcDistance(at, b->dir, p.radius) + 80.0;
				if (def->extractsMetal > 0.0f) rank -= p.MetalAround(at, extractorRadius) * 0.05;
				if (rank < bestAt) { bestAt = rank; best = at; }
			}
			if (bestAt < 1e30) {
				Give(team, b->id, {PlanetOrder::Build, best, -1, def->id});
				// (what this tick has handed out counts for the next builder)
				if (def->extractsMetal > 0.0f) ++mexes;
				else if (def->isFactory) labs.push_back(b);
				else if (kind == 0 && what == side.gun) ++guns;
				else ++power;
				break;
			}
			if (def->extractsMetal > 0.0f) b->stuck = -2;              // none left within reach
		}
	}
	// factories: two constructors first, then a mixed army
	for (PlanetUnit* l : labs) {
		if (l->progress < 1.0 || !l->queue.empty() || l->building >= 0 || !l->def->isFactory) continue;
		const PlanetGame::Side& s = sideOf(*l->def, &PlanetGame::Side::factory);
		const PlanetGame::Made& made = l->def->minWaterDepth > 0.0f ? s.sea : l->def->name.find(game.vehicles) != std::string::npos ? s.wheels : s.land;
		if (constructors < 2) {
			Queue(team, l->id, made.builder, 1);
			++constructors;
			continue;
		}
		const bool heavy = Random() % 3 == 0;
		Queue(team, l->id, heavy ? made.heavy : made.light, 5);
	}
	// waves: those that wait go together, each wave larger than the last, at the nearest enemy
	// building to where they wait (the commander when there is none)
	size_t waiting = 0;
	DVec3 middle{0, 0, 0};
	int where = -1;
	for (const PlanetUnit* u : army)
		if (u->orders.empty()) { ++waiting; middle = Add(middle, u->dir); where = u->planet; }
	if (enemies.empty() || waiting < size_t(std::min(6 + frame / 1200, 24))) return;
	middle = Unit(middle);
	PlanetUnit* foe = nullptr;
	double foeAt = 1e30;
	for (PlanetUnit* e : enemies) {
		const double rank = (e->planet == where ? ArcDistance(e->dir, middle, planets[size_t(where)].radius) : 1e6 + e->id) + (e->def->isImmobile ? 0.0 : 3000.0);
		if (rank < foeAt) { foeAt = rank; foe = e; }
	}
	for (PlanetUnit* u : army) {
		if (!u->orders.empty() && u->orders.front().kind != PlanetOrder::Move) continue;
		if (u->planet == foe->planet) {
			Give(team, u->id, {PlanetOrder::Fight, foe->dir, -1, -1});
		} else {
			const int g = GateToward(u->planet, foe->planet);
			if (g >= 0) Give(team, u->id, {PlanetOrder::Transfer, gates[size_t(g)].entry, g, -1});
		}
	}
}

// The first gate of the fewest that lead from one planet to another (-1: none do); ties go to the
// gate listed first.
int PlanetSim::GateToward(int from, int to) const {
	if (from == to) return -1;
	std::vector<int> first(planets.size(), -1);
	std::vector<int> todo{from};
	std::vector<char> seen(planets.size(), 0);
	seen[size_t(from)] = 1;
	for (size_t at = 0; at < todo.size(); ++at) {
		const int here = todo[at];
		for (size_t g = 0; g < gates.size(); ++g) {
			const int next = gates[g].to;
			if (gates[g].from != here || next < 0 || size_t(next) >= planets.size() || seen[size_t(next)]) continue;
			seen[size_t(next)] = 1;
			first[size_t(next)] = here == from ? int(g) : first[size_t(here)];
			if (next == to) return first[size_t(next)];
			todo.push_back(next);
		}
	}
	return -1;
}

// ---- the system: orbits, orders to other planets, strategic missiles ----

namespace {
}  // namespace

bool PlanetOrbit::Valid() const {
	if (!Finite(initial) || !Finite(focus) || !Finite(tangent) || !(eccentricity >= 0.0 && eccentricity < 1.0) || !std::isfinite(periodFrames) || !std::isfinite(epochMeanAnomaly) || periodFrames < 0) return false;
	if (periodFrames == 0) return true;
	const DVec3 radial = Sub(initial, focus);
	const double r2 = Dot(radial, radial);
	if (periodFrames < 2 || !(r2 > 0.0) || !std::isfinite(r2)) return false;
	const DVec3 across = Sub(tangent, Mul(radial, Dot(tangent, radial) / r2));
	return Dot(across, across) > 1e-12 * Dot(tangent, tangent) && Dot(tangent, tangent) > 0.0;
}

namespace {
// Start at an apsis. Signed eccentricity is positive at periapsis and negative at apoapsis.
void EllipseAngles(double e, double mean, float& sine, float& cosine) {
	// E - e sin E = M: Newton from M (from pi when the ellipse is long), a fixed number of steps
	double E = e > 0.8 ? 3.141592653589793 : mean;
	for (int k = 0; e != 0.0 && k < 16; ++k) {
		float sine = 0.0f, cosine = 0.0f;
		SinCos(float(E), sine, cosine);
		E -= (E - e * sine - mean) / (1.0 - e * cosine);
	}
	SinCos(float(E), sine, cosine);
}
DVec3 EllipsePosition(DVec3 initial, DVec3 focus, DVec3 tangent, double e, double mean) {
	float sine, cosine;
	EllipseAngles(e, mean, sine, cosine);
	const DVec3 radial = Sub(initial, focus);
	const double radius = Length(radial), a = radius / (1.0 - e), b = a * std::sqrt(1.0 - e * e);
	const DVec3 u = Mul(radial, 1.0 / radius);
	const DVec3 v = Unit(Sub(tangent, Mul(u, Dot(tangent, u))));
	return Add(focus, Add(Mul(u, (double(cosine) - e) * a), Mul(v, double(sine) * b)));
}
}  // namespace

namespace {
// Within a float binade repeated addition has a constant stride after the first
// rounding. Skip only whole additions whose results stay strictly inside it.
float CelestialClock(float value, int64_t ticks) {
	const float step = ticks < 0 ? -(0.1f * 0.8f) : 0.1f * 0.8f;
	for (int64_t left = std::abs(ticks); left > 0; ) {
		float next = value + step;
		const double stride = double(next) - value;
		if (stride == 0) break;
		value = next;
		--left;
		if (left == 0 || value == 0 || double(value + step) - value != stride) continue;
		const int exponent = std::ilogb(std::fabs(value));
		const bool growing = (value > 0) == (step > 0);
		const double edge = std::copysign(std::ldexp(1.0, exponent + int(growing)), value);
		const double room = std::fabs((edge - value) / stride);
		const int64_t skip = int64_t(std::max(0.0, std::min(double(left), std::floor(room) - 1)));
		value = float(double(value) + double(skip)*stride);
		left -= skip;
	}
	return value;
}

DVec3 ProjectOrbit(float anomaly, float apsis, float axis, float e, DVec3 parentCenter) {
	const float sn = celestial_math::RadialComponent(anomaly,false), cs = celestial_math::RadialComponent(anomaly,true);
	float sa, ca;
	celestial_math::SinCos(apsis - PI, sa, ca);
	const float radius = axis * (1.0f - e*e) / (1.0f + e*cs);
	const float x = -cs*radius, y = -sn*radius;
	return {float(parentCenter.x) + (x*ca - y*sa), float(parentCenter.y) + (x*sa + y*ca), parentCenter.z};
}
}
DVec3 PlanetOrbit::CelestialCenter(int64_t frame, DVec3 parentCenter, float radialAxis, float radialEccentricity, float* trueAnomaly) const {
	const auto& el = *elements;
	const int64_t elapsed = frame - el.epochFrame;
	if (!elapsed) return Add(parentCenter, initial);
	const float clock = CelestialClock(el.clock, elapsed / 3) + float(elapsed % 3) * (0.1f * 0.8f / 3.0f);
	const float e = float(eccentricity);
	const float mean = std::fmod((clock + el.epochOffset) * el.motion, 2.0f * PI);
	float s, co;
	celestial_math::SinCos(mean, s, co);
	const float e2 = e*e;
	float E = mean + s * (((e2*e*co + e2)*co) + e);
	for (int k = 0; k < 20; ++k) {
		celestial_math::SinCos(E, s, co);
		s = celestial_math::RadialComponent(E,false);
		const float next = E - ((E - e*s) - mean)/(1.0f - e*co);
		const float change = std::fabs(next - E);
		E = next;
		if (change <= 1.0e-4f) break;
	}
	co = celestial_math::RadialComponent(E,true);
	const float cosine = std::clamp((co - e)/(1.0f-e*co), -1.0f, 1.0f);
	float anomaly = celestial_math::Acos(cosine);
	if (E > PI || (E < 0 && E > -PI)) anomaly = 2.0f*PI - anomaly;
	if (trueAnomaly) *trueAnomaly = anomaly;
	return ProjectOrbit(anomaly, el.apsis, radialAxis > 0 ? radialAxis : el.semimajor,
	                    radialAxis > 0 ? radialEccentricity : e, parentCenter);
}

DVec3 PlanetOrbit::Center(int64_t frame) const {
	if (elements) return CelestialCenter(frame, {});
	if (periodFrames <= 0) return initial;
	double phase = std::fmod(double(frame), periodFrames);
	if (phase < 0) phase += periodFrames;
	if (phase == 0) return initial;
	constexpr double TAU = 6.283185307179586;
	const double delta = TAU * phase / periodFrames;
	if (epochMeanAnomaly == 0.0 || eccentricity == 0.0)
		return EllipsePosition(initial, focus, tangent, eccentricity, delta);
	const double epoch = std::remainder(epochMeanAnomaly, TAU);
	float s0, c0, s1, c1;
	EllipseAngles(eccentricity, epoch, s0, c0);
	EllipseAngles(eccentricity, std::remainder(epoch + delta, TAU), s1, c1);
	const double minor = std::sqrt(1.0 - eccentricity * eccentricity);
	const double x0 = c0 - eccentricity, y0 = minor * s0;
	const double x1 = c1 - eccentricity, y1 = minor * s1;
	const double norm2 = x0*x0 + y0*y0;
	const DVec3 radial = Sub(initial, focus);
	const DVec3 transverse = Tangent(tangent, Unit(radial));
	return Add(focus, Add(Mul(radial, (x0*x1 + y0*y1) / norm2),
	                      Mul(transverse, Length(radial) * (x0*y1 - y0*x1) / norm2)));
}

namespace {
Quat Product(Quat a, Quat b) {
	const Vec3 av{a.x,a.y,a.z}, bv{b.x,b.y,b.z}, v = bv*a.r + av*b.r + av.Cross(bv);
	return {v.x,v.y,v.z,a.r*b.r-av.Dot(bv)};
}
float SpinPhase(float phase, float period) {
	if (period == 0) return phase;
	phase = std::fmod(phase + (0.1f*0.8f)/period,TWOPI);
	return phase < 0 ? phase+TWOPI : phase;
}
Quat AroundZ(float phase) {
	const float half = phase*0.5f;
	return {0,0,celestial_math::RadialComponent(half,false),celestial_math::RadialComponent(half,true)};
}
bool ValidAttitude(Quat q) {
	return std::fabs(q.x*q.x+q.y*q.y+q.z*q.z+q.r*q.r-1.0f) < 0.001f;
}
Quat AimPlanet(Quat q, Vec3 thrust, Vec3 travel) {
	if (travel.SqLength() == 0) return q;
	const Vec3 desired = AxisUnit(travel), forward = RotateAxes(q,thrust);
	const float cosine = forward.Dot(desired)/(std::sqrt(forward.SqLength())*std::sqrt(desired.SqLength()));
	const float angle = celestial_math::Acos(std::clamp(cosine,-1.0f,1.0f));
	if (angle < 1e-5f) return q;
	const float fraction = std::min(1.0f,(0.1f*0.8f)*(PI*0.25f)/angle);
	const Vec3 sum = forward+desired;
	Quat turn;
	if (sum.SqLength() < 1e-16f) turn = RotationBetween(forward,desired);
	else {
		const Vec3 half = AxisUnit(sum), axis = forward.Cross(half);
		turn = {axis.x,axis.y,axis.z,forward.Dot(half)};
	}
	const Quat end = Product(turn,q);
	const float sign = q.x*end.x+q.y*end.y+q.z*end.z+q.r*end.r < 0 ? -1.0f : 1.0f;
	const float a = 1.0f-fraction, b = sign*fraction;
	return UnitRotation({a*q.x+b*end.x,a*q.y+b*end.y,a*q.z+b*end.z,a*q.r+b*end.r});
}
}

bool PlanetSim::SetCelestialAttitude(int planet, Quat basis, DVec3 localThrust, float spinPeriod, float precessionPeriod) {
	if (frame != 0 || planet < 0 || size_t(planet) >= planets.size() || !ValidAttitude(basis) ||
	    !Finite(localThrust) || (Dot(localThrust,localThrust)>0 && std::fabs(Dot(localThrust,localThrust)-1.0)>0.001) ||
	    !std::isfinite(spinPeriod) || !std::isfinite(precessionPeriod)) return false;
	BodySpin spin;
	spin.orientation = spin.basis = basis;
	spin.deriveThrust = Dot(localThrust,localThrust) == 0;
	spin.thrust = localThrust; spin.previous = PlanetCenter(planet);
	spin.spinPeriod = spinPeriod; spin.precessionPeriod = precessionPeriod;
	bodySpin_[planet] = spin;
	return true;
}

Quat PlanetSim::CelestialOrientation(int planet) const {
	const auto it=bodySpin_.find(planet);
	return it==bodySpin_.end() ? Quat{} : it->second.orientation;
}

void PlanetSim::AdvanceSpin() {
	if (frame%3) return;
	for (auto& [planet,spin] : bodySpin_) {
		const int64_t last = LastBreakupFrame(planet);
		if (last >= 0 && frame > last) continue;
		const DVec3 at = PlanetCenter(planet);
		auto course = courses_.find(planet);
		if (course != courses_.end() && course->second.moving && Dot(spin.thrust,spin.thrust)>0)
			spin.orientation = AimPlanet(spin.orientation,Single(spin.thrust),Single(Sub(at,spin.previous)));
		else {
			spin.spin = SpinPhase(spin.spin,spin.spinPeriod);
			spin.precession = SpinPhase(spin.precession,spin.precessionPeriod);
			spin.orientation = Product(Product(AroundZ(spin.precession),spin.basis),AroundZ(spin.spin));
		}
		spin.previous = at;
	}
}

bool PlanetSim::SetCelestialOrbit(int planet, DVec3 initial, CelestialElements el, float eccentricity, int parent) {
	if (!Finite(initial) || initial.z != 0 || !(el.semimajor > 0) || !std::isfinite(el.semimajor) ||
	    el.motion == 0 || !std::isfinite(el.motion) || !std::isfinite(el.epochOffset) ||
	    !std::isfinite(el.apsis) || !std::isfinite(el.clock) || el.epochFrame < 0 || el.epochFrame > frame) return false;
	if (el.gravity == 0) {
		const double a = el.semimajor;
		el.gravity = float(double(el.motion) * el.motion * a * a * a);
	}
	if (!(el.gravity > 0) || !std::isfinite(el.gravity) || !(el.mass >= 0) || !std::isfinite(el.mass)) return false;
	PlanetOrbit orbit;
	orbit.initial = initial;
	orbit.parent = parent;
	orbit.elements = el;
	orbit.eccentricity = eccentricity;
	orbit.periodFrames = double(2.0f*PI) * 30.0 / (0.8 * std::fabs(double(el.motion)));
	orbit.epochMeanAnomaly = double((el.clock + el.epochOffset) * el.motion);
	orbit.tangent = Mul(DVec3{-initial.y, initial.x, 0}, el.motion > 0 ? 1 : -1);
	return SetOrbit(planet, orbit);
}

bool PlanetSim::SetOrbit(int planet, const PlanetOrbit& orbit) {
	if (planet < 0 || size_t(planet) >= planets.size() || !orbit.Valid()) return false;
	if (orbit.parent != -1) {                                     // (a moon: of a planet with an orbit, never of itself)
		if (orbit.parent < 0 || size_t(orbit.parent) >= orbitSet_.size() || !orbitSet_[size_t(orbit.parent)]) return false;
		for (int body = orbit.parent; body >= 0; body = orbits[size_t(body)].parent)
			if (body == planet) return false;
	}
	if (orbits.size() < planets.size()) orbits.resize(planets.size());
	orbits[size_t(planet)] = orbit;
	orbitSet_.resize(planets.size(), 0);
	orbitSet_[size_t(planet)] = 1;
	return true;
}

// Overlapping bodies schedule their own breakup. A powered strike can retire the attacking
// body before its target. Commanders survive until their own planet breaks up.
int64_t PlanetSim::DestructionTimeUs(int planet) const {
	const auto exact = destructionTimeUs_.find(planet);
	if (exact != destructionTimeUs_.end()) return exact->second;
	const int f=DestructionFrame(planet);
	return f < 0 ? -1 : (int64_t(f)*1000000+15)/30;
}

int64_t PlanetSim::LastBreakupFrame(int planet) const {
	const int deadline = DestructionFrame(planet);
	if (deadline < 0) return -1;
	for (const auto& [mover, time] : destructionTimeUs_) {
		const auto course = courses_.find(mover);
		if (planet == mover || (course != courses_.end() && course->second.target == planet))
			return ((int64_t(deadline)+2)/3+1)*3;
	}
	return -1;
}

void PlanetSim::Contacts() {
	if (!planetsCollide) return;
	destroyedAt_.resize(planets.size(), -1);
	orbitSet_.resize(planets.size(), 0);
	for (size_t a = 0; a < planets.size(); ++a)
		for (size_t b = a + 1; b < planets.size(); ++b) {
			if (frame%3 && ((bodySpin_.count(int(a)) && courses_.count(int(a))) ||
			                (bodySpin_.count(int(b)) && courses_.count(int(b))))) continue;
			if (!orbitSet_[a] || !orbitSet_[b] || destroyedAt_[a] >= 0 || destroyedAt_[b] >= 0) continue;
			const DVec3 ca = PlanetCenter(int(a)), cb = PlanetCenter(int(b));
			const double reach = planets[a].radius + planets[b].radius;
			const DVec3 apart = Sub(cb, ca);
			if (Dot(apart, apart) >= reach * reach) continue;
			int credit = -1;                                       // (a planet sent at the other: its team broke both)
			int mover = -1, moving = 0;
			for (const size_t k : {a, b}) {
				const auto course = courses_.find(int(k));
				if (course == courses_.end() || !course->second.moving) continue;
				++moving;
				credit = course->second.team;
				if (course->second.target == int(k == a ? b : a)) mover = int(k);
			}
			const DVec3 toward = Unit(apart);
			const bool targeted = moving == 1 && mover >= 0 && smashMoverFrames_ > 0;
			if (targeted && bodySpin_.count(mover) && smashMoverDelayMs_ > 0) {
				const int target = mover == int(a) ? int(b) : int(a);
				const PlanetOrbit& orbit = orbits[target];
				if (orbit.elements) {
					const auto el = *orbit.elements;
					const DVec3 focus = orbit.parent >= 0 ? PlanetCenter(orbit.parent) : DVec3{};
					const DVec3 local = Wide(Single(PlanetCenter(target))-Single(focus));
					const float x = float(local.x), y = float(local.y), axis = std::sqrt(x*x+y*y);
					if (axis > 0) {
						const float clock = CelestialClock(el.clock,(frame-el.epochFrame)/3);
						const float motion = std::copysign(0.5f*std::sqrt(el.gravity/((axis*axis)*axis)),el.motion);
						const float apsis = celestial_math::Atan2(y/axis,x/axis);
						SetCelestialOrbit(target,local,{axis,motion,-clock,apsis,clock,frame,el.gravity,el.mass},0,orbit.parent);
					}
				}
			}
			for (const size_t k : {a, b}) {
				int delay = targeted ? (int(k) == mover ? smashMoverFrames_ : smashTargetFrames_) : impactFrames;
				if (targeted && int(k) == mover && bodySpin_.count(mover) && smashMoverDelayMs_ > 0) {
					const int64_t when = (int64_t(frame)*1000000+15)/30 + int64_t(smashMoverDelayMs_)*1000;
					destructionTimeUs_[mover] = when;
					delay = int((when*30+999999)/1000000)-frame;
				}
				events.push_back({PlanetEvent::PlanetContact, frame, int(k), -1, -1, k == a ? toward : Mul(toward, -1.0),
				                  0.0, double(delay), {}, 0.0, int(k == a ? b : a)});
				ScheduleBreakUp(int(k), credit, delay);
			}
		}
}

void PlanetSim::ScheduleBreakUp(int planet, int credit, int delay) {
	destroyedAt_.resize(planets.size(), -1);
	impactCredit_.resize(planets.size(), -1);
	delay = std::min(delay, std::numeric_limits<int>::max() - frame);
	destroyedAt_[size_t(planet)] = frame + delay;
	impactCredit_[size_t(planet)] = credit;
	for (auto& [id, u] : units) {
		if (u.dead || u.planet != planet || (u.transitUntil >= 0 && u.carrier < 0)) continue;
		u.impactAt = Leads(*u.def) || delay == 0 ? destroyedAt_[size_t(planet)] : frame + 1 + int(Random() % uint32_t(delay));
	}
}

// Planet weapons charge once finished on a planet; when charged, the planet breaks up.
void PlanetSim::PlanetWeapons() {
	if (charge_.empty()) return;
	for (auto& [id, u] : units) {
		if (u.dead || u.progress < 1.0 || u.transitUntil >= 0 || ChargeOf(*u.def) <= 0 || DestructionFrame(u.planet) >= 0) continue;
		if (u.firesAt < 0) { u.firesAt = frame + ChargeOf(*u.def); continue; }
		if (frame < u.firesAt) continue;
		events.push_back({PlanetEvent::PlanetWeaponFired, frame, u.planet, u.id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
		ScheduleBreakUp(u.planet, u.team, impactFrames);
	}
}

// What the break-up reaches this frame is lost; at the end the planet is gone, with all on it.
void PlanetSim::BreakUp() {
	if (destroyedAt_.empty()) return;
	quietDeath_ = true;
	for (auto& [id, u] : units) {
		if (u.dead || size_t(u.planet) >= destroyedAt_.size() || destroyedAt_[size_t(u.planet)] < 0) continue;
		// (gone through a gate or up into the sky in time: not here any more; a passenger goes with its transport)
		const bool here = u.carrier >= 0 ? units.count(u.carrier) != 0 && units.at(u.carrier).transitUntil < 0 && units.at(u.carrier).planet == u.planet : u.transitUntil < 0;
		if (!here) continue;
		if ((u.impactAt >= 0 && frame >= u.impactAt) || frame >= destroyedAt_[size_t(u.planet)]) Kill(u);
	}
	quietDeath_ = false;
	for (size_t k = 0; k < destroyedAt_.size(); ++k) {
		if (destroyedAt_[k] != frame) continue;
		for (auto it = wrecks.begin(); it != wrecks.end();) it = it->second.planet == int(k) ? wrecks.erase(it) : std::next(it);
		events.push_back({PlanetEvent::PlanetDestroyed, frame, int(k), -1, -1, {0, 1, 0}, 0.0, planets[k].radius, {}, 0.0});
		events.back().timeUs = DestructionTimeUs(int(k));
	}
}

DVec3 PlanetSim::PlanetCenterAt(int planet, int at) const {
	const int64_t last = LastBreakupFrame(planet);
	if (last >= 0 && at > last) at = int(last);
	if (const auto c = courses_.find(planet); c != courses_.end() && c->second.coastLeft == 0) return c->second.at;
	if (size_t(planet) >= orbits.size()) return DVec3{0, 0, 0};
	const PlanetOrbit& o = orbits[size_t(planet)];
	if (o.elements) return o.CelestialCenter(at, o.parent >= 0 ? PlanetCenterAt(o.parent, at) : DVec3{});
	const DVec3 own = o.Center(at);
	return o.parent >= 0 ? Add(PlanetCenterAt(o.parent, at), own) : own;   // (a moon goes with its planet)
}

bool PlanetSim::LoadPlanetRules(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	const Json& coast = root["departure_coast_frames"];
	if (root.Has("departure_coast_frames") && (!coast.IsNumber() || !(coast.number >= 0 && coast.number <= std::numeric_limits<int>::max()) || std::floor(coast.number) != coast.number)) {
		error = "planet rules: departure_coast_frames must be a nonnegative integer";
		return false;
	}
	const Json& smash = root["smash_destruction_frames"];
	const int moverMs = smash.Int("mover_delay_ms",0);
	if (moverMs < 0 || moverMs > 3600000) { error = "invalid mover destruction delay"; return false; }
	if (root.Has("smash_destruction_frames")) {
		for (const char* role : {"mover", "target"}) {
			const Json& delay = smash[role];
			if (!delay.IsNumber() || !(delay.number >= 1 && delay.number <= std::numeric_limits<int>::max()) || delay.number != std::floor(delay.number)) {
				error = "planet rules: expected a positive smash destruction frame count for " + std::string(role);
				return false;
			}
		}
	}
	const Json& transfer = root["sibling_departure"];
	double factor = 0.0, height = 0.0, escape = 0.0;
	int interval = 1;
	const float gravityPerMass = transfer.Float("gravity_per_mass", 0);
	if (!(gravityPerMass >= 0) || !std::isfinite(gravityPerMass)) { error = "invalid gravity per unit mass"; return false; }
	const float guidedGain = transfer.Float("guided_speed_gain",0), guidedLimit = transfer.Float("guided_speed_limit",0);
	if (!(guidedGain >= 0 && guidedLimit >= 0) || !std::isfinite(guidedGain) || !std::isfinite(guidedLimit)) {
		error = "invalid terminal velocity profile"; return false;
	}
	const double parking = transfer.Float("system_parking_radius", 0.0f);
	const double targetFraction = transfer.Float("target_orbit_fraction", 1.0f);
	const double range = transfer.Float("terminal_range", 0.0f);
	const double acceleration = transfer.Float("terminal_acceleration", 0.0f);
	if (root.Has("sibling_departure")) {
		factor = transfer.Float("speed_factor", 0.0f);
		height = transfer.Float("periapsis_height", 0.0f);
		escape = transfer.Float("escape_fraction", 0.0f);
		const Json& update = transfer["update_frames"];
		if (transfer.Has("update_frames")) {
			if (!update.IsNumber() || !(update.number >= 1 && update.number <= std::numeric_limits<int>::max()) || update.number != std::floor(update.number)) {
				error = "planet rules: invalid transfer update interval";
				return false;
			}
			interval = int(update.number);
		}
		if (!(factor > 0 && height > 0 && std::isfinite(factor) && std::isfinite(height) && escape >= 0 && escape < 1 && parking >= 0 && std::isfinite(parking) && targetFraction > 0 && targetFraction <= 1 && range >= 0 && std::isfinite(range) && acceleration >= 0 && std::isfinite(acceleration))) {
			error = "planet rules: invalid sibling departure speed or periapsis height";
			return false;
		}
	}
	int most = 0;                                               // (ids need not be dense)
	for (const UnitDef& d : defs.unitDefs) most = std::max(most, d.id);
	std::vector<double> thrust(size_t(most) + 1, 0.0);
	for (const Json& e : root["engines"].array) {
		const UnitDef* d = defs.FindByName(e.Str("unit", ""));
		const double power = e.Float("thrust", 0.0f);
		if (d == nullptr || size_t(d->id) >= thrust.size() || !(power > 0.0)) { error = "planet rules: an engine that is no unit or has no thrust"; return false; }
		thrust[size_t(d->id)] = power;
	}
	std::vector<int> charge(size_t(most) + 1, 0);
	for (const Json& e : root["planet_weapons"].array) {
		const UnitDef* d = defs.FindByName(e.Str("unit", ""));
		const int frames = e.Int("charge_frames", 0);
		if (d == nullptr || frames < 1) { error = "planet rules: a planet weapon that is no unit or has no charge"; return false; }
		charge[size_t(d->id)] = frames;
	}
	charge_ = std::move(charge);
	for (const Json& e : root["required_thrust"].array)
		if (!SetRequiredThrust(e.Int("planet", -1), e.Float("power", 0.0f))) { error = "planet rules: a required thrust for no planet"; return false; }
	thrust_ = std::move(thrust);
	departureCoastFrames_ = root.Int("departure_coast_frames", 0);
	smashMoverFrames_ = smash.Int("mover", 0);
	smashMoverDelayMs_ = moverMs;
	guidedSpeedGain_ = guidedGain; guidedSpeedLimit_ = guidedLimit;
	smashTargetFrames_ = smash.Int("target", 0);
	gravityPerMass_ = gravityPerMass;
	transferSpeedFactor_ = factor;
	transferPeriapsisHeight_ = height;
	transferEscapeFraction_ = escape;
	transferUpdateFrames_ = interval;
	systemParkingRadius_ = parking;
	targetOrbitFraction_ = targetFraction;
	terminalRange_ = range;
	terminalAcceleration_ = acceleration;
	return true;
}

bool PlanetSim::SetRequiredThrust(int planet, double power) {
	if (planet < 0 || size_t(planet) >= planets.size() || !(power >= 0.0)) return false;
	requiredThrust_.resize(planets.size(), 0.0);
	requiredThrust_[size_t(planet)] = power;
	return true;
}

int PlanetSim::ThrustController(int planet) const {
	if (size_t(planet) >= requiredThrust_.size() || !(requiredThrust_[size_t(planet)] > 0.0) || DestructionFrame(planet) >= 0) return -1;
	std::vector<double> push(teams.size(), 0.0);
	for (const auto& [id, u] : units)
		if (!u.dead && u.planet == planet && u.progress >= 1.0 && u.transitUntil < 0 && size_t(u.team) < push.size()) push[size_t(u.team)] += ThrustOf(*u.def);
	// (our rule) the team that pushes hardest, with no other as hard
	int best = -1;
	double top = 0.0;
	for (size_t t = 0; t < push.size(); ++t)
		if (push[t] > top) { top = push[t]; best = int(t); }
	if (best < 0) return -1;
	for (size_t t = 0; t < push.size(); ++t)
		if (int(t) != best && push[t] >= top) return -1;
	return top >= requiredThrust_[size_t(planet)] ? best : -1;
}

PlanetSim::TransferArc PlanetSim::PlanTransfer(int planet, int target, int coastFrames) const {
	if (transferSpeedFactor_ <= 0 || size_t(planet) >= orbits.size() || size_t(target) >= orbits.size()) return {};
	const PlanetOrbit& source = orbits[size_t(planet)];
	if (source.parent < 0 || Dot(source.focus, source.focus) != 0.0 || (orbits[size_t(target)].parent != source.parent && orbits[size_t(target)].parent >= 0) || target == source.parent || source.periodFrames < 3) return {};
	const auto& primary = orbits[size_t(source.parent)];
	if (transferEscapeFraction_ > 0 && (primary.parent != -1 || primary.periodFrames < 3)) return {};
	const int64_t departure = int64_t(frame) + coastFrames;
	const DVec3 apoapsis = source.Center(departure);
	const double outer = Length(apoapsis);
	const double inner = planets[size_t(source.parent)].radius + transferPeriapsisHeight_;
	if (!(outer > inner)) return {};
	double ratio = (1.0 + inner / outer) / 2.0;
	if (source.eccentricity != 0.0) {
		float sine, cosine;
		EllipseAngles(source.eccentricity, std::remainder(source.epochMeanAnomaly, 6.283185307179586), sine, cosine);
		const double axis = Length(Sub(source.initial, source.focus)) / (1.0 - source.eccentricity * cosine);
		ratio = (inner + outer) / (2.0 * axis);
	}
	const double halfPeriod = 0.5 * source.periodFrames * ratio * std::sqrt(ratio) / transferSpeedFactor_;
	if (!(halfPeriod >= 1 && halfPeriod < std::numeric_limits<int>::max())) return {};
	TransferArc arc;
	arc.parent = source.parent;
	arc.initial = apoapsis;
	arc.tangent = Tangent(Sub(source.Center(departure + 1), source.Center(departure - 1)), Unit(apoapsis));
	arc.eccentricity = (inner - outer) / (inner + outer);
	arc.halfPeriod = halfPeriod;
	return arc;
}

std::string PlanetSim::OrderPlanetSmash(int team, int engine, int target) {
	const auto it = units.find(engine);
	if (it == units.end() || it->second.dead || it->second.team != team) return "no such unit";
	const PlanetUnit& u = it->second;
	if (u.progress < 1.0 || u.transitUntil >= 0 || !(ThrustOf(*u.def) > 0.0)) return "it is no planet engine";
	if (target < 0 || size_t(target) >= planets.size() || target == u.planet || DestructionFrame(target) >= 0) return "no such planet";
	if (DestructionFrame(u.planet) >= 0) return "the planet is breaking up";
	if (ThrustController(u.planet) != team) return "not enough thrust";
	const DVec3 now = PlanetCenter(u.planet);                    // (before it has a course: from its orbit)
	auto [course, departing] = courses_.try_emplace(u.planet);
	auto body = bodySpin_.find(u.planet);
	if (body != bodySpin_.end() && body->second.deriveThrust) {
		Vec3 net;
		for (const auto& [id, motor] : units) {
			if (motor.dead || motor.planet != u.planet || motor.progress < 1 || motor.transitUntil >= 0 || !Allied(team,motor.team)) continue;
			const float force = float(ThrustOf(*motor.def));
			if (force > 0) net = net - Single(Mul(motor.dir,UnitRadius(motor)))*force;
		}
		body->second.thrust = net.SqLength() > 0 ? Wide(AxisUnit(net)) : DVec3{};
	}
	Course& c = course->second;
	if (departing) {
		c.coastLeft = departureCoastFrames_;
		c.transfer = PlanTransfer(u.planet, target, c.coastLeft);
	} else if (c.transfer.parent >= 0 && (size_t(target) >= orbits.size() || target == c.transfer.parent || (orbits[size_t(target)].parent >= 0 && orbits[size_t(target)].parent != c.transfer.parent))) {
		c.transfer = {};
	}
	c.at = now;
	c.team = team;
	c.target = target;
	c.moving = true;
	return "";
}

namespace {
constexpr double ORBIT_PI = 3.141592653589793;

double ScaledPeriod(double period, double axisRatio) {
	return period * axisRatio * std::sqrt(axisRatio);
}

float PlanarRadius(DVec3 p) {
	const float x = float(p.x), y = float(p.y);
	return std::sqrt(x*x+y*y);
}

float GuidedMotion(float gravity, float axis, double thrust) {
	return float(thrust) * std::sqrt(gravity / ((axis*axis)*axis));
}

float OffsetAtAnomaly(float anomaly, float e, float motion, float clock) {
	float sn, cs;
	celestial_math::SinCos(anomaly, sn, cs);
	const float argument = std::clamp((e+cs)/(1.0f+e*cs),-1.0f,1.0f);
	float E = celestial_math::Acos(argument);
	if (anomaly > PI) E = TWOPI-E;
	celestial_math::SinCos(E,sn,cs);
	const float mean = E - e*sn;
	return TWOPI/std::fabs(motion) + mean/motion - clock;
}

// Match the current direction on an ellipse whose periapsis already faces the destination.
double MeanAtDirection(DVec3 radial, DVec3 axis, DVec3 along, double e) {
	const float anomaly = LibmAtan2(float(std::sqrt(1-e*e) * Dot(radial, along)), float(e + Dot(radial, axis)));
	return anomaly - e * Sin(anomaly);
}
}  // namespace

// Each transfer leg advances relative to its own focus. At a change of gravity well,
// the new orbital plane comes from the moon's motion in the destination frame.
void PlanetSim::AdvanceTransfer(int planet, Course& course) {
	TransferArc& arc = course.transfer;
	const PlanetOrbit& primary = orbits[size_t(arc.parent)];
	const DVec3 centre = arc.solar ? primary.focus : PlanetCenter(arc.parent);
	const DVec3 previous = course.at;
	const double oldAxis = Length(arc.initial) / (1.0 - arc.eccentricity);
	double eccentricity = arc.eccentricity, half = arc.halfPeriod;
	if (arc.solar && arc.phase == TransferArc::Outbound) {
		const double near = Length(arc.initial);
		const double far = Length(Sub(PlanetCenter(course.target), centre)) * targetOrbitFraction_;
		if (far > near) {
			eccentricity = (far - near) / (far + near);
			half = ScaledPeriod(arc.halfPeriod, (far + near) / (2.0 * oldAxis));
		}
	}
	++arc.elapsed;
	const double fraction = arc.elapsed / half;
	const double angle = arc.meanOffset + ORBIT_PI * (transferEscapeFraction_ > 0 ? fraction : std::min(1.0, fraction));
	const DVec3 outward = Sub(PlanetCenter(arc.parent), primary.focus);
	const DVec3 normal = Unit(Cross(arc.initial, arc.tangent));
	DVec3 initial = arc.initial, tangent = arc.tangent;
	// An outbound apsis follows its reference body as that body moves.
	if (arc.phase == TransferArc::Outbound || (arc.solar && arc.phase == TransferArc::Inbound)) {
		const DVec3 ray = arc.solar && arc.phase == TransferArc::Outbound ? Sub(centre, PlanetCenter(course.target)) : outward;
		const DVec3 axis = Tangent(ray, normal);
		initial = Mul(axis, Length(initial));
		tangent = Unit(Cross(normal, axis));
	}
	// The extent of the parent's gravity well varies with its distance from the star.
	const auto escapeRadius = [&](DVec3 parentPosition, float gravity) {
		const float distance = PlanarRadius(parentPosition);
		if (gravityPerMass_ > 0 && primary.elements) {
			const float stellarMass = primary.elements->gravity/gravityPerMass_;
			float mass = gravity/gravityPerMass_;
			if (arc.solar && arc.phase == TransferArc::Outbound) {
				const auto& target = orbits[course.target].elements;
				mass = target && target->mass > 0 ? target->mass : stellarMass*float(1.0/targetOrbitFraction_-1.0);
			}
			return (distance*(arc.solar ? stellarMass : mass))/(mass+stellarMass);
		}
		if (arc.solar && arc.phase == TransferArc::Outbound) return distance*float(targetOrbitFraction_);
		return distance * (arc.solar ? float(1.0-transferEscapeFraction_) : (1.0f-float(1.0-transferEscapeFraction_)));
	};
	DVec3 local = EllipsePosition(initial, {}, tangent, eccentricity, angle);
	const bool guidedSolar = arc.solar && arc.guidingGravity > 0;
	const bool solarArrival = guidedSolar && arc.phase == TransferArc::Inbound;
	if ((!arc.solar || guidedSolar) && orbits[planet].elements) {
		auto& child = orbits[planet];
		if (arc.phase == TransferArc::Outbound || solarArrival) {
			// Solve the anomaly with the previous motion and bearing. Project its
			// radius using the gravity well at the current parent position.
			const int previousBoundary = child.elements->epochFrame + ((frame - child.elements->epochFrame - 1) / 3)*3;
			const int guide = guidedSolar && !solarArrival ? course.target : arc.parent;
			const DVec3 prior = Sub(PlanetCenterAt(guide, previousBoundary), primary.focus);
			const DVec3 guideNow = Sub(PlanetCenter(guide),primary.focus);
			const float near = solarArrival ? float(systemParkingRadius_) : float(Length(arc.initial));
			const float guiding = guidedSolar ? arc.guidingGravity : child.elements->gravity;
			const float far = escapeRadius(guideNow, guiding);
			const float axis = (near+far)*0.5f;
			const float previousAxis = (near+escapeRadius(prior, guiding))*0.5f;
			child.elements->motion = std::copysign(GuidedMotion(child.elements->gravity, previousAxis, transferSpeedFactor_), child.elements->motion);
			const DVec3 apsis = guidedSolar ? Mul(prior,-1) : prior;
			child.elements->apsis = celestial_math::Atan2(float(apsis.y),float(apsis.x));
			const float shape = far/axis-1.0f;
			float anomaly = 0;
			course.at = child.CelestialCenter(frame, centre, axis, shape, &anomaly);
			auto spin = bodySpin_.find(planet);
			if (guidedSolar && !solarArrival && frame%3 == 0 && spin != bodySpin_.end()) {
				float sn,cs;
				celestial_math::SinCos(anomaly,sn,cs);
				const float den = 1.0f+shape*cs;
				const float radius = axis*(1.0f-shape*shape)/den;
				const float speed = std::copysign(std::sqrt((2.0f/radius-1.0f/axis)*child.elements->gravity),child.elements->motion);
				const float direction = HALFPI - std::atan(shape*sn/den);
				celestial_math::SinCos(direction,sn,cs);
				const Vec3 ray = AxisUnit(Single(Sub(course.at,centre)));
				spin->second.velocity = Wide(Vec3{speed*(ray.x*cs-ray.y*sn),speed*(ray.x*sn+ray.y*cs),0});
			}
		} else course.at = child.CelestialCenter(frame, centre);
		local = Sub(course.at, centre);
	} else course.at = Add(centre, local);
	if (arc.elapsed % transferUpdateFrames_ != 0) return;
	if (arc.solar && arc.phase == TransferArc::Outbound &&
	    Length(Sub(PlanetCenter(course.target), course.at)) <= terminalRange_) {
		course.speed = Length(Sub(course.at, previous));
		course.terminal = true;
		arc = {};
		return;
	}
	if (arc.phase != TransferArc::Parking && angle < ORBIT_PI) return;

	const double radius = Length(local);
	if (arc.phase == TransferArc::Outbound) {
		if (arc.solar) {
			course.speed = Length(Sub(course.at, previous));
			course.terminal = true;
			arc = {};
			return;
		}
		const DVec3 solar = Sub(course.at, primary.focus);
		const double outer = Length(solar), inner = systemParkingRadius_;
		const double primaryRadius = Length(Sub(primary.initial, primary.focus));
		if (!(inner > 0 && outer > inner && primaryRadius > 0 && primary.periodFrames > 0 && primary.parent == -1)) { arc = {}; return; }
		arc.phase = TransferArc::Inbound;
		arc.solar = true;
		arc.initial = solar;
		arc.tangent = Tangent(Sub(course.at, previous), Unit(solar));
		arc.eccentricity = (inner - outer) / (inner + outer);
		arc.halfPeriod = ScaledPeriod(primary.periodFrames / (2.0 * transferSpeedFactor_), (outer + inner) / (2.0 * primaryRadius));
		arc.elapsed = 0;
		const DVec3 solarNormal = Unit(Cross(arc.initial, arc.tangent));
		const DVec3 axis = Tangent(outward, solarNormal);
		arc.meanOffset = MeanAtDirection(Unit(solar), axis, Unit(Cross(solarNormal, axis)), arc.eccentricity);
		if (primary.elements && orbits[planet].elements) {
			const auto el = *orbits[planet].elements;
			const float near = float(inner), far = PlanarRadius(solar), entryAxis = (near+far)*0.5f;
			const float e = far/entryAxis-1.0f, gravity = primary.elements->gravity;
			const DVec3 velocity = Sub(course.at,previous);
			const float sign = Cross(solar,velocity).z < 0 ? -1.0f : 1.0f;
			const float motion = sign*GuidedMotion(gravity,entryAxis,transferSpeedFactor_);
			const float apsis = celestial_math::Atan2(-float(outward.y),-float(outward.x));
			const float heading = celestial_math::Atan2(float(solar.y)/far,float(solar.x)/far);
			float anomaly = std::fmod(((heading-PI)-apsis)+PI,TWOPI);
			if (anomaly < 0) anomaly += TWOPI;
			const float clock = CelestialClock(el.clock,(frame-el.epochFrame)/3);
			const float offset = OffsetAtAnomaly(anomaly,e,motion,clock);
			const float movingFar = escapeRadius(outward,el.gravity), movingAxis = (near+movingFar)*0.5f;
			const DVec3 position = ProjectOrbit(anomaly,apsis,movingAxis,movingFar/movingAxis-1.0f,primary.focus);
			if (SetCelestialOrbit(planet,Sub(position,primary.focus),{entryAxis,motion,offset,apsis,clock,frame,gravity,el.mass},e,-1)) {
				course.at = position;
				arc.guidingGravity = el.gravity;
			}
		}
		return;
	}

	if (arc.phase == TransferArc::Inbound) {
		if (transferEscapeFraction_ == 0) { arc = {}; return; }
		if ((!arc.solar || guidedSolar) && orbits[planet].elements) {
			const auto el = *orbits[planet].elements;
			const float x = float(local.x), y = float(local.y);
			const float axis = std::sqrt(x*x + y*y);
			const float clock = CelestialClock(el.clock, (frame - el.epochFrame)/3);
			// Thrust changes mean motion; the parent gravity is constant across both legs.
			const float motion = std::copysign(GuidedMotion(el.gravity,axis,transferSpeedFactor_),el.motion);
			SetCelestialOrbit(planet, local, {axis, motion, -clock, celestial_math::Atan2(y/axis,x/axis), clock, frame, el.gravity, el.mass}, 0, arc.solar ? -1 : arc.parent);
		}
		arc.phase = TransferArc::Parking;
		arc.halfPeriod = ScaledPeriod(arc.halfPeriod, radius / oldAxis);
		arc.eccentricity = 0.0;
		arc.initial = local;
		arc.tangent = Unit(Cross(normal, local));
		arc.elapsed = 0;
		arc.meanOffset = 0.0;
		return;
	}

	// The first circular sample establishes the bearing. The following update
	// is the first one on which solar parking can dispatch a new course.
	if (arc.solar && arc.elapsed == transferUpdateFrames_) return;
	const DVec3 ray = arc.solar ? Sub(centre, PlanetCenter(course.target)) : outward;
	const DVec3 bearing = Tangent(ray, normal);
	const DVec3 prior = EllipsePosition(arc.initial, {}, arc.tangent, 0.0, angle - ORBIT_PI * transferUpdateFrames_ / arc.halfPeriod);
	// At insertion the target can already be inside the terminal capture cone.
	const bool justEntered = arc.solar && arc.elapsed == 2 * int64_t(transferUpdateFrames_) &&
	                         Length(Cross(Unit(local), ray)) < terminalRange_;
	if ((!justEntered && Dot(Cross(prior, bearing), normal) < 0) || Dot(Cross(local, bearing), normal) > 0 || Dot(local, bearing) <= 0) return;
	const double outer = Length(ray) * (arc.solar ? targetOrbitFraction_ : transferEscapeFraction_);
	if (!(outer > radius)) { arc = {}; return; }
	const double halfPeriod = ScaledPeriod(arc.halfPeriod, (radius + outer) / (2.0 * radius));
	arc.phase = TransferArc::Outbound;
	arc.halfPeriod = halfPeriod;
	arc.eccentricity = (outer - radius) / (outer + radius);
	arc.initial = Mul(bearing, radius);
	arc.tangent = Unit(Cross(normal, bearing));
	arc.meanOffset = MeanAtDirection(Unit(local), bearing, arc.tangent, arc.eccentricity);
	arc.elapsed = 0;
	if ((!arc.solar || guidedSolar) && orbits[planet].elements) {
		const auto el = *orbits[planet].elements;
		const DVec3 guide = arc.solar ? Sub(PlanetCenter(course.target),centre) : outward;
		const float x = float(local.x), y = float(local.y);
		const float near = std::sqrt(x*x+y*y);
		const float far = escapeRadius(guide, el.gravity);
		const float axis = (far+near)*0.5f;
		const float e = far/axis - 1.0f;
		const float motion = std::copysign(GuidedMotion(el.gravity, axis, transferSpeedFactor_),el.motion);
		const float clock = CelestialClock(el.clock,(frame-el.epochFrame)/3);
		const DVec3 bearingFromFocus = arc.solar ? Mul(guide,-1) : guide;
		const float apsis = celestial_math::Atan2(float(bearingFromFocus.y),float(bearingFromFocus.x));
		float anomaly = celestial_math::Atan2(y/near,x/near) - apsis;
		if (anomaly < 0) anomaly += TWOPI;
		const float offset = OffsetAtAnomaly(anomaly,e,motion,clock);
		course.at = ProjectOrbit(anomaly, apsis, axis, e, centre);
		if (SetCelestialOrbit(planet, Sub(course.at,centre), {axis,motion,offset,apsis,clock,frame,el.gravity,el.mass}, e, arc.solar ? -1 : arc.parent)) {
			arc.initial = Mul(bearing,near);
			return;
		}
	}
	course.at = Add(centre, EllipsePosition(arc.initial, {}, arc.tangent, arc.eccentricity, arc.meanOffset));
}

// Planets on their way to another: faster and faster at it while their team still moves them; a
// planet whose team has lost the thrust stops where it is.
void PlanetSim::Courses() {
	for (auto& [planet, c] : courses_) {
		if (!c.moving) continue;
		const bool breaking = c.terminal && destructionTimeUs_.count(planet) && transferSpeedFactor_ > 0;
		if ((breaking && frame > LastBreakupFrame(planet)) ||
		    (!breaking && (DestructionFrame(planet) >= 0 || DestructionFrame(c.target) >= 0 || ThrustController(planet) != c.team))) {
			c.moving = false; c.speed = 0; c.coastLeft = 0; c.terminal = false; c.transfer = {};
			continue;
		}
		if (c.coastLeft > 0) continue;
		TransferArc& arc = c.transfer;
		if (arc.parent >= 0 && DestructionFrame(arc.parent) < 0) {
			AdvanceTransfer(planet, c);
			continue;
		}
		arc = {};
		const DVec3 toTarget = Sub(PlanetCenter(c.target), c.at);
		const auto body = bodySpin_.find(planet);
		if (c.terminal && guidedSpeedLimit_ > 0 && body != bodySpin_.end() && Dot(body->second.thrust,body->second.thrust)>0) {
			if (frame%3 || Dot(toTarget,toTarget)==0) continue;
			BodySpin& spin = body->second;
			const Vec3 aim = AxisUnit(Single(toTarget)), thrust = RotateAxes(spin.orientation,Single(spin.thrust));
			const float limit = breaking ? guidedSpeedLimit_*0.25f/float(transferSpeedFactor_) : guidedSpeedLimit_;
			const float speed = std::min(limit, std::sqrt(Single(spin.velocity).SqLength())+guidedSpeedGain_);
			const Vec3 velocity = (aim*0.3f+thrust*0.7f)*speed;
			spin.velocity = Wide(velocity); c.at = Wide(Single(c.at)+velocity);
			continue;
		}
		if (c.terminal) c.speed = std::min(Length(toTarget), c.speed + terminalAcceleration_);
		else c.speed = std::min(smashTopSpeed, c.speed + smashAcceleration);
		c.at = Add(c.at, Mul(Unit(toTarget), c.speed));
	}
	// Sample coasting moons after powered parents have moved for this frame.
	for (auto& [planet, c] : courses_) {
		if (c.coastLeft == 0) continue;
		c.at = PlanetCenter(planet);
		--c.coastLeft;
		if (c.coastLeft || c.transfer.parent < 0 || !orbits[planet].elements) continue;
		const auto& orbit = orbits[planet];
		const auto source = *orbit.elements;
		const DVec3 parent = PlanetCenter(orbit.parent);
		const DVec3 local = Sub(c.at, parent);
		const float x = float(local.x), y = float(local.y);
		const float outer = std::sqrt(x*x + y*y);
		const float inner = float(planets[orbit.parent].radius + transferPeriapsisHeight_);
		if (!(outer > inner)) continue;
		const float axis = (outer + inner)*0.5f;
		const float e = outer / axis - 1.0f;
		const float motion = GuidedMotion(source.gravity, axis, transferSpeedFactor_);
		const float clock = CelestialClock(source.clock,(frame-source.epochFrame)/3);
		const float apsis = LibmAtan2(float(local.y),float(local.x)) - PI;
		SetCelestialOrbit(planet, local, {axis, motion, PI/motion - clock, apsis, clock, frame, source.gravity, source.mass}, e, orbit.parent);
	}
}

namespace {
DVec3 Slerp(const DVec3& a, const DVec3& b, double t) {
	const double c = std::clamp(Dot(a, b), -1.0, 1.0);
	if (c > 1.0 - 1e-12) return b;
	DVec3 across = Sub(b, Mul(a, c));
	if (Dot(across, across) < 1e-18) across = Tangent(std::fabs(a.x) < 0.9 ? DVec3{1, 0, 0} : DVec3{0, 1, 0}, a);
	across = Unit(across);
	const double angle = double(Acos(float(c)));
	float sine = 0.0f, cosine = 0.0f;
	SinCos(float(angle * t), sine, cosine);
	return Unit(Add(Mul(a, double(cosine)), Mul(across, double(sine))));
}
double Smooth(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }
double Part(int at, int from, int to) { return to > from ? std::clamp(double(at - from) / double(to - from), 0.0, 1.0) : 1.0; }
}  // namespace

DVec3 PlanetSim::SystemPosition(const PlanetUnit& u) const {
	const PlanetFlight& f = u.flight;
	if (!f.Active()) return Add(PlanetCenter(u.planet), Mul(u.dir, UnitRadius(u)));
	const DVec3 c1 = PlanetCenter(f.from), c2 = PlanetCenter(f.to), facing = Unit(Sub(c2, c1));
	const double r1 = planets[size_t(f.from)].radius, r2 = planets[size_t(f.to)].radius;
	if (frame < f.up) return Add(c1, Mul(f.origin, r1 + f.startAltitude + (orbitHeight - f.startAltitude) * Smooth(Part(frame, f.start, f.up))));
	if (frame < f.round) return Add(c1, Mul(Slerp(f.origin, facing, Part(frame, f.up, f.round)), r1 + orbitHeight));
	if (frame < f.across) {
		const DVec3 a = Add(c1, Mul(facing, r1 + orbitHeight)), b = Sub(c2, Mul(facing, r2 + orbitHeight));
		return Add(a, Mul(Sub(b, a), Part(frame, f.round, f.across)));
	}
	if (frame < f.over) return Add(c2, Mul(Slerp(Mul(facing, -1.0), f.destination, Part(frame, f.across, f.over)), r2 + orbitHeight));
	return Add(c2, Mul(f.destination, r2 + orbitHeight + (f.endAltitude - orbitHeight) * Smooth(Part(frame, f.over, f.land))));
}

double PlanetSim::GroundRange(const UnitDef& def) const {
	const CombatUnitDef* c = defs.CombatOf(def);
	double best = 0.0;
	if (c != nullptr)
		for (const auto& m : c->weapons) {
			if (m.def < 0 || size_t(m.def) >= defs.combat.weaponDefs.size()) continue;
			const WeaponDef& w = defs.combat.weaponDefs[size_t(m.def)];
			bool onlyAir = false;
			for (const auto& n : m.onlyTargetNames) onlyAir |= n == "vtol";
			if (w.isShield || w.interceptor != 0 || w.stockpile || w.manualFire || w.noExplode || onlyAir) continue;
			best = std::max(best, double(w.range));
		}
	return best;
}

bool PlanetSim::CanCarry(const PlanetUnit& c, const PlanetUnit& p) const {
	const UnitDef &cd = *c.def, &pd = *p.def;
	if (!cd.IsAirUnit() || !cd.IsTransportUnit() || c.passenger >= 0 || c.id == p.id) return false;
	if (p.team != c.team || p.dead || p.progress < 1.0 || p.carrier >= 0 || p.passenger >= 0 || p.transitUntil >= 0) return false;
	if (pd.IsAirUnit() || pd.isImmobile || pd.cantBeTransported) return false;
	// (Recoil's CTransportCAI::CanTransport: footprint against transportSize, mass against transportMass)
	if (pd.xsize > cd.air.transportSize * 2 || pd.xsize < cd.air.minTransportSize * 2) return false;
	if (pd.mass > cd.air.transportMass || pd.mass < cd.air.minTransportMass) return false;
	return defs.CanCarry(cd, pd.id);
}

bool PlanetSim::CanSetDown(int planet, const PlanetUnit& passenger, const DVec3& at) const {
	if (planet < 0 || size_t(planet) >= planets.size() || DestructionFrame(planet) >= 0) return false;
	const Planet& p = planets[size_t(planet)];
	const DVec3 d = Unit(at);
	if (!p.Passable(p.CellAt(d), RulesOf(*passenger.def))) return false;
	const double own = std::max(passenger.def->xsize, passenger.def->zsize) * 4.0;
	for (const auto& [id, u] : units) {
		if (u.dead || u.planet != planet || u.transitUntil >= 0 || u.id == passenger.id || u.def->IsAirUnit()) continue;
		if (ArcDistance(u.dir, d, p.radius) < own + std::max(u.def->xsize, u.def->zsize) * 4.0) return false;
	}
	return true;
}

void PlanetSim::Board(PlanetUnit& c, PlanetUnit& p) {
	c.passenger = p.id;
	p.carrier = c.id;
	p.orders.clear();
	p.path.clear();
	p.routing = false;
	p.speed = 0.0;
	p.target = -1;
	p.building = -1;
	p.transitUntil = ABOARD;
	p.transitGate = -1;
	p.dir = c.dir;
	p.altitude = c.altitude - 10.0;
}

void PlanetSim::SetDown(PlanetUnit& c, PlanetUnit& p, const DVec3& at) {
	c.passenger = -1;
	p.carrier = -1;
	p.transitUntil = -1;
	p.planet = c.planet;
	p.dir = Unit(at);
	p.front = Tangent(c.front, p.dir);
	p.altitude = Ground(p);
	p.onDeck = false;
	events.push_back({PlanetEvent::Arrived, frame, p.planet, p.id, -1, p.dir, p.altitude, 0.0, {}, 0.0});
}

void PlanetSim::Fly(PlanetUnit& u, int to, const DVec3& at) {
	PlanetFlight f;
	f.from = u.planet;
	f.to = to;
	f.start = frame;
	f.origin = u.dir;
	f.destination = Unit(at);
	f.startAltitude = u.altitude;
	const Planet& target = planets[size_t(to)];
	f.endAltitude = std::max(target.HeightAt(f.destination), target.water) + std::max(60.0, double(u.def->air.wantedHeight));
	const DVec3 c1 = PlanetCenter(f.from), c2 = PlanetCenter(to), facing = Unit(Sub(c2, c1));
	const double r1 = planets[size_t(f.from)].radius + orbitHeight, r2 = target.radius + orbitHeight;
	const double speed = std::max(1.0, double(u.def->speed) / 30.0 * crossingSpeed);   // elmos a frame
	const auto frames = [&](double far) { return std::max(1, int(far / speed) + 1); };
	f.up = f.start + climbFrames;
	f.round = f.up + frames(double(Acos(float(std::clamp(Dot(f.origin, facing), -1.0, 1.0)))) * r1);
	f.across = f.round + frames(std::max(0.0, Length(Sub(c2, c1)) - r1 - r2));
	f.over = f.across + frames(double(Acos(float(std::clamp(-Dot(f.destination, facing), -1.0, 1.0)))) * r2);
	f.land = f.over + climbFrames;
	u.flight = f;
	u.transitUntil = f.land;
	u.transitGate = -1;
	u.path.clear();
	u.routing = false;
	u.speed = 0.0;
	u.target = -1;
	events.push_back({PlanetEvent::Departed, frame, u.planet, u.id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
}

// Flights that land this frame: on their planet, or lost with it when it is gone.
void PlanetSim::Flights() {
	for (auto& [id, u] : units) {
		if (u.dead || !u.flight.Active() || frame < u.flight.land) continue;
		const PlanetFlight f = u.flight;
		u.flight = {};
		u.transitUntil = -1;
		if (DestructionFrame(f.to) >= 0) { u.planet = f.to; u.dir = f.destination; quietDeath_ = true; Kill(u); quietDeath_ = false; continue; }
		u.planet = f.to;
		u.dir = f.destination;
		u.front = Tangent(u.front, u.dir);
		u.altitude = f.endAltitude;
		u.onDeck = false;
		events.push_back({PlanetEvent::Arrived, frame, u.planet, u.id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
		if (u.passenger >= 0)
			if (const auto p = units.find(u.passenger); p != units.end()) { p->second.planet = u.planet; p->second.dir = u.dir; p->second.altitude = u.altitude - 10.0; }
	}
}

std::string PlanetSim::WorldOrder(int team, int unit, int planet, PlanetOrder order, bool queued) {
	const auto it = units.find(unit);
	if (it == units.end() || it->second.dead) return "no such unit";
	PlanetUnit& u = it->second;
	if (u.team != team) return "not yours";
	if (u.progress < 1.0 && (planet != u.planet || order.kind != PlanetOrder::Move)) return "not finished";
	if (planet < 0 || size_t(planet) >= planets.size() || DestructionFrame(planet) >= 0) return "no such planet";
	if (u.carrier >= 0) return "it rides in a transport";
	if (!Finite(order.localGoal)) return "no such place";
	if (order.kind != PlanetOrder::Move && order.kind != PlanetOrder::Attack && order.kind != PlanetOrder::Fight && order.kind != PlanetOrder::Unload && order.kind != PlanetOrder::Patrol && order.kind != PlanetOrder::AttackGround) return "not an order for another planet";
	if (order.kind == PlanetOrder::Unload) {
		if (u.passenger < 0) return "it carries nothing";
		if (!CanSetDown(planet, units.at(u.passenger), Unit(order.at))) return "no room to set it down";
	}
	if (order.kind == PlanetOrder::Attack) {
		const auto t = units.find(order.target);
		if (t == units.end() || t->second.dead || t->second.planet != planet || t->second.transitUntil >= 0 || !Known(t->second, team)) return "no such target";
		order.at = t->second.dir;
	}
	if (!Finite(order.at) || !(Dot(order.at, order.at) > 0.0)) return "no such place";
	// where it will be when this order begins: across the gate it is in, behind the gates it has been sent through
	int origin = u.flight.Active() ? u.flight.to : (u.transitUntil >= 0 ? gates[size_t(u.transitGate)].to : u.planet);
	if (queued)
		for (const PlanetOrder& o : u.orders) {
			if (o.kind == PlanetOrder::Transfer) origin = gates[size_t(o.target)].to;
			if (o.kind == PlanetOrder::Fly) origin = o.target;
		}
	if (origin == planet && u.transitUntil < 0) return Give(team, unit, order, queued);
	if (u.def->isImmobile || u.def->speed <= 0.0f) return "it cannot move";
	std::vector<PlanetOrder> way;
	if (origin != planet && FliesBetweenPlanets(*u.def)) {         // (a transport flies there, gates or none)
		order.at = Unit(order.at);
		way.push_back({PlanetOrder::Fly, order.at, planet, -1});
		way.push_back(order);
		if (!queued) {
			u.orders.clear();
			u.path.clear();
			u.routing = false;
			u.blocked = u.since = 0;
			u.nearest = 1e30;
		}
		u.orders.insert(u.orders.end(), way.begin(), way.end());
		return "";
	}
	// the fewest gates (ties: the one listed first), through no destroyed planet
	std::vector<int> via(planets.size(), -1), todo{origin};
	via[size_t(origin)] = -2;
	for (size_t at = 0; at < todo.size() && via[size_t(planet)] == -1; ++at)
		for (size_t g = 0; g < gates.size(); ++g) {
			const int next = gates[g].to;
			if (gates[g].from != todo[at] || next < 0 || size_t(next) >= planets.size() || via[size_t(next)] != -1 || DestructionFrame(next) >= 0) continue;
			via[size_t(next)] = int(g);
			todo.push_back(next);
		}
	if (origin != planet && via[size_t(planet)] < 0) return "no way to that planet";
	for (int at = planet; at != origin;) {
		const int g = via[size_t(at)];
		way.insert(way.begin(), PlanetOrder{PlanetOrder::Transfer, Unit(gates[size_t(g)].entry), g, -1});
		at = gates[size_t(g)].from;
	}
	order.at = Unit(order.at);
	way.push_back(order);
	if (!queued) {
		u.orders.clear();
		u.path.clear();
		u.routing = false;
		u.blocked = u.since = 0;
		u.nearest = 1e30;
		u.building = -1;
	}
	u.orders.insert(u.orders.end(), way.begin(), way.end());
	return "";
}

std::string PlanetSim::QueueMissile(int team, int unit) const {
	const auto it = units.find(unit);
	if (it == units.end() || it->second.dead || it->second.team != team) return "no such unit";
	if (it->second.stock.empty()) return "it has no missiles";
	// (a launcher builds its missiles by itself, one after the other, as long as there is metal and energy)
	return "";
}

std::string PlanetSim::LaunchMissile(int team, int unit, int planet, const DVec3& aim) {
	const auto it = units.find(unit);
	if (it == units.end() || it->second.dead || it->second.team != team) return "no such unit";
	PlanetUnit& u = it->second;
	if (u.progress < 1.0 || u.transitUntil >= 0) return "not ready";
	if (planet < 0 || size_t(planet) >= planets.size() || DestructionFrame(planet) >= 0) return "no such planet";
	if (!Finite(aim) || !(Dot(aim, aim) > 0.0)) return "no such place";
	const CombatUnitDef* c = defs.CombatOf(*u.def);
	if (c == nullptr || u.stock.empty()) return "it has no missiles";
	// the first strategic weapon with a missile ready (manual fire first: a nuke rather than anything else)
	int pick = -1;
	for (int pass = 0; pass < 2 && pick < 0; ++pass)
		for (size_t k = 0; k < u.stock.size() && k < c->weapons.size(); ++k) {
			const int index = c->weapons[k].def;
			if (index < 0 || u.stock[k] <= 0 || frame < u.reload[k]) continue;
			const WeaponDef& w = defs.combat.weaponDefs[size_t(index)];
			if (!w.stockpile || w.interceptor != 0 || (pass == 0 && !w.manualFire)) continue;
			pick = int(k);
			break;
		}
	if (pick < 0) return "no missile ready";
	const int index = c->weapons[size_t(pick)].def;
	const WeaponDef& w = defs.combat.weaponDefs[size_t(index)];
	const DVec3 to = Unit(aim);
	const Planet& target = planets[size_t(planet)];
	const double toAltitude = std::max(target.HeightAt(to), target.water) + 4.0;
	PlanetShot s;
	s.planet = planet;
	s.weapon = index;
	s.team = u.team;
	s.owner = u.id;
	s.from = u.dir;
	s.fromAltitude = u.altitude + u.def->height * 0.7;
	s.to = to;
	s.toAltitude = toAltitude;
	const double speed = w.projectileSpeed > 0.1f ? double(w.projectileSpeed) : 10.0;
	if (planet == u.planet) {
		const double far = ArcDistance(u.dir, to, target.radius);
		if (far > w.range) return "out of range";
		s.arrives = frame + std::min(300, int(far / speed)) + 1;
	} else {
		const DVec3 start = SystemPosition(u), end = Add(PlanetCenter(planet), Mul(to, target.radius + toAltitude));
		const double far = Length(Sub(end, start));
		if (far > w.range) return "out of range";
		s.fromPlanet = u.planet;
		s.launched = frame;
		// (our design: the weapon's speed along the way, and never less than 15 seconds between the planets)
		s.arrives = frame + std::max(450, int(far / speed)) + 1;
	}
	--u.stock[size_t(pick)];
	u.reload[size_t(pick)] = frame + std::max(1, int(w.reload * 30.0f));
	if (SensorOf(*u.def).decloakOnFire) u.decloakedUntil = std::max(u.decloakedUntil, frame + 150);
	shots.push_back(s);
	events.push_back({PlanetEvent::Shot, frame, u.planet, u.id, index, s.fromPlanet >= 0 ? s.from : s.to, s.fromPlanet >= 0 ? s.fromAltitude : s.toAltitude, double(s.arrives - frame), s.from, s.fromAltitude});
	return "";
}

DVec3 PlanetSim::ShotPosition(const PlanetShot& s) const {
	if (s.missile) return Add(PlanetCenter(s.planet), s.missile->position);
	const int source = s.fromPlanet >= 0 ? s.fromPlanet : s.planet;
	const double r0 = planets[size_t(source)].radius + s.fromAltitude, r1 = planets[size_t(s.planet)].radius + s.toAltitude;
	const DVec3 p0 = Add(PlanetCenter(source), Mul(s.from, r0)), p3 = Add(PlanetCenter(s.planet), Mul(s.to, r1));
	const int begun = s.launched >= 0 ? s.launched : s.arrives - 1;
	const double t = std::clamp(double(frame - begun) / double(std::max(1, s.arrives - begun)), 0.0, 1.0);
	// (our design) a cubic Bezier that leaves straight up from the launcher and comes straight down on the target
	const double lift = std::max(600.0, 0.3 * Length(Sub(p3, p0)));
	const DVec3 p1 = Add(p0, Mul(s.from, lift)), p2 = Add(p3, Mul(s.to, lift));
	const double a = 1.0 - t;
	return Add(Add(Mul(p0, a * a * a), Mul(p1, 3.0 * a * a * t)), Add(Mul(p2, 3.0 * a * t * t), Mul(p3, t * t * t)));
}

bool PlanetSim::CountsForSurvival(const PlanetUnit& u) const {
	if (u.dead) return false;
	if (eradication_ == 0) return Leads(*u.def);                // (BAR's rule)
	if (u.progress < 1.0) return false;
	if (Leads(*u.def)) return true;
	for (const std::string& start : game.supports)
		if (u.def->name.compare(0, start.size(), start) == 0) return (eradication_ & SupportCommanders) != 0;
	if ((eradication_ & Factories) && u.def->isFactory) return true;
	return (eradication_ & Fabricators) && !u.def->isFactory && !u.def->isImmobile && u.def->buildSpeed > 0.0f && !u.def->buildOptions.empty();
}

bool PlanetSim::SetAlliance(int first, int second) {
	if (frame != 0 || first == second || first < 0 || second < 0 || size_t(first) >= teams.size() || size_t(second) >= teams.size()) return false;
	if (allies_.size() < teams.size()) for (size_t t = allies_.size(); t < teams.size(); ++t) allies_.push_back(1u << t);
	allies_[size_t(first)] |= 1u << second;
	allies_[size_t(second)] |= 1u << first;
	return true;
}

bool PlanetSim::SetEradicationRules(int rules) {
	if (frame != 0 || rules < 0 || rules > 15 || (rules != 0 && (rules & Enabled) == 0)) return false;
	eradication_ = rules;
	return true;
}

bool PlanetSim::HasWon(int team) const {
	if (winner < 0 || size_t(team) >= teams.size() || teams[size_t(team)].lost) return false;
	for (size_t t = 0; t < teams.size(); ++t)
		if (!teams[t].lost && !Allied(team, int(t))) return false;
	return true;
}

std::string PlanetSim::CancelProduction(int team, int factory, std::string_view name, int count, bool active) {
	const auto it = units.find(factory);
	if (it == units.end() || it->second.dead || it->second.team != team || !it->second.def->isFactory) return "no such factory";
	PlanetUnit& f = it->second;
	const UnitDef* def = defs.FindByName(name);
	if (def == nullptr || count < 1) return "no such unit";
	int left = std::min(count, 100);
	for (size_t k = f.queue.size(); k-- > 0 && left > 0;)
		if (f.queue[k] == def->id) { f.queue.erase(f.queue.begin() + long(k)); --left; }
	const auto made = units.find(f.building);
	if (active && left > 0 && made != units.end() && !made->second.dead && made->second.def == def && made->second.progress < 1.0) {
		quietDeath_ = true;                                       // (unfinished: nothing to blow up or leave)
		Kill(made->second);
		quietDeath_ = false;
		f.building = -1;
		--left;
	}
	return left == std::min(count, 100) ? "nothing of that to cancel" : "";
}

// A team with nothing left that keeps it in the match (CountsForSurvival) has lost; the match is
// over when those left are all allies (the first of them is the winner), or none is left (-2).
void PlanetSim::CheckWinner() {
	if (winner != -1 || teams.size() < 2) return;
	std::vector<char> alive(teams.size(), 0);
	for (const auto& [id, u] : units)
		if (size_t(u.team) < alive.size() && CountsForSurvival(u)) alive[size_t(u.team)] = 1;
	std::vector<int> left;
	for (size_t t = 0; t < teams.size(); ++t) {
		if (!alive[t] && !teams[t].lost) {
			teams[t].lost = true;                                 // BAR's rule: no commander, no team
			events.push_back({PlanetEvent::TeamLost, frame, 0, int(t), -1, {}, 0.0, 0.0, {}, 0.0});
			for (auto& [id, u] : units) if (u.team == int(t)) { u.dead = true; }
		}
		if (!teams[t].lost) left.push_back(int(t));
	}
	bool together = true;
	for (int a : left) for (int b : left) together &= Allied(a, b);
	if (left.size() <= 1 || together) {
		winner = left.empty() ? -2 : left.front();
		events.push_back({PlanetEvent::GameOver, frame, 0, winner, -1, {}, 0.0, 0.0, {}, 0.0});
	}
}

void PlanetSim::Step() {
	events.clear();
	++frame;
	Economy();
	for (size_t t = 0; t < teams.size(); ++t)
		if (teams[t].ai && !teams[t].lost && (frame + int(t) * 7) % 30 == 0) Ai(int(t));
	Courses();
	AdvanceSpin();
	Contacts();
	PlanetWeapons();
	Flights();
	// arrivals from another planet
	for (auto& [id, u] : units) {
		if (u.dead || u.transitUntil < 0 || frame < u.transitUntil || u.transitGate < 0) continue;
		const PlanetGate& g = gates[size_t(u.transitGate)];
		u.planet = g.to;
		if (DestructionFrame(g.to) >= 0) {                        // (into a planet breaking up: lost)
			u.transitUntil = u.transitGate = -1;
			u.dir = Unit(g.exit);
			quietDeath_ = true;
			Kill(u);
			quietDeath_ = false;
			continue;
		}
		// (spread over the exit by the unit's number, so that a group does not stand in one place)
		const DVec3 exit = Unit(g.exit);
		const DVec3 a = Tangent({0.3, 0.2, 0.9}, exit);
		const DVec3 b{exit.y * a.z - exit.z * a.y, exit.z * a.x - exit.x * a.z, exit.x * a.y - exit.y * a.x};
		const double r = planets[size_t(g.to)].radius;
		u.dir = Unit(Add(exit, Add(Mul(a, ((u.id * 7) % 9 - 4) * 14.0 / r), Mul(b, ((u.id * 5) % 9 - 4) * 14.0 / r))));
		u.front = Tangent(u.front, u.dir);
		u.transitUntil = u.transitGate = -1;
		u.onDeck = false;
		u.altitude = Ground(u);
		u.path.clear();
		u.target = -1;
		events.push_back({PlanetEvent::Arrived, frame, u.planet, u.id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
	}
	std::vector<int> ids;
	for (const auto& [id, u] : units) if (!u.dead && u.transitUntil < 0) ids.push_back(id);
	for (int id : ids) Think(units.at(id));
	// Builders and reclaimers settle against this frame's production. Other devices draw from storage.
	for (auto& t : teams) {
		t.metal = std::min(t.metal, t.metalStorage);
		t.energy = std::min(t.energy, t.energyStorage);
	}
	// a few route searches a frame, first come first served
	for (int k = 0; k < ROUTES_PER_FRAME && !routeQueue_.empty();) {
		const int id = routeQueue_.front();
		routeQueue_.erase(routeQueue_.begin());
		const auto it = units.find(id);
		if (it == units.end() || it->second.dead || !it->second.routing || it->second.path.empty() || it->second.transitUntil >= 0) continue;
		PlanetUnit& u = it->second;
		const Planet& p = planets[size_t(u.planet)];
		const DVec3 goal = u.path.back();
		// a goal it cannot stand on: the nearest place round it that it can
		const PlanetMoveRules rules = RulesOf(*u.def);
		DVec3 to = goal;
		if (!p.Passable(p.CellAt(to), rules)) {
			const DVec3 a = Tangent(Sub(u.dir, goal), goal);
			const DVec3 b{goal.y * a.z - goal.z * a.y, goal.z * a.x - goal.x * a.z, goal.x * a.y - goal.y * a.x};
			static constexpr double ROUND[8][2] = {{1, 0}, {0.7071067811865476, 0.7071067811865476}, {0.7071067811865476, -0.7071067811865476}, {0, 1}, {0, -1}, {-0.7071067811865476, 0.7071067811865476}, {-0.7071067811865476, -0.7071067811865476}, {-1, 0}};
			bool found = false;
			for (int ring = 1; ring <= 12 && !found; ++ring)
				for (const auto& o : ROUND) {
					const DVec3 at = Unit(Add(goal, Add(Mul(a, o[0] * ring * 16.0 / p.radius), Mul(b, o[1] * ring * 16.0 / p.radius))));
					if (p.Passable(p.CellAt(at), rules)) { to = at; found = true; break; }
				}
		}
		DVec3 from = u.dir;
		if (!p.Passable(p.CellAt(from), rules)) {
			const DVec3 a = Tangent(Sub(goal, from), from);
			const DVec3 b{from.y * a.z - from.z * a.y, from.z * a.x - from.x * a.z, from.x * a.y - from.y * a.x};
			bool found = false;
			for (int ring = 1; ring <= 8 && !found; ++ring)
				for (int s = -1; s <= 1 && !found; ++s)
					for (int q = -1; q <= 1; ++q) {
						const DVec3 at = Unit(Add(from, Add(Mul(a, s * ring * 12.0 / p.radius), Mul(b, q * ring * 12.0 / p.radius))));
						if (p.Passable(p.CellAt(at), rules)) { from = at; found = true; break; }
					}
		}
		if (ArcDistance(u.dir, to, p.radius) < 12.0 && ArcDistance(u.dir, goal, p.radius) > 12.0) {
			u.routing = false;                                      // it stands where its way would end
			u.path.clear();
			u.stuck = -1;
			continue;
		}
		const PlanetRoute route = p.FindRouteFast(from, to, rules, CacheOf(u.planet, *u.def), &routeScratch_);
		u.routing = false;
		++k;
		if (!route.found) {
			u.path.clear();
			u.stuck = -1;                                          // there is no way
			continue;
		}
		// Ground routes keep their deck transitions. A surface-navigation unit can bypass
		// intermediate waypoints while the straight segment remains traversable.
		PlanetPathCache& cache = CacheOf(u.planet, *u.def);
		const bool smooth = SurfaceAcceleration(*u.def) > 0.0;
		const auto straight = [&](const DVec3& a, const DVec3& b) {
			const double intervals = ArcDistance(a, b, p.radius) / 3.0;
			if (smooth && (Dot(a, b) < 0.0 || intervals > 2048.0)) return false;
			const int steps = std::clamp(int(intervals), 1, smooth ? 2048 : 32);
			for (int q = 1; q < steps; ++q)
				if (!p.PassableCached(p.CellAt(Unit(Add(a, Mul(Sub(b, a), double(q) / steps)))), rules, cache)) return false;
			return true;
		};
		size_t kept = 0;
		u.path.clear();
		u.decks.clear();
		for (size_t n = 1; n < route.points.size(); ++n) {
			const bool deck = route.decks[n] > -1e29, near = deck || (n + 1 < route.points.size() && route.decks[n + 1] > -1e29) || route.decks[n - 1] > -1e29;
			const DVec3& anchor = smooth && kept == 0 ? u.dir : route.points[kept];
			const bool last = n + 1 == route.points.size();
			if (near || (!smooth && n - kept >= 3) ||
			    ((!last || smooth) && !straight(anchor, last ? to : route.points[n + 1]))) {
				u.path.push_back(route.points[n]);
				u.decks.push_back(route.decks[n]);
				kept = n;
			}
		}
		u.path.push_back(to);
		u.decks.push_back(-1e30);
		u.pathAt = 0;
	}
	near_.clear();
	for (int id : ids) {
		const PlanetUnit& u = units.at(id);
		if (u.dead || u.transitUntil >= 0 || u.def->IsAirUnit()) continue;
		const PlanetCell cell = planets[size_t(u.planet)].CellAt(u.dir);
		near_[{u.planet, cell.face, cell.i >> 3, cell.j >> 3}].push_back(id);
	}
	// All pilots read the same pre-integration target positions within an air step.
	if (bucketSearchActive_ && frame % 3 == 0) {
		flightTargets_.clear();
		for (int id : ids) {
			const auto& u = units.at(id);
			if (!u.dead && Wing(*u.def)) flightTargets_.emplace(id,Single(Mul(u.dir,UnitRadius(u))));
		}
	}
	for (int id : ids) {
		PlanetUnit& u = units.at(id);
		if (!u.dead && u.transitUntil < 0 && !u.def->isImmobile && u.progress >= 1.0) FollowPath(u);
		else if (!u.dead && u.def->isImmobile) u.altitude = Ground(u);
	}
	for (auto& [id, u] : units)                                 // passengers ride where their transport is
		if (!u.dead && u.carrier >= 0) {
			const auto c = units.find(u.carrier);
			if (c == units.end()) continue;
			u.planet = c->second.planet;
			u.dir = c->second.dir;
			u.front = c->second.front;
			u.altitude = c->second.altitude - 10.0;
		}
	if (frame % 3 == 0) UpdateBodyAttitudes();
	const bool refreshSight = fog && frame % 10 == 1;
	PrepareCombat(refreshSight);
	if (refreshSight) Remember();
	Shields();
	Cloaks();
	Stockpiles();
	Intercept();
	for (int id : ids) {
		PlanetUnit& u = units.at(id);
		if (!u.dead && u.transitUntil < 0) Weapons(u);
	}
	// Planning reads the previous proximity pass. On the initial step the spatial
	// world has no previous observations. Reinforcements join the running cycle.
	if (bucketSearchActive_ && frame > 3 && frame % 3 == 0) RefreshAircraftTargets();
	std::vector<PlanetShot> landing;
	std::vector<AirImpact> impacts;
	const auto firstLanding = std::remove_if(shots.begin(), shots.end(), [&](PlanetShot& shot) {
		if (shot.missile) return AdvanceAirMissile(shot,impacts);
		if (shot.arrives > frame) return false;
		landing.push_back(shot);
		return true;
	});
	shots.erase(firstLanding, shots.end());
	std::stable_sort(impacts.begin(),impacts.end(),[](const AirImpact& a,const AirImpact& b) { return a.event.timeUs<b.event.timeUs; });
	for (const auto& impact : impacts) {
		events.push_back(impact.event);
		Damage(units.at(impact.event.struckUnit),impact.direct,impact.team,impact.event.timeUs);
		for (int id : impact.neighbors) Damage(units.at(id),impact.splash,impact.team,impact.event.timeUs);
	}
	for (const PlanetShot& s : landing)
		if (DestructionFrame(s.planet) < 0 || frame < DestructionFrame(s.planet)) Land(s);
	if (bucketSearchActive_ && frame > 3 && frame % 3 == 0) PlanAircraftTargets();
	combatIndexActive_ = false; // positions can change again outside this phase
	BreakUp();
	CheckWinner();
	for (auto it = units.begin(); it != units.end();) it = it->second.dead ? units.erase(it) : std::next(it);
}

uint64_t PlanetSim::StateHash() const {
	uint64_t h = 1469598103934665603ull;
	const auto bytes = [&](const void* p, size_t n) { for (size_t k = 0; k < n; ++k) { h ^= static_cast<const uint8_t*>(p)[k]; h *= 1099511628211ull; } };
	for (const Planet& p : planets) { const uint64_t s = p.StateHash(); bytes(&s, 8); }
	const std::string save = Encode(false);
	// (Save has the heights in it as craters; the rest of the state follows them)
	bytes(save.data(), save.size());
	return h;
}

std::string PlanetSim::Save() const { return Encode(true); }

// knowledge: what the teams remember (last known buildings): saved, but no part of the state hash, as it
// changes nothing the simulation does
std::string PlanetSim::Encode(bool knowledge) const {
	Writer w;
	w.out = "BARPSAV3";
	w.Put(frame); w.Put(winner); w.Put(rng); w.Put(nextId_);
	w.Put(uint32_t(planets.size()));
	for (const Planet& p : planets) {
		w.Put(p.n);
		for (const auto& face : p.height) w.out.append(reinterpret_cast<const char*>(face.data()), face.size() * 4);
	}
	w.Put(uint32_t(teams.size()));
	for (const PlanetTeam& t : teams) { w.Put(t.metal); w.Put(t.energy); w.Put(t.metalStorage); w.Put(t.energyStorage); w.Put(uint8_t(t.ai)); w.Put(uint8_t(t.lost)); }
	w.Put(uint32_t(units.size()));
	for (const auto& [id, u] : units) {
		w.Put(id); w.Put(u.team); w.Put(u.planet); w.Text(u.def->name);
		w.Vec(u.dir); w.Vec(u.front);
		w.Put(u.altitude); w.Put(u.health); w.Put(u.progress); w.Put(u.speed); w.Put(uint8_t(u.onDeck)); w.Put(u.income);
		w.Put(uint32_t(u.orders.size()));
		for (const PlanetOrder& o : u.orders) { w.Put(uint8_t(o.kind)); w.Vec(o.at); w.Put(o.target); w.Put(o.def); }
		w.Put(uint32_t(u.path.size()));
		for (size_t k = 0; k < u.path.size(); ++k) { w.Vec(u.path[k]); w.Put(u.decks[k]); }
		w.Put(uint32_t(u.pathAt)); w.Put(uint8_t(u.routing)); w.Put(u.stuck); w.Put(u.blocked); w.Put(u.nearest); w.Put(u.since);
		w.Put(uint32_t(u.reload.size()));
		for (int r : u.reload) w.Put(r);
		w.Put(u.target);
		w.Put(uint32_t(u.queue.size()));
		for (int q : u.queue) w.Put(q);
		w.Put(u.building); w.Put(u.transitUntil); w.Put(u.transitGate);
		w.Put(u.shield); w.Put(uint8_t(u.shieldDown)); w.Put(u.seenBy); w.Put(u.radarBy);
		w.Put(uint8_t(u.cloaked)); w.Put(u.decloakedUntil);
		w.Put(uint32_t(u.stock.size()));
		for (size_t k = 0; k < u.stock.size(); ++k) { w.Put(u.stock[k]); w.Put(u.stocking[k]); }
	}
	w.Put(uint32_t(shots.size()));
	for (const PlanetShot& s : shots) { w.Put(s.planet); w.Put(s.weapon); w.Put(s.team); w.Put(s.owner); w.Put(s.target); w.Put(s.arrives); w.Vec(s.from); w.Vec(s.to); w.Put(s.fromAltitude); w.Put(s.toAltitude); }
	w.Put(uint8_t(fog));
	w.Put(uint32_t(wrecks.size()));
	for (const auto& [id, k] : wrecks) { w.Put(id); w.Put(k.planet); w.Text(defs.featureDefs[size_t(k.def)].name); w.Vec(k.dir); w.Vec(k.front); w.Put(k.altitude); w.Put(k.health); w.Put(k.left); w.Put(k.rising); }
	w.Put(uint32_t(routeQueue_.size()));
	for (int q : routeQueue_) w.Put(q);
	// what version 3 had no place for, in sections after it (version 4); a match that uses none of it is
	// saved as before, so its state hash is the same
	Writer ext;
	const auto section = [&](const char* tag, const Writer& body) {
		if (body.out.empty()) return;
		ext.out.append(tag, 4);
		ext.Put(uint32_t(body.out.size()));
		ext.out += body.out;
	};
	Writer far;                                                   // missiles from other planets
	for (size_t k = 0; k < shots.size(); ++k)
		if (shots[k].fromPlanet >= 0) { far.Put(uint32_t(k)); far.Put(shots[k].fromPlanet); far.Put(shots[k].launched); }
	section("SHTX", far);
	Writer air;                                                   // transports, passengers, flights
	bool newer = false;
	for (const auto& [id, u] : units) {
		for (const PlanetOrder& o : u.orders) newer |= o.kind > PlanetOrder::Cloak;
		if (u.carrier < 0 && u.passenger < 0 && !u.flight.Active()) continue;
		const PlanetFlight& f = u.flight;
		air.Put(id); air.Put(u.carrier); air.Put(u.passenger);
		air.Put(f.from); air.Put(f.to); air.Put(f.start); air.Put(f.up); air.Put(f.round); air.Put(f.across); air.Put(f.over); air.Put(f.land);
		air.Vec(f.origin); air.Vec(f.destination); air.Put(f.startAltitude); air.Put(f.endAltitude);
	}
	section("AIRX", air);
	Writer broken;                                                // planets breaking up, and when it reaches each unit
	bool any = false;
	for (int d : destroyedAt_) any |= d >= 0;
	if (any) {
		broken.Put(uint32_t(destroyedAt_.size()));
		for (int d : destroyedAt_) broken.Put(d);
		for (const auto& [id, u] : units)
			if (u.impactAt >= 0) { broken.Put(id); broken.Put(u.impactAt); }
	}
	section("DSTX", broken);
	Writer moved;                                                 // planets out of their orbits
	for (const auto& [planet, c] : courses_) { moved.Put(planet); moved.Put(c.team); moved.Put(c.target); moved.Vec(c.at); moved.Put(c.speed); moved.Put(uint8_t(c.moving)); }
	section("CRSX", moved);
	Writer coast;
	for (const auto& [planet, c] : courses_) {
		if (c.coastLeft <= 0) continue;
		coast.Put(planet);
		coast.Put(c.coastLeft);
	}
	section("CSTX", coast);
	Writer arcs;
	for (const auto& [planet, c] : courses_) {
		const TransferArc& arc = c.transfer;
		if (arc.parent < 0) continue;
		arcs.Put(planet); arcs.Put(arc.parent); arcs.Put(arc.elapsed); arcs.Put(uint8_t(arc.phase)); arcs.Put(uint8_t(arc.solar)); arcs.Put(arc.meanOffset);
		arcs.Put(arc.eccentricity); arcs.Put(arc.halfPeriod); arcs.Vec(arc.initial); arcs.Vec(arc.tangent);
	}
	section("DARC", arcs);
	Writer guiding;
	for (const auto& [planet, c] : courses_) if (c.transfer.guidingGravity > 0) {
		guiding.Put(planet); guiding.Put(c.transfer.guidingGravity);
	}
	section("GDRV", guiding);
	Writer terminal;
	for (const auto& [planet, c] : courses_) if (c.terminal) terminal.Put(planet);
	section("TRMX", terminal);
	Writer rules;                                                 // alliances, eradication, who broke which planet
	bool credited = false;
	for (int c : impactCredit_) credited |= c >= 0;
	if (!allies_.empty() || eradication_ != 0 || credited) {
		rules.Put(eradication_);
		rules.Put(uint32_t(allies_.size()));
		for (uint32_t a : allies_) rules.Put(a);
		rules.Put(uint32_t(impactCredit_.size()));
		for (int c : impactCredit_) rules.Put(c);
	}
	section("RULX", rules);
	Writer charging;                                              // planet weapons charging
	for (const auto& [id, u] : units) if (u.firesAt >= 0) { charging.Put(id); charging.Put(u.firesAt); }
	section("WPNX", charging);
	Writer cooldown;
	for (const auto& [id, u] : units)
		if (u.factoryReadyFrame > frame) { cooldown.Put(id); cooldown.Put(u.factoryReadyFrame); }
	section("FCDX", cooldown);
	Writer detail;
	for (size_t k = 0; k < planets.size(); ++k) {
		const uint64_t hash = planets[k].ContactDetailHash();
		if (hash) { detail.Put(uint32_t(k)); detail.Put(hash); }
	}
	section("HDTX", detail);
	Writer ephemerides, gravity, masses;
	for (size_t i = 0; i < orbits.size(); ++i) if (orbits[i].elements) {
		const auto& o = orbits[i]; const auto& el = *o.elements;
		ephemerides.Put(uint32_t(i)); ephemerides.Put(o.parent); ephemerides.Vec(o.initial); ephemerides.Put(float(o.eccentricity));
		ephemerides.Put(el.semimajor); ephemerides.Put(el.motion); ephemerides.Put(el.epochOffset);
		ephemerides.Put(el.apsis); ephemerides.Put(el.clock); ephemerides.Put(el.epochFrame);
		gravity.Put(uint32_t(i)); gravity.Put(el.gravity);
		if (el.mass > 0) { masses.Put(uint32_t(i)); masses.Put(el.mass); }
	}
	section("EPHX", ephemerides);
	section("GRVX", gravity);
	section("MSBX", masses);
	Writer deadlines;
	for (const auto& [id,when] : destructionTimeUs_) { deadlines.Put(id); deadlines.Put(when); }
	section("DUSX",deadlines);
	Writer spins;
	for (const auto& [planet,s] : bodySpin_) {
		spins.Put(planet);
		for (const Quat q : {s.basis,s.orientation}) { spins.Put(q.x); spins.Put(q.y); spins.Put(q.z); spins.Put(q.r); }
		spins.Vec(s.thrust); spins.Vec(s.previous); spins.Vec(s.velocity);
		spins.Put(s.spinPeriod); spins.Put(s.precessionPeriod); spins.Put(s.spin); spins.Put(s.precession); spins.Put(uint8_t(s.deriveThrust));
	}
	section("BSPN",spins);
	Writer missiles;
	for (size_t i = 0; i < shots.size(); ++i) if (shots[i].missile) {
		const auto& m = *shots[i].missile;
		missiles.Put(uint32_t(i)); missiles.Vec(m.position); missiles.Vec(m.heading);
		missiles.Put(m.turnRate); missiles.Put(m.radius); missiles.Put(m.splashDamage); missiles.Put(m.launchFrame);
	}
	section("AMSL", missiles);
	Writer wings;
	if (fixedWingActive_) {
		wings.Put(uint8_t(1));
		for (const auto& [id, u] : units) if (u.climbRate != 0 || u.trackedAircraft >= 0) {
			wings.Put(id); wings.Put(u.climbRate); wings.Put(u.trackedAircraft); wings.Put(u.acquiredFrame); wings.Vec(u.turretAim);
		}
	}
	section("WNGX", wings);
	Writer targets;
	if (bucketSearchActive_) {
		targets.Put(targetSearchRandom_);
		for (const auto& [id, u] : units) if (u.targetBucket >= 0) {
			targets.Put(id); targets.Put(uint8_t(u.targetBucket)); targets.Put(uint32_t(u.nearbyAircraft.size()));
			for (int other : u.nearbyAircraft) targets.Put(other);
		}
	}
	section("TGTC", targets);
	Writer velocities;
	for (const auto& [id,u] : units) if (Dot(u.airVelocity,u.airVelocity)>0) { velocities.Put(id); velocities.Vec(u.airVelocity); }
	section("WVEL",velocities);
	Writer lift;
	for (const auto& [id,u] : units) if (u.liftVelocity) {
		lift.Put(id); lift.Vec(*u.liftVelocity);
	}
	section("LFTV",lift);
	Writer maneuvers;
	for (const auto& [id,u] : units) if (u.maneuverTarget >= 0) {
		maneuvers.Put(id); maneuvers.Put(u.maneuverTarget); maneuvers.Put(uint8_t(u.verticalTakeoff));
	}
	section("AMNV",maneuvers);
	Writer plans;
	for (const auto& [id,u] : units) if (u.reviewFrame || u.plannedAircraft != -2) {
		plans.Put(id); plans.Put(u.plannedAircraft); plans.Put(u.reviewFrame);
	}
	section("ATPL",plans);
	Writer poses;
	for (const auto& [id, u] : units) if (u.attitude) {
		const Quat& q = *u.attitude;
		poses.Put(id); poses.Put(q.x); poses.Put(q.y); poses.Put(q.z); poses.Put(q.r); poses.Vec(u.attitudeHeading); poses.Vec(u.supportNormal); poses.Vec(u.landingRay);
	}
	section("POSQ", poses);
	Writer contacts;
	for (const auto& [id,u] : units) if (Dot(u.groundContact,u.groundContact)>0) { contacts.Put(id); contacts.Vec(u.groundContact); }
	section("GCNT",contacts);
	Writer turning;
	for (const auto& [id, u] : units) if (u.turningToPath || u.keepSteeringHeading) {
		turning.Put(id);
		turning.Put(uint8_t(u.turningToPath | (int(u.keepSteeringHeading) << 1)));
	}
	section("TURN", turning);
	Writer flowGoals;
	for (const auto& [id,u] : units) if (Dot(u.flowGoal,u.flowGoal)>0) {
		flowGoals.Put(id); flowGoals.Vec(u.flowGoal);
	}
	section("FLWG",flowGoals);
	Writer orderPoints;
	for (const auto& [id,u] : units) {
		for (size_t k=0; k<u.orders.size(); ++k) if (Dot(u.orders[k].localGoal,u.orders[k].localGoal)>0) {
			orderPoints.Put(id); orderPoints.Put(uint32_t(k)); orderPoints.Vec(u.orders[k].localGoal);
		}
	}
	section("ORDP",orderPoints);
	Writer groundMotion;
	if (surfaceNavigationActive_) groundMotion.Put(uint8_t(1));
	section("GNDX", groundMotion);
	Writer known;                                                 // last known enemy buildings
	for (const auto& [key, k] : sightings_) { known.Put(key.first); known.Put(key.second); known.Put(k.planet); known.Text(defs.Find(k.def) != nullptr ? defs.Find(k.def)->name : std::string()); known.Vec(k.dir); known.Vec(k.front); }
	if (knowledge) section("SGTX", known);
	if (!ext.out.empty() || newer) {
		w.out.replace(0, 8, "BARPSAV4");
		w.out += ext.out;
	}
	return w.out;
}

bool PlanetSim::Load(const std::string& data, std::string& error) {
	error = "damaged save";
	const bool v4 = data.compare(0, 8, "BARPSAV4") == 0;
	if (data.compare(0, 8, "BARPSAV3") != 0 && !v4) { error = "not a planet save"; return false; }
	Reader r{data, 8};
	PlanetSim fresh;
	fresh.frame = r.Get<int>(); fresh.winner = r.Get<int>(); fresh.rng = r.Get<uint64_t>(); fresh.nextId_ = r.Get<int>();
	if (r.Count(64) != planets.size()) { error = "a save of other planets"; return false; }
	std::vector<std::array<std::vector<float>, 6>> heights(planets.size());
	for (size_t k = 0; k < planets.size(); ++k) {
		if (r.Get<int>() != planets[k].n) { error = "a save of other planets"; return false; }
		for (size_t f = 0; f < 6; ++f) {
			const size_t bytes = planets[k].height[f].size() * 4;
			if (!r.ok || bytes > data.size() - r.at) return false;
			heights[k][f].resize(planets[k].height[f].size());
			std::memcpy(heights[k][f].data(), data.data() + r.at, bytes);
			for (float h : heights[k][f]) if (!std::isfinite(h)) return false;
			r.at += bytes;
		}
	}
	const uint32_t nt = r.Count(32);
	for (uint32_t k = 0; k < nt && r.ok; ++k) {
		PlanetTeam t;
		t.metal = r.Get<double>(); t.energy = r.Get<double>(); t.metalStorage = r.Get<double>(); t.energyStorage = r.Get<double>(); t.ai = r.Get<uint8_t>() != 0; t.lost = r.Get<uint8_t>() != 0;
		fresh.teams.push_back(t);
	}
	const uint32_t nu = r.Count(100000);
	for (uint32_t k = 0; k < nu && r.ok; ++k) {
		PlanetUnit u;
		u.id = r.Get<int>(); u.team = r.Get<int>(); u.planet = r.Get<int>();
		u.def = defs.FindByName(r.Text());
		if (!r.ok || u.def == nullptr || u.team < 0 || u.team >= int(nt) || u.planet < 0 || size_t(u.planet) >= planets.size()) return false;
		u.dir = r.Vec(); u.front = r.Vec();
		u.altitude = r.Get<double>(); u.health = r.Get<double>(); u.progress = r.Get<double>(); u.speed = r.Get<double>(); u.onDeck = r.Get<uint8_t>() != 0; u.income = r.Get<double>();
		for (uint32_t n = r.Count(10000); n > 0 && r.ok; --n) {
			PlanetOrder o;
			const uint8_t kind = r.Get<uint8_t>();
			if (kind > PlanetOrder::Last || (!v4 && kind > PlanetOrder::Cloak)) return false;
			o.kind = PlanetOrder::Kind(kind); o.at = r.Vec(); o.target = r.Get<int>(); o.def = r.Get<int>();
			if (o.kind == PlanetOrder::Transfer && (o.target < 0 || size_t(o.target) >= gates.size())) return false;
			if (o.kind == PlanetOrder::Fly && (o.target < 0 || size_t(o.target) >= planets.size())) return false;
			u.orders.push_back(o);
		}
		for (uint32_t n = r.Count(1000000); n > 0 && r.ok; --n) { u.path.push_back(r.Vec()); u.decks.push_back(r.Get<double>()); }
		u.pathAt = r.Get<uint32_t>(); u.routing = r.Get<uint8_t>() != 0; u.stuck = r.Get<int>(); u.blocked = r.Get<int>(); u.nearest = r.Get<double>(); u.since = r.Get<int>();
		for (uint32_t n = r.Count(64); n > 0 && r.ok; --n) u.reload.push_back(r.Get<int>());
		const CombatUnitDef* c = defs.CombatOf(*u.def);
		if (u.reload.size() != (c != nullptr ? c->weapons.size() : 0)) return false;
		u.target = r.Get<int>();
		for (uint32_t n = r.Count(1000); n > 0 && r.ok; --n) u.queue.push_back(r.Get<int>());
		u.building = r.Get<int>(); u.transitUntil = r.Get<int>(); u.transitGate = r.Get<int>();
		if (u.transitUntil >= 0 && (u.transitGate < -1 || (u.transitGate >= 0 && size_t(u.transitGate) >= gates.size()) || (u.transitGate == -1 && !v4))) return false;
		u.shield = r.Get<double>(); u.shieldDown = r.Get<uint8_t>() != 0; u.seenBy = r.Get<uint32_t>(); u.radarBy = r.Get<uint32_t>();
		u.cloaked = r.Get<uint8_t>() != 0; u.decloakedUntil = r.Get<int>();
		for (uint32_t n = r.Count(64); n > 0 && r.ok; --n) { u.stock.push_back(r.Get<int>()); u.stocking.push_back(r.Get<double>()); }
		if (!u.stock.empty() && u.stock.size() != u.reload.size()) return false;
		const int id = u.id;
		if (!fresh.units.emplace(id, std::move(u)).second) return false;
	}
	for (uint32_t n = r.Count(1000000); n > 0 && r.ok; --n) {
		PlanetShot s;
		s.planet = r.Get<int>(); s.weapon = r.Get<int>(); s.team = r.Get<int>(); s.owner = r.Get<int>(); s.target = r.Get<int>(); s.arrives = r.Get<int>(); s.from = r.Vec(); s.to = r.Vec(); s.fromAltitude = r.Get<double>(); s.toAltitude = r.Get<double>();
		if (s.planet < 0 || size_t(s.planet) >= planets.size() || s.weapon < 0 || size_t(s.weapon) >= defs.combat.weaponDefs.size()) return false;
		fresh.shots.push_back(s);
	}
	fresh.fog = r.Get<uint8_t>() != 0;
	for (uint32_t n = r.Count(1000000); n > 0 && r.ok; --n) {
		PlanetWreck k;
		k.id = r.Get<int>(); k.planet = r.Get<int>(); k.def = defs.FindFeatureDef(r.Text()); k.dir = r.Vec(); k.front = r.Vec();
		k.altitude = r.Get<double>(); k.health = r.Get<double>(); k.left = r.Get<double>(); k.rising = r.Get<double>();
		if (!r.ok || k.def < 0 || k.planet < 0 || size_t(k.planet) >= planets.size()) return false;
		if (!fresh.wrecks.emplace(k.id, k).second) return false;
	}
	for (uint32_t n = r.Count(100000); n > 0 && r.ok; --n) fresh.routeQueue_.push_back(r.Get<int>());
	std::map<int, PlanetOrbit> savedEphemerides;
	std::map<int, float> savedGravity, savedMass;
	std::vector<uint64_t> contactHashes(planets.size());
	while (v4 && r.ok && r.at < data.size()) {
		if (data.size() - r.at < 8) return false;
		const std::string tag = data.substr(r.at, 4);
		r.at += 4;
		const uint32_t size = r.Get<uint32_t>();
		if (!r.ok || size > data.size() - r.at) return false;
		const size_t end = r.at + size;
		if (tag == "SHTX") {
			while (r.ok && r.at < end) {
				const uint32_t k = r.Get<uint32_t>();
				const int from = r.Get<int>(), launched = r.Get<int>();
				if (!r.ok || k >= fresh.shots.size() || from < 0 || size_t(from) >= planets.size() || launched < 0 || launched >= fresh.shots[k].arrives) return false;
				fresh.shots[k].fromPlanet = from;
				fresh.shots[k].launched = launched;
			}
		} else if (tag == "SGTX") {
			while (r.ok && r.at < end) {
				const int team = r.Get<int>(), id = r.Get<int>();
				PlanetSighting k;
				k.planet = r.Get<int>();
				const UnitDef* d = defs.FindByName(r.Text());
				k.dir = r.Vec(); k.front = r.Vec();
				if (!r.ok || d == nullptr || k.planet < 0 || size_t(k.planet) >= planets.size() || team < 0) return false;
				k.def = d->id;
				fresh.sightings_[{team, id}] = k;
			}
		} else if (tag == "AMSL") {
			while (r.ok && r.at < end) {
				const uint32_t id = r.Get<uint32_t>();
				AirMissile m{r.Vec(), r.Vec(), r.Get<double>(), r.Get<double>(), r.Get<double>(), r.Get<int>()};
				if (!r.ok || id >= fresh.shots.size() || fresh.shots[id].missile || !Finite(m.position) || !Finite(m.heading) ||
				    !(std::fabs(Dot(m.heading,m.heading)-1) < 0.001) || !std::isfinite(m.turnRate) || !(m.turnRate > 0) ||
				    !std::isfinite(m.radius) || !(m.radius > 0) || !std::isfinite(m.splashDamage) || !(m.splashDamage >= 0) ||
				    m.launchFrame < 0 || m.launchFrame > fresh.frame || fresh.shots[id].arrives <= m.launchFrame) return false;
				fresh.shots[id].missile = m;
			}
		} else if (tag == "WNGX") {
			if (fixedWing_.empty() || fresh.fixedWingActive_ || r.Get<uint8_t>() != 1) return false;
			fresh.fixedWingActive_ = true;
			int previous = -1;
			while (r.ok && r.at < end) {
				const int id = r.Get<int>();
				const auto it = fresh.units.find(id);
				if (id <= previous || it == fresh.units.end() || !fixedWing_.count(it->second.def->id)) return false;
				previous = id;
				auto& u = it->second;
				u.climbRate = r.Get<double>(); u.trackedAircraft = r.Get<int>(); u.acquiredFrame = r.Get<int>(); u.turretAim = r.Vec();
				if (!std::isfinite(u.climbRate) || !Finite(u.turretAim) || u.trackedAircraft < -1 || u.acquiredFrame < 0 || u.acquiredFrame > fresh.frame) return false;
			}
		} else if (tag == "EPHX") {
			while (r.ok && r.at < end) {
				const int id = r.Get<int>(), parent = r.Get<int>();
				const DVec3 initial = r.Vec();
				const float e = r.Get<float>();
				CelestialElements el{r.Get<float>(), r.Get<float>(), r.Get<float>(), r.Get<float>(), r.Get<float>(), r.Get<int>()};
				if (!r.ok || id < 0 || size_t(id) >= planets.size() || savedEphemerides.count(id)) return false;
				// Parent indices are validated as a graph once every element has been read.
				fresh.planets.resize(planets.size());
				if (!fresh.SetCelestialOrbit(id, initial, el, e, -1)) return false;
				auto orbit = fresh.orbits[size_t(id)]; orbit.parent = parent;
				savedEphemerides.emplace(id, orbit);
			}
		} else if (tag == "GCNT") {
			while (r.ok && r.at < end) {
				auto it = fresh.units.find(r.Get<int>());
				const DVec3 normal = r.Vec();
				if (!r.ok || it == fresh.units.end() || !Finite(normal) || std::fabs(Dot(normal,normal)-1)>0.01 ||
				    Dot(it->second.groundContact,it->second.groundContact)>0) return false;
				it->second.groundContact = normal;
			}
		} else if (tag == "ORDP") {
			while (r.ok && r.at < end) {
				auto it = fresh.units.find(r.Get<int>());
				const uint32_t index = r.Get<uint32_t>();
				const DVec3 point = r.Vec();
				if (!r.ok || it == fresh.units.end() || index >= it->second.orders.size() ||
				    !Finite(point) || !(Dot(point,point)>0)) return false;
				auto& order = it->second.orders[index];
				if (Dot(order.localGoal,order.localGoal)>0) return false;
				order.localGoal = point;
			}
		} else if (tag == "FLWG") {
			while (r.ok && r.at < end) {
				auto it = fresh.units.find(r.Get<int>());
				const DVec3 goal = r.Vec();
				if (!r.ok || !Finite(goal) || Dot(goal,goal) == 0 || it == fresh.units.end() ||
				    !planets[it->second.planet].HasNavigation() || Dot(it->second.flowGoal,it->second.flowGoal) != 0) return false;
				it->second.flowGoal = goal;
			}
		} else if (tag == "TURN") {
			while (r.ok && r.at < end) {
				const auto it = fresh.units.find(r.Get<int>());
				const uint8_t flags = r.Get<uint8_t>();
				if (!r.ok || flags < 1 || flags > 3 || it == fresh.units.end() || it->second.keepSteeringHeading ||
				    it->second.turningToPath || it->second.def->IsAirUnit()) return false;
				it->second.turningToPath = flags & 1;
				it->second.keepSteeringHeading = flags & 2;
			}
		} else if (tag == "ATPL") {
			while (r.ok && r.at<end) {
				auto it = fresh.units.find(r.Get<int>());
				const int pending = r.Get<int>(), review = r.Get<int>();
				if (!r.ok || it == fresh.units.end() || !fixedWing_.count(it->second.def->id) ||
				    it->second.reviewFrame || it->second.plannedAircraft != -2 || pending < -2 || pending >= fresh.nextId_ ||
				    review < 0 || (!review && pending == -2)) return false;
				it->second.plannedAircraft = pending; it->second.reviewFrame = review;
			}
		} else if (tag == "AMNV") {
			while (r.ok && r.at < end) {
				auto it = fresh.units.find(r.Get<int>());
				const int target = r.Get<int>(); const uint8_t takingOff = r.Get<uint8_t>();
				if (!r.ok || it == fresh.units.end() || !fixedWing_.count(it->second.def->id) || target < 0 ||
				    target >= fresh.nextId_ || takingOff > 1 || it->second.maneuverTarget >= 0) return false;
				it->second.maneuverTarget=target; it->second.verticalTakeoff=takingOff;
			}
		} else if (tag == "LFTV") {
			while (r.ok && r.at < end) {
				auto it = fresh.units.find(r.Get<int>());
				const DVec3 velocity = r.Vec();
				if (!r.ok || !Finite(velocity) || it == fresh.units.end() || it->second.liftVelocity ||
				    !fixedWing_.count(it->second.def->id)) return false;
				it->second.liftVelocity = velocity;
			}
		} else if (tag == "WVEL") {
			while (r.ok && r.at < end) {
				auto it = fresh.units.find(r.Get<int>());
				DVec3 value = r.Vec();
				if (!r.ok || !Finite(value) || Dot(value,value)==0 || it == fresh.units.end() ||
				    !fixedWing_.count(it->second.def->id) || Dot(it->second.airVelocity,it->second.airVelocity)>0) return false;
				it->second.airVelocity = value;
			}
		} else if (tag == "TGTC") {
			if (fresh.bucketSearchActive_ || fixedWing_.empty()) return false;
			fresh.bucketSearchActive_ = true;
			fresh.targetSearchRandom_ = r.Get<uint32_t>();
			if (!fresh.targetSearchRandom_) return false;
			while (r.ok && r.at < end) {
				const auto it = fresh.units.find(r.Get<int>());
				const int bucket = r.Get<uint8_t>();
				if (!r.ok || bucket >= 10 || it == fresh.units.end() || it->second.targetBucket >= 0) return false;
				auto& u = it->second;
				u.targetBucket = bucket;
				const auto count = r.Count(uint32_t(fresh.nextId_));
				std::set<int> distinct;
				for (uint32_t i = 0; i < count && r.ok; ++i) {
					const int id = r.Get<int>();
					if (id <= 0 || id >= fresh.nextId_ || !distinct.insert(id).second) return false;
					u.nearbyAircraft.push_back(id);
				}
			}
		} else if (tag == "DUSX") {
			while (r.ok && r.at < end) {
				const int id = r.Get<int>(); const int64_t when = r.Get<int64_t>();
				if (!r.ok || id < 0 || size_t(id) >= planets.size() || when < 0 ||
				    when > int64_t(std::numeric_limits<int>::max())*1000000/30 ||
				    !fresh.destructionTimeUs_.emplace(id,when).second) return false;
			}
		} else if (tag == "BSPN") {
			while (r.ok && r.at < end) {
				const int id=r.Get<int>();
				BodySpin spin;
				const auto readQ=[&]() { return Quat{r.Get<float>(),r.Get<float>(),r.Get<float>(),r.Get<float>()}; };
				spin.basis=readQ(); spin.orientation=readQ();
				spin.thrust=r.Vec(); spin.previous=r.Vec(); spin.velocity=r.Vec();
				spin.spinPeriod=r.Get<float>(); spin.precessionPeriod=r.Get<float>(); spin.spin=r.Get<float>(); spin.precession=r.Get<float>();
				const auto derive = r.Get<uint8_t>(); spin.deriveThrust = derive == 1;
				if (derive > 1 || !r.ok || id<0 || size_t(id)>=planets.size() || !ValidAttitude(spin.basis) || !ValidAttitude(spin.orientation) ||
				    !Finite(spin.thrust) || (Dot(spin.thrust,spin.thrust)>0 && std::fabs(Dot(spin.thrust,spin.thrust)-1)>0.001) || !Finite(spin.previous) || !Finite(spin.velocity) ||
				    !std::isfinite(spin.spinPeriod) || !std::isfinite(spin.precessionPeriod) || !std::isfinite(spin.spin) ||
				    !std::isfinite(spin.precession) || !fresh.bodySpin_.emplace(id,spin).second) return false;
			}
		} else if (tag == "GRVX" || tag == "MSBX") {
			auto& parameters = tag == "MSBX" ? savedMass : savedGravity;
			while (r.ok && r.at < end) {
				const int id = r.Get<int>(); const float gravity = r.Get<float>();
				if (!r.ok || !(gravity > 0) || !std::isfinite(gravity) || !parameters.emplace(id, gravity).second) return false;
			}
		} else if (tag == "POSQ") {
			while (r.ok && r.at < end) {
				const auto it = fresh.units.find(r.Get<int>());
				Quat q{r.Get<float>(), r.Get<float>(), r.Get<float>(), r.Get<float>()};
				const float norm = q.x*q.x + q.y*q.y + q.z*q.z + q.r*q.r;
				if (!r.ok || it == fresh.units.end() || it->second.attitude || !(std::fabs(norm - 1.0f) < 0.001f)) return false;
				it->second.attitude = q;
				it->second.attitudeHeading = r.Vec(); it->second.supportNormal = r.Vec(); it->second.landingRay = r.Vec();
				if (!r.ok || !Finite(it->second.attitudeHeading) || !Finite(it->second.supportNormal) || !Finite(it->second.landingRay)) return false;
			}
		} else if (tag == "GNDX") {
			if (fresh.surfaceNavigationActive_ || surfaceAcceleration_.empty() || size != 1 || r.Get<uint8_t>() != 1) return false;
			fresh.surfaceNavigationActive_ = true;
		} else if (tag == "HDTX") {
			while (r.ok && r.at < end) {
				const uint32_t planet = r.Get<uint32_t>();
				const uint64_t hash = r.Get<uint64_t>();
				if (!r.ok || planet >= planets.size() || !hash || contactHashes[planet]) return false;
				contactHashes[planet] = hash;
			}
		} else if (tag == "FCDX") {
			while (r.ok && r.at < end) {
				const auto it = fresh.units.find(r.Get<int>());
				const int64_t when = r.Get<int64_t>();
				if (!r.ok || it == fresh.units.end() || !it->second.def->isFactory || it->second.factoryReadyFrame != 0 ||
				    when <= fresh.frame || when > int64_t(fresh.frame) + std::numeric_limits<int>::max()) return false;
				it->second.factoryReadyFrame = when;
			}
		} else if (tag == "WPNX") {
			while (r.ok && r.at < end) {
				const auto it = fresh.units.find(r.Get<int>());
				const int when = r.Get<int>();
				if (!r.ok || it == fresh.units.end() || when < 0) return false;
				it->second.firesAt = when;
			}
		} else if (tag == "RULX") {
			fresh.eradication_ = r.Get<int>();
			for (uint32_t n = r.Count(32); n > 0 && r.ok; --n) fresh.allies_.push_back(r.Get<uint32_t>());
			for (uint32_t n = r.Count(64); n > 0 && r.ok; --n) fresh.impactCredit_.push_back(r.Get<int>());
			if (!r.ok || fresh.eradication_ < 0 || fresh.eradication_ > 15 || fresh.impactCredit_.size() > planets.size()) return false;
		} else if (tag == "CRSX") {
			while (r.ok && r.at < end) {
				const int planet = r.Get<int>();
				Course c;
				c.team = r.Get<int>(); c.target = r.Get<int>(); c.at = r.Vec(); c.speed = r.Get<double>(); c.moving = r.Get<uint8_t>() != 0;
				if (!r.ok || planet < 0 || size_t(planet) >= planets.size() || c.target < 0 || size_t(c.target) >= planets.size() || c.team < 0 || !Finite(c.at) || !fresh.courses_.emplace(planet, c).second) return false;
			}
		} else if (tag == "TRMX") {
			while (r.ok && r.at < end) {
				const auto it = fresh.courses_.find(r.Get<int>());
				if (!r.ok || it == fresh.courses_.end() || it->second.terminal || it->second.transfer.parent >= 0) return false;
				it->second.terminal = true;
			}
		} else if (tag == "DARC") {
			while (r.ok && r.at < end) {
				const int planet = r.Get<int>();
				const auto it = fresh.courses_.find(planet);
				TransferArc arc;
				arc.parent = r.Get<int>(); arc.elapsed = r.Get<int>(); arc.phase = TransferArc::Phase(r.Get<uint8_t>());
				arc.solar = r.Get<uint8_t>() != 0; arc.meanOffset = r.Get<double>();
				arc.eccentricity = r.Get<double>(); arc.halfPeriod = r.Get<double>();
				arc.initial = r.Vec(); arc.tangent = r.Vec();
				if (!r.ok || it == fresh.courses_.end() || !it->second.moving || it->second.transfer.parent >= 0 ||
				    size_t(arc.parent) >= planets.size() || size_t(arc.parent) >= orbits.size() || size_t(arc.parent) >= orbitSet_.size() || !orbitSet_[size_t(arc.parent)] || arc.parent == planet || arc.elapsed < 0 ||
				    !(arc.halfPeriod >= 1 && arc.halfPeriod < std::numeric_limits<int>::max()) ||
				    !std::isfinite(arc.meanOffset) || std::fabs(arc.meanOffset) > ORBIT_PI || it->second.terminal || arc.phase > TransferArc::Outbound || !(arc.eccentricity > -1 && arc.eccentricity < 1) ||
				    (arc.phase == TransferArc::Inbound && arc.eccentricity >= 0) ||
				    (arc.phase == TransferArc::Parking && arc.eccentricity != 0) ||
				    (arc.phase == TransferArc::Outbound && arc.eccentricity <= 0) || !Finite(arc.initial) || !Finite(arc.tangent) ||
				    !(Length(arc.initial) > 0 && Length(arc.tangent) > 0)) return false;
				it->second.transfer = arc;
			}
		} else if (tag == "GDRV") {
			while (r.ok && r.at < end) {
				auto it = fresh.courses_.find(r.Get<int>());
				const float gravity = r.Get<float>();
				if (!r.ok || it == fresh.courses_.end() || !it->second.transfer.solar || it->second.transfer.guidingGravity ||
				    !(gravity > 0) || !std::isfinite(gravity)) return false;
				it->second.transfer.guidingGravity = gravity;
			}
		} else if (tag == "CSTX") {
			while (r.ok && r.at < end) {
				const auto it = fresh.courses_.find(r.Get<int>());
				const int left = r.Get<int>();
				if (!r.ok || it == fresh.courses_.end() || !it->second.moving || it->second.coastLeft != 0 || left <= 0) return false;
				it->second.coastLeft = left;
			}
		} else if (tag == "DSTX") {
			const uint32_t n = r.Count(64);
			if (n != planets.size()) return false;
			fresh.destroyedAt_.clear();
			for (uint32_t k = 0; k < n; ++k) fresh.destroyedAt_.push_back(r.Get<int>());
			while (r.ok && r.at < end) {
				const auto it = fresh.units.find(r.Get<int>());
				const int when = r.Get<int>();
				if (!r.ok || it == fresh.units.end() || when < 0) return false;
				it->second.impactAt = when;
			}
		} else if (tag == "AIRX") {
			while (r.ok && r.at < end) {
				const int id = r.Get<int>();
				const auto it = fresh.units.find(id);
				if (!r.ok || it == fresh.units.end()) return false;
				PlanetUnit& u = it->second;
				PlanetFlight& f = u.flight;
				u.carrier = r.Get<int>(); u.passenger = r.Get<int>();
				f.from = r.Get<int>(); f.to = r.Get<int>(); f.start = r.Get<int>(); f.up = r.Get<int>(); f.round = r.Get<int>(); f.across = r.Get<int>(); f.over = r.Get<int>(); f.land = r.Get<int>();
				f.origin = r.Vec(); f.destination = r.Vec(); f.startAltitude = r.Get<double>(); f.endAltitude = r.Get<double>();
				if (!r.ok || u.carrier < -1 || u.passenger < -1 || f.from < -1) return false;
				if (f.from >= 0 && (size_t(f.from) >= planets.size() || f.to < 0 || size_t(f.to) >= planets.size() || f.from == f.to || !(f.start <= f.up && f.up <= f.round && f.round <= f.across && f.across <= f.over && f.over <= f.land) || u.transitUntil != f.land || u.transitGate != -1)) return false;
			}
		} else {
			return false;
		}
		if (r.at != end) return false;
	}
	// transports and passengers name each other; whoever is off the ground without a gate flies or rides
	for (const auto& [id, u] : fresh.units) {
		if (u.passenger >= 0) { const auto p = fresh.units.find(u.passenger); if (p == fresh.units.end() || p->second.carrier != id) return false; }
		if (u.carrier >= 0) { const auto c = fresh.units.find(u.carrier); if (c == fresh.units.end() || c->second.passenger != id || u.transitUntil != ABOARD) return false; }
		if (u.transitUntil >= 0 && u.transitGate < 0 && !u.flight.Active() && u.carrier < 0) return false;
	}
	if (!r.ok || r.at != data.size()) return false;
	for (size_t k = 0; k < planets.size(); ++k) if (contactHashes[k] != planets[k].ContactDetailHash()) {
		error = "a save of another planet contact surface";
		return false;
	}
	for (const auto& [id, mass] : savedMass) {
		auto orbit = savedEphemerides.find(id);
		if (orbit == savedEphemerides.end()) return false;
		orbit->second.elements->mass = mass;
	}
	for (const auto& [id, gravity] : savedGravity) {
		auto orbit = savedEphemerides.find(id);
		if (orbit == savedEphemerides.end()) return false;
		orbit->second.elements->gravity = gravity;
	}
	for (const auto& [id, orbit] : savedEphemerides) {
		int index = orbit.parent;
		for (size_t depth = 0; index != -1; ++depth) {
			if (depth >= planets.size() || index == id || index < 0 || size_t(index) >= planets.size()) return false;
			if (auto it = savedEphemerides.find(index); it != savedEphemerides.end()) index = it->second.parent;
			else if (size_t(index) < orbitSet_.size() && orbitSet_[index]) index = orbits[index].parent;
			else return false;
		}
	}
	for (const auto& [id,when] : fresh.destructionTimeUs_) {
		if (fresh.DestructionFrame(id) != (when*30+999999)/1000000) return false;
	}
	// all of it was right: nothing was changed before this
	if (!savedEphemerides.empty()) {
		orbits.resize(planets.size()); orbitSet_.resize(planets.size());
		for (const auto& [id, orbit] : savedEphemerides) { orbits[id] = orbit; orbitSet_[id] = 1; }
	}
	surfaceNavigationActive_ = fresh.surfaceNavigationActive_;
	fixedWingActive_ = fresh.fixedWingActive_;
	bucketSearchActive_ = fresh.bucketSearchActive_;
	targetSearchRandom_ = fresh.targetSearchRandom_;
	bodySpin_ = std::move(fresh.bodySpin_);
	for (size_t k = 0; k < planets.size(); ++k) planets[k].height = std::move(heights[k]);
	frame = fresh.frame; winner = fresh.winner; rng = fresh.rng; nextId_ = fresh.nextId_;
	teams = std::move(fresh.teams); units = std::move(fresh.units); shots = std::move(fresh.shots); wrecks = std::move(fresh.wrecks); fog = fresh.fog; routeQueue_ = std::move(fresh.routeQueue_);
	destroyedAt_ = std::move(fresh.destroyedAt_);
	destructionTimeUs_ = std::move(fresh.destructionTimeUs_);
	courses_ = std::move(fresh.courses_);
	sightings_ = std::move(fresh.sightings_);
	allies_ = std::move(fresh.allies_);
	eradication_ = fresh.eradication_;
	impactCredit_ = std::move(fresh.impactCredit_);
	passable_.clear();
	events.clear();
	error.clear();
	return true;
}

}  // namespace barsim
