// Command native simulation core (GPL v2 or later).
#include "commandsim/planet_sim.h"
#include "commandsim/planet_silo.h"
#include "commandsim/fmath.h"
#include "commandsim/command_engine_recon.h"
#include "commandsim/command_engine_impact.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <string_view>

namespace commandsim {
namespace {

constexpr std::string_view PLANET_SAVE_HEADER = "COMMANDPSAV1";
constexpr std::string_view LEGACY_PLANET_SAVE_HEADER = "BARPSAV1";

constexpr double STEP = 1.0 / 30.0;
constexpr int ROUTES_PER_FRAME = 2;
constexpr double ORBITAL_HEIGHT = 480;
constexpr double LAYER_CHANGE_PER_TICK = 200.0 * 8.0 / 30.0; // stock lander vertical speed at Command scale
// Build 124731 charges for 56 seconds, then delays firing for 10.67 seconds.
constexpr int WORLDBREAKER_FIRE_FRAMES = 1680 + 321;
constexpr int WORLDBREAKER_IMPACT_FRAMES = 150;
constexpr std::string_view WORLDBREAKER_TAG = "WBR1";

const DVec3* MetalSite(const UnitDef& def, const Planet& planet, const DVec3& direction, double fieldRadius) {
	if (def.metalPerDeposit <= 0) return nullptr;
	double nearest = std::min(std::max(def.xsize, def.zsize) * 4.0, fieldRadius * 0.5);
	const DVec3* result = nullptr;
	for (const auto& site : planet.metalSites) {
		const double distance = CommandEngineSurfaceDistance(direction, site, planet.radius);
		if (distance <= nearest) { nearest = distance; result = &site; }
	}
	return result;
}

double ExtractorIncome(const UnitDef& def, const Planet& planet, const DVec3& direction, double radius) {
	if (def.metalPerDeposit <= 0) return def.extractsMetal * planet.MetalAround(direction, radius);
	if (!planet.metalSites.empty()) return MetalSite(def, planet, direction, radius) ? def.metalPerDeposit : 0;
	const double footprint = std::min(std::max(def.xsize, def.zsize) * 4.0, radius * 0.5);
	return planet.MetalAround(direction, footprint) > 0 ? def.metalPerDeposit : 0;
}

bool IsCommander(const UnitDef& def) {
	return def.name == "armcom" || def.name == "corcom" || def.name == "legcom" || IsImperialCommander(def.name);
}

double Dot(const DVec3& a, const DVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
DVec3 Add(const DVec3& a, const DVec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
DVec3 Sub(const DVec3& a, const DVec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec3 Mul(const DVec3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double Length(const DVec3& a) { return std::sqrt(Dot(a, a)); }
DVec3 Cross(const DVec3& a, const DVec3& b) {
	return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
constexpr double STELLAR_PARKING_RADIUS = 7500*8;
constexpr double FINAL_GUIDANCE_RADIUS = 10000*8;
double GravityWellRadius(double separation, double planetMass) { return separation * planetMass/(100000+planetMass); }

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
	return CommandEngineSurfaceDistance(a, b, radius);
}

bool PlanetSim::LoadDefs(std::string_view defsText, std::string_view combatText, std::string& error) {
	if (!units.empty()) { error = "cannot replace definitions during a match"; return false; }
	if (!defs.LoadJsonText(defsText, error) || (!combatText.empty() && !defs.LoadCombatDefsJsonText(combatText, error))) return false;
	defs.AddHalleyDefinition();
	defs.AddWorldbreakerDefinition();
	defs.AddDeepSpaceRadarDefinition();
	defs.AddPlanetSiloDefinitions();
	defs.AddPlanetEconomyDefinitions();
	defs.AddPlanetProductionDefinitions();
	return true;
}

PlanetMoveRules PlanetSim::RulesOf(const UnitDef& def) const {
	PlanetMoveRules r;
	if (def.moveDef < 0) return r;
	const MoveDef& m = defs.moveDefs[size_t(def.moveDef)];
	// (one answer for a move class, as its cache is: the tallest of those that move so)
	if (heights_.size() != defs.moveDefs.size()) {
		heights_.assign(defs.moveDefs.size(), 0.0);
		for (const auto& other : defs.unitDefs)
			if (other.moveDef >= 0) heights_[size_t(other.moveDef)] = std::max(heights_[size_t(other.moveDef)], double(other.height));
	}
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

double PlanetSim::Ground(const PlanetUnit& u) const {
	const Planet& p = planets[size_t(u.planet)];
	const double h = p.HeightAt(u.dir);
	const bool floats = u.def->moveDef >= 0 ? defs.moveDefs[size_t(u.def->moveDef)].FloatOnWater() : u.def->floatOnWater;
	return floats ? std::max(h, p.water) : h;
}

int PlanetSim::Spawn(std::string_view name, int team, int planet, const DVec3& at, bool finished) {
	const UnitDef* def = defs.FindByName(name);
	if (def == nullptr || planet < 0 || size_t(planet) >= planets.size() || team < 0 || size_t(team) >= teams.size() || DestructionFrame(planet) >= 0) return -1;
	PlanetUnit u;
	u.id = nextId_++;
	u.team = team;
	u.planet = planet;
	u.def = def;
	u.dir = Unit(at);
	u.front = Tangent({0, 0, 1}, u.dir);
	u.altitude = Ground(u) + (def->IsAirUnit() ? 80.0 : 0.0);
	u.health = finished ? def->health : 0.1 * def->health;
	u.progress = finished ? 1.0 : 0.0;
	if (const CombatUnitDef* c = defs.CombatOf(*def)) u.reload.assign(c->weapons.size(), 0);
	if (def->RequiresMetalSite()) u.income = ExtractorIncome(*def, planets[size_t(planet)], u.dir, extractorRadius);
	const int id = u.id;
	events.push_back({PlanetEvent::Created, frame, planet, id, -1, u.dir, u.altitude, 0.0, {}, 0.0});
	units.emplace(id, std::move(u));
	if (finished) {
		if (def->name == "worldbreaker") worldbreakers_.emplace(id, Worldbreaker{planet, frame + WORLDBREAKER_FIRE_FRAMES});
		teams[size_t(team)].metalStorage += def->storage.metal;
		teams[size_t(team)].energyStorage += def->storage.energy;
	}
	return id;
}

int PlanetSim::StartImperialDelta(int team, int planet, const DVec3& direction, const DVec3& front, double metal, double energy) {
	return StartImperialCommander("imperial_delta", team, planet, direction, front, metal, energy);
}

int PlanetSim::StartImperialCommander(std::string_view spec, int team, int planet, const DVec3& direction, const DVec3& front, double metal, double energy) {
	if (!IsImperialCommander(spec) || frame != 0 || !std::isfinite(metal) || !std::isfinite(energy) || metal < 0 || metal > ImperialDelta.metalStorage ||
	    energy < 0 || energy > ImperialDelta.energyStorage || !std::isfinite(Length(direction)) || Length(direction) < 1e-6 ||
	    !std::isfinite(Length(front)) || Length(front) < 1e-6) return -1;
	for (const auto& [id, existing] : units) if (existing.team == team) return -1;
	const int id = Spawn(spec, team, planet, direction);
	if (id < 0) return -1;
	auto& commander = units.at(id);
	commander.front = Tangent(front, commander.dir);
	auto& army = teams[size_t(team)];
	army.metalStorage = commander.def->storage.metal;
	army.energyStorage = commander.def->storage.energy;
	army.metal = metal;
	army.energy = energy;
	return id;
}

std::string PlanetSim::BuildError(const UnitDef& def, int planet, const DVec3& at, int team) const {
	if (planet < 0 || size_t(planet) >= planets.size()) return "no such planet";
	if (DestructionFrame(planet) >= 0) return "planet is breaking apart";
	if (def.name == "delta_v_engine" && !RequiredThrust(planet)) return "this planet cannot be propelled";
	const Planet& p = planets[size_t(planet)];
	DVec3 d = Unit(at);
	if (const auto* site = MetalSite(def, p, d, extractorRadius)) d = *site;
	const double reach = std::max(def.xsize, def.zsize) * 4.0;
	const bool sea = def.minWaterDepth > 0.0f;
	// Command's maxHeightDif is over a building's footprint: the same height over its reach
	const double run = std::max(reach, 8.0);
	const double tilt = def.maxHeightDif / std::sqrt(double(def.maxHeightDif) * def.maxHeightDif + run * run);
	const double slope = def.maxHeightDif > 0.0f ? 1.0 - std::sqrt(std::max(0.0, 1.0 - tilt * tilt)) : 0.3;
	const PlanetPlacement place = p.CanBuild(d, reach, sea ? 1e30 : std::max(slope, 0.02), 1e30);
	if (place.blockedClass) return "the ground is blocked";
	if (!place.ok) return "the ground is too steep";
	if (place.waterDepth > def.maxWaterDepth && !sea) return "the water is too deep";
	if (p.water - p.HeightAt(d) < def.minWaterDepth) return "the water is too shallow";
	if (def.RequiresMetalSite() && ExtractorIncome(def, p, d, extractorRadius) <= 0.0) return "there is no metal";
	if (def.needGeo) return "there is no vent";
	for (const auto& [id, u] : units) {
		if (u.planet != planet || u.dead || u.transitUntil >= 0) continue;
		const double apart = ArcDistance(u.dir, d, p.radius);
		// Build 124731 keeps the completed basic extractor alive underneath its advanced counterpart.
		if (def.name == "metal_extractor_adv" && u.def->name == "metal_extractor" &&
		    u.team == team && u.progress >= 1.0 && apart < 0.001) continue;
		if (u.def->isImmobile && apart < reach + std::max(u.def->xsize, u.def->zsize) * 4.0) return "something stands there";
		if (def.RequiresMetalSite() && u.def->RequiresMetalSite() && apart < extractorRadius) return "the metal is taken";
	}
	for (const auto& b : p.bridges)
		for (const auto& q : b.points)
			if (ArcDistance(q, d, p.radius) < reach + b.width) return "a bridge is in the way";
	return "";
}

bool PlanetSim::CanCarry(const PlanetUnit& ship, const PlanetUnit& unit) const {
	const auto& air = ship.def->air;
	return ship.def->IsAirUnit() && air.transportCapacity >= 1 && unit.team == ship.team &&
	       !unit.def->cantBeTransported && !unit.def->IsAirUnit() && !unit.def->isImmobile &&
	       !unit.def->IsTransportUnit() && unit.progress >= 1 && !unit.dead &&
	       unit.def->xsize >= air.minTransportSize * 2 && unit.def->xsize <= air.transportSize * 2 &&
	       unit.def->mass >= air.minTransportMass && unit.def->mass <= air.transportMass && unit.def->mass < 100000;
}

bool PlanetSim::BoardingAvailable(const PlanetUnit& ship, const PlanetUnit& passenger) const {
	return !ship.dead && !ship.orbitalLayer && ship.progress >= 1 && ship.passenger < 0 && ship.transitUntil < 0 &&
	       passenger.carrier < 0 && passenger.transitUntil < 0 && passenger.planet == ship.planet &&
	       CanCarry(ship, passenger);
}

void PlanetSim::Board(PlanetUnit& ship, PlanetUnit& cargo) {
	cargo.orders.clear(); cargo.path.clear(); cargo.decks.clear();
	cargo.routing = false; cargo.pathAt = 0; cargo.building = -1; cargo.target = -1;
	cargo.speed = 0; cargo.stuck = 0; cargo.onDeck = false;
	cargo.carrier = ship.id; cargo.planet = -1;
	ship.passenger = cargo.id;
}

bool PlanetSim::CanSetDown(int planet, const PlanetUnit& ship, const PlanetUnit& passenger, DVec3 at) const {
	const auto& world = planets[size_t(planet)];
	if (!world.Passable(world.CellAt(at), RulesOf(*passenger.def))) return false;
	for (const auto& [id, other] : units) {
		if (id == ship.id || id == passenger.id || other.dead || other.planet != planet || other.transitUntil >= 0 || other.def->IsAirUnit()) continue;
		if (ArcDistance(at, other.dir, world.radius) < other.def->radius + passenger.def->radius) return false;
	}
	return true;
}

void PlanetSim::SetDown(PlanetUnit& ship, PlanetUnit& unit, DVec3 at) {
	unit.carrier = -1;
	ship.passenger = -1;
	unit.planet = ship.planet;
	unit.dir = at;
	unit.front = Tangent(ship.front, at);
	unit.altitude = Ground(unit);
}

// Patrol points share their queue with normal orders. The origin is captured when
// the unit actually starts patrolling, which may be on the far side of a gate.
static constexpr int CAPTURE_PATROL_ORIGIN = -2;
static constexpr int PATROL_ORIGIN = -3;
static void AppendOrder(PlanetUnit& unit, PlanetOrder order) {
	order.at = Unit(order.at);
	auto& queue = unit.orders;
	if (order.kind == PlanetOrder::Patrol) {
		const auto previous = std::find_if(queue.rbegin(), queue.rend(), [](const auto& item) { return item.kind != PlanetOrder::Patrol; });
		auto first = previous.base();
		order.target = first == queue.end() ? CAPTURE_PATROL_ORIGIN : -1;
		auto origin = std::find_if(first, queue.end(), [](const auto& item) { return item.target == PATROL_ORIGIN; });
		if (origin != queue.end() && origin != queue.begin()) {
			queue.insert(origin, order);
			return;
		}
	}
	queue.push_back(order);
}

std::string PlanetSim::Give(int team, int unit, PlanetOrder order, bool queued) {
	const auto it = units.find(unit);
	if (it == units.end() || it->second.dead) return "no such unit";
	PlanetUnit& u = it->second;
	if (u.team != team) return "not yours";
	if (u.carrier >= 0) return "unit is aboard a transport";
	if (u.progress < 1.0) {
		// Stock factories assign the Hummingbird its departure order one stock
		// tick after birth. Think and movement start only once construction finishes.
		if (u.def->name != "fighter" || order.kind != PlanetOrder::Move) return "not finished";
		const double length = Dot(order.at, order.at);
		if (!(length > 0 && std::isfinite(length))) return "invalid departure point";
	}
	if (u.transitUntil >= 0) return "on its way to another planet";
	if (order.kind == PlanetOrder::OrbitalFlight && (DestructionFrame(order.target) >= 0 || order.target < 0 || size_t(order.target) >= planets.size() ||
	    !u.def->IsAirUnit() || !u.def->IsTransportUnit() || !std::isfinite(Dot(order.at,order.at)) || Dot(order.at,order.at)<=0))
		return "invalid orbital flight";
	if (order.kind == PlanetOrder::LoadPassenger) {
		const auto it = units.find(order.target);
		if (it == units.end() || !BoardingAvailable(u, it->second)) return "cannot pick up this unit";
	}
	if (order.kind == PlanetOrder::BoardTransport) {
		const auto ship = units.find(order.target);
		if (ship == units.end() || !BoardingAvailable(ship->second, u)) return "cannot board this transport";
	}
	if (order.kind == PlanetOrder::UnloadPassenger) {
		if (u.passenger < 0) return "transport is empty";
		if (u.orbitalLayer && !queued) return "descend before unloading";
		if (!std::isfinite(Dot(order.at,order.at)) || Dot(order.at,order.at) <= 0 ||
		    !CanSetDown(u.planet, u, units.at(u.passenger), Unit(order.at))) return "no clear landing site";
	}
	if (order.kind == PlanetOrder::Build) {
		const UnitDef* def = defs.Find(order.def);
		if (def == nullptr || std::find(u.def->buildOptions.begin(), u.def->buildOptions.end(), order.def) == u.def->buildOptions.end()) return "it cannot build that";
		if (u.def->isFactory) return "a factory takes a queue";
		if (const auto* site = MetalSite(*def, planets[u.planet], Unit(order.at), extractorRadius)) order.at = *site;
		const std::string why = BuildError(*def, u.planet, order.at, team);
		if (!why.empty()) return why;
	}
	if (order.kind == PlanetOrder::Transfer && (order.target < 0 || size_t(order.target) >= gates.size() || gates[size_t(order.target)].from != u.planet || DestructionFrame(gates[size_t(order.target)].to) >= 0)) return "no such gate here";
	if (u.def->isFactory && order.kind == PlanetOrder::Move) {
		const double size = Dot(order.at,order.at);
		if (!(size > 0 && std::isfinite(size))) return "invalid rally point";
		if (!queued) u.orders.clear();
		AppendOrder(u,order);
		return "";
	}
	if ((order.kind == PlanetOrder::Move || order.kind == PlanetOrder::Fight || order.kind == PlanetOrder::Patrol || order.kind == PlanetOrder::Transfer) && (u.def->isImmobile || u.def->speed <= 0.0f)) return "it cannot move";
	if (order.kind == PlanetOrder::SpecialMove &&
	    (!u.def->IsAirUnit() || !u.def->IsTransportUnit() || order.target != -1 ||
	     !(Dot(order.at,order.at) > 0) || !std::isfinite(Dot(order.at,order.at)))) return "choose a transport and a destination";
	if (order.kind == PlanetOrder::DisintegrateGround) {
		if (DisintegratorMount(*u.def) < 0) return "no manual disintegrator";
		if (order.target != -1 || !(Dot(order.at,order.at) > 0) || !std::isfinite(Dot(order.at,order.at)))
			return "choose a surface position";
	}
	if (order.kind == PlanetOrder::AttackGround) {
		if (!(Dot(order.at,order.at) > 0) || !std::isfinite(Dot(order.at,order.at))) return "invalid ground target";
		const double range = GroundAttackRange(*u.def);
		if (range <= 0) return "no ground attack weapon";
		if (u.def->isImmobile && ArcDistance(u.dir,Unit(order.at),planets[u.planet].radius) > range) return "ground target out of range";
	}
	if (order.kind == PlanetOrder::Assist) {
		const auto target = units.find(order.target);
		if (!u.def->canAssist || u.def->buildSpeed <= 0 || target == units.end() || target->first == u.id ||
		    target->second.dead || !Allied(team,target->second.team) || target->second.planet != u.planet ||
		    target->second.transitUntil >= 0 || target->second.carrier >= 0 ||
		    (target->second.progress >= 1 && !target->second.def->isBuilder)) return "no friendly construction to assist";
	}
	if (order.kind == PlanetOrder::ReclaimWreck) {
		if (!u.def->canReclaim || u.def->reclaimSpeed <= 0) return "it cannot reclaim wrecks";
		const auto wreck = wrecks_.find(order.target);
		if (wreck == wrecks_.end() || wreck->second.planet != u.planet || !SeesWreck(team, wreck->second) ||
		    !defs.featureDefs[wreck->second.feature].reclaimable) return "no visible salvage here";
	}
	if (order.kind == PlanetOrder::Repair) {
		const auto target = units.find(order.target);
		if (target == units.end() || target->second.dead || !Allied(target->second.team, team) ||
		    target->second.planet != u.planet || target->second.transitUntil >= 0) return "no friendly target here";
	}
	if (order.kind == PlanetOrder::Attack) {
		const auto foe = units.find(order.target);
		if (foe == units.end() || foe->second.orbitalLayer || Allied(foe->second.team, team) || !VisibleTo(team, foe->second)) return "no visible target";
	}
	if (!queued) {
		u.orders.clear();
		u.path.clear();
		u.routing = false;
		u.building = u.def->isFactory ? u.building : -1;
	}
	if (order.kind != PlanetOrder::Stop) {
		AppendOrder(u, order);
	}
	return "";
}

std::string PlanetSim::GiveWorldOrder(int team, int unit, int destination, PlanetOrder order, bool queued) {
	const auto found = units.find(unit);
	if (found == units.end() || found->second.dead) return "no such unit";
	PlanetUnit& u = found->second;
	if (u.team != team || u.carrier >= 0) return "unit is unavailable";
	if (destination < 0 || size_t(destination) >= planets.size() || DestructionFrame(destination) >= 0) return "no available destination planet";
	if (u.progress < 1) {
		if (destination == u.planet && order.kind == PlanetOrder::Move) return Give(team, unit, order, queued);
		return "unit is unavailable";
	}
	if (order.kind == PlanetOrder::DisintegrateGround) {
		if (destination != u.planet || u.transitUntil >= 0) return "choose a target on this planet";
		return Give(team,unit,order,queued);
	}
	if (order.kind == PlanetOrder::SpecialMove && (!u.def->IsAirUnit() || !u.def->IsTransportUnit() || order.target != -1))
		return "choose a transport and a destination";
	if (order.kind != PlanetOrder::SpecialMove && order.kind != PlanetOrder::Move && order.kind != PlanetOrder::Fight && order.kind != PlanetOrder::Patrol && order.kind != PlanetOrder::AttackGround && order.kind != PlanetOrder::Attack && order.kind != PlanetOrder::UnloadPassenger)
		return "unsupported planetary order";
	if (order.kind == PlanetOrder::UnloadPassenger) {
		if (u.passenger < 0) return "transport is empty";
		if (u.orbitalLayer && !queued) return "descend before unloading";
		if (Dot(order.at,order.at) > 0 && std::isfinite(Dot(order.at,order.at)) &&
		    !CanSetDown(destination, u, units.at(u.passenger), Unit(order.at))) return "no clear landing site";
	}
	if (order.kind == PlanetOrder::Attack) {
		const auto foe = units.find(order.target);
		if (foe == units.end() || foe->second.orbitalLayer || Allied(foe->second.team, team) || foe->second.dead ||
		    foe->second.transitUntil >= 0 || foe->second.planet != destination || !VisibleTo(team, foe->second)) return "no target on that planet";
		order.at = foe->second.dir;
	}
	if (!(Dot(order.at,order.at) > 0) || !std::isfinite(Dot(order.at,order.at))) return "invalid destination";
	if (order.kind == PlanetOrder::AttackGround && GroundAttackRange(*u.def) <= 0) return "no ground attack weapon";
	// The current crossing is committed. Future orders start where that crossing will end.
	const bool crossing = u.transitUntil >= 0;
	int origin = u.planet;
	if (crossing) origin = u.flight.Active() ? u.flight.to : gates[size_t(u.transitGate)].to;
	if (queued) for (const auto& planned : u.orders) {
		if (planned.kind == PlanetOrder::Transfer) origin = gates[size_t(planned.target)].to;
		if (planned.kind == PlanetOrder::OrbitalFlight) origin = planned.target;
	}
	if (origin == destination && !crossing && origin == u.planet) return Give(team,unit,order,queued);
	if (u.def->isImmobile || u.def->speed <= 0) return "unit cannot travel";
	std::vector<PlanetOrder> itinerary;
	if (origin != destination && u.def->IsAirUnit() && u.def->IsTransportUnit()) {
		itinerary.push_back({PlanetOrder::OrbitalFlight,Unit(order.at),destination,-1});
	} else if (origin != destination) {
		// Breadth-first search gives a shortest directed route. Gate order breaks ties.
		std::vector<int> via(planets.size(), -1), queue{origin};
		via[origin] = -2;
		for (size_t i = 0; i < queue.size() && via[destination] == -1; ++i) {
			for (size_t g = 0; g < gates.size(); ++g) {
				const auto& gate = gates[g];
				if (gate.from != queue[i] || gate.to < 0 || size_t(gate.to) >= via.size() || via[gate.to] != -1 || DestructionFrame(gate.to) >= 0) continue;
				via[gate.to] = int(g); queue.push_back(gate.to);
			}
		}
		if (via[destination] < 0) return "no gate route to that planet";
		for (int at = destination; at != origin;) {
			const int g = via[at];
			itinerary.push_back({PlanetOrder::Transfer,gates[g].entry,g,-1});
			at = gates[g].from;
		}
		std::reverse(itinerary.begin(),itinerary.end());
	}
	// Validate the complete route before replacing the unit's previous commands.
	if (!queued) {
		if (crossing) u.orders.clear();
		else Give(team,unit,{PlanetOrder::Stop,{},-1,-1});
	}
	u.orders.insert(u.orders.end(),itinerary.begin(),itinerary.end());
	AppendOrder(u, order);
	return "";
}

bool PlanetSim::LaunchFlight(PlanetUnit& u, const PlanetOrder& order) {
	if (DestructionFrame(order.target) >= 0 || order.target == u.planet || !u.def->IsAirUnit() || !u.def->IsTransportUnit()) return false;
	const double speed = std::max(1.0, double(u.def->speed) / 30);
	const double distance = Length(Sub(PlanetCenter(order.target),PlanetCenter(u.planet)));
	const double leg = std::ceil((400 + 3.142 * std::max(planets[u.planet].radius,planets[order.target].radius)) / (speed * 4));
	const double cruise = std::max(1.0,std::ceil(distance / (speed * 8)));
	if (!(leg >= 1 && frame + 2*leg + cruise < 2147483647.0)) return false;
	const int leave = frame + int(leg), enter = leave + int(cruise);
	PlanetUnit landing;
	landing.planet = order.target;
	landing.dir = order.at;
	landing.def = u.def;
	const double arrivalHeight = Ground(landing) + (u.orbitalLayer ? ORBITAL_HEIGHT : 80);
	u.flight = {u.planet, order.target, frame, leave, enter, enter+int(leg), u.dir, order.at, u.altitude, arrivalHeight};
	u.transitUntil = u.flight.land;
	u.transitGate = -1;
	u.path.clear(); u.decks.clear(); u.pathAt = 0; u.routing = false;
	u.target = -1; u.speed = 0; u.onDeck = false;
	events.push_back({PlanetEvent::Departed, frame, u.planet, u.id, -1, u.dir, u.altitude, 0, {}, 0, order.target});
	return true;
}

DVec3 PlanetSim::SystemPosition(const PlanetUnit& u) const {
	if (u.carrier >= 0) return SystemPosition(units.at(u.carrier));
	const auto& f = u.flight;
	if (f.Active()) return f.Position(frame, PlanetCenter(f.from), planets[f.from].radius,
	                                  PlanetCenter(f.to), planets[f.to].radius);
	return Add(PlanetCenter(u.planet), Mul(u.dir,UnitRadius(u)));
}

bool PlanetSim::VisibleTo(int team, const PlanetUnit& target) const {
	return ContactFor(team, target) == Contact::Sight;
}

PlanetSim::Contact PlanetSim::ContactFor(int team, const PlanetUnit& target) const {
	if (team < 0 || size_t(team) >= teams.size() || target.dead) return Contact::Hidden;
	if (Allied(target.team, team)) return Contact::Sight;
	if (target.carrier >= 0 || (target.transitUntil >= 0 && !target.flight.Active())) return Contact::Hidden;
	const int planet = target.flight.Active() ? target.flight.PlanetAt(frame) : target.planet;
	if (planet < 0) return HasCelestialSight(team) ? Contact::Sight : Contact::Hidden;
	const auto position = target.flight.Active() ? Sub(SystemPosition(target), PlanetCenter(planet))
	                                            : Mul(target.dir, UnitRadius(target));
	const bool orbital = target.orbitalLayer || (target.flight.Active() && Length(position) - planets[planet].radius > 240.0);
	return DetectPosition(team, planet, position, target.def->radius, orbital, &target);
}

bool PlanetSim::HasCelestialSight(int team) const {
	if (team < 0 || size_t(team) >= teams.size()) return false;
	for (const auto& [id, unit] : units) {
		if (unit.def->name == "deep_space_radar" && Allied(team, unit.team) && unit.progress >= 1 &&
		    !unit.dead && !unpoweredSensors_.contains(id)) return true;
	}
	return false;
}

bool PlanetSim::SeesPosition(int team, int planet, DVec3 position, float targetRadius, bool orbital) const {
	if (planet < 0) return HasCelestialSight(team);
	return DetectPosition(team, planet, position, targetRadius, orbital) == Contact::Sight;
}

bool PlanetSim::LoadSensors(std::string_view text, std::string& error) {
	std::map<int, SensorDef> parsed;
	if (!ReadSensorDefs(text, parsed, error)) return false;
	if (const auto* radar = defs.FindByName("deep_space_radar")) {
		SensorDef profile;
		profile.losRadius = profile.airLosRadius = 70;
		profile.leavesGhost = true;
		parsed[radar->id] = profile;
	}
	sensors_ = std::move(parsed);
	return true;
}

bool PlanetSim::Underwater(const UnitDef& def, int planet, double altitude) const {
	return (def.moveDef >= 0 && defs.moveDefs[size_t(def.moveDef)].isSubmarine) ||
	       (!def.IsAirUnit() && altitude + def.height < planets[planet].water);
}

PlanetSim::Contact PlanetSim::DetectPosition(int team, int planet, DVec3 position, float targetRadius, bool orbital, const PlanetUnit* target) const {
	if (team < 0 || size_t(team) >= teams.size() || planet < 0 || size_t(planet) >= planets.size()) return Contact::Hidden;
	// Stock's celestial-layer observer increments the army-wide orbital sight counter.
	// Orbital and interplanetary contacts are identified independently of local surface coverage.
	if (orbital && HasCelestialSight(team)) return Contact::Sight;
	Contact detected = Contact::Hidden;
	const bool submerged = target && !sensors_.empty() && !target->flight.Active() && Underwater(*target->def, planet, target->altitude);
	const auto signature = target ? sensors_.find(target->def->id) : sensors_.end();
	const bool stealth = signature != sensors_.end() && (submerged ? signature->second.sonarStealth : signature->second.stealth);
	const double radius = planets[planet].radius;
	for (const auto& [id, observer] : units) {
		if (!Allied(observer.team, team) || observer.dead || observer.progress < 1 || observer.carrier >= 0) continue;
		const int observerPlanet = observer.flight.Active() ? observer.flight.PlanetAt(frame) : observer.planet;
		if (observerPlanet != planet || (observer.transitUntil >= 0 && !observer.flight.Active())) continue;
		const bool lander = observer.def->IsAirUnit() && observer.def->IsTransportUnit();
		if (orbital && !lander) continue;
		const auto sensor = sensors_.find(observer.def->id);
		float range = lander ? (orbital ? 300.0f : 100.0f) : observer.def->sightDistance;
		float radar = observer.def->radarDistance;
		if (sensor != sensors_.end()) {
			const auto& profile = sensor->second;
			if (!lander) range = target && target->def->IsAirUnit() ? profile.airLosRadius : profile.losRadius;
			if (submerged && observer.def->name != "deep_space_radar" && !Underwater(*observer.def, planet, observer.altitude)) range = 0;
			radar = submerged ? profile.sonarRadius : profile.radarRadius;
		}
		if (submerged && (observer.def->name == "tank_light_laser" || observer.def->name == "tank_heavy_armor")) range = 0;
		if (orbital || stealth || unpoweredSensors_.contains(id)) radar = 0;
		if (range <= 0 && radar <= 0) continue;
		const auto at = observer.flight.Active() ? Sub(SystemPosition(observer), PlanetCenter(planet))
		                                        : Mul(observer.dir, UnitRadius(observer));
		const auto up = Unit(at);
		const auto start = observer.flight.Active() ? Mul(up, radius + planets[planet].HeightAt(up)) : at;
		const auto end = Mul(up, radius + 400.0);
		if (range > 0 && ReconContact(position, targetRadius, orbital ? at : start, end, range, !orbital))
			return Contact::Sight;
		// A radar hit supplies an anonymous blip. A later observer can still identify it by sight.
		if (radar > 0 && detected == Contact::Hidden && ReconContact(position, targetRadius, start, end, radar, true))
			detected = Contact::Radar;
	}
	if (detected == Contact::Radar && target && !sensors_.empty()) {
		for (const auto& [id, jammer] : units) {
			if (!Allied(jammer.team, target->team) || jammer.planet != planet || jammer.dead || jammer.progress < 1 ||
			    jammer.carrier >= 0 || jammer.transitUntil >= 0 || unpoweredSensors_.contains(id)) continue;
			const auto sensor = sensors_.find(jammer.def->id);
			if (sensor == sensors_.end()) continue;
			const int reach = submerged ? sensor->second.sonarJamRadius : sensor->second.jammerRadius;
			if (reach > 0 && ReconContact(position, targetRadius, Mul(jammer.dir, UnitRadius(jammer)),
			    Mul(jammer.dir, radius + 400), float(reach), true)) return Contact::Hidden;
		}
	}
	return detected;
}

void PlanetSim::UpdateSightings() {
	if (sensors_.empty()) return;
	for (const auto& [id, u] : units) {
		if (u.dead || !u.def->isImmobile) continue;
		const auto sensor = sensors_.find(u.def->id);
		if (sensor == sensors_.end() || !sensor->second.leavesGhost) continue;
		for (int viewer = 0; viewer < int(teams.size()); ++viewer) {
			if (Allied(viewer, u.team) || !VisibleTo(viewer, u)) continue;
			sightings_[{viewer, id}] = {u.team, u.planet, u.def->id, u.dir, u.front, u.altitude, u.health, u.progress};
		}
	}
	for (auto it = sightings_.begin(); it != sightings_.end();) {
		const auto& [key, last] = *it;
		const auto unit = units.find(key.second);
		const bool gone = unit == units.end() || unit->second.dead;
		const UnitDef* def = defs.Find(last.definition);
		if (PlanetDestroyed(last.planet) || (gone && SeesPosition(key.first, last.planet,
		    Mul(last.direction, planets[last.planet].radius + last.altitude), def->radius, false))) it = sightings_.erase(it);
		else ++it;
	}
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

std::string PlanetSim::CancelProduction(int team, int factory, std::string_view name, int count, bool cancelActive) {
	const auto it = units.find(factory);
	if (it == units.end() || it->second.dead || it->second.team != team || !it->second.def->isFactory ||
	    it->second.progress < 1) return "no such factory";
	auto& builder = it->second;
	const auto* def = defs.FindByName(name);
	if (def == nullptr || count < 1 || count > 100) return "invalid cancellation";
	int remaining = count;
	while (remaining > 0) {
		const auto last = std::find(builder.queue.rbegin(), builder.queue.rend(), def->id);
		if (last == builder.queue.rend()) break;
		builder.queue.erase(std::prev(last.base()));
		--remaining;
	}
	const auto product = units.find(builder.building);
	if (cancelActive && remaining && product != units.end() && !product->second.dead &&
	    product->second.def == def && product->second.progress < 1) {
		// Paid construction is consumed. The unfinished unit has no storage or death weapon.
		Kill(product->second);
		units.erase(product);
		builder.building = -1;
		--remaining;
	}
	return count == remaining ? "no matching production" : "";
}

// ---- economy and construction ----

int PlanetSim::StrategicMount(const UnitDef& def) const {
	const auto* combat = defs.CombatOf(def);
	if (!combat) return -1;
	for (size_t slot = 0; slot < combat->weapons.size(); ++slot) {
		int index = combat->weapons[slot].def;
		if (index < 0 || size_t(index) >= defs.combat.weaponDefs.size()) continue;
		const auto& w = defs.combat.weaponDefs[index];
		if (w.stockpile && (w.interceptor || (w.targetable && w.type == WeaponType::StarburstLauncher)))
			return int(slot);
	}
	return -1;
}

std::string PlanetSim::QueueMissile(int team, int unit) {
	auto it = units.find(unit);
	if (it == units.end() || it->second.team != team || it->second.dead || it->second.progress < 1 ||
	    StrategicMount(*it->second.def) < 0) return "select a completed strategic launcher";
	auto& silo = it->second;
	if (PlanetSilo(silo.def->name)) return "ammunition production is automatic";
	if (silo.stockpileReady + silo.stockpileQueued >= 1000) return "stockpile queue is full";
	++silo.stockpileQueued;
	return "";
}

void PlanetSim::Stockpile(PlanetUnit& silo) {
	const int slot = StrategicMount(*silo.def);
	const auto& w = defs.combat.weaponDefs[defs.CombatOf(*silo.def)->weapons[slot].def];
	const int duration = std::max(1, int(std::ceil(w.stockpileTime)));
	auto& team = teams[silo.team];
	const double metal = double(w.metalCost) / duration, energy = double(w.energyCost) / duration;
	if (team.metal < metal || team.energy < energy) return;
	team.metal -= metal;
	team.energy -= energy;
	team.metalUse += metal / STEP;
	team.energyUse += energy / STEP;
	if (++silo.stockpileFrames == duration) {
		silo.stockpileFrames = 0;
		--silo.stockpileQueued;
		++silo.stockpileReady;
	}
}

std::string PlanetSim::LaunchMissile(int team, int unit, int destination, DVec3 aim) {
	auto it = units.find(unit);
	if (it == units.end() || it->second.team != team || it->second.dead || it->second.progress < 1 ||
	    it->second.carrier >= 0 || it->second.transitUntil >= 0) return "launcher is unavailable";
	auto& silo = it->second;
	const int slot = StrategicMount(*silo.def);
	if (slot < 0 || silo.stockpileReady <= 0) return "no strategic missile ready";
	if (silo.reload[slot] > frame) return "launcher is reloading";
	if (destination < 0 || size_t(destination) >= planets.size() || DestructionFrame(destination) >= 0 || !std::isfinite(Dot(aim,aim)) || Dot(aim,aim) <= 0)
		return "invalid strike location";
	aim = Unit(aim);
	const int weapon = defs.CombatOf(*silo.def)->weapons[slot].def;
	const auto& w = defs.combat.weaponDefs[weapon];
	if (w.interceptor) return "interceptor fires automatically";
	const auto& source = planets[silo.planet];
	const auto& target = planets[destination];
	const bool remote = destination != silo.planet;
	const double distance = remote ? Length(Sub(PlanetCenter(silo.planet), PlanetCenter(destination))) :
	                                 ArcDistance(silo.dir, aim, source.radius);
	if (distance > w.range) return "target out of range";
	const double speed = std::max(1.0, double(w.projectileSpeed));
	const double cruise = std::max(1.0, std::ceil(distance / speed));
	const double climb = std::ceil((400 + 3.142 * source.radius) / speed);
	const double descent = std::ceil((400 + 3.142 * target.radius) / speed);
	const double elapsed = cruise + (remote ? climb + descent : 0);
	if (!std::isfinite(elapsed) || elapsed + frame >= 2147483647.0) return "invalid flight duration";
	PlanetShot shot;
	shot.owner = silo.id; shot.team = team; shot.weapon = weapon; shot.planet = destination;
	shot.from = silo.dir; shot.to = aim;
	shot.fromAltitude = silo.altitude + silo.def->height;
	shot.toAltitude = target.HeightAt(aim);
	shot.arrives = frame + int(elapsed);
	if (remote) {
		shot.launchPlanet = silo.planet;
		shot.launched = frame;
		shot.leave = frame + int(climb);
		shot.enter = shot.leave + int(cruise);
	}
	shots.push_back(shot);
	--silo.stockpileReady;
	silo.reload[slot] = frame + std::max(1, int(w.reload * 30));
	return "";
}

DVec3 PlanetSim::MissilePosition(const PlanetShot& shot) const {
	if (shot.launchPlanet < 0) {
		const auto& planet = planets[shot.planet];
		const auto& weapon = defs.combat.weaponDefs[shot.weapon];
		const double arc = ArcDistance(shot.from, shot.to, planet.radius);
		const double duration = std::max(1.0, std::ceil(arc / std::max(1.0, double(weapon.projectileSpeed))));
		const double t = std::clamp(1.0 - (shot.arrives - frame) / duration, 0.0, 1.0);
		const double altitude = (1.0 - t) * shot.fromAltitude + t * shot.toAltitude +
		                        4.0 * t * (1.0 - t) * std::min(400.0, arc * 0.25);
		return Add(PlanetCenter(shot.planet), Mul(CommandEngineArc(shot.from, shot.to, t), planet.radius + altitude));
	}
	CommandEngineFlight flight{shot.launchPlanet, shot.planet, shot.launched, shot.leave, shot.enter,
	                           shot.arrives, shot.from, shot.to, shot.fromAltitude, shot.toAltitude};
	return flight.Position(frame, PlanetCenter(flight.from), planets[flight.from].radius,
	                       PlanetCenter(flight.to), planets[flight.to].radius);
}

bool PlanetSim::InterceptMissile(PlanetShot& shot) {
	const auto& incoming = defs.combat.weaponDefs[shot.weapon];
	if (!incoming.stockpile || !incoming.targetable || incoming.interceptor) return false;
	if (shot.launchPlanet >= 0 && frame < shot.enter) return false;
	const auto& world = planets[shot.planet];
	const DVec3 target = Sub(MissilePosition(shot), PlanetCenter(shot.planet));
	auto& defense = shot.defense;
	if (defense.Active()) {
		const auto& weapon = defs.combat.weaponDefs[defense.weapon];
		const DVec3 start = defense.position;
		const DVec3 pursuit = Sub(target, start);
		const double distance = Length(pursuit);
		const double step = std::max(1.0, double(weapon.projectileSpeed));
		defense.position = distance <= step ? target : Add(start, Mul(pursuit, step / distance));

		// Sweep the two simultaneous paths. A fast crossing can hit between frame endpoints.
		const DVec3 offset = Sub(start, defense.previousTarget);
		const DVec3 relativeStep = Sub(Sub(defense.position, start), Sub(target, defense.previousTarget));
		const double length2 = Dot(relativeStep, relativeStep);
		const double t = length2 > 0 ? std::clamp(-Dot(offset, relativeStep) / length2, 0.0, 1.0) : 0.0;
		const DVec3 separation = Add(offset, Mul(relativeStep, t));
		const double radius = std::max(0.0f, weapon.collisionSize) + std::max(0.0f, incoming.collisionSize);
		const DVec3 contact = Add(defense.previousTarget, Mul(Sub(target, defense.previousTarget), t));
		defense.previousTarget = target;
		if (Dot(separation, separation) > radius * radius) return false;
		events.push_back({PlanetEvent::MissileIntercepted, frame, shot.planet, defense.launcher, defense.weapon,
		                  Unit(contact), Length(contact) - world.radius, 32, Unit(start), Length(start) - world.radius});
		return true;
	}
	if (frame >= shot.arrives) return false;
	for (auto& [id, defender] : units) {
		if (defender.planet != shot.planet || Allied(defender.team, shot.team) || defender.dead || defender.progress < 1 ||
		    defender.stockpileReady == 0 || defender.transitUntil >= 0 || defender.carrier >= 0) continue;
		const int slot = StrategicMount(*defender.def);
		if (slot < 0 || defender.reload[slot] > frame) continue;
		const int index = defs.CombatOf(*defender.def)->weapons[slot].def;
		const auto& w = defs.combat.weaponDefs[index];
		if (!(w.interceptor & incoming.targetable) || ArcDistance(defender.dir, shot.to, world.radius) > w.coverageRange) continue;
		const auto start = Mul(defender.dir, world.radius + defender.altitude + defender.def->height);
		if (Length(Sub(target, start)) > w.coverageRange) continue;
		--defender.stockpileReady;
		defender.reload[slot] = frame + std::max(1, int(w.reload * 30));
		defense = {id, defender.team, index, start, target};
		break;
	}
	return false;
}

void PlanetSim::Economy() {
	unpoweredSensors_.clear();
	for (auto& t : teams) t.metalIncome = t.energyIncome = t.metalUse = t.energyUse = 0.0;
	for (auto& [id, u] : units) {
		if (u.dead || u.progress < 1.0) continue;
		PlanetTeam& t = teams[size_t(u.team)];
		const UnitDef& d = *u.def;
		t.metalIncome += u.income + d.resourceMake.metal + std::max(0.0f, -d.upkeep.metal);
		t.energyIncome += d.resourceMake.energy + std::max(0.0f, -d.upkeep.energy) + std::min(double(d.windGenerator.energy), wind);
		const double use = std::max(0.0f, d.upkeep.energy) * STEP;
		if (use > t.energy && (sensors_.contains(d.id) || d.name == "deep_space_radar"))
			unpoweredSensors_.insert(id);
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
		// Current production can fund this frame's jobs before surplus is discarded.
		t.metal += t.metalIncome * STEP;
		t.energy += t.energyIncome * STEP;
	}
}

void PlanetSim::RequestConstruction(const PlanetUnit& builder, const PlanetUnit& target, ConstructionRequests& requests) {
	auto& request = requests[target.id];
	const double part = builder.def->buildSpeed * STEP / std::max(1.0f, target.def->buildTime);
	request.part += part;
	if (const double energy = PlanetBuildEnergy(builder.def->name, target.def->metalCost); energy >= 0) {
		// The same Ant uses a different energy rate in each factory. Assisting builders
		// contribute at their own rate, and the last fractional frame pays proportionally.
		request.toolEnergyAdjustment += part * (energy - target.def->energyCost);
	}
	if (builder.def->isFactory) request.factory = builder.id;
}

void PlanetSim::SettleConstruction(ConstructionRequests& requests) {
	if (requests.empty()) return;
	struct Lanes { double energy = 0, metal = 0; };
	std::vector<Lanes> demand(teams.size()), factors(teams.size());
	for (auto& [id, request] : requests) {
		const PlanetUnit& target = units.at(id);
		// Several builders can assist the same unfinished unit.
		if (!request.ammunition) {
			request.energyCost = target.def->energyCost;
			if (request.toolEnergyAdjustment != 0 && request.part > 0)
				request.energyCost += request.toolEnergyAdjustment / request.part;
			request.part = std::min(request.part, 1.0 - target.progress);
			request.metalCost = target.def->metalCost;
		}
		demand[target.team].energy += request.energyCost * request.part;
		demand[target.team].metal += request.metalCost * request.part;
	}
	const auto settle = [](double& stored, double income, double& use, double requested) {
		if (requested <= 0) return 1.0;
		// At exact depletion the stock allocator uses production, including on
		// the first tick that drains a previously positive balance.
		const double production = std::max(0.0, (income - use) * STEP);
		const double paid = std::min(stored, requested);
		stored -= paid;
		use += paid / STEP;
		return stored > 0 ? 1.0 : std::min(1.0, production / requested);
	};
	for (size_t i = 0; i < teams.size(); ++i) {
		auto& t = teams[i];
		factors[i].energy = settle(t.energy, t.energyIncome, t.energyUse, demand[i].energy);
		factors[i].metal = settle(t.metal, t.metalIncome, t.metalUse, demand[i].metal * factors[i].energy);
	}
	for (const auto& [id, request] : requests) {
		PlanetUnit& target = units.at(id);
		const UnitDef& def = *target.def;
		const auto& efficiency = factors[target.team];
		const double factor = request.metalCost > 0 ? efficiency.energy * efficiency.metal :
		                      request.energyCost > 0 ? efficiency.energy : 1.0;
		const double part = request.part * factor;
		if (request.ammunition) {
			target.ammunitionProgress += part;
			if (target.ammunitionProgress >= 1.0 - 1e-12) {
				target.ammunitionProgress = 0;
				++target.stockpileReady;
				target.ammunitionCooldown = PlanetSilo(def.name)->cooldownFrames;
			}
			continue;
		}
		if (part == 0 && target.progress < 1.0) continue;
		target.progress += part;
		target.health = std::min(double(def.health), target.health + 0.9 * def.health * part);
		if (target.progress < 1.0 - 1e-9) continue;
		if (request.part > 0) {
			target.progress = 1.0;
			if (def.name == "worldbreaker")
				worldbreakers_.emplace(id, Worldbreaker{target.planet, frame + WORLDBREAKER_FIRE_FRAMES});
			teams[target.team].metalStorage += def.storage.metal;
			teams[target.team].energyStorage += def.storage.energy;
			events.push_back({PlanetEvent::Finished, frame, target.planet, id, -1, target.dir, target.altitude, 0.0, {}, 0.0});
		}
		if (request.factory >= 0) {
			auto& factory = units.at(request.factory);
			factory.building = -1;
			if (const auto* tool = PlanetFactory(factory.def->name)) factory.factoryReadyFrame = frame + tool->cooldownFrames;
			if (target.orders.empty()) {
				const double out = (factory.def->zsize * 4.0 + 70.0) / planets[size_t(factory.planet)].radius;
				target.orders.push_back({PlanetOrder::Move, Advance(factory.dir, factory.front, out), -1, -1});
				for (const PlanetOrder& order : factory.orders) target.orders.push_back(order);
			}
		}
	}
}

void PlanetSim::Factory(PlanetUnit& u, ConstructionRequests& requests) {
	if (frame < u.factoryReadyFrame) return;
	if (u.building >= 0) {
		const auto it = units.find(u.building);
		if (it == units.end() || it->second.dead) {
			u.building = -1;
			return;
		}
		RequestConstruction(u, it->second, requests);
		return;
	}
	if (u.queue.empty()) return;
	const UnitDef* def = defs.Find(u.queue.front());
	u.queue.erase(u.queue.begin());
	if (def == nullptr) return;
	u.building = Spawn(def->name, u.team, u.planet, u.dir, false);
	if (u.building >= 0 && PlanetFactory(u.def->name)) {
		// Both stock factory recordings retain zero progress through birth + 100 ms.
		// At 30 Hz the first paid interval ends four frames after product creation.
		u.factoryReadyFrame = frame + 4;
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

void PlanetSim::FollowPath(PlanetUnit& u) {
	const Planet& p = planets[size_t(u.planet)];
	const UnitDef& d = *u.def;
	const double top = d.speed * STEP;
	const bool air = d.IsAirUnit();
	if (u.routing || u.path.empty() || u.pathAt >= u.path.size()) {
		u.speed = std::max(0.0, u.speed - std::max(0.05, double(d.maxDec)));
	} else {
		const bool last = u.pathAt + 1 == u.path.size();
		const DVec3 to = u.path[u.pathAt];
		const double left = ArcDistance(u.dir, to, p.radius);
		if (left < (last ? 6.0 : 14.0)) {
			u.onDeck = u.decks[u.pathAt] > -1e29;
			++u.pathAt;
			if (last) u.path.clear();
		} else {
			const DVec3 wanted = Tangent(Sub(to, u.dir), u.dir);
			// turn rate: heading units of 1/65536 of a turn a frame
			const double turn = std::min(1.0, double(d.turnRate) / 65536.0 * 6.283185307179586);
			const double off = 1.0 - Dot(u.front, wanted);
			u.front = Tangent(Add(u.front, Mul(wanted, off < 1.9 ? std::max(turn * 1.2, 0.02) : 1.0)), u.dir);
			const double facing = Dot(u.front, wanted);
			const double aim = facing > 0.7 ? top * facing : (d.turnInPlace ? 0.0 : top * 0.3);
			u.speed = u.speed < aim ? std::min(aim, u.speed + std::max(0.02, double(d.maxAcc))) : std::max(aim, u.speed - std::max(0.05, double(d.maxDec)));
			if (u.speed > 0.0) {
				const double step = std::min(u.speed, left);
				const double uphill = air ? 1.0 : 1.0 / std::sqrt(1.0 + 4.0 * p.CellSlope(p.CellAt(u.dir)));
				const DVec3 next = Advance(u.dir, facing > 0.7 ? wanted : u.front, step * uphill / p.radius);
				double under = 0.0;
				const bool deck = u.decks[u.pathAt] > -1e29 && (u.onDeck || left < 24.0) && DeckUnder(u.planet, next, under);
				bool open = air || deck || (u.onDeck && DeckUnder(u.planet, next, under));
				if (!open) {
					const PlanetCell cell = p.CellAt(next);
					open = p.PassableCached(cell, RulesOf(d), CacheOf(u.planet, d)) || [&] { const PlanetCell here = p.CellAt(u.dir); return !p.Passable(here, RulesOf(d)); }();   // (out of a hole it may)
				}
				if (open) {
					u.dir = next;
					u.front = Tangent(u.front, u.dir);
					u.stuck = 0;
					if (deck) u.onDeck = true;
				} else {
					u.speed = 0.0;
					if (++u.stuck > 10) {                        // the ground has changed: another way
						const DVec3 goal = u.path.back();
						u.stuck = 0;
						u.path.clear();
						Walk(u, goal, 8.0);
					}
				}
			}
		}
	}
	double height = Ground(u);
	if (u.onDeck) {
		double deck = 0.0;
		if (!DeckUnder(u.planet, u.dir, deck) || deck < height - 1.0) u.onDeck = false;
		else height = std::max(deck, height);
	}
	if (air) {
		const double cruise = std::max(height, p.water) + std::max(60.0, double(d.air.wantedHeight));
		const bool changing = !u.orders.empty() && u.orders.front().kind == PlanetOrder::SpecialMove;
		const bool high = changing ? u.orders.front().target == 1 : u.orbitalLayer;
		const double base = std::max(height,p.water);
		const double normal = u.path.empty() && u.orders.empty() ? base + 4.0 : cruise;
		const double want = high ? base + ORBITAL_HEIGHT : normal;
		const double rate = changing ? LAYER_CHANGE_PER_TICK : 2.0;
		u.altitude += std::clamp(want-u.altitude,-rate,rate);
	} else {
		u.altitude = height;
	}
}

// Units on one planet keep out of each other; buildings do not give way.
void PlanetSim::Separate() {
	std::vector<PlanetUnit*> list;
	for (auto& [id, u] : units)
		if (!u.dead && u.carrier < 0 && u.transitUntil < 0 && !(u.def->IsAirUnit())) list.push_back(&u);
	for (size_t a = 0; a < list.size(); ++a)
		for (size_t b = a + 1; b < list.size(); ++b) {
			PlanetUnit &x = *list[a], &y = *list[b];
			if (x.planet != y.planet || (x.def->isImmobile && y.def->isImmobile)) continue;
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

static bool CanFireAtGround(const WeaponDef& weapon, const UnitDefWeapon& mount) {
	return weapon.canAttackGround && !weapon.isShield && !weapon.stockpile && !weapon.interceptor &&
	       !weapon.manualFire && !weapon.noExplode && weapon.range > 0 &&
	       std::find(mount.onlyTargetNames.begin(), mount.onlyTargetNames.end(), "vtol") == mount.onlyTargetNames.end();
}

int PlanetSim::DisintegratorMount(const UnitDef& def) const {
	const auto* combat = defs.CombatOf(def);
	if (combat) for (size_t mount = 0; mount < combat->weapons.size(); ++mount) {
		const int id = combat->weapons[mount].def;
		if (id < 0 || size_t(id) >= defs.combat.weaponDefs.size()) continue;
		const auto& w = defs.combat.weaponDefs[id];
		if (w.manualFire && w.type == WeaponType::DGun && w.range > 0 && w.projectileSpeed > 0)
			return int(mount);
	}
	return -1;
}

bool PlanetSim::AdvanceDisintegrator(const PlanetShot& shot) {
	const auto& w = defs.combat.weaponDefs[shot.weapon];
	const auto& p = planets[shot.planet];
	const int lifetime = int(std::ceil(w.range / w.projectileSpeed));
	const int age = frame - (shot.arrives - lifetime);
	if (age <= 0) return false;
	const double travelled = std::min(double(w.range), age * double(w.projectileSpeed));
	float sine, cosine;
	SinCos(float(travelled / p.radius), sine, cosine);
	const auto dir = Unit(Add(Mul(shot.from,cosine),Mul(Tangent(shot.to,shot.from),sine)));
	const double height = std::max(p.water,p.HeightAt(dir));
	const bool deflected = Explode(shot.planet, dir, height, shot.weapon, shot.team, shot.owner);
	return deflected || age >= lifetime;
}

double PlanetSim::GroundAttackRange(const UnitDef& def) const {
	const auto* combat = defs.CombatOf(def);
	double range = 0;
	if (combat) for (const auto& mount : combat->weapons) {
		if (mount.def < 0 || size_t(mount.def) >= defs.combat.weaponDefs.size()) continue;
		const auto& weapon = defs.combat.weaponDefs[mount.def];
		if (CanFireAtGround(weapon,mount)) range = std::max(range,double(weapon.range));
	}
	return range;
}

void PlanetSim::Weapons(PlanetUnit& u) {
	const CombatUnitDef* c = defs.CombatOf(*u.def);
	if (c == nullptr || c->weapons.empty() || u.progress < 1.0) return;
	const Planet& p = planets[size_t(u.planet)];
	const DVec3 at = Mul(u.dir, p.radius + u.altitude);
	const bool groundAttack = !u.orders.empty() && u.orders.front().kind == PlanetOrder::AttackGround;
	bool fired = false;
	for (size_t k = 0; k < c->weapons.size(); ++k) {
		const int index = c->weapons[k].def;
		if (index < 0 || size_t(index) >= defs.combat.weaponDefs.size() || frame < u.reload[k]) continue;
		const WeaponDef& w = defs.combat.weaponDefs[size_t(index)];
		if (w.isShield || w.manualFire || w.stockpile || w.interceptor != 0 || w.range < 1.0f || w.noExplode) continue;
		if ((frame + u.id) % 5 != 0) continue;                   // looks for a target six times a second
		const bool straight = Straight(w.type);
		int wanted = -1;
		if (!u.orders.empty() && u.orders.front().kind == PlanetOrder::Attack) wanted = u.orders.front().target;
		// Ground is an explicit map position, including under fog. Never enumerate hidden units to choose it.
		PlanetUnit ground;
		PlanetUnit* best = nullptr;
		if (groundAttack) {
			if (!CanFireAtGround(w,c->weapons[k])) continue;
			ground.id = -1;
			ground.planet = u.planet;
			ground.dir = u.orders.front().at;
			ground.altitude = std::max(p.water,p.HeightAt(ground.dir));
			if (Length(Sub(Mul(ground.dir,p.radius + ground.altitude),at)) > w.range ||
			    (straight && !Sees(u,ground,std::max(8.0,u.def->height * 0.7)))) continue;
			best = &ground;
		}
		double bestAt = 1e30;
		if (!groundAttack) for (auto& [id, e] : units) {
			if (e.dead || e.orbitalLayer || e.planet != u.planet || e.transitUntil >= 0 || Allied(e.team, u.team)) continue;
			const bool flies = e.def->IsAirUnit();
			bool onlyAir = false, notAir = false;
			for (const auto& n : c->weapons[k].onlyTargetNames) {
				onlyAir |= n == "vtol";
				notAir |= n == "notair" || n == "surface" || n == "noweapon";
			}
			if (onlyAir && !flies) continue;
			if (flies && (notAir || w.type == WeaponType::Cannon)) continue;
			if ((w.name == "tank_light_laser_ammo" || w.name == "tank_heavy_armor_ammo") && Underwater(*e.def, e.planet, e.altitude)) continue;
			const double far = Length(Sub(Mul(e.dir, p.radius + e.altitude), at));
			if (far > w.range) continue;
			const double rank = (e.id == wanted ? -1e6 : 0.0) + far;
			if (rank >= bestAt || !VisibleTo(u.team, e)) continue;
			if (straight && !Sees(u, e, std::max(8.0, u.def->height * 0.7))) continue;
			best = &e;
			bestAt = rank;
		}
		if (best == nullptr) continue;
		PlanetTeam& t = teams[size_t(u.team)];
		if (t.energy < w.energyCost || t.metal < w.metalCost) continue;
		t.energy -= w.energyCost;
		t.metal -= w.metalCost;
		u.target = best->id;
		u.reload[k] = frame + std::max(1, int(w.reload * 30.0f));
		if (u.def->isImmobile || u.path.empty()) u.front = Tangent(Sub(best->dir, u.dir), u.dir);
		const double far = Length(Sub(Mul(best->dir, p.radius + best->altitude), at));
		PlanetShot s;
		s.planet = u.planet;
		s.weapon = index;
		s.team = u.team;
		s.owner = u.id;
		s.target = best->id;
		fired = true;
		s.from = u.dir;
		s.fromAltitude = u.altitude + u.def->height * 0.7;
		s.to = best->dir;
		s.toAltitude = groundAttack ? ground.altitude : best->altitude + std::max(4.0, best->def->height * 0.5);
		s.arrives = frame + (w.projectileSpeed > 0.1f ? std::min(300, int(far / w.projectileSpeed)) : 0) + 1;
		for (int n = 0; n < std::clamp(w.salvoSize * w.projectilesPerShot, 1, 40); ++n) {
			shots.push_back(s);
			shots.back().arrives += n * int(w.salvoDelay * 30.0f / std::max(1, w.projectilesPerShot));
		}
		events.push_back({PlanetEvent::Shot, frame, u.planet, u.id, index, s.to, s.toAltitude, double(s.arrives - frame), s.from, s.fromAltitude});
	}
	if (groundAttack && fired && u.orders.size() > 1) {
		u.orders.erase(u.orders.begin());
		u.path.clear(); u.routing = false;
	}
}

void PlanetSim::Damage(PlanetUnit& u, double amount, int) {
	if (u.dead || amount <= 0.0) return;
	u.health -= amount;
	if (u.health <= 0.0) Kill(u);
}

bool PlanetSim::SeesWreck(int viewer, const PlanetWreck& wreck) const {
	if (viewer == -1) return true;
	const auto& planet = planets[wreck.planet];
	return SeesPosition(viewer, wreck.planet, Mul(wreck.direction, planet.radius + planet.HeightAt(wreck.direction)),
	                    defs.featureDefs[wreck.feature].radius, false);
}

void PlanetSim::LeaveWreck(const PlanetUnit& unit) {
	if (unit.progress < 1 || unit.planet < 0 || unit.transitUntil >= 0 || defs.featureDefs.empty()) return;
	const auto* combat = defs.CombatOf(*unit.def);
	if (!combat || combat->corpse.empty()) return;
	const int feature = defs.FindFeatureDef(combat->corpse);
	if (feature >= 0) wrecks_.emplace(unit.id, PlanetWreck{unit.planet, feature, unit.dir, unit.front, 1});
}

void PlanetSim::UpdateWrecks() {
	for (auto it = wrecks_.begin(); it != wrecks_.end();) {
		const auto& [id, wreck] = *it;
		if (PlanetDestroyed(wreck.planet)) { it = wrecks_.erase(it); continue; }
		for (int viewer = 0; viewer < int(teams.size()); ++viewer)
			if (SeesWreck(viewer, wreck)) rememberedWrecks_[{viewer,id}] = wreck;
		++it;
	}
	for (auto it = rememberedWrecks_.begin(); it != rememberedWrecks_.end();) {
		const auto& [key, wreck] = *it;
		if (PlanetDestroyed(wreck.planet) || (!wrecks_.contains(key.second) && SeesWreck(key.first, wreck)))
			it = rememberedWrecks_.erase(it);
		else ++it;
	}
}

void PlanetSim::Kill(PlanetUnit& u) {
	if (u.dead) return;
	LeaveWreck(u);
	u.dead = true;
	if (u.passenger >= 0) {
		auto& cargo = units.at(u.passenger);
		SetDown(u, cargo, u.dir);
		if (!u.def->air.releaseHeld || !CanSetDown(u.planet, u, cargo, u.dir)) Kill(cargo);
	}
	events.push_back({PlanetEvent::Death, frame, u.planet, u.id, -1, u.dir, u.altitude, double(u.def->radius), {}, 0.0});
	if (u.progress >= 1.0) {
		PlanetTeam& t = teams[size_t(u.team)];
		t.metalStorage -= u.def->storage.metal;
		t.energyStorage -= u.def->storage.energy;
	}
	const CombatUnitDef* c = defs.CombatOf(*u.def);
	if (c != nullptr && c->deathExplosionDef >= 0 && u.progress >= 1.0) Explode(u.planet, u.dir, u.altitude, c->deathExplosionDef, u.team, u.id);
}

bool PlanetSim::Explode(int planet, const DVec3& at, double altitude, int weapon, int team, int owner) {
	const WeaponDef& w = defs.combat.weaponDefs[size_t(weapon)];
	Planet& p = planets[size_t(planet)];
	const DVec3 center = Mul(at, p.radius + altitude);
	const bool disintegrator = w.manualFire && w.type == WeaponType::DGun;
	const bool vanguard = w.name == "tank_heavy_armor_ammo";
	bool deflected = false;
	std::vector<std::pair<int, double>> hurt;
	for (auto& [id, e] : units) {
		if (e.dead || e.planet != planet || e.transitUntil >= 0 || (id == owner && w.noSelfDamage)) continue;
		if (vanguard && Allied(e.team, team)) continue;
		const double far = std::max(0.0, Length(Sub(Mul(e.dir, p.radius + e.altitude + e.def->height * 0.5), center)) - e.def->radius);
		if (far > w.damageAreaOfEffect) continue;
		const double edge = w.damageAreaOfEffect > 0.0f ? (w.damageAreaOfEffect - far) / (w.damageAreaOfEffect - far * std::min(0.999, double(w.edgeEffectiveness))) : 1.0;
		const CombatUnitDef* c = defs.CombatOf(*e.def);
		const int armor = c != nullptr ? c->armorType : 0;
		double damage = w.Damage(armor) * edge;
		if (vanguard) {
			const double inner = Vanguard.fullSplash * 8;
			const double factor = std::clamp((w.damageAreaOfEffect - far) / (w.damageAreaOfEffect - inner), 0.0, 1.0);
			damage = w.Damage(armor) * factor;
		}
		if (disintegrator && IsCommander(*e.def)) {
			damage = w.Damage(armor);
			deflected = true;
		} else if (disintegrator && (e.def->name == "armdecom" || e.def->name == "cordecom" || e.def->name == "legdecom")) {
			damage = w.Damage(0);
		}
		hurt.push_back({id, damage});
	}
	events.push_back({PlanetEvent::Hit, frame, planet, owner, weapon, at, altitude, double(w.damageAreaOfEffect), {}, 0.0});
	// the ground: Command's crater radius, a depth that grows with the damage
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
	return deflected;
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
	if (w.name == "fighter_ammo") {
		events.push_back({PlanetEvent::Hit,frame,s.planet,s.owner,s.weapon,at,altitude,w.damageAreaOfEffect,{},0});
		const auto point = Mul(at,planets[s.planet].radius+altitude);
		for (auto& [id,unit] : units) {
			if (unit.dead || unit.planet != s.planet || unit.transitUntil >= 0 || unit.orbitalLayer ||
			    unit.carrier >= 0 || !unit.def->IsAirUnit() || Allied(unit.team,s.team)) continue;
			const auto center = Mul(unit.dir,planets[s.planet].radius+unit.altitude+unit.def->height*0.5);
			if (Length(Sub(center,point)) <= unit.def->radius+w.damageAreaOfEffect)
				Damage(unit,id == s.target ? w.Damage(0) : Hummingbird.splashDamage,s.team);
		}
		return;
	}
	const bool deltaBullet = w.name == "base_commander_ammo_bullet";
	if (w.name == "tank_light_laser_ammo" || deltaBullet) {
		// Direct rounds strike one hull. The Delta bullet also accepts a seafloor target.
		const Planet& planet = planets[size_t(s.planet)];
		const DVec3 point = Mul(at, planet.radius + altitude);
		PlanetUnit* struck = nullptr;
		double nearest = 1e30;
		for (auto& [id, unit] : units) {
			if (unit.dead || unit.planet != s.planet || unit.transitUntil >= 0 || unit.carrier >= 0 ||
			    unit.orbitalLayer || unit.def->IsAirUnit() || (!deltaBullet && Underwater(*unit.def, unit.planet, unit.altitude))) continue;
			const double distance = Length(Sub(Mul(unit.dir, planet.radius + unit.altitude + unit.def->height * 0.5), point));
			if (distance > unit.def->radius || (distance >= nearest && id != s.target)) continue;
			struck = &unit;
			nearest = distance;
			if (id == s.target) break;
		}
		events.push_back({PlanetEvent::Hit, frame, s.planet, s.owner, s.weapon, at, altitude, 0, {}, 0});
		if (struck) Damage(*struck, w.Damage(0), s.team);
		return;
	}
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

void PlanetSim::Think(PlanetUnit& u, ConstructionRequests& requests) {
	if (u.progress < 1.0) return;
	if (u.def->isFactory) {
		Factory(u, requests);
		return;
	}
	const Planet& p = planets[size_t(u.planet)];
	if (u.orders.empty()) {
		u.path.clear();
		u.routing = false;
		return;
	}
	PlanetOrder& o = u.orders.front();
	const auto done = [&] { u.orders.erase(u.orders.begin()); u.path.clear(); u.routing = false; u.building = -1; };
	switch (o.kind) {
		case PlanetOrder::Stop: done(); break;
		case PlanetOrder::Move:
			if (ArcDistance(u.dir, o.at, p.radius) < 12.0 + u.def->xsize * 2.0 || (u.path.empty() && u.stuck == -1)) { u.stuck = 0; done(); break; }
			Walk(u, o.at, 8.0);
			break;
		case PlanetOrder::Patrol: {
			// Capture the origin on arrival, after any preceding move or interplanetary transfer.
			if (o.target == CAPTURE_PATROL_ORIGIN) {
				o.target = -1;
				const auto end = std::find_if(u.orders.begin(), u.orders.end(), [](const auto& next) { return next.kind != PlanetOrder::Patrol; });
				u.orders.insert(end, {PlanetOrder::Patrol, u.dir, PATROL_ORIGIN});
				break;
			}
			if (ArcDistance(u.dir, o.at, p.radius) < 12.0 + u.def->xsize * 2.0 || u.stuck == -1) {
				const PlanetOrder visited = o;
				u.stuck = 0;
				done();
				if (std::all_of(u.orders.begin(), u.orders.end(), [](const auto& next) { return next.kind == PlanetOrder::Patrol; }))
					u.orders.push_back(visited);
				break;
			}
			Walk(u, o.at, 8.0);
			break;
		}
		case PlanetOrder::Fight: {
			if (ArcDistance(u.dir, o.at, p.radius) < 40.0 || u.stuck == -1) { u.stuck = 0; done(); break; }
			// stops for what it can shoot at
			bool busy = false;
			const auto t = units.find(u.target);
			const CombatUnitDef* c = defs.CombatOf(*u.def);
			if (t != units.end() && !t->second.dead && t->second.transitUntil < 0 && t->second.planet == u.planet && c != nullptr && Length(Sub(Mul(t->second.dir, p.radius + t->second.altitude), Mul(u.dir, p.radius + u.altitude))) < c->maxWeaponRange * 0.95) busy = !u.def->IsAirUnit();
			if (busy) u.path.clear();
			else Walk(u, o.at, 30.0);
			break;
		}
		case PlanetOrder::Attack: {
			const auto t = units.find(o.target);
			if (t == units.end() || t->second.dead || t->second.transitUntil >= 0 || t->second.planet != u.planet || t->second.orbitalLayer || !VisibleTo(u.team, t->second)) { done(); break; }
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
				if (!BuildError(*def, u.planet, o.at, u.team).empty()) { done(); break; }
				const int made = Spawn(def->name, u.team, u.planet, o.at, false);
				if (made < 0) { done(); break; }
				u.building = made;
				const auto it = units.find(made);
				it->second.front = Tangent(Sub(u.dir, it->second.dir), it->second.dir);
				break;
			}
			u.front = Tangent(Sub(b->second.dir, u.dir), u.dir);
			RequestConstruction(u, b->second, requests);
			break;
		}
		case PlanetOrder::SpecialMove: {
			if (o.target < 0) o.target = u.orbitalLayer ? 0 : 1;
			const bool high = o.target == 1;
			const double base = std::max(Ground(u),p.water);
			const double height = high ? ORBITAL_HEIGHT : std::max(60.0,double(u.def->air.wantedHeight));
			const bool arrived = ArcDistance(u.dir,o.at,p.radius) <= 16.0;
			if (arrived) u.path.clear();
			else Walk(u,o.at,8);
			if (std::abs(u.altitude - base - height) <= 2.0) {
				u.orbitalLayer = high;
				if (arrived) done();
			}
			break;
		}
		case PlanetOrder::DisintegrateGround: {
			const int mount = DisintegratorMount(*u.def);
			if (mount < 0 || u.stuck == -1) { u.stuck = 0; done(); break; }
			const int weapon = defs.CombatOf(*u.def)->weapons[mount].def;
			const auto& w = defs.combat.weaponDefs[weapon];
			if (ArcDistance(u.dir,o.at,p.radius) > w.range) { Walk(u,o.at,w.range*0.85); break; }
			u.path.clear(); u.routing = false;
			auto& team = teams[u.team];
			if (frame < u.reload[mount] || team.energy < w.energyCost || team.metal < w.metalCost) break;
			team.energy -= w.energyCost; team.metal -= w.metalCost;
			u.reload[mount] = frame + std::max(1,int(w.reload*30));
			const DVec3 heading = Length(Sub(o.at,u.dir)) > 1e-9 ? Tangent(o.at,u.dir) : u.front;
			u.front = heading;
			float sine, cosine;
			SinCos(float(w.range/p.radius),sine,cosine);
			PlanetShot shot;
			shot.owner = u.id; shot.team = u.team; shot.planet = u.planet; shot.weapon = weapon;
			shot.from = u.dir; shot.to = Unit(Add(Mul(u.dir,cosine),Mul(heading,sine)));
			shot.fromAltitude = u.altitude; shot.toAltitude = std::max(p.water,p.HeightAt(shot.to));
			const int lifetime = int(std::ceil(w.range/w.projectileSpeed));
			shot.arrives = frame + lifetime;
			shots.push_back(shot);
			events.push_back({PlanetEvent::Shot,frame,u.planet,u.id,weapon,shot.to,shot.toAltitude,double(lifetime),shot.from,shot.fromAltitude});
			done();
			break;
		}
		case PlanetOrder::AttackGround: {
			const double range = GroundAttackRange(*u.def);
			if (u.stuck == -1 || range <= 0) { u.stuck = 0; done(); break; }
			if (ArcDistance(u.dir,o.at,p.radius) > range * 0.9) Walk(u,o.at,range * 0.75);
			else u.path.clear();
			break;
		}
		case PlanetOrder::Assist: {
			auto builder = units.find(o.target);
			if (builder == units.end() || builder->second.dead || builder->second.planet != u.planet ||
			    builder->second.carrier >= 0 || builder->second.transitUntil >= 0) { done(); break; }
			auto target = builder;
			if (builder->second.progress >= 1) {
				if (!builder->second.def->isBuilder) { done(); break; }
				const auto product = units.find(builder->second.building);
				if (product != units.end() && !product->second.dead && product->second.progress < 1) target = product;
			}
			const double reach = u.def->buildDistance + target->second.def->radius;
			if (ArcDistance(u.dir,target->second.dir,p.radius) > reach) Walk(u,target->second.dir,reach * 0.8);
			else {
				u.path.clear();
				if (target->second.progress < 1) RequestConstruction(u,target->second,requests);
				else if (u.orders.size() > 1) done();
			}
			break;
		}
		case PlanetOrder::ReclaimWreck: {
			auto found = wrecks_.find(o.target);
			if (found == wrecks_.end() || found->second.planet != u.planet || !SeesWreck(u.team, found->second)) { done(); break; }
			auto& wreck = found->second;
			const auto& feature = defs.featureDefs[wreck.feature];
			const double reach = u.def->buildDistance + feature.radius;
			if (ArcDistance(u.dir, wreck.direction, p.radius) > reach) {
				if (u.stuck == -1) { u.stuck = 0; done(); break; }
				Walk(u, wreck.direction, reach * 0.8);
				break;
			}
			u.path.clear();
			const double work = std::min(wreck.remaining, u.def->reclaimSpeed * STEP / std::max(1.0f, feature.reclaimTime));
			auto& team = teams[u.team];
			team.metal += work * feature.metal;
			team.energy += work * feature.energy;
			wreck.remaining -= work;
			if (wreck.remaining <= 0) { wrecks_.erase(found); done(); }
			break;
		}
		case PlanetOrder::Repair: {
			const auto t = units.find(o.target);
			if (t == units.end() || t->second.dead || t->second.transitUntil >= 0 || t->second.planet != u.planet || u.def->buildSpeed <= 0.0f || (t->second.progress >= 1.0 && t->second.health >= t->second.def->health)) { done(); break; }
			const double reach = u.def->buildDistance + t->second.def->radius;
			if (ArcDistance(u.dir, t->second.dir, p.radius) > reach) { Walk(u, t->second.dir, reach * 0.8); break; }
			u.path.clear();
			if (t->second.progress < 1.0) RequestConstruction(u, t->second, requests);
			else t->second.health = std::min(double(t->second.def->health), t->second.health + t->second.def->health * u.def->buildSpeed * STEP / std::max(1.0f, t->second.def->buildTime));
			break;
		}
		case PlanetOrder::LoadPassenger: {
			auto it = units.find(o.target);
			if (it == units.end() || !BoardingAvailable(u, it->second)) { done(); break; }
			auto& cargo = it->second;
			if (ArcDistance(u.dir, cargo.dir, p.radius) > 16) { Walk(u, cargo.dir, 8); break; }
			Board(u, cargo);
			done();
			break;
		}
		case PlanetOrder::BoardTransport: {
			auto ship = units.find(o.target);
			if (ship == units.end() || !BoardingAvailable(ship->second, u) || u.stuck == -1) {
				u.stuck = 0; done(); break;
			}
			if (ArcDistance(u.dir, ship->second.dir, p.radius) > 16) { Walk(u, ship->second.dir, 8); break; }
			done();
			Board(ship->second, u);
			break;
		}
		case PlanetOrder::UnloadPassenger: {
			if (u.orbitalLayer) { done(); break; }
			auto it = units.find(u.passenger);
			if (it == units.end()) { done(); break; }
			if (!CanSetDown(u.planet, u, it->second, o.at)) {
				events.push_back({PlanetEvent::UnloadBlocked, frame, u.planet, u.id, -1, o.at, 0, 0, {}, 0});
				done();
				break;
			}
			if (ArcDistance(u.dir, o.at, p.radius) > 16) { Walk(u, o.at, 8); break; }
			SetDown(u, it->second, o.at);
			done();
			break;
		}
		case PlanetOrder::OrbitalFlight:
			if (!LaunchFlight(u,o)) { u.orders.clear(); break; }
			done();
			break;
		case PlanetOrder::Transfer: {
			const PlanetGate& g = gates[size_t(o.target)];
			if (g.from != u.planet || DestructionFrame(g.to) >= 0) { u.orders.clear(); break; }
			if (ArcDistance(u.dir, Unit(g.entry), p.radius) > g.reach) {
				if (u.stuck == -1) { u.stuck = 0; u.orders.clear(); break; }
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
	}
}

// ---- the simple opponent ----

void PlanetSim::AddStartSite(int planet, DVec3 place) {
	if (frame == 0 && planet >= 0 && size_t(planet) < planets.size() && Dot(place, place) > 0)
		startSites_.emplace_back(planet, Unit(place));
}

bool PlanetSim::AiBuildNear(PlanetUnit& builder, const std::string& name) {
	const auto* def = defs.FindByName(name);
	if (!def || builder.progress < 1 || builder.carrier >= 0 || builder.transitUntil >= 0 ||
	    (!builder.orders.empty() && builder.orders.front().kind == PlanetOrder::Build)) return false;
	const auto east = Tangent({0,1,0}, builder.dir);
	const DVec3 north{builder.dir.y*east.z - builder.dir.z*east.y, builder.dir.z*east.x - builder.dir.x*east.z,
	                  builder.dir.x*east.y - builder.dir.y*east.x};
	for (int ring = 1; ring <= 12; ++ring) {
		for (const auto& offset : std::array<std::pair<int,int>,8>{{{1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,1},{1,-1},{-1,-1}}}) {
			const double scale = ring * 35.0 / planets[builder.planet].radius;
			const auto site = Unit(Add(builder.dir, Add(Mul(east, scale*offset.first), Mul(north, scale*offset.second))));
			if (BuildError(*def, builder.planet, site).empty() &&
			    Give(builder.team, builder.id, {PlanetOrder::Build, site, -1, def->id}).empty()) return true;
		}
	}
	return false;
}

// Public starting sites direct reconnaissance. Only a current optical contact authorizes a smash.
bool PlanetSim::PlanPlanetaryStrategy(PlanetUnit& com, const std::set<int>& commandWorlds, PlanetUnit* seen) {
	if (requiredThrust_.empty() || startSites_.empty() || winner != -1) return false;
	int moon = -1;
	for (const auto& [planet, power] : requiredThrust_)
		if (!commandWorlds.contains(planet) && DestructionFrame(planet) < 0) { moon = planet; break; }
	if (moon < 0) return false;
	const bool cor = com.def->name == "corcom";
	if (!cor && com.def->name != "armcom") return false;
	const std::string prefix = cor ? "cor" : "arm";
	const std::string transport = cor ? "corvalk" : "armatlas";
	std::map<std::string, PlanetUnit*> first;
	std::map<std::string,int> count;
	int engines = 0;
	PlanetUnit* engine = nullptr;
	for (auto& [id,u] : units) {
		if (u.team != com.team || u.dead) continue;
		first.try_emplace(u.def->name, &u);
		++count[u.def->name];
		if (u.planet == moon && u.def->name == "delta_v_engine") {
			++engines;
			if (u.progress >= 1) engine = &u;
		}
	}
	const auto get = [&](const std::string& name) -> PlanetUnit* {
		auto it = first.find(name);
		return it == first.end() || it->second->progress < 1 ? nullptr : it->second;
	};
	const auto produce = [&](const std::string& factory, const std::string& product) {
		auto* lab = get(factory);
		if (lab && !count[product] && lab->building < 0 && lab->queue.empty())
			Queue(com.team, lab->id, product);
	};
	// Pay for the economy and the entire production chain with normal build and queue orders.
	if (count[prefix+"mex"] < 3 && AiBuildNear(com, prefix+"mex")) return true;
	if (count[prefix+"solar"] < 3 && AiBuildNear(com, prefix+"solar")) return true;
	if (!count[prefix+"lab"]) AiBuildNear(com, prefix+"lab");
	else if (!count[prefix+"ap"]) AiBuildNear(com, prefix+"ap");
	produce(prefix+"lab", prefix+"ck");
	produce(prefix+"ap", transport);
	auto* basic = get(prefix+"ck");
	if (basic && !count[prefix+"alab"]) AiBuildNear(*basic, prefix+"alab");
	produce(prefix+"alab", prefix+"ack");
	auto* engineer = get(prefix+"ack");
	auto* ship = get(transport);
	if (!engineer || !ship) return true;
	if (!count[prefix+"moho"] && engineer->planet == com.planet && AiBuildNear(*engineer, prefix+"moho")) return true;
	if (engineer->planet == com.planet && !engineer->orders.empty() && engineer->orders.front().kind == PlanetOrder::Build) return true;
	if (ship->transitUntil >= 0) return true;
	if (engineer->planet == moon && engineer->carrier < 0) {
		if (engines < RequiredThrust(moon) || (engine && ThrustController(moon) != com.team &&
		    engineer->orders.empty()))
			AiBuildNear(*engineer, "delta_v_engine");
		if (engine && seen && !commandWorlds.contains(seen->planet) && seen->planet != moon &&
		    SmashTarget(moon) < 0) OrderPlanetSmash(com.team, engine->id, seen->planet);
		if (seen || !ship->orders.empty()) return true;
		for (const auto& [planet, site] : startSites_) {
			if (commandWorlds.contains(planet) || planet == moon || DestructionFrame(planet) >= 0) continue;
			if (ship->planet != planet || ArcDistance(ship->dir, site, planets[planet].radius) > 32)
				GiveWorldOrder(com.team, ship->id, planet, {PlanetOrder::Move, site});
			break;
		}
	} else if (ship->passenger == engineer->id && ship->orders.empty()) {
		// Prefer the surveyed gate landing, then look for available, traversable ground.
		DVec3 landing = {0,1,0};
		for (const auto& gate : gates) if (gate.to == moon) { landing = Unit(gate.exit); break; }
		for (int attempt = 0; attempt < 64; ++attempt) {
			if (GiveWorldOrder(com.team, ship->id, moon, {PlanetOrder::UnloadPassenger, landing}).empty()) break;
			landing = Unit({double(int(Random()%2001)-1000),double(int(Random()%2001)-1000),double(int(Random()%2001)-1000)});
		}
	} else if (ship->passenger < 0 && engineer->carrier < 0 && ship->planet == engineer->planet &&
	           (ship->orders.empty() || ship->orders.front().kind != PlanetOrder::LoadPassenger)) {
		Give(com.team, ship->id, {PlanetOrder::LoadPassenger, {}, engineer->id});
	}
	return true;
}

void PlanetSim::Ai(int team) {
	std::vector<PlanetUnit*> silos, engines;
	std::set<int> commandWorlds;
	PlanetUnit* commander = nullptr;
	PlanetUnit* foe = nullptr;
	bool spottedCommander = false;
	std::vector<PlanetUnit*> army, labs;
	int mexes = 0, power = 0, guns = 0;
	for (auto& [id, u] : units) {
		if (u.dead || u.carrier >= 0) continue;
		const CombatUnitDef* c = defs.CombatOf(*u.def);
		const bool leads = c != nullptr && c->HasCategory("commander");
		const bool com = leads || IsCommander(*u.def);
		if (u.team != team) {
			if (Allied(team,u.team)) continue;
			if (!spottedCommander && (com || foe == nullptr) && u.transitUntil < 0 &&
			    !teams[size_t(u.team)].lost && VisibleTo(team, u)) {
				foe = &u;
				spottedCommander = com;
			}
			continue;
		}
		if (u.progress >= 1 && u.transitUntil < 0 && StrategicMount(*u.def) >= 0) silos.push_back(&u);
		if (u.def->name == "delta_v_engine" && u.progress >= 1) engines.push_back(&u);
		if (com) { commander = &u; commandWorlds.insert(u.planet); }
		else if (u.def->RequiresMetalSite()) ++mexes;
		else if (u.def->windGenerator.energy > 0.0f || u.def->upkeep.energy < 0.0f || u.def->name == "energy_plant" || u.def->name == "energy_plant_adv") ++power;
		else if (u.def->isFactory) labs.push_back(&u);
		else if (u.def->isImmobile && c != nullptr && !c->weapons.empty()) ++guns;
		else if (!u.def->isImmobile && u.progress >= 1.0 && u.transitUntil < 0 && c != nullptr && !c->weapons.empty()) army.push_back(&u);
	}
	if (commander == nullptr || commander->transitUntil >= 0) return;
	// A visible Worldbreaker charge or an active collision course gives the commander time to leave.
	std::set<int> threatened;
	for (const auto& [id, device] : worldbreakers_) {
		const auto found = units.find(id);
		if (found != units.end() && VisibleTo(team, found->second)) threatened.insert(device.planet);
	}
	for (const auto& [planet, course] : courses_) if (course.target >= 0) {
		threatened.insert(planet);
		threatened.insert(course.target);
	}
	if (threatened.contains(commander->planet)) {
		for (size_t i = 0; i < gates.size(); ++i) {
			const auto& gate = gates[i];
			if (gate.from != commander->planet || threatened.contains(gate.to) || DestructionFrame(gate.to) >= 0) continue;
			if (commander->orders.empty() || commander->orders.front().kind != PlanetOrder::Transfer ||
			    commander->orders.front().target != int(i))
				Give(team, commander->id, {PlanetOrder::Transfer, gate.entry, int(i)});
			return;
		}
	}
	if (spottedCommander && !commandWorlds.contains(foe->planet)) {
		for (auto* engine : engines)
			if (!commandWorlds.contains(engine->planet) && OrderPlanetSmash(team, engine->id, foe->planet).empty()) break;
	}
	for (auto* silo : silos) {
		if (silo->stockpileReady == 0 && silo->stockpileQueued == 0 && !PlanetSilo(silo->def->name)) QueueMissile(team, silo->id);
		if (silo->stockpileReady > 0 && foe != nullptr) {
			const auto& mount = defs.CombatOf(*silo->def)->weapons[StrategicMount(*silo->def)];
			if (!defs.combat.weaponDefs[mount.def].interceptor) LaunchMissile(team, silo->id, foe->planet, foe->dir);
		}
	}
	if (PlanPlanetaryStrategy(*commander, commandWorlds, spottedCommander ? foe : nullptr)) return;
	const bool cor = commander->def->name[0] == 'c';
	if (commander->orders.empty()) {
		const Planet& p = planets[size_t(commander->planet)];
		const std::string side = cor ? "cor" : "arm";
		const std::string lab = side + "lab";
		const bool metal = mexes < 4 && commander->stuck != -2;
		const bool distantSurfaceOpponent = planets.size() == 1 && startSites_.size() >= 2;
		const std::string airPlant = side + "ap";
		std::string what;
		if (IsImperialCommander(commander->def->name)) {
			if (metal && mexes < 1) what = "metal_extractor";
			else if (power < 1) what = "energy_plant";
			else if (labs.empty()) what = "vehicle_factory";
			else if (metal) what = "metal_extractor";
		} else if (metal && mexes < (distantSurfaceOpponent ? 1 : 2)) what = side + "mex";
		else if (power < 2) what = side + "solar";
		else if (labs.empty()) what = lab;
		else if (distantSurfaceOpponent && std::none_of(labs.begin(), labs.end(), [&](auto* l) { return l->def->name == airPlant; })) what = airPlant;
		else if (metal) what = side + "mex";
		else if (power < 8) what = side + "solar";
		else if (guns < 3) what = side + "llt";
		const UnitDef* def = defs.FindByName(what);
		if (def != nullptr) {
			DVec3 best;
			double bestAt = 1e30;
			for (int tries = 0; tries < (def->RequiresMetalSite() ? 160 : (distantSurfaceOpponent ? 80 : 24)); ++tries) {
				const double a = (Random() % 2001) / 1000.0 - 1.0, b = (Random() % 2001) / 1000.0 - 1.0;
				const double far = def->RequiresMetalSite() ? 700.0 : (distantSurfaceOpponent && tries >= 24 ? 1100.0 : 260.0);
				const DVec3 side1 = Tangent({0.31, 0.7, 0.2}, commander->dir);
				const DVec3 side2{commander->dir.y * side1.z - commander->dir.z * side1.y, commander->dir.z * side1.x - commander->dir.x * side1.z, commander->dir.x * side1.y - commander->dir.y * side1.x};
				DVec3 at = Unit(Add(commander->dir, Add(Mul(side1, a * far / p.radius), Mul(side2, b * far / p.radius))));
				if (!BuildError(*def, commander->planet, at).empty()) continue;
				double rank = ArcDistance(at, commander->dir, p.radius) + 80.0;
				if (def->RequiresMetalSite()) rank -= p.MetalAround(at, extractorRadius) * 0.05;
				if (rank < bestAt) { bestAt = rank; best = at; }
			}
			// Sparse metal maps can place the first deposit beyond the local sampling radius.
			// Metal is public map data. Inspect marked cells and take the nearest open site.
			if (distantSurfaceOpponent && bestAt == 1e30 && def->RequiresMetalSite()) {
				const int width = p.n / 2;
				for (int face = 0; face < 6; ++face) {
					for (size_t k = 0; k < p.metal[face].size(); ++k) {
						if (!p.metal[face][k]) continue;
						const DVec3 at = p.Direction(face, 2 * (k % width) + 1, 2 * (k / width) + 1);
						const double distance = ArcDistance(commander->dir, at, p.radius);
						if (distance > 1800 || distance >= bestAt || !BuildError(*def, commander->planet, at).empty()) continue;
						bestAt = distance;
						best = at;
					}
				}
			}
			if (bestAt < 1e30) Give(team, commander->id, {PlanetOrder::Build, best, -1, def->id});
			else if (def->RequiresMetalSite()) commander->stuck = -2;      // none left within reach
		}
	}
	for (PlanetUnit* factory : labs) {
		if (factory->progress < 1 || !factory->queue.empty() || factory->building >= 0) continue;
		const auto& name = factory->def->name;
		if (name == "air_factory")
			Queue(team, factory->id, "fighter", 1);
		else if (PlanetFactory(name))
			Queue(team, factory->id, "tank_light_laser", 5);
		else if (name == "armap" || name == "corap")
			Queue(team, factory->id, name == "armap" ? "armthund" : "corshad");
		else
			Queue(team, factory->id, name.starts_with("cor") ? "corak" : "armpw", 5);
	}
	// Attack a confirmed contact at its observed position. The order survives lost sight.
	// While searching, keep a scout on the surface and dispatch assembled waves through gates.
	const int waiting = int(std::count_if(army.begin(), army.end(), [](const auto* unit) {
		return unit->orders.empty();
	}));
	const bool waveReady = waiting >= std::min(6 + frame / 1200, 24);
	for (auto* unit : army) {
		if (foe != nullptr) {
			const auto& orders = unit->orders;
			if (!orders.empty() && orders.back().kind == PlanetOrder::Fight &&
			    Dot(orders.back().at, foe->dir) > 0.9999 && (unit->planet == foe->planet || orders.size() > 1)) continue;
			GiveWorldOrder(team, unit->id, foe->planet, {PlanetOrder::Fight, foe->dir});
			continue;
		}
		if (!unit->orders.empty()) continue;
		const auto exit = std::find_if(gates.begin(), gates.end(), [&](const auto& gate) {
			return gate.from == unit->planet && gate.to != unit->planet && DestructionFrame(gate.to) < 0;
		});
		if (waveReady && exit != gates.end()) {
			GiveWorldOrder(team, unit->id, exit->to, {PlanetOrder::Fight, exit->exit});
		} else if (planets.size() == 1 && (waveReady || unit->def->IsAirUnit() || unit == army.front())) {
			// Landing zones are published with the map. A patrol can scout them even
			// when no hostile unit has ever been seen.
			const auto scoutSite = std::max_element(startSites_.begin(), startSites_.end(), [&](const auto& a, const auto& b) {
				return Dot(commander->dir, a.second) > Dot(commander->dir, b.second);
			});
			if (scoutSite != startSites_.end()) {
				const auto site = scoutSite->second;
				const DVec3 sample{double(int(Random() % 2001) - 1000), double(int(Random() % 2001) - 1000),
				                   double(int(Random() % 2001) - 1000)};
				const auto destination = Advance(site, Tangent(sample, site), (Random() % 1500) / planets.front().radius);
				Give(team, unit->id, {PlanetOrder::Fight, destination});
				continue;
			}
		}
		if (unit->orders.empty() && (unit == army.front() || unit->id % 5 == 0)) {
			const DVec3 sample{double(int(Random() % 2001) - 1000), double(int(Random() % 2001) - 1000),
			                   double(int(Random() % 2001) - 1000)};
			const auto heading = Tangent(sample, unit->dir);
			const double stride = 2 * unit->def->sightDistance / planets[unit->planet].radius;
			Give(team, unit->id, {PlanetOrder::Fight, Advance(unit->dir, heading, stride)});
		}
	}
}

bool PlanetSim::SetEradicationRules(int rules) {
	if (frame != 0 || rules < 0 || rules > 15 || (rules != 0 && !(rules & Enabled))) return false;
	eradicationRules_ = rules;
	return true;
}

bool PlanetSim::CountsForSurvival(const PlanetUnit& unit) const {
	const auto& def = *unit.def;
	if (unit.dead || (eradicationRules_ && unit.progress < 1)) return false;
	if (IsCommander(def)) return true;
	if ((eradicationRules_ & Factories) && def.isFactory) return true;
	const bool support = def.name.starts_with("armdecom") || def.name.starts_with("cordecom") || def.name.starts_with("legdecom");
	if (support) return eradicationRules_ & SupportCommanders;
	return (eradicationRules_ & Fabricators) && def.isBuilder && !def.isFactory && !def.buildOptionNames.empty();
}

bool PlanetSim::SetAlliance(int first, int second) {
	if (frame != 0 || first == second || size_t(first) >= teams.size() || size_t(second) >= teams.size()) return false;
	allies_.insert(std::minmax(first,second));
	return true;
}

bool PlanetSim::Allied(int first, int second) const {
	return first == second || (!allies_.empty() && allies_.contains(std::minmax(first,second)));
}

bool PlanetSim::HasWon(int team) const {
	if (winner < 0 || size_t(team) >= teams.size()) return false;
	for (size_t rival=0; rival<teams.size(); ++rival)
		if (!teams[rival].lost && !Allied(team,int(rival))) return false;
	return true;
}

void PlanetSim::CheckWinner() {
	if (winner != -1 || teams.size() < 2) return;
	std::vector<bool> alive(teams.size()), survivesImpact(teams.size());
	for (const auto& [id, u] : units) {
		if (!CountsForSurvival(u)) continue;
		alive[u.team] = true;
		const auto carrier = units.find(u.carrier);
		if (u.impactDeathFrame < 0 && (carrier == units.end() || carrier->second.impactDeathFrame < 0))
			survivesImpact[u.team] = true;
	}
	std::vector<int> remaining;
	for (size_t t = 0; t < teams.size(); ++t) {
		if (!alive[t] && !teams[t].lost) {
			teams[t].lost = true;
			events.push_back({PlanetEvent::TeamLost, frame, 0, int(t), -1, {}, 0.0, 0.0, {}, 0.0});
			for (auto& [id, u] : units) if (u.team == int(t)) { u.dead = true; }
		}
		if (!teams[t].lost) remaining.push_back(int(t));
	}
	const bool decided = std::all_of(remaining.begin(), remaining.end(), [&](int team) {
		return survivesImpact[team] && std::all_of(remaining.begin(),remaining.end(),[&](int other){ return Allied(team,other); });
	});
	if (decided) {
		winner = remaining.empty() ? -2 : remaining.front();
		events.push_back({PlanetEvent::GameOver, frame, 0, winner, -1, {}, 0.0, 0.0, {}, 0.0});
	}
}

void PlanetSim::Step() {
	events.clear();
	++frame;
	AdvanceSmashCourses();
	UpdatePlanetContacts();
	Economy();
	for (size_t t = 0; t < teams.size(); ++t)
		if (teams[t].ai && !teams[t].lost && (frame + int(t) * 7) % 30 == 0) Ai(int(t));
	// arrivals from another planet
	for (auto& [id, u] : units) {
		if (u.dead || u.transitUntil < 0) continue;
		if (u.flight.Active()) {
			const auto& flight = u.flight;
			u.planet = flight.PlanetAt(frame);
			if (u.planet == flight.to && PlanetDestroyed(u.planet)) { RemoveImpactUnit(u); continue; }
			if (frame < flight.land) continue;
			u.dir = flight.destination;
			u.front = Tangent(u.front,u.dir);
			u.altitude = Ground(u) + (u.orbitalLayer ? ORBITAL_HEIGHT : 80);
			u.flight = {};
			u.transitUntil = -1;
			events.push_back({PlanetEvent::Arrived, frame, u.planet, u.id, -1, u.dir, u.altitude, 0, {}, 0});
			continue;
		}
		if (frame < u.transitUntil) continue;
		const PlanetGate& g = gates[size_t(u.transitGate)];
		u.planet = g.to;
		if (PlanetDestroyed(g.to)) { RemoveImpactUnit(u); continue; }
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
	for (const auto& [id, u] : units) if (!u.dead && u.carrier < 0 && u.transitUntil < 0) ids.push_back(id);
	ConstructionRequests construction;
	for (int id : ids) {
		auto& unit = units.at(id);
		if (unit.carrier >= 0) continue;
		if (unit.stockpileQueued > 0) Stockpile(unit);
		if (const auto* silo = PlanetSilo(unit.def->name); silo && !unit.dead && unit.progress >= 1) {
			if (unit.ammunitionCooldown > 0) --unit.ammunitionCooldown;
			else if (unit.stockpileReady < silo->capacity) {
				auto& request = construction[id];
				request.ammunition = true;
				request.metalCost = silo->ammoMetal;
				request.energyCost = double(silo->ammoMetal) * silo->energyPerSecond / silo->metalPerSecond;
				request.part = std::min(1.0 - unit.ammunitionProgress, silo->metalPerSecond * STEP / silo->ammoMetal);
			}
		}
		Think(unit, construction);
	}
	SettleConstruction(construction);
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
		const PlanetRoute route = p.FindRouteFast(from, to, rules, CacheOf(u.planet, *u.def));
		u.routing = false;
		++k;
		if (!route.found) {
			u.path.clear();
			u.stuck = -1;                                          // there is no way
			continue;
		}
		// every third ground point, the deck points, and the end
		u.path.clear();
		u.decks.clear();
		for (size_t n = 1; n < route.points.size(); ++n) {
			const bool deck = route.decks[n] > -1e29, near = deck || (n + 1 < route.points.size() && route.decks[n + 1] > -1e29) || route.decks[n - 1] > -1e29;
			if (near || n % 3 == 0) { u.path.push_back(route.points[n]); u.decks.push_back(route.decks[n]); }
		}
		u.path.push_back(to);
		u.decks.push_back(-1e30);
		u.pathAt = 0;
	}
	for (int id : ids) {
		PlanetUnit& u = units.at(id);
		if (!u.dead && u.carrier < 0 && u.transitUntil < 0 && !u.def->isImmobile && u.progress >= 1.0) FollowPath(u);
		else if (!u.dead && u.def->isImmobile) u.altitude = Ground(u);
	}
	if (frame % 2 == 0) Separate();
	for (int id : ids) {
		PlanetUnit& u = units.at(id);
		if (!u.dead && u.carrier < 0 && u.transitUntil < 0) Weapons(u);
	}
	std::vector<PlanetShot> landing;
	for (size_t k = 0; k < shots.size();) {
		const auto& w = defs.combat.weaponDefs[shots[k].weapon];
		if (w.manualFire && w.type == WeaponType::DGun) {
			if (AdvanceDisintegrator(shots[k])) shots.erase(shots.begin() + long(k));
			else ++k;
			continue;
		}
		const bool intercepted = InterceptMissile(shots[k]);
		if (intercepted || shots[k].arrives <= frame) {
			if (!intercepted) landing.push_back(shots[k]);
			shots.erase(shots.begin() + long(k));
		} else {
			++k;
		}
	}
	for (const PlanetShot& s : landing) Land(s);
	for (auto& team : teams) {
		team.metal = std::min(team.metal, team.metalStorage);
		team.energy = std::min(team.energy, team.energyStorage);
	}
	CheckWinner();
	UpdateSightings();
	UpdateWrecks();
	UpdateTerrainVision(true);
	for (auto it = units.begin(); it != units.end();) it = it->second.dead ? units.erase(it) : std::next(it);
}

bool PlanetSim::SetRequiredThrust(int planet, int power) {
	if (frame != 0 || !orbits_.contains(planet) || power <= 0) return false;
	requiredThrust_[planet] = power;
	return true;
}

int PlanetSim::RequiredThrust(int planet) const {
	auto it = requiredThrust_.find(planet);
	return it == requiredThrust_.end() ? 0 : it->second;
}

int PlanetSim::ThrustController(int planet) const {
	const int required = RequiredThrust(planet);
	if (!required || teams.empty() || DestructionFrame(planet) >= 0) return -1;
	std::vector<int> power(teams.size(), 0);
	for (const auto& [id, u] : units)
		if (u.planet == planet && !u.dead && u.progress >= 1 && u.def->name == "delta_v_engine") ++power[u.team];
	const int leader = int(std::max_element(power.begin(), power.end()) - power.begin());
	if (power[leader] < required) return -1;
	for (size_t t = 0; t < power.size(); ++t)
		if (!Allied(int(t),leader) && power[leader] - power[t] < required) return -1;
	return leader;
}

int PlanetSim::SmashTarget(int planet) const {
	const auto it = courses_.find(planet);
	return it == courses_.end() ? -1 : it->second.target;
}

const char* PlanetSim::SmashPhase(int planet) const {
	const auto it = courses_.find(planet);
	if (it == courses_.end() || it->second.target < 0) return "idle";
	switch (it->second.arc.stage) {
	case TransferStage::FinalGuidance:
	case TransferStage::PoweredGuidance: return "approach";
	case TransferStage::Escape: return "escape";
	case TransferStage::StellarTransfer: return "stellar transfer";
	case TransferStage::StellarParking: return "stellar parking";
	case TransferStage::TargetTransfer: return "target transfer";
	default: break;
	}
	const auto& departure = it->second.departure;
	if (departure.orderFrame < 0) return "approach";
	return frame < departure.parkingFrame ? "departure" : "parking";
}

bool PlanetSim::PlanDeparture(int planet, int at, CommandEngineDeparture& plan) const {
	const auto& orbit = orbits_.at(planet);
	if (orbit.parent < 0) return false;
	// Stock parking clears the parent surface by 500 PA units. Command terrain bundles
	// can carry larger moons, whose own surface must also clear the parent.
	const double clearance = std::max(4000.0,planets[planet].radius+8.0);
	return plan.Plan(orbit,planets[orbit.parent].radius+clearance,at);
}

std::string PlanetSim::OrderPlanetSmash(int team, int engine, int destination) {
	const auto found = units.find(engine);
	if (winner != -1 || found == units.end() || found->second.dead || found->second.team != team ||
	    found->second.progress < 1 || found->second.def->name != "delta_v_engine") return "select a finished Halley";
	const int source = found->second.planet;
	if (destination == -1) {
		auto course = courses_.find(source);
		if (course == courses_.end() || course->second.target < 0 || course->second.team != team ||
		    DestructionFrame(source) >= 0) return "no active course to cancel";
		course->second.target = -1;
		course->second.departure = {};
		course->second.arc = {};
		course->second.velocity = {};
		return "";
	}
	if (source == destination || !orbits_.contains(destination) || DestructionFrame(destination) >= 0 || SmashTarget(destination) >= 0)
		return "select another intact planet";
	if (ThrustController(source) != team) return "insufficient uncontested planetary thrust";
	if (SmashTarget(source) >= 0) return "planet already has a target";
	DVec3 engines{};
	for (const auto& [id, u] : units)
		if (u.planet == source && u.team == team && !u.dead && u.progress >= 1 && u.def->name == "delta_v_engine")
			engines = Add(engines, Mul(u.dir, planets[source].radius + u.altitude));
	const auto position = PlanetCenter(source);
	const auto velocity = courses_.contains(source) ? DVec3{} :
		Sub(position, PlanetCenterAt(source,std::max(0, frame-1)));
	SmashCourse ordered{team, destination, position, velocity, Mul(Unit(engines), -1)};
	const auto& sourceOrbit = orbits_.at(source);
	if (!courses_.contains(source) && sourceOrbit.mass > 0 && orbits_.at(destination).mass > 0 &&
	    sourceOrbit.parent != destination) {
		CommandEngineDeparture departure;
		if (DestructionFrame(sourceOrbit.parent) < 0 && PlanDeparture(source,frame,departure)) ordered.departure = departure;
		else if (sourceOrbit.parent < 0 && sourceOrbit.periodFrames > 0 && frame <= std::numeric_limits<int>::max()-3) {
			// Like a moon departure, a direct stellar transfer begins at the first
			// stock position tick after the order, using the unpowered launch position.
			const auto radial = Sub(sourceOrbit.Center(frame+3), sourceOrbit.focus);
			if (ordered.arc.Begin(TransferStage::StellarTransfer,radial,
			                  Cross(Sub(sourceOrbit.initial,sourceOrbit.focus),sourceOrbit.tangent),
			                  STELLAR_PARKING_RADIUS,sourceOrbit,frame))
				ordered.arc.firstMean -= 3 * ordered.arc.rate;
		}
	}
	courses_[source] = ordered;
	return "";
}

void PlanetSim::AdvanceSmashCourses() {
	// Sample all targets before moving any body so simultaneous orders are independent of planet ID.
	std::map<int, DVec3> targets;
	if (courses_.empty()) return;
	for (const auto& [planet, orbit] : orbits_) targets.emplace(planet,PlanetCenter(planet));
	for (auto& [planet, course] : courses_) {
		if (course.target < 0 || DestructionFrame(planet) >= 0) continue;
		if (DestructionFrame(course.target) >= 0 || ThrustController(planet) != course.team) {
			course.target = -1;
			course.departure = {};
			course.arc = {};
			course.velocity = {};
			continue;
		}
		if (AdvanceTransfer(planet,course,targets)) continue;
		const DVec3 delta = Sub(targets.at(course.target), course.position);
		if (Length(delta) == 0) continue;
		const DVec3 heading = Unit(delta);
		// Turn the planet's thrust axis towards its target at the smash order's pi/4 rad/s.
		constexpr double cosTurn = 0.9996573249755573, sinTurn = 0.02617694830787315; // pi/120
		if (Dot(course.thrustDirection, heading) >= cosTurn) course.thrustDirection = heading;
		else course.thrustDirection = Unit(Add(Mul(course.thrustDirection, cosTurn),
		                                      Mul(Tangent(heading, course.thrustDirection), sinTurn)));
		const double speed = std::min(Length(course.velocity) + 5.0, 3000.0);
		course.velocity = Mul(Add(Mul(heading, 0.3), Mul(course.thrustDirection, 0.7)), speed);
		course.position = Add(course.position, course.velocity);
	}
}

bool PlanetSim::AdvanceTransfer(int planet, SmashCourse& course, const std::map<int,DVec3>& centers) {
	auto& departure = course.departure;
	auto& arc = course.arc;
	if (departure.orderFrame < 0 && arc.stage == TransferStage::None) return false;
	const auto& source = orbits_.at(planet);
	const auto& primary = source.parent < 0 ? source : orbits_.at(source.parent);
	const auto star = primary.parent < 0 ? primary.focus : Add(centers.at(primary.parent),primary.focus);
	const auto well = source.parent < 0 ? star : Add(centers.at(source.parent),source.focus);
	const bool stockClock = source.exactPeriodFrames > 0;
	const auto startPosition = course.position;
	auto move = [&](DVec3 position) {
		course.velocity = Sub(position,startPosition);
		course.position = position;
	};
	if (source.parent < 0 && arc.stage == TransferStage::StellarTransfer && frame-arc.start <= 3) {
		move(source.Center(frame));
		return true;
	}
	if (arc.stage == TransferStage::PoweredGuidance) {
		// Stock steers every 100 ms. Advance its chosen displacement in three
		// equal steps so contact and saves still use the 30 Hz simulation clock.
		if ((frame - arc.start - 1) % 3 == 0) {
			const auto aim = Unit(Sub(centers.at(course.target), course.position));
			const double speed = std::min(3000.0 * 8 / 3, Length(course.velocity) + 5.0 * 8 / 3);
			course.velocity = Mul(Add(Mul(aim, 0.3), Mul(course.thrustDirection, 0.7)), speed);
			const auto heading = Unit(course.velocity);
			constexpr double cosTurn = 0.9980267284282716, sinTurn = 0.06279051952931337;
			if (Dot(heading, course.thrustDirection) >= cosTurn) course.thrustDirection = heading;
			else course.thrustDirection = Unit(Add(Mul(course.thrustDirection, cosTurn),
			                                      Mul(Tangent(heading, course.thrustDirection), sinTurn)));
		}
		course.position = Add(course.position, course.velocity);
		return true;
	}
	if (arc.stage == TransferStage::FinalGuidance) {
		const auto delta = Sub(centers.at(course.target),course.position);
		if (Length(delta) <= 0) return true;
		const auto aim = Unit(delta);
		const double incoming = Length(course.velocity);
		const auto heading = incoming > 0 ? Unit(Add(Mul(Unit(course.velocity),0.9),Mul(aim,0.1))) : aim;
		// Stock terminal velocity ramps by 500 PA units/s each second after guidance takes over.
		const double speed = std::max(incoming,1000*8.0/30) + 500*8.0/(30*30);
		move(Add(course.position,Mul(heading,speed)));
		return true;
	}
	if (departure.orderFrame >= 0) {
		if (DestructionFrame(source.parent) >= 0) { departure = {}; return false; }
		const auto local = Sub(departure.Position(source,frame),source.focus);
		move(Add(well,local));
		const int parked = frame-departure.parkingFrame;
		if (parked < 3 || parked % 3 != 0) return true;
		const auto outward = Sub(well,star);
		const auto previous = Sub(departure.Position(source,frame-3),source.focus);
		if (!departure.OutwardCrossing(previous,local,outward) && parked*departure.parkingRate < 6.283185307179586) return true;
		if (arc.Begin(TransferStage::Escape,local,departure.normal,
		          GravityWellRadius(Length(outward),primary.mass),source,frame)) {
			arc.AlignAtEntry(local,outward);
			if (stockClock) move(Add(well,arc.Facing(outward).CenterAtMeanAnomaly(arc.firstMean)));
		}
		departure = {};
		return true;
	}
	const bool escaping = arc.stage == TransferStage::Escape;
	if (escaping && DestructionFrame(source.parent) >= 0) { arc = {}; return false; }
	const auto target = centers.at(course.target);
	const auto outward = Sub(well,star);
	const auto targetRadial = Sub(target,star);
	const double distance = Length(targetRadial);
	const double destinationRadius = distance-GravityWellRadius(distance,orbits_.at(course.target).mass);
	// Orbital phase uses the last celestial update's geometry. Radius and
	// surface contact use the moving wells at the current update.
	auto phaseOutward = outward;
	auto phaseTarget = targetRadial;
	double phaseRadius = destinationRadius;
	if (stockClock) {
		const int previous = std::max(arc.start, frame-3);
		const auto origin = primary.parent < 0 ? primary.focus : Add(PlanetCenterAt(primary.parent,previous),primary.focus);
		if (source.parent >= 0) phaseOutward = Sub(Add(PlanetCenterAt(source.parent,previous),source.focus),origin);
		phaseTarget = Sub(PlanetCenterAt(course.target,previous),origin);
		const double r = Length(phaseTarget);
		phaseRadius = r-GravityWellRadius(r,orbits_.at(course.target).mass);
	}
	auto shape = arc.shape;
	double mean = arc.firstMean+(frame-arc.start)*arc.rate;
	if (escaping) shape = arc.Facing(phaseOutward);
	else if (arc.stage == TransferStage::StellarTransfer && source.parent >= 0) shape = arc.Facing(Mul(phaseOutward,-1));
	else if (arc.stage == TransferStage::TargetTransfer) {
		shape = arc.Facing(Mul(phaseTarget,-1));
		const double peri = Length(shape.initial);
		const double ratio = (2*peri/(1-shape.eccentricity))/(peri+phaseRadius);
		mean *= ratio*std::sqrt(ratio);
	}
	auto local = shape.CenterAtMeanAnomaly(mean);
	if (arc.stage == TransferStage::TargetTransfer) {
		// The planned ellipse supplies the angle. The moving target changes the radius
		// at that angle, as well as the orbital clock above.
		const auto direction = Unit(local);
		const double peri = Length(shape.initial);
		const double e = (destinationRadius-peri)/(destinationRadius+peri);
		const double cosine = Dot(direction,Unit(shape.initial));
		local = Mul(direction,peri*(1+e)/(1+e*cosine));
	}
	move(Add(escaping ? well : star,local));
	const auto normal = Cross(shape.initial,shape.tangent);
	if (arc.stage == TransferStage::StellarParking) {
		if (frame-arc.start < (stockClock && source.parent >= 0 ? 6 : 3) || (frame-arc.start)%3 != 0) return true;
		// The imported system leaves on the sampled crossing. Earlier map layouts
		// use their original one-tick prediction to continue existing replays.
		const auto crossing = stockClock ? local : shape.CenterAtMeanAnomaly(mean+3*arc.rate);
		const auto farSide = Mul(targetRadial,-1);
		if ((Dot(crossing,farSide) <= 0 || Dot(Cross(farSide,crossing),normal) < 0) &&
		    mean < 6.283185307179586) return true;
		if (arc.Begin(TransferStage::TargetTransfer,local,normal,destinationRadius,primary,frame)) {
			const auto periapsis = Mul(targetRadial,-1);
			arc.AlignAtEntry(local,periapsis);
			if (stockClock) move(Add(star,arc.Facing(periapsis).CenterAtMeanAnomaly(arc.firstMean)));
		} else arc = {};
		return true;
	}
	if (arc.stage == TransferStage::TargetTransfer && frame % 3 == 0 &&
	    Length(Sub(target,course.position)) <= FINAL_GUIDANCE_RADIUS) {
		// The last transfer ellipse supplies the inertial speed (vis-viva).
		// Its apoapsis follows the moving target's current gravity-well boundary.
		const double radiusPA = Length(local) / 8;
		const double axisPA = (Length(shape.initial) + destinationRadius) / 16;
		const double speedSquared = 5000.0 * 100000.0 * (2.0/radiusPA - 1.0/axisPA);
		if (!(speedSquared > 0)) { arc.stage = TransferStage::FinalGuidance; return true; }
		course.thrustDirection = Unit(course.velocity);
		course.velocity = Mul(course.thrustDirection, std::sqrt(speedSquared) * 8 / 3);
		arc.stage = TransferStage::PoweredGuidance;
		arc.start = frame;
		return true;
	}
	const double endMean = arc.stage == TransferStage::StellarTransfer ? 6.283185307179586 : 3.141592653589793;
	// PA publishes the next transfer leg on its 100 ms celestial update.
	// Crossing periapsis between updates still advances the outgoing ellipse.
	if (mean < endMean || (stockClock && (frame-arc.start)%3 != 0)) return true;
	if (escaping) {
		const auto radial = Sub(course.position,star);
		const auto direction = Cross(radial,course.velocity);
		if (arc.Begin(TransferStage::StellarTransfer,radial,direction,STELLAR_PARKING_RADIUS,primary,frame))
			arc.AlignAtEntry(radial,Mul(outward,-1));
		else arc = {};
	} else if (arc.stage == TransferStage::StellarTransfer) {
		if (!arc.Begin(TransferStage::StellarParking,local,normal,Length(local),primary,frame)) arc = {};
	} else arc.stage = TransferStage::FinalGuidance;
	return true;
}

// PA's published apsides are in system units and its orbital clock advances
// 0.8 seconds per simulation second. The elements precede the launch order.
bool PlanetSim::SetPaOrbit(int planet, int parent, double mass, float periapsis, float apoapsis,
                           float angle, float meanMotion, float timeOffset) {
	constexpr double tau = 6.2831853071795864769;
	if (!std::isfinite(meanMotion) || meanMotion == 0) return false;
	// All five orbital elements in the stock stream are IEEE binary32. Promote
	// those values for integration, independent of how a client reads JSON.
	const double motion = std::abs(double(meanMotion));
	const double peri = periapsis, apo = apoapsis;
	const double period = tau * 30 / (0.8 * motion);
	if (!(periapsis > 0 && apoapsis >= periapsis && period >= 2 && period <= std::numeric_limits<int>::max()) ||
	    !std::isfinite(apoapsis) || !std::isfinite(angle) || !std::isfinite(timeOffset)) return false;
	float sine, cosine;
	SinCos(float(std::remainder(angle, tau)), sine, cosine);
	const double sign = meanMotion > 0 ? 1.0 : -1.0;
	return SetOrbit(planet, {{8*peri*cosine,8*peri*sine,0},{},{-sign*sine,sign*cosine,0},
	                         int(std::round(period)),(apo-peri)/(apo+peri),parent,mass,
	                         period,std::remainder(motion*timeOffset,tau)});
}

bool PlanetSim::SetOrbit(int planet, const CommandEngineOrbit& orbit) {
	if (frame != 0 || planet < 0 || size_t(planet) >= planets.size() || !orbit.Valid()) return false;
	if (orbit.parent != -1) {
		if (!orbits_.contains(orbit.parent) || orbit.periodFrames == 0) return false;
		for (int body=orbit.parent; body >= 0; body=orbits_.at(body).parent)
			if (body == planet) return false;
	}
	if (orbit.exactPeriodFrames == 0) alternateOrbits_.erase(planet);
	else if (const auto previous = orbits_.find(planet); previous != orbits_.end() && previous->second.exactPeriodFrames == 0)
		alternateOrbits_[planet] = previous->second;
	orbits_[planet] = orbit;
	return true;
}

DVec3 PlanetSim::PlanetCenter(int planet) const { return PlanetCenterAt(planet,frame); }

DVec3 PlanetSim::PlanetCenterAt(int planet, int at) const {
	auto course = courses_.find(planet);
	if (course != courses_.end()) return course->second.position;
	auto it = orbits_.find(planet);
	const int end = DestructionFrame(planet);
	if (it == orbits_.end()) return {};
	if (end >= 0) at = std::min(at,end);
	const auto local = it->second.Center(at);
	return it->second.parent < 0 ? local : Add(PlanetCenterAt(it->second.parent,at),local);
}

int PlanetSim::DestructionFrame(int planet) const {
	const auto it = destructionFrames_.find(planet);
	return it == destructionFrames_.end() ? -1 : it->second;
}

int PlanetSim::ImpactCredit(int planet) const {
	const auto credit = impactCredits_.find(planet);
	return credit == impactCredits_.end() ? -1 : credit->second;
}

bool PlanetSim::PlanetDestroyed(int planet) const {
	const int end = DestructionFrame(planet);
	return end >= 0 && end <= frame;
}

int PlanetSim::WorldbreakerFireFrame(int unit) const {
	const auto it = worldbreakers_.find(unit);
	return it == worldbreakers_.end() ? -1 : it->second.fireFrame;
}

void PlanetSim::UpdateWorldbreakers() {
	for (auto it = worldbreakers_.begin(); it != worldbreakers_.end();) {
		const auto [planet, fire] = it->second;
		const auto owner = units.find(it->first);
		const bool lostBeforeFire = frame <= fire && (owner == units.end() || owner->second.dead);
		if (DestructionFrame(planet) >= 0 || lostBeforeFire) {
			it = worldbreakers_.erase(it);
		} else if (frame - fire >= WORLDBREAKER_IMPACT_FRAMES) {
			ScheduleImpact(planet, true);
			it = worldbreakers_.erase(it);
		} else {
			if (frame == fire) {
				const auto& unit = owner->second;
				events.push_back({PlanetEvent::PlanetWeaponFired, frame, planet, unit.id, -1, unit.dir, unit.altitude, 0, {}, 0});
			}
			++it;
		}
	}
}

void PlanetSim::ScheduleImpact(int planet, bool killCommandersNow) {
	const bool propelled = !killCommandersNow && SmashTarget(planet) >= 0;
	const int destructionMs = propelled ? 670 : 2000;
	destructionFrames_.emplace(planet, frame + (destructionMs * 30 + 999) / 1000);
	uint32_t state = uint32_t(rng);
	for (auto& [id, unit] : units) {
		if (unit.dead || unit.carrier >= 0) continue;
		const int member = unit.flight.Active() ? unit.flight.PlanetAt(frame) :
		                   (unit.transitUntil < 0 ? unit.planet : -1);
		if (member != planet) continue;
		if (killCommandersNow && IsCommander(*unit.def)) {
			unit.impactDeathFrame = frame;
			continue;
		}
		const int delayMs = CommandEngineImpactDelay(state, propelled ? 0.67f : 2.0f);
		unit.impactDeathFrame = frame + (delayMs * 30 + 999) / 1000;
	}
}

void PlanetSim::RemoveImpactUnit(PlanetUnit& unit) {
	if (unit.dead) return;
	unit.dead = true;
	if (unit.carrier >= 0) {
		units.at(unit.carrier).passenger = -1;
		unit.carrier = -1;
	}
	if (unit.progress >= 1) {
		auto& team = teams[unit.team];
		team.metalStorage -= unit.def->storage.metal;
		team.energyStorage -= unit.def->storage.energy;
	}
	if (unit.planet >= 0)
		events.push_back({PlanetEvent::Death, frame, unit.planet, unit.id, -1, unit.dir, unit.altitude, unit.def->radius, {}, 0});
	if (unit.passenger >= 0) {
		auto& passenger = units.at(unit.passenger);
		passenger.carrier = -1;
		unit.passenger = -1;
		RemoveImpactUnit(passenger);
	}
}

void PlanetSim::UpdatePlanetContacts() {
	std::set<int> impacted;
	for (auto a = orbits_.begin(); a != orbits_.end(); ++a) {
		const int i = a->first;
		if (DestructionFrame(i) >= 0) continue;
		const DVec3 center = PlanetCenter(i);
		for (auto b = std::next(a); b != orbits_.end(); ++b) {
			const int j = b->first;
			if (DestructionFrame(j) >= 0) continue;
			const DVec3 delta = Sub(PlanetCenter(j), center);
			const double reach = planets[i].radius + planets[j].radius;
			if (Dot(delta,delta) >= reach*reach) continue;
			events.push_back({PlanetEvent::PlanetContact, frame, i, -1, -1, Unit(delta), 0, 0, {}, 0, j});
			if (impacted.insert(i).second) {
				const int army = ThrustController(j);
				if (army >= 0) impactCredits_[i] = army;
			}
			if (impacted.insert(j).second) {
				const int army = ThrustController(i);
				if (army >= 0) impactCredits_[j] = army;
			}
		}
	}
	for (int planet : impacted) ScheduleImpact(planet);
	UpdateWorldbreakers();
	if (destructionFrames_.empty()) return;
	for (const auto& [planet, end] : destructionFrames_) {
		if (end != frame) continue;
		events.push_back({PlanetEvent::PlanetDestroyed, frame, planet, -1, -1, {}, 0, 0, {}, 0});
		std::erase_if(shots, [&](const PlanetShot& shot) { return shot.planet == planet; });
	}
	for (auto& [id, unit] : units) {
		if (unit.dead) continue;
		const int member = unit.flight.Active() ? unit.flight.PlanetAt(frame) :
		                   (unit.transitUntil < 0 ? unit.planet : -1);
		if ((unit.impactDeathFrame >= 0 && unit.impactDeathFrame <= frame) || (unit.carrier < 0 && PlanetDestroyed(member)))
			RemoveImpactUnit(unit);
	}
}

std::string PlanetSim::OrbitSettings() const {
	Writer w;
	w.Put(uint32_t(orbits_.size()));
	for (const auto& [id, orbit] : orbits_) {
		w.Put(id); w.Vec(orbit.initial); w.Vec(orbit.focus); w.Vec(orbit.tangent);
		w.Put(orbit.periodFrames); w.Put(orbit.eccentricity);
	}
	for (const auto& [planet, orbit] : orbits_) if (orbit.parent >= 0) {
		w.out += "PAR1"; w.Put(planet); w.Put(orbit.parent);
	}
	for (const auto& [planet, orbit] : orbits_) if (orbit.mass > 0) {
		w.out += "MAS1"; w.Put(planet); w.Put(orbit.mass);
	}
	for (const auto& [planet, orbit] : orbits_) if (orbit.exactPeriodFrames != 0 || orbit.epochMeanAnomaly != 0) {
		w.out += "PHS1"; w.Put(planet); w.Put(orbit.exactPeriodFrames); w.Put(orbit.epochMeanAnomaly);
	}
	return w.out;
}

uint64_t PlanetSim::StateHash() const {
	uint64_t h = 1469598103934665603ull;
	const auto bytes = [&](const void* p, size_t n) { for (size_t k = 0; k < n; ++k) { h ^= static_cast<const uint8_t*>(p)[k]; h *= 1099511628211ull; } };
	for (const Planet& p : planets) { const uint64_t s = p.StateHash(); bytes(&s, 8); }
	const std::string save = Save();
	// (Save has the heights in it as craters; the rest of the state follows them)
	bytes(save.data(), save.size());
	return h;
}

uint64_t PlanetSim::NetworkHash() const {
	const std::string state = EncodeState(true);
	uint64_t hash = 1469598103934665603ull;
	for (unsigned char byte : state) { hash ^= byte; hash *= 1099511628211ull; }
	return hash;
}

std::string PlanetSim::Save() const { return EncodeState(false); }

std::string PlanetSim::EncodeState(bool forNetwork) const {
	Writer w;
	const bool thrust = !requiredThrust_.empty();
	const bool impacts = thrust || !destructionFrames_.empty();
	const bool missiles = impacts || std::any_of(shots.begin(), shots.end(), [](const auto& shot) { return shot.launchPlanet >= 0; }) ||
		std::any_of(units.begin(), units.end(), [](const auto& item) {
			return item.second.stockpileReady > 0 || item.second.stockpileQueued > 0;
		});
	const bool cargo = missiles || std::any_of(units.begin(), units.end(), [](const auto& item) {
		const auto& u = item.second;
		return u.carrier >= 0 || std::any_of(u.orders.begin(), u.orders.end(), [](const auto& order) {
			return order.kind == PlanetOrder::LoadPassenger || order.kind == PlanetOrder::UnloadPassenger || order.kind == PlanetOrder::BoardTransport;
		});
	});
	const bool flights = cargo || std::any_of(units.begin(),units.end(),[](const auto& entry) {
		const auto& u = entry.second;
		return u.flight.Active() || std::any_of(u.orders.begin(),u.orders.end(),[](const auto& o) { return o.kind == PlanetOrder::OrbitalFlight; });
	});
	w.out = thrust ? "COMMANDPSAV7" : impacts ? "COMMANDPSAV6" : missiles ? "COMMANDPSAV5" : cargo ? "COMMANDPSAV4" : flights ? "COMMANDPSAV3" : (orbits_.empty() ? PLANET_SAVE_HEADER : "COMMANDPSAV2");
	if (flights || !orbits_.empty()) w.out += OrbitSettings();
	if (thrust) {
		w.Put(uint32_t(requiredThrust_.size()));
		for (const auto& [planet, power] : requiredThrust_) { w.Put(planet); w.Put(power); }
		w.Put(uint32_t(courses_.size()));
		for (const auto& [planet, course] : courses_) {
			w.Put(planet); w.Put(course.team); w.Put(course.target);
			w.Vec(course.position); w.Vec(course.velocity); w.Vec(course.thrustDirection);
		}
	}
	if (impacts) {
		w.Put(uint32_t(destructionFrames_.size()));
		for (const auto& [planet, end] : destructionFrames_) { w.Put(planet); w.Put(end); }
	}
	w.Put(frame); w.Put(winner); w.Put(rng); w.Put(nextId_);
	w.Put(uint32_t(planets.size()));
	for (size_t i = 0; i < planets.size(); ++i) {
		const Planet& p = planets[i];
		w.Put(p.n);
		if (forNetwork) {
			// Terrain layers are fixed after map setup except for craters and snapshot restore.
			auto [entry, inserted] = terrainHashes_.try_emplace(i);
			if (inserted || entry->second.revision != p.TerrainRevision())
				entry->second = {p.TerrainRevision(), p.StateHash()};
			w.Put(entry->second.hash);
		} else {
			for (const auto& face : p.height) w.out.append(reinterpret_cast<const char*>(face.data()), face.size() * 4);
		}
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
		w.Put(uint32_t(u.pathAt)); w.Put(uint8_t(u.routing)); w.Put(u.stuck);
		w.Put(uint32_t(u.reload.size()));
		for (int r : u.reload) w.Put(r);
		w.Put(u.target);
		w.Put(uint32_t(u.queue.size()));
		for (int q : u.queue) w.Put(q);
		w.Put(u.building); w.Put(u.transitUntil); w.Put(u.transitGate);
		if (impacts) w.Put(u.impactDeathFrame);
		if (missiles) { w.Put(u.stockpileReady); w.Put(u.stockpileQueued); w.Put(u.stockpileFrames); }
		if (cargo) { w.Put(u.carrier); w.Put(u.passenger); }
		if (flights) {
			const auto& f = u.flight;
			w.Put(f.from);
			if (f.Active()) {
				w.Put(f.to); w.Put(f.launch); w.Put(f.leave); w.Put(f.enter); w.Put(f.land);
				w.Vec(f.origin); w.Vec(f.destination); w.Put(f.startHeight); w.Put(f.endHeight);
			}
		}
	}
	w.Put(uint32_t(shots.size()));
	for (const PlanetShot& s : shots) { w.Put(s.planet); w.Put(s.weapon); w.Put(s.team); w.Put(s.owner); w.Put(s.target); w.Put(s.arrives); w.Vec(s.from); w.Vec(s.to); w.Put(s.fromAltitude); w.Put(s.toAltitude);
		if (missiles) { w.Put(s.launchPlanet); if (s.launchPlanet >= 0) { w.Put(s.launched); w.Put(s.leave); w.Put(s.enter); } }
	}
	w.Put(uint32_t(routeQueue_.size()));
	for (int q : routeQueue_) w.Put(q);
	Writer devices;
	uint32_t count = 0;
	for (const auto& [owner, device] : worldbreakers_) {
		// A charging device can die in combat after this frame's countdown update.
		if (DestructionFrame(device.planet) >= 0 || (frame < device.fireFrame && !units.contains(owner))) continue;
		devices.Put(owner); devices.Put(device.planet); devices.Put(device.fireFrame);
		++count;
	}
	if (count) { w.out += WORLDBREAKER_TAG; w.Put(count); w.out += devices.out; }
	const auto activeDefenses = std::count_if(shots.begin(), shots.end(), [](const auto& s) { return s.defense.Active(); });
	if (activeDefenses) {
		w.out += "INT1";
		w.Put(uint32_t(activeDefenses));
		for (size_t i = 0; i < shots.size(); ++i) {
			const auto& defense = shots[i].defense;
			if (!defense.Active()) continue;
			w.Put(uint32_t(i)); w.Put(defense.launcher); w.Put(defense.team); w.Put(defense.weapon);
			w.Vec(defense.position); w.Vec(defense.previousTarget);
		}
	}
	if (eradicationRules_) {
		w.out += "ERA1";
		w.Put(uint8_t(eradicationRules_));
	}
	if (!sightings_.empty() || !unpoweredSensors_.empty()) {
		w.out += "OBS1";
		w.Put(uint32_t(sightings_.size()));
		for (const auto& [key, last] : sightings_) {
			w.Put(key.first); w.Put(key.second); w.Put(last.team); w.Put(last.planet); w.Put(last.definition);
			w.Vec(last.direction); w.Vec(last.front); w.Put(last.altitude); w.Put(last.health); w.Put(last.progress);
		}
		w.Put(uint32_t(unpoweredSensors_.size()));
		for (int id : unpoweredSensors_) w.Put(id);
	}
	if (!fogMaps_.empty()) {
		w.out += "FOG1";
		w.Put(uint32_t(fogMaps_.size()));
		for (const auto& [key, map] : fogMaps_) {
			w.Put(key.first); w.Put(key.second);
			w.out.append(reinterpret_cast<const char*>(map.explored.data()), map.explored.size());
		}
		w.Put(uint32_t(terrainEyes_.size()));
		for (const auto& [id, eye] : terrainEyes_) {
			w.Put(id); w.Put(eye.team); w.Put(eye.planet); w.Put(eye.cell); w.Put(eye.reach);
		}
	}
	if (!allies_.empty()) {
		w.out += "ALY1"; w.Put(uint32_t(allies_.size()));
		for (const auto& [a,b] : allies_) { w.Put(a); w.Put(b); }
	}
	if (!impactCredits_.empty()) {
		w.out += "CRD1"; w.Put(uint32_t(impactCredits_.size()));
		for (const auto& [planet,army] : impactCredits_) { w.Put(planet); w.Put(army); }
	}
	if (!wrecks_.empty() || !rememberedWrecks_.empty()) {
		w.out += "WRK1";
		const auto put = [&](const PlanetWreck& wreck) {
			w.Put(wreck.planet); w.Text(defs.featureDefs[wreck.feature].name);
			w.Vec(wreck.direction); w.Vec(wreck.front); w.Put(wreck.remaining);
		};
		w.Put(uint32_t(wrecks_.size()));
		for (const auto& [id, wreck] : wrecks_) { w.Put(id); put(wreck); }
		w.Put(uint32_t(rememberedWrecks_.size()));
		for (const auto& [key, wreck] : rememberedWrecks_) { w.Put(key.first); w.Put(key.second); put(wreck); }
	}
	const auto orbitalCount = std::count_if(units.begin(),units.end(),[](const auto& item){return item.second.orbitalLayer;});
	if (orbitalCount) {
		w.out += "ORB1"; w.Put(uint32_t(orbitalCount));
		for (const auto& [id, u] : units) if (u.orbitalLayer) w.Put(id);
	}
	for (const auto& [planet, course] : courses_) if (course.departure.orderFrame >= 0) {
		w.out += "DEP1"; w.Put(planet); w.Put(course.departure.orderFrame);
	}
	for (const auto& [planet, course] : courses_) if (course.arc.stage != TransferStage::None) {
		const auto& arc = course.arc;
		w.out += "ARC1"; w.Put(planet); w.Put(int(arc.stage)); w.Put(arc.start);
		w.Put(arc.firstMean); w.Put(arc.rate); w.Vec(arc.shape.initial); w.Vec(arc.shape.tangent);
		w.Put(arc.shape.periodFrames); w.Put(arc.shape.eccentricity);
	}
	for (const auto& [id, unit] : units) if (unit.ammunitionProgress > 0 || unit.ammunitionCooldown > 0) {
		w.out += "AMM1"; w.Put(id); w.Put(unit.ammunitionProgress); w.Put(unit.ammunitionCooldown);
	}
	for (const auto& [id, unit] : units) if (unit.factoryReadyFrame > frame) {
		w.out += "FCD1"; w.Put(id); w.Put(unit.factoryReadyFrame);
	}
	return w.out;
}

bool PlanetSim::Load(const std::string& data, std::string& error) {
	if (LoadWithOrbits(data,error)) return true;
	if (error != "different Command Engine orbits" || alternateOrbits_.empty()) return false;
	auto swapOrbits = [&] {
		for (auto& [id, orbit] : alternateOrbits_) std::swap(orbits_.at(id),orbit);
	};
	swapOrbits();
	if (LoadWithOrbits(data,error)) return true;
	swapOrbits();
	return false;
}

bool PlanetSim::LoadWithOrbits(const std::string& data, std::string& error) {
	error = "damaged save";
	const bool thrust = data.starts_with("COMMANDPSAV7");
	const bool impacts = thrust || data.starts_with("COMMANDPSAV6");
	const bool missiles = impacts || data.starts_with("COMMANDPSAV5");
	const bool cargo = missiles || data.starts_with("COMMANDPSAV4");
	const bool flights = cargo || data.starts_with("COMMANDPSAV3");
	const bool hasOrbits = flights || data.starts_with("COMMANDPSAV2");
	const std::string_view header = thrust ? "COMMANDPSAV7" : impacts ? "COMMANDPSAV6" : missiles ? "COMMANDPSAV5" : cargo ? "COMMANDPSAV4" : flights ? "COMMANDPSAV3" : hasOrbits ? "COMMANDPSAV2" :
		(data.starts_with(PLANET_SAVE_HEADER) ? PLANET_SAVE_HEADER : LEGACY_PLANET_SAVE_HEADER);
	if (!data.starts_with(header)) { error = "not a planet save"; return false; }
	Reader r{data, header.size()};
	if (hasOrbits) {
		const std::string settings = OrbitSettings();
		if (data.compare(r.at, settings.size(), settings) != 0) { error = "different Command Engine orbits"; return false; }
		r.at += settings.size();
	}
	PlanetSim fresh;
	if (thrust) {
		if (requiredThrust_.empty() || r.Count(64) != requiredThrust_.size()) return false;
		for (const auto& [planet, power] : requiredThrust_) {
			if (r.Get<int>() != planet || r.Get<int>() != power) { error = "different planetary thrust requirements"; return false; }
		}
		for (uint32_t n = r.Count(64); n > 0 && r.ok; --n) {
			const int planet = r.Get<int>();
			SmashCourse course{r.Get<int>(), r.Get<int>(), r.Vec(), r.Vec(), r.Vec()};
			if (!requiredThrust_.contains(planet) || course.team < 0 || course.team >= 64 ||
			    course.target == planet || (course.target != -1 && !orbits_.contains(course.target)) ||
			    !std::isfinite(Dot(course.position, course.position)) || !std::isfinite(Dot(course.velocity, course.velocity)) ||
			    !(std::abs(Length(course.thrustDirection) - 1) < 1e-6) ||
			    !fresh.courses_.emplace(planet, course).second) return false;
		}
	}
	if (impacts) {
		for (uint32_t n = r.Count(64); n > 0 && r.ok; --n) {
			const int planet = r.Get<int>(), end = r.Get<int>();
			if (planet < 0 || size_t(planet) >= planets.size() || end < (thrust ? 22 : 61) || !fresh.destructionFrames_.emplace(planet, end).second) return false;
		}
		if (!thrust && fresh.destructionFrames_.empty()) return false;
	}
	fresh.frame = r.Get<int>(); fresh.winner = r.Get<int>(); fresh.rng = r.Get<uint64_t>(); fresh.nextId_ = r.Get<int>();
	for (const auto& [planet, end] : fresh.destructionFrames_)
		if (int64_t(end) - fresh.frame > 60) return false;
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
	const uint32_t nt = r.Count(64);
	for (const auto& [planet, course] : fresh.courses_) if (uint32_t(course.team) >= nt) return false;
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
		if (!r.ok || u.def == nullptr || u.team < 0 || u.team >= int(nt) || u.planet < (flights ? -1 : 0) || u.planet >= int(planets.size())) return false;
		u.dir = r.Vec(); u.front = r.Vec();
		u.altitude = r.Get<double>(); u.health = r.Get<double>(); u.progress = r.Get<double>(); u.speed = r.Get<double>(); u.onDeck = r.Get<uint8_t>() != 0; u.income = r.Get<double>();
		for (uint32_t n = r.Count(10000); n > 0 && r.ok; --n) {
			PlanetOrder o;
			const uint8_t kind = r.Get<uint8_t>();
			if (kind > PlanetOrder::SpecialMove || (kind < PlanetOrder::Patrol && kind > (cargo ? PlanetOrder::UnloadPassenger : flights ? PlanetOrder::OrbitalFlight : PlanetOrder::Repair))) return false;
			o.kind = PlanetOrder::Kind(kind); o.at = r.Vec(); o.target = r.Get<int>(); o.def = r.Get<int>();
			if (o.kind == PlanetOrder::AttackGround && (!(std::abs(Dot(o.at,o.at)-1) < 1e-6) || GroundAttackRange(*u.def) <= 0)) return false;
			if (o.kind == PlanetOrder::SpecialMove && (!u.def->IsAirUnit() || !u.def->IsTransportUnit() ||
			    o.target < -1 || o.target > 1 || !(std::abs(Dot(o.at,o.at)-1) < 1e-6))) return false;
			if (o.kind == PlanetOrder::DisintegrateGround && (o.target != -1 || DisintegratorMount(*u.def) < 0 ||
			    !(std::abs(Dot(o.at,o.at)-1) < 1e-6))) return false;
			if (o.kind == PlanetOrder::BoardTransport && (o.target <= 0 || o.target >= fresh.nextId_)) return false;
			if (o.kind == PlanetOrder::Assist && (!u.def->canAssist || o.target <= 0 || o.target >= fresh.nextId_)) return false;
			if (o.kind == PlanetOrder::ReclaimWreck && (!u.def->canReclaim || o.target <= 0 || o.target >= fresh.nextId_)) return false;
			if (o.kind == PlanetOrder::Patrol && ((o.target != CAPTURE_PATROL_ORIGIN && o.target != PATROL_ORIGIN && o.target != -1) ||
			    !(std::abs(Dot(o.at, o.at) - 1) < 1e-6) || u.def->isImmobile)) return false;
			if (o.kind == PlanetOrder::Transfer && (o.target < 0 || size_t(o.target) >= gates.size())) return false;
			if (o.kind == PlanetOrder::OrbitalFlight && (o.target < 0 || size_t(o.target) >= planets.size() ||
			    !u.def->IsAirUnit() || !u.def->IsTransportUnit() || !(std::abs(Dot(o.at,o.at)-1) < 1e-6))) return false;
			u.orders.push_back(o);
		}
		for (uint32_t n = r.Count(1000000); n > 0 && r.ok; --n) { u.path.push_back(r.Vec()); u.decks.push_back(r.Get<double>()); }
		u.pathAt = r.Get<uint32_t>(); u.routing = r.Get<uint8_t>() != 0; u.stuck = r.Get<int>();
		for (uint32_t n = r.Count(64); n > 0 && r.ok; --n) u.reload.push_back(r.Get<int>());
		const CombatUnitDef* c = defs.CombatOf(*u.def);
		if (u.reload.size() != (c != nullptr ? c->weapons.size() : 0)) return false;
		u.target = r.Get<int>();
		for (uint32_t n = r.Count(1000); n > 0 && r.ok; --n) u.queue.push_back(r.Get<int>());
		u.building = r.Get<int>(); u.transitUntil = r.Get<int>(); u.transitGate = r.Get<int>();
		if (impacts) {
			u.impactDeathFrame = r.Get<int>();
			if (u.impactDeathFrame != -1 && (u.impactDeathFrame <= fresh.frame ||
			    std::none_of(fresh.destructionFrames_.begin(), fresh.destructionFrames_.end(),
		        [&](const auto& item) { return item.second >= u.impactDeathFrame; }))) return false;
		}
		if (missiles) {
			u.stockpileReady = r.Get<int>(); u.stockpileQueued = r.Get<int>(); u.stockpileFrames = r.Get<int>();
			if (u.stockpileQueued < 0 || u.stockpileReady < 0 || u.stockpileReady > 1000 ||
			    u.stockpileQueued > 1000 - u.stockpileReady || u.stockpileFrames < 0 ||
			    (u.stockpileQueued == 0 && u.stockpileFrames != 0)) return false;
			if (const auto* spec = PlanetSilo(u.def->name); spec && (u.stockpileQueued || u.stockpileReady > spec->capacity)) return false;
			if (u.stockpileQueued || u.stockpileReady) {
				const int slot = StrategicMount(*u.def);
				if (slot < 0 || u.progress < 1) return false;
				const auto& w = defs.combat.weaponDefs[defs.CombatOf(*u.def)->weapons[slot].def];
				if (u.stockpileFrames >= std::max(1.0, std::ceil(double(w.stockpileTime)))) return false;
			}
		}
		if (cargo) { u.carrier = r.Get<int>(); u.passenger = r.Get<int>(); }
		if (flights) {
			auto& f = u.flight;
			f.from = r.Get<int>();
			if (f.from < -1 || f.from >= int(planets.size())) return false;
			if (f.Active()) {
				f.to = r.Get<int>(); f.launch = r.Get<int>(); f.leave = r.Get<int>(); f.enter = r.Get<int>(); f.land = r.Get<int>();
				f.origin = r.Vec(); f.destination = r.Vec(); f.startHeight = r.Get<double>(); f.endHeight = r.Get<double>();
				if (f.to < 0 || f.to >= int(planets.size()) || f.to == f.from || f.launch < 0 ||
				    !(f.launch < f.leave && f.leave < f.enter && f.enter < f.land) ||
				    fresh.frame < f.launch || fresh.frame >= f.land || u.planet != f.PlanetAt(fresh.frame) ||
				    u.transitGate != -1 || u.transitUntil != f.land || !u.def->IsAirUnit() || !u.def->IsTransportUnit() ||
				    !(std::abs(Dot(f.origin,f.origin)-1) < 1e-6 && std::abs(Dot(f.destination,f.destination)-1) < 1e-6) ||
				    !std::isfinite(f.startHeight) || !std::isfinite(f.endHeight)) return false;
			}
		}
		if (!u.flight.Active() && ((u.planet < 0 && u.carrier < 0) || (u.transitUntil >= 0 && (u.transitGate < 0 || size_t(u.transitGate) >= gates.size())))) return false;
		const int id = u.id;
		if ((u.transitUntil < 0 || u.flight.Active()) && fresh.PlanetDestroyed(u.planet)) return false;
		if (!fresh.units.emplace(id, std::move(u)).second) return false;
	}
	if (cargo) for (const auto& [id, u] : fresh.units) {
		if (u.carrier < -1 || u.passenger < -1) return false;
		if (u.carrier >= 0) {
			auto ship = fresh.units.find(u.carrier);
			if (ship == fresh.units.end() || ship->second.passenger != id || !CanCarry(ship->second, u) ||
			    u.planet != -1 || u.flight.Active() || u.transitUntil >= 0 || !u.orders.empty()) return false;
		}
		if (u.passenger >= 0) {
			auto unit = fresh.units.find(u.passenger);
			if (unit == fresh.units.end() || unit->second.carrier != id) return false;
		}
	}
	for (uint32_t n = r.Count(1000000); n > 0 && r.ok; --n) {
		PlanetShot s;
		s.planet = r.Get<int>(); s.weapon = r.Get<int>(); s.team = r.Get<int>(); s.owner = r.Get<int>(); s.target = r.Get<int>(); s.arrives = r.Get<int>(); s.from = r.Vec(); s.to = r.Vec(); s.fromAltitude = r.Get<double>(); s.toAltitude = r.Get<double>();
		if (s.planet < 0 || size_t(s.planet) >= planets.size() || s.weapon < 0 || size_t(s.weapon) >= defs.combat.weaponDefs.size()) return false;
		if (missiles) {
			s.launchPlanet = r.Get<int>();
			if (s.launchPlanet < -1 || s.launchPlanet >= int(planets.size())) return false;
			if (s.launchPlanet >= 0) {
				s.launched = r.Get<int>(); s.leave = r.Get<int>(); s.enter = r.Get<int>();
				if (s.launchPlanet == s.planet || s.launched < 0 || s.launched > fresh.frame || fresh.frame >= s.arrives ||
				    !(s.launched < s.leave && s.leave < s.enter && s.enter < s.arrives) ||
				    !(std::abs(Dot(s.from,s.from)-1) < 1e-6 && std::abs(Dot(s.to,s.to)-1) < 1e-6) ||
				    !std::isfinite(s.fromAltitude) || !std::isfinite(s.toAltitude)) return false;
			}
		}
		if (fresh.PlanetDestroyed(s.planet)) return false;
		fresh.shots.push_back(s);
	}
	for (uint32_t n = r.Count(100000); n > 0 && r.ok; --n) fresh.routeQueue_.push_back(r.Get<int>());
	if (r.ok && data.compare(r.at, WORLDBREAKER_TAG.size(), WORLDBREAKER_TAG) == 0) {
		r.at += WORLDBREAKER_TAG.size();
		const uint32_t count = r.Count(100000);
		if (!count) return false;
		for (uint32_t k = 0; k < count && r.ok; ++k) {
			const int owner = r.Get<int>(), planet = r.Get<int>(), fire = r.Get<int>();
			if (owner <= 0 || owner >= fresh.nextId_ || planet < 0 || size_t(planet) >= planets.size() ||
			    fresh.DestructionFrame(planet) >= 0 || fire < WORLDBREAKER_FIRE_FRAMES ||
			    int64_t(fire) + WORLDBREAKER_IMPACT_FRAMES <= fresh.frame ||
			    int64_t(fire) - fresh.frame > WORLDBREAKER_FIRE_FRAMES ||
			    !fresh.worldbreakers_.emplace(owner, Worldbreaker{planet, fire}).second) return false;
			const auto unit = fresh.units.find(owner);
			if (unit == fresh.units.end()) {
				if (fresh.frame < fire) return false;
			} else if (unit->second.def->name != "worldbreaker" || unit->second.progress < 1.0 || unit->second.planet != planet) return false;
		}
	}
	for (const auto& [id, unit] : fresh.units)
		if (unit.def->name == "worldbreaker" && unit.progress >= 1 && fresh.DestructionFrame(unit.planet) < 0 &&
		    !fresh.worldbreakers_.contains(id)) return false;
	if (r.ok && data.compare(r.at, 4, "INT1") == 0) {
		r.at += 4;
		const uint32_t count = r.Count(uint32_t(fresh.shots.size()));
		if (count == 0) return false;
		for (uint32_t i = 0; i < count && r.ok; ++i) {
			const uint32_t index = r.Get<uint32_t>();
			if (index >= fresh.shots.size()) return false;
			auto& shot = fresh.shots[index];
			auto& defense = shot.defense;
			if (defense.Active() || shot.arrives <= fresh.frame) return false;
			defense.launcher = r.Get<int>(); defense.team = r.Get<int>(); defense.weapon = r.Get<int>();
			defense.position = r.Vec(); defense.previousTarget = r.Vec();
			if (!r.ok || defense.launcher < 0 || defense.launcher >= fresh.nextId_ ||
			    defense.team < 0 || size_t(defense.team) >= fresh.teams.size() || defense.team == shot.team ||
			    defense.weapon < 0 || size_t(defense.weapon) >= defs.combat.weaponDefs.size() ||
			    !std::isfinite(Dot(defense.position,defense.position)) ||
			    !std::isfinite(Dot(defense.previousTarget,defense.previousTarget))) return false;
			const auto& incoming = defs.combat.weaponDefs[shot.weapon];
			if (!incoming.stockpile || incoming.interceptor || !(defs.combat.weaponDefs[defense.weapon].interceptor & incoming.targetable))
				return false;
		}
	}
	if (r.ok && data.compare(r.at, 4, "ERA1") == 0) {
		r.at += 4;
		fresh.eradicationRules_ = r.Get<uint8_t>();
		if (!(fresh.eradicationRules_ & Enabled) || fresh.eradicationRules_ > 15) return false;
	}
	if (r.ok && data.compare(r.at, 4, "OBS1") == 0) {
		r.at += 4;
		const uint32_t count = r.Count(1000000);
		for (uint32_t i = 0; i < count && r.ok; ++i) {
			const int viewer = r.Get<int>(), id = r.Get<int>();
			PlanetSighting last{r.Get<int>(), r.Get<int>(), r.Get<int>(), r.Vec(), r.Vec(), r.Get<double>(), r.Get<double>(), r.Get<double>()};
			if (size_t(viewer) >= fresh.teams.size() || size_t(last.team) >= fresh.teams.size() || viewer == last.team ||
			    size_t(last.planet) >= planets.size() || !defs.Find(last.definition) || id <= 0 || id >= fresh.nextId_ ||
			    !std::isfinite(Dot(last.direction,last.direction)) || !std::isfinite(Dot(last.front,last.front)) ||
			    !std::isfinite(last.altitude) || !std::isfinite(last.health) || !(last.progress >= 0 && last.progress <= 1) ||
			    !fresh.sightings_.emplace(std::pair{viewer,id},last).second) return false;
		}
		const uint32_t n = r.Count(1000000);
		for (uint32_t i = 0; i < n && r.ok; ++i) {
			const int id = r.Get<int>();
			if (id <= 0 || id >= fresh.nextId_ || !fresh.unpoweredSensors_.insert(id).second) return false;
		}
	}
	if (r.ok && data.compare(r.at, 4, "FOG1") == 0) {
		r.at += 4;
		const uint32_t count = r.Count(uint32_t(planets.size() * fresh.teams.size()));
		for (uint32_t i = 0; i < count && r.ok; ++i) {
			const int team = r.Get<int>(), planet = r.Get<int>();
			if (size_t(team) >= fresh.teams.size() || size_t(planet) >= planets.size()) return false;
			auto [entry, inserted] = fresh.fogMaps_.try_emplace({team,planet});
			auto& seen = entry->second.explored;
			if (!inserted || seen.size() > data.size() - r.at) return false;
			std::memcpy(seen.data(), data.data() + r.at, seen.size());
			r.at += seen.size();
		}
		const uint32_t eyes = r.Count(1000000);
		for (uint32_t i = 0; i < eyes && r.ok; ++i) {
			const int id = r.Get<int>();
			TerrainEye eye{r.Get<int>(),r.Get<int>(),r.Get<int>(),r.Get<double>()};
			if (id <= 0 || id >= fresh.nextId_ || !fresh.fogMaps_.contains({eye.team,eye.planet}) ||
			    eye.cell < 0 || eye.cell >= 6*FogSize*FogSize || !(eye.reach >= 0 && std::isfinite(eye.reach)) ||
			    !fresh.terrainEyes_.emplace(id,eye).second) return false;
			fresh.ApplyTerrainEye(eye,true,false);
		}
	}
	if (r.ok && data.compare(r.at,4,"ALY1") == 0) {
		r.at += 4;
		const uint32_t n = r.Count(uint32_t(fresh.teams.size()*fresh.teams.size()));
		for (uint32_t i=0; i<n && r.ok; ++i) {
			const int first = r.Get<int>(), second = r.Get<int>();
			if (first < 0 || first >= second || size_t(second) >= fresh.teams.size() || !fresh.allies_.emplace(first,second).second) return false;
		}
	}
	if (r.ok && data.compare(r.at,4,"CRD1") == 0) {
		r.at += 4;
		const uint32_t n = r.Count(uint32_t(planets.size()));
		for (uint32_t i=0; i<n && r.ok; ++i) {
			const int planet = r.Get<int>(), army = r.Get<int>();
			if (!fresh.destructionFrames_.contains(planet) || size_t(army) >= fresh.teams.size() ||
			    !fresh.impactCredits_.emplace(planet,army).second) return false;
		}
	}
	if (r.ok && data.compare(r.at,4,"WRK1") == 0) {
		r.at += 4;
		const auto get = [&](int id, PlanetWreck& wreck) {
			wreck.planet = r.Get<int>(); wreck.feature = defs.FindFeatureDef(r.Text());
			wreck.direction = r.Vec(); wreck.front = r.Vec(); wreck.remaining = r.Get<double>();
			return r.ok && id > 0 && id < fresh.nextId_ && wreck.feature >= 0 &&
			       size_t(wreck.planet) < planets.size() && !fresh.PlanetDestroyed(wreck.planet) &&
			       std::abs(Dot(wreck.direction,wreck.direction)-1) < 1e-6 &&
			       std::abs(Dot(wreck.front,wreck.front)-1) < 1e-6 && wreck.remaining > 0 && wreck.remaining <= 1;
		};
		for (uint32_t n = r.Count(1000000); n && r.ok; --n) {
			const int id = r.Get<int>(); PlanetWreck wreck;
			if (!get(id,wreck) || !fresh.wrecks_.emplace(id,wreck).second) return false;
		}
		for (uint32_t n = r.Count(4000000); n && r.ok; --n) {
			const int team = r.Get<int>(), id = r.Get<int>(); PlanetWreck wreck;
			if (size_t(team) >= fresh.teams.size() || !get(id,wreck) ||
			    !fresh.rememberedWrecks_.emplace(std::pair{team,id},wreck).second) return false;
		}
	}
	if (r.ok && data.compare(r.at,4,"ORB1") == 0) {
		r.at += 4;
		for (uint32_t n = r.Count(uint32_t(fresh.units.size())); n && r.ok; --n) {
			auto unit = fresh.units.find(r.Get<int>());
			if (unit == fresh.units.end() || unit->second.orbitalLayer || unit->second.progress < 1 ||
			    !unit->second.def->IsAirUnit() || !unit->second.def->IsTransportUnit()) return false;
			unit->second.orbitalLayer = true;
		}
	}
	while (r.ok && data.compare(r.at,4,"DEP1") == 0) {
		r.at += 4;
		const int planet = r.Get<int>(), order = r.Get<int>();
		auto found = fresh.courses_.find(planet);
		if (found == fresh.courses_.end() || found->second.target < 0 || order < 0 || order > fresh.frame ||
		    found->second.departure.orderFrame >= 0) return false;
		if (!PlanDeparture(planet,order,found->second.departure)) return false;
	}
	while (r.ok && data.compare(r.at,4,"ARC1") == 0) {
		r.at += 4;
		const auto planet = r.Get<int>();
		auto found = fresh.courses_.find(planet);
		if (found == fresh.courses_.end() || found->second.target < 0 ||
		    found->second.departure.orderFrame >= 0 || found->second.arc.stage != TransferStage::None) return false;
		auto& arc = found->second.arc;
		const auto stage = r.Get<int>();
		if (stage < int(TransferStage::Escape) || stage > int(TransferStage::PoweredGuidance) ||
		    (stage == int(TransferStage::Escape) && orbits_.at(planet).parent < 0)) return false;
		arc.stage = TransferStage(stage); arc.start = r.Get<int>();
		arc.firstMean = r.Get<double>(); arc.rate = r.Get<double>();
		arc.shape.initial = r.Vec(); arc.shape.tangent = r.Vec();
		arc.shape.periodFrames = r.Get<int>(); arc.shape.eccentricity = r.Get<double>();
		if (arc.start < 0 || arc.start > fresh.frame || !std::isfinite(arc.firstMean) ||
		    !(arc.rate > 0 && std::isfinite(arc.rate)) || arc.shape.periodFrames < 2 || !arc.shape.Valid()) return false;
	}
	while (r.ok && data.compare(r.at, 4, "AMM1") == 0) {
		r.at += 4;
		auto found = fresh.units.find(r.Get<int>());
		const double progress = r.Get<double>();
		const int cooldown = r.Get<int>();
		if (found == fresh.units.end()) return false;
		auto& unit = found->second;
		const auto* spec = PlanetSilo(unit.def->name);
		if (!spec || unit.progress < 1 || unit.ammunitionProgress || unit.ammunitionCooldown ||
		    !(progress >= 0 && progress < 1) || cooldown < 0 || cooldown > spec->cooldownFrames ||
		    ((progress > 0) == (cooldown > 0)) || (progress > 0 && unit.stockpileReady >= spec->capacity)) return false;
		unit.ammunitionProgress = progress; unit.ammunitionCooldown = cooldown;
	}
	while (r.ok && data.compare(r.at, 4, "FCD1") == 0) {
		r.at += 4;
		auto found = fresh.units.find(r.Get<int>());
		const int ready = r.Get<int>();
		if (found == fresh.units.end()) return false;
		const auto* tool = PlanetFactory(found->second.def->name);
		if (!tool || found->second.factoryReadyFrame || ready <= fresh.frame || int64_t(ready) - fresh.frame > tool->cooldownFrames) return false;
		found->second.factoryReadyFrame = ready;
	}

	if (!r.ok || r.at != data.size()) return false;
	// all of it was right: nothing was changed before this
	for (size_t k = 0; k < planets.size(); ++k) planets[k].height = std::move(heights[k]);
	courses_ = std::move(fresh.courses_);
	worldbreakers_ = std::move(fresh.worldbreakers_);
	impactCredits_ = std::move(fresh.impactCredits_);
	allies_ = std::move(fresh.allies_);
	wrecks_ = std::move(fresh.wrecks_);
	rememberedWrecks_ = std::move(fresh.rememberedWrecks_);
	sightings_ = std::move(fresh.sightings_);
	unpoweredSensors_ = std::move(fresh.unpoweredSensors_);
	eradicationRules_ = fresh.eradicationRules_;
	destructionFrames_ = std::move(fresh.destructionFrames_);
	frame = fresh.frame; winner = fresh.winner; rng = fresh.rng; nextId_ = fresh.nextId_;
	teams = std::move(fresh.teams); units = std::move(fresh.units); shots = std::move(fresh.shots); routeQueue_ = std::move(fresh.routeQueue_);
	passable_.clear();
	terrainHashes_.clear();
	terrainEyes_ = std::move(fresh.terrainEyes_);
	fogMaps_ = std::move(fresh.fogMaps_);
	events.clear();
	error.clear();
	return true;
}

}  // namespace commandsim
