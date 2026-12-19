// BAR native simulation core (GPL v2 or later).
//
// A match on spherical planets: BAR's units, buildings and weapons (speeds,
// costs, health, damage and ranges from the same definitions as the flat Sim)
// under rules of its own for a curved world. It is not a port of Recoil's
// movement or combat code, and its results are not comparable with Recoil's.
// Deterministic: fixed step of 1/30 s, doubles with + - * / sqrt only, no
// unordered containers, no clock.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "barsim/defs.h"
#include "barsim/model_pieces.h"
#include "barsim/planet.h"

namespace barsim {

// A way from a place on one planet to a place on another (transfers.json).
struct PlanetGate {
	std::string id;
	int from = 0, to = 0;
	DVec3 entry, exit;
	double reach = 64.0;              // how near the entry a unit must come
	int frames = 300;                 // how long the way takes
};

// Where a planet's centre is in the system (system space; units stay in their planet's frame).
// A Kepler ellipse round `focus`: `initial` is the periapsis, `tangent` the way it goes there
// (made square to the radius here), one revolution in `periodFrames` (0: it stands at `initial`).
// Kepler's equation is solved with a fixed number of Newton steps on fdlibm's sine (fmath.h), so
// every machine agrees on every frame.
struct CelestialElements {
	float semimajor = 0, motion = 0, epochOffset = 0, apsis = 0, clock = 0;
	int epochFrame = 0;
	float gravity = 0;                 // natural gravitational parameter of the parent, in engine units
	float mass = 0;                    // body mass, if supplied by the authored system
};

struct PlanetOrbit {
	DVec3 initial, focus, tangent{0, 0, 1};
	double periodFrames = 0.0;
	double eccentricity = 0.0;
	int parent = -1;                  // a moon's: the planet it goes round (initial and focus are then from that planet's centre)
	std::optional<CelestialElements> elements;
	double epochMeanAnomaly = 0.0;     // radians at frame zero; initial is the observed position then
	bool Valid() const;
	DVec3 Center(int64_t frame) const;
	DVec3 CelestialCenter(int64_t frame, DVec3 parentCenter, float radialAxis = 0, float radialEccentricity = 0, float* trueAnomaly = nullptr) const;
};

struct PlanetOrder {
	enum Kind : uint8_t { Stop, Move, Attack, Fight, Build, Transfer, Repair, Reclaim, Resurrect, Cloak, Load, Unload, Fly, Patrol, AttackGround, Assist, Board, Last = Board };
	Kind kind = Stop;
	DVec3 at;
	int target = -1;                  // unit id (Attack, Repair, Load, Assist, Board), wreck id (Reclaim, Resurrect), gate index (Transfer), 1 on / 0 off (Cloak), planet (Fly)
	int def = -1;                     // unit definition id (Build)
	DVec3 localGoal{};                // exact picked point for voxel navigation when supplied
};

// A flight from one planet to another without a gate (air transports; our design, PA-PORT-2): it
// climbs straight up to the orbit height, goes round its planet on that height to the side that
// faces the other, crosses, goes round the other to above where it lands, and comes down. The
// frames of each part are fixed when it leaves, from the distances then; the places follow the
// planets as they move.
struct PlanetFlight {
	int from = -1, to = -1;
	int start = 0, up = 0, round = 0, across = 0, over = 0, land = 0;   // the frame each part ends (start: it began)
	DVec3 origin, destination;        // unit directions on the two planets
	double startAltitude = 0.0, endAltitude = 0.0;
	bool Active() const { return from >= 0; }
};

// The game's own units that the rules and the simple opponent name: set before LoadDefs.
struct PlanetGame {
	struct Made { std::string builder, light, heavy; };
	struct Side {
		std::string leader, factory;        // how the names of its leader and of its factories start ("": any)
		std::string extractor, power, lab, vehicles, gun, shipyard, seaPower, seaGun;
		Made land, wheels, sea;             // what each kind of factory makes
	};
	std::vector<std::string> leaders;       // commanders
	std::vector<std::string> supports;      // how the names of support commanders start
	std::string vehicles;                   // what the name of a factory of vehicles has in it
	std::vector<Side> sides;                // the opponent's; the last one fits any name
};

struct PlanetUnit {
	int id = 0, team = 0, planet = 0;
	const UnitDef* def = nullptr;
	DVec3 dir{0, 1, 0};               // unit direction from the planet's centre
	DVec3 front{1, 0, 0};             // unit tangent
	DVec3 supportNormal, landingRay, flowGoal;
	DVec3 groundContact;               // the support found by the last completed placement
	DVec3 attitudeHeading;             // last navigation heading applied to the body
	std::optional<Quat> attitude;      // local model axes are forward -Y, up +Z
	double altitude = 0.0;            // above the planet's radius
	double health = 0.0;
	double progress = 1.0;            // of construction
	double speed = 0.0;               // elmos a frame
	double climbRate = 0.0;           // elmos/second
	int trackedAircraft = -1, acquiredFrame = 0;
	int targetBucket = -1, maneuverTarget = -1;
	bool verticalTakeoff = false;
	int plannedAircraft = -2, reviewFrame = 0; // -2 means no pending target decision
	std::vector<int> nearbyAircraft;
	DVec3 turretAim, airVelocity;
	std::optional<DVec3> liftVelocity;
	bool onDeck = false;
	bool turningToPath = false;
	bool keepSteeringHeading = false;
	double income = 0.0;              // metal a second (extractors)
	std::vector<PlanetOrder> orders;
	std::vector<DVec3> path;
	std::vector<double> decks;
	size_t pathAt = 0;
	bool routing = false;             // waits for a route search
	int stuck = 0;
	int blocked = 0;                  // how often the way to where it goes had to be looked for anew
	double nearest = 1e30;            // to the next place of its way, and how long it has come no nearer
	int since = 0;
	std::vector<int> reload;          // frame each weapon may fire again
	int target = -1;
	int64_t factoryReadyFrame = 0;    // earliest frame the factory may start another unit
	std::vector<int> queue;           // a factory's: unit definition ids
	int building = -1;                // unit being made
	int transitUntil = -1, transitGate = -1;
	double shield = 0.0;              // power left
	bool shieldDown = false;          // was broken: waits until it is strong enough again
	uint32_t seenBy = 0, radarBy = 0; // teams (bits) that see it, and those that only know where it is
	bool cloaked = false;
	int decloakedUntil = -1;          // seen in spite of its cloak until this frame (it fired, or an enemy came near)
	std::vector<int> stock;           // a weapon's: shots built up (stockpile weapons)
	std::vector<double> stocking;     // and the part of the next one
	int carrier = -1, passenger = -1; // the transport it rides in; the unit it carries
	int impactAt = -1;                // the frame its planet's break-up reaches it (-1: none)
	int firesAt = -1;                 // a planet weapon's: the frame its charge breaks its planet (-1: not charging)
	PlanetFlight flight;
	bool dead = false;
};

// What a dead unit leaves (BAR's corpse, and its heap after that): metal to reclaim.
struct PlanetWreck {
	int id = 0, planet = 0, def = -1; // index into DefTable::featureDefs
	DVec3 dir{0, 1, 0}, front{1, 0, 0};
	double altitude = 0.0, health = 0.0;
	double left = 1.0;                // part not yet reclaimed
	double rising = 0.0;              // part resurrected
};

// `planet` is where it lands. A shot from another planet (a strategic missile) has `fromPlanet` and the
// frame it was `launched` (-1 for every other shot: `from` is then on `planet` too).
struct AirMissile {
	DVec3 position, heading;
	double turnRate = 0, radius = 0, splashDamage = 0;
	int launchFrame = 0;
};
struct PlanetShot { int planet = 0, weapon = -1, team = 0, owner = -1, target = -1, arrives = 0; DVec3 from, to; double fromAltitude = 0, toAltitude = 0; int fromPlanet = -1, launched = -1; std::optional<AirMissile> missile; };

struct PlanetBuildCost { double work, energy; };

struct PlanetTeam {
	double metal = 1000, energy = 1000, metalStorage = 1000, energyStorage = 1000;
	double metalIncome = 0, energyIncome = 0, metalUse = 0, energyUse = 0;
	bool ai = false, lost = false;
};

struct PlanetEvent { enum Kind : uint8_t { Shot, Hit, Death, Crater, Created, Finished, Departed, Arrived, TeamLost, GameOver, ShieldHit, Wrecked, Intercepted, UnloadBlocked, PlanetContact, PlanetDestroyed, PlanetWeaponFired }; Kind kind; int frame, planet, unit, weapon; DVec3 at; double altitude, size; DVec3 from; double fromAltitude; int otherPlanet = -1; int assignedTarget = -1, struckUnit = -1; int64_t timeUs = -1; };

// An enemy building as a team saw it last (its "last known" place): kept until the team sees that it
// is gone.
struct PlanetSighting { int planet = 0, def = -1; DVec3 dir, front; };

class WorkerPool;

class PlanetSim {
public:
	// Optional match-owned workers. A null pool keeps headless matches single-threaded.
	void SetWorkers(WorkerPool* workers) { workers_ = workers; }
	std::vector<Planet> planets;
	std::vector<PlanetGate> gates;
	std::vector<PlanetTeam> teams;
	std::map<int, PlanetUnit> units;          // by id: the order everything is done in
	std::map<int, PlanetWreck> wrecks;        // ids of the same row as the units'
	std::vector<PlanetShot> shots;
	std::vector<PlanetEvent> events;          // of the last step
	DefTable defs;
	std::vector<double> tidal;                // a planet's, by its number (0 where none is said)
	std::vector<PlanetOrbit> orbits;          // a planet's, by its number (none: it stands at the system's origin)
	double wind = 10.0, extractorRadius = 90.0, gravity = 100.0;
	int frame = 0;
	int winner = -1;                          // team, or -2 when all have lost
	bool fog = true;                          // nothing is shot at that its team neither sees nor has on radar
	// Flights between planets (our design values, PA-PORT-2): how high above the ground they cross,
	// how long the climb and the descent take, and how much faster than its own speed it crosses.
	double orbitHeight = 600.0;
	int climbFrames = 90;
	double crossingSpeed = 3.0;
	// Planets that touch (their spheres overlap, both with an orbit set) break up together this many
	// frames later; what stands on them is lost over that time, a unit at a time in an order the
	// match's random numbers give (our design, PA-PORT-2).
	bool planetsCollide = true;
	int impactFrames = 150;
	// Planet engines (our design, PA-PORT-2): which units push a planet and how hard is data
	// (LoadPlanetRules: {"engines": [{"unit": NAME, "thrust": N}], "required_thrust": [{"planet": P,
	// "power": N}]}). A planet with a required thrust moves for the team whose finished engines on it
	// push hardest, at least that much and more than any other team's; it leaves its orbit and goes
	// for the planet it was sent at, faster and faster up to a top speed, until they meet.
	double smashAcceleration = 0.05;          // elmos a frame, each frame
	double smashTopSpeed = 40.0;              // elmos a frame
	uint64_t rng = 0x9E3779B97F4A7C15ull;

	PlanetGame game;
	// (featureText: without it nothing leaves a wreck)
	// (sensorText, sensor_defs.json: without it nothing jams or cloaks)
	// (planetUnits: units of the planet game only, command.planet_units.v1, PA-PORT-2: each is made from
	// a unit of the definitions ("like") with the fields it sets, its weapons copied from that unit's
	// with theirs, appended after every id there is, and offered by the builders it names or by those
	// that build what it names in "built_by_like". The BAR definitions themselves are not changed.)
	bool LoadDefs(std::string_view defsText, std::string_view combatText, std::string& error, std::string_view featureText = {}, std::string_view sensorText = {}, std::string_view planetUnits = {});
	struct Sensor { double jammer = 0.0, decloak = 0.0, cloakCost = 0.0, cloakCostMoving = 0.0; bool canCloak = false, stealth = false, decloakOnFire = true; };
	const Sensor& SensorOf(const UnitDef& def) const { static const Sensor none; return size_t(def.id) < sensors_.size() ? sensors_[size_t(def.id)] : none; }
	// Cloaked, and no enemy has made it out: neither seen nor (when stealthy too) on radar.
	bool Hidden(const PlanetUnit& u) const { return u.cloaked && frame >= u.decloakedUntil; }
	// The unit a wreck would be raised as, null when it is no unit's.
	const UnitDef* RisesAs(const PlanetWreck& w) const;
	int LandUnit(std::string_view name, int team, int planet, const DVec3& landing, const DVec3* position = nullptr);
	enum class SpawnSpace { SurfaceDirection, LocalPosition };
	int Spawn(std::string_view def, int team, int planet, const DVec3& at, bool finished = true, const DVec3& front = {0, 0, 1}, SpawnSpace space = SpawnSpace::SurfaceDirection);
	// At match setup, start with the resources carried by this team's commanders.
	bool StartWithCommanderStorage(int team);
	PlanetBuildCost BuildCost(const UnitDef& builder, const UnitDef& product) const;
	// Puts the order in place of what the unit does, or behind it. "" or why not.
	std::string Give(int team, int unit, const PlanetOrder& order, bool queued = false);
	std::string Queue(int team, int factory, std::string_view def, int count = 1);
	// Takes up to `count` of a unit out of a factory's queue, the last first; with `active`, also the
	// one it is making when that is left (what was paid for it is lost). "" or why not.
	std::string CancelProduction(int team, int factory, std::string_view def, int count, bool active = false);
	// Match rules (PA-PORT-2). Alliances: allied teams do not shoot at each other, see what the other
	// sees, and win together (set before the first frame). Eradication: besides commanders, what keeps a
	// team in the match (0: BAR's rule, a commander, finished or not).
	enum Eradication { Enabled = 1, Factories = 2, Fabricators = 4, SupportCommanders = 8 };
	bool SetAlliance(int first, int second);
	bool Allied(int first, int second) const { return first == second || (size_t(first) < allies_.size() && ((allies_[size_t(first)] >> second) & 1u) != 0); }
	bool SetEradicationRules(int rules);
	int EradicationRules() const { return eradication_; }
	bool CountsForSurvival(const PlanetUnit& u) const;
	bool HasWon(int team) const;
	// The team whose planet engine broke this planet (-1: none did).
	int ImpactCredit(int planet) const { return size_t(planet) < impactCredit_.size() ? impactCredit_[size_t(planet)] : -1; }
	// The first gate of the fewest that lead from one planet to another; -1 when none do.
	int GateToward(int from, int to) const;
	// The planets' places in the system (PlanetOrbit); false when the orbit is none.
	bool SetOrbit(int planet, const PlanetOrbit& orbit);
	bool SetTargetSearchSeed(uint32_t seed);
	bool SetCelestialAttitude(int planet, Quat basis, DVec3 localThrust, float spinPeriod, float precessionPeriod);
	Quat CelestialOrientation(int planet) const;
	bool SetCelestialOrbit(int planet, DVec3 initial, CelestialElements elements, float eccentricity, int parent);
	DVec3 PlanetCenter(int planet) const { return PlanetCenterAt(planet, frame); }
	DVec3 PlanetCenterAt(int planet, int at) const;
	bool LoadPlanetRules(std::string_view json, std::string& error);
	bool SetRequiredThrust(int planet, double power);
	double ThrustOf(const UnitDef& def) const { return size_t(def.id) < thrust_.size() ? thrust_[size_t(def.id)] : 0.0; }
	// Planet weapons (planet rules "planet_weapons": [{"unit": NAME, "charge_frames": N}]): finished on a
	// planet, one charges that long and then breaks the planet it stands on (lost before: nothing).
	const std::map<std::pair<int, int>, PlanetSighting>& Sightings() const { return sightings_; }
	// a commander: one of PlanetGame's leaders, or a planet unit marked one ("commander": true, command.planet_units.v1)
	bool Leads(const UnitDef& def) const { return size_t(def.id) < commander_.size() && commander_[size_t(def.id)]; }
	int ChargeOf(const UnitDef& def) const { return size_t(def.id) < charge_.size() ? charge_[size_t(def.id)] : 0; }
	// The team that moves a planet (-1: none: too little thrust, or no team ahead of the others).
	int ThrustController(int planet) const;
	std::string OrderPlanetSmash(int team, int engine, int target);
	int SmashTarget(int planet) const { const auto c = courses_.find(planet); return c != courses_.end() && c->second.moving ? c->second.target : -1; }
	bool SmashStopped(int planet) const { const auto c = courses_.find(planet); return c != courses_.end() && !c->second.moving; }
	// A unit's place in the system (on its way between planets too).
	DVec3 SystemPosition(const PlanetUnit& u) const;
	// What a transport may carry (BAR's transportCapacity, transportMass, transportSize and
	// cantBeTransported; one passenger at a time), and whether it may set it down there.
	bool CanCarry(const PlanetUnit& carrier, const PlanetUnit& passenger) const;
	bool CanSetDown(int planet, const PlanetUnit& passenger, const DVec3& at) const;
	// Can it fly to another planet without a gate (an air transport)?
	static bool FliesBetweenPlanets(const UnitDef& def) { return def.IsAirUnit() && def.IsTransportUnit(); }
	// How far its weapons reach at a place on the ground (0: none that may: no shields, interceptors,
	// stockpiled or manual-fire weapons).
	double GroundRange(const UnitDef& def) const;
	// The frame a planet was destroyed on (-1: it was not).
	int64_t DestructionTimeUs(int planet) const;
	int DestructionFrame(int planet) const { return size_t(planet) < destroyedAt_.size() ? destroyedAt_[size_t(planet)] : -1; }
	// An order to a place (or unit) on any planet: on another one, the unit goes there first through
	// the fewest gates (ties: the gate listed first), then does it. Move, Attack and Fight.
	std::string WorldOrder(int team, int unit, int planet, PlanetOrder order, bool queued = false);
	// Strategic missiles: a launcher's stockpile weapon (one that is no interceptor) fires its next
	// missile at a place on this or another planet, within the weapon's range in the system.
	std::string QueueMissile(int team, int unit) const;
	std::string LaunchMissile(int team, int unit, int planet, const DVec3& at);
	// Where a missile from another planet is now (system space).
	DVec3 ShotPosition(const PlanetShot& s) const;
	// The frame a missile from another planet comes within reach of its target planet's defences.
	static int Descending(const PlanetShot& s) { return s.launched + (s.arrives - s.launched) * 3 / 4; }
	// Its commanders die (a player who is gone).
	void Resign(int team);
	// Why a building may not be put there, "" when it may.
	std::string BuildError(const UnitDef& def, int planet, const DVec3& at) const;
	void Step();
	uint64_t StateHash() const;
	std::string Save() const;
	bool Load(const std::string& data, std::string& error);
	bool Known(const PlanetUnit& u, int team) const { return !fog || Allied(u.team, team) || (((u.seenBy | u.radarBy) & AlliesOf(team)) != 0); }
	bool Seen(const PlanetUnit& u, int team) const { return !fog || Allied(u.team, team) || ((u.seenBy & AlliesOf(team)) != 0); }
	uint32_t AlliesOf(int team) const { return size_t(team) < allies_.size() ? allies_[size_t(team)] : (team >= 0 && team < 32 ? 1u << team : 0u); }
	double SightOf(const PlanetUnit& u) const { return u.def->sightDistance; }
	const WeaponDef* ShieldOf(const UnitDef& def) const;
	double UnitRadius(const PlanetUnit& u) const { return planets[size_t(u.planet)].radius + u.altitude; }

private:
	struct CombatWorld {
		struct Entry { PlanetUnit* unit; DVec3 position; };
		std::vector<PlanetUnit*> members; // ascending ID, including unfinished units
		std::vector<PlanetUnit*> ground;
		std::vector<Entry> byAxis;
		int axis = 0;
		double blastPadding = 0;
		void Prepare(double radius);
	};
	WorkerPool* workers_ = nullptr;
	std::vector<CombatWorld> combatWorlds_;
	bool combatIndexActive_ = false;
	void PrepareCombat(bool refreshSight);
	void LookOnPlanet(const CombatWorld& world);
	template<class F> void CombatCandidates(int planet, DVec3 center, double reach, bool blast, F&& visit);

	PlanetRouteScratch routeScratch_;
	std::vector<double> heights_;              // [move class]
	std::vector<std::vector<PlanetPathCache>> passable_;   // [planet][rules]
	std::vector<int> routeQueue_;
	std::vector<std::pair<int, double>> radar_;        // unit definition id -> radar distance, by id
	std::vector<Sensor> sensors_;                      // by unit definition id
	std::map<std::tuple<int, int, int, int>, std::vector<int>> near_;   // (planet, face, i / 8, j / 8) -> ground units there, this frame
	int nextId_ = 1;
	std::map<int,int64_t> destructionTimeUs_;
	int64_t LastBreakupFrame(int planet) const;
	std::vector<int> destroyedAt_;                     // by planet
	std::vector<uint32_t> allies_;                     // by team: its allies (bits), itself among them
	int eradication_ = 0;
	std::vector<int> impactCredit_;                    // by planet
	std::vector<uint8_t> orbitSet_;                    // by planet: SetOrbit was called (only those can touch)
	std::vector<double> thrust_;                       // by unit definition id: a planet engine's push
	std::vector<int> charge_;                          // by unit definition id: a planet weapon's charge
	std::map<int, int> factoryCooldownFrames_;
	std::map<int, double> constructionEnergyPerMetal_;           // builders with a tool demand per second
	std::vector<double> surfaceAcceleration_;          // by definition, in elmos per tick squared
	std::map<int, double> surfaceTurnRate_;
	std::map<int, float> groundProbeSpan_;
	std::map<int, uint32_t> navigationClasses_;
	struct FlightProfile {
		double cruise = 0, brake = 0, band = 0, settle = 0, climb = 0;
		double turn = 0, arcCos = 0, missileTurn = 0, missileRadius = 0, splashDamage = 0;
		int missileFrames = 0;
		DVec3 halfBounds;
		double aggressiveDistance = 0;
		float bankFactor = 1;
	};
	std::map<int, FlightProfile> fixedWing_;
	std::map<int,Vec3> flightTargets_;                  // scratch for simultaneous aircraft integration
	bool fixedWingActive_ = false;
	bool bucketSearchActive_ = false;
	uint32_t targetSearchRandom_ = 0x6d2b79f5;
	void RefreshAircraftTargets();
	void PlanAircraftTargets();
	const FlightProfile* Wing(const UnitDef& d) const {
		const auto it = fixedWing_.find(d.id);
		return fixedWingActive_ && it != fixedWing_.end() ? &it->second : nullptr;
	}
	bool surfaceNavigationActive_ = false;             // legacy saves keep their original movement rules
	std::vector<uint8_t> commander_;                   // by unit definition id: those that Lead
	std::map<std::pair<int, int>, PlanetSighting> sightings_;   // (team, unit) -> where it saw an enemy building last
	void Remember();
	std::string Encode(bool knowledge) const;
	void ScheduleBreakUp(int planet, int credit, int delay);
	void PlanetWeapons();
	std::vector<double> requiredThrust_;               // by planet (0: it cannot be moved)
	int departureCoastFrames_ = 0;
	int smashMoverFrames_ = 0, smashTargetFrames_ = 0, smashMoverDelayMs_ = 0;
	float guidedSpeedGain_ = 0, guidedSpeedLimit_ = 0;
	float gravityPerMass_ = 0;
	double transferSpeedFactor_ = 0.0, transferPeriapsisHeight_ = 0.0, transferEscapeFraction_ = 0.0;
	int transferUpdateFrames_ = 1;
	double systemParkingRadius_ = 0.0, targetOrbitFraction_ = 1.0, terminalRange_ = 0.0, terminalAcceleration_ = 0.0;
	struct BodySpin {
		Quat basis, orientation;
		DVec3 thrust, previous, velocity;
		float spinPeriod = 0, precessionPeriod = 0, spin = 0, precession = 0;
		bool deriveThrust = false;
	};
	std::map<int,BodySpin> bodySpin_;
	void AdvanceSpin();
	struct TransferArc {
		enum Phase : uint8_t { Inbound, Parking, Outbound };
		Phase phase = Inbound;
		int parent = -1, elapsed = 0;
		bool solar = false;
		float guidingGravity = 0;
		double eccentricity = 0.0, halfPeriod = 0.0, meanOffset = 0.0;
		DVec3 initial, tangent;
	};
	struct Course {
		int team = -1, target = -1;
		DVec3 at;
		double speed = 0.0;
		bool moving = true, terminal = false;
		int coastLeft = 0;
		TransferArc transfer;
	};
	TransferArc PlanTransfer(int planet, int target, int coastFrames) const;
	void AdvanceTransfer(int planet, Course& course);
	std::map<int, Course> courses_;                    // planets out of their orbits: on their way, or stopped where they were
	void Courses();
	bool quietDeath_ = false;                          // (lost with its planet: no explosion, no wreck)
	void Contacts();
	void BreakUp();
	static constexpr int ABOARD = 0x7FFFFFFF;          // a passenger's transitUntil: off the ground until set down
	void Fly(PlanetUnit& u, int to, const DVec3& at);
	void Flights();
	void Board(PlanetUnit& carrier, PlanetUnit& passenger);
	void SetDown(PlanetUnit& carrier, PlanetUnit& passenger, const DVec3& at);

	PlanetMoveRules RulesOf(const UnitDef& def) const;
	PlanetPathCache& CacheOf(int planet, const UnitDef& def);
	double SurfaceAcceleration(const UnitDef& d) const { return surfaceNavigationActive_ && size_t(d.id) < surfaceAcceleration_.size() ? surfaceAcceleration_[size_t(d.id)] : 0.0; }
	double Ground(const PlanetUnit& u, const DVec3& direction) const;
	double Ground(const PlanetUnit& u) const { return Ground(u, u.dir); }
	void Economy();
	void Think(PlanetUnit& u);
	void Walk(PlanetUnit& u, const DVec3& goal, double near);
	void FollowPath(PlanetUnit& u);
	void FlyAircraft(PlanetUnit& u);
	void FlightAltitude(PlanetUnit& u, const FlightProfile& profile);
	double FlightSurface(const PlanetUnit& u) const;
	void UpdateBodyAttitudes();
	DVec3 Steer(const PlanetUnit& u, const DVec3& wanted) const;
	bool DeckUnder(int planet, const DVec3& at, double& altitude) const;
	void Weapons(PlanetUnit& u);
	void Construct(PlanetUnit& builder, PlanetUnit& what);
	void Factory(PlanetUnit& u);
	void Separate(const std::vector<PlanetUnit*>& ground);
	void Land(const PlanetShot& shot);
	struct AirImpact {
		PlanetEvent event;
		int team;
		double direct, splash;
		std::vector<int> neighbors;
	};
	bool AdvanceAirMissile(PlanetShot& shot,std::vector<AirImpact>& impacts);
	Vec3 AircraftAimPoint(const PlanetUnit& target, Vec3 origin, float speed, float tolerance) const;
	double AircraftRangeTop(const PlanetUnit& shooter) const;
	bool InAircraftRange(const PlanetUnit& shooter, const PlanetUnit& target, double reach, double top) const;
	void Damage(PlanetUnit& u, double amount, int byTeam, int64_t timeUs = -1);
	void Kill(PlanetUnit& u, int64_t timeUs = -1);
	void Explode(int planet, const DVec3& at, double altitude, int weapon, int team, int owner);
	bool Sees(const PlanetUnit& from, const PlanetUnit& to, double lift) const;

	void Shields();
	void Cloaks();
	void Stockpiles();
	void Intercept();
	bool Intercepted(const PlanetShot& shot, const DVec3& at, double altitude);
	void Leave(int planet, const DVec3& dir, const DVec3& front, double altitude, int featureDef, double left);
	void Ai(int team);
	void CheckWinner();
	uint32_t Random();
	double ArcDistance(const DVec3& a, const DVec3& b, double radius) const;
};

}  // namespace barsim
