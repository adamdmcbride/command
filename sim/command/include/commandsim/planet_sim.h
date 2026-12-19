// Command native simulation core (GPL v2 or later).
//
// A match on spherical planets: Command's units, buildings and weapons (speeds,
// costs, health, damage and ranges from the same definitions as the flat Sim)
// under rules of its own for a curved world. It is not a port of Recoil's
// movement or combat code, and its results are not comparable with Recoil's.
// Deterministic: fixed step of 1/30 s, doubles with + - * / sqrt only, no
// unordered containers, no clock.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <set>
#include <vector>

#include "commandsim/defs.h"
#include "commandsim/los_handler.h"
#include "commandsim/command_engine_orbit.h"
#include "commandsim/command_engine_flight.h"

namespace commandsim {

// A way from a place on one planet to a place on another (transfers.json).
struct PlanetGate {
	std::string id;
	int from = 0, to = 0;
	DVec3 entry, exit;
	double reach = 64.0;              // how near the entry a unit must come
	int frames = 300;                 // how long the way takes
};

struct PlanetOrder {
	enum Kind : uint8_t { Stop, Move, Attack, Fight, Build, Transfer, Repair, OrbitalFlight, LoadPassenger, UnloadPassenger, Patrol, ReclaimWreck, AttackGround, Assist, BoardTransport, DisintegrateGround, SpecialMove };
	Kind kind = Stop;
	DVec3 at;
	int target = -1;                  // unit id (Attack, Repair), gate index (Transfer)
	int def = -1;                     // unit definition id (Build)
};

struct PlanetUnit {
	int id = 0, team = 0, planet = 0;
	const UnitDef* def = nullptr;
	DVec3 dir{0, 1, 0};               // unit direction from the planet's centre
	DVec3 front{1, 0, 0};             // unit tangent
	double altitude = 0.0;            // above the planet's radius
	double health = 0.0;
	double progress = 1.0;            // of construction
	double speed = 0.0;               // elmos a frame
	bool onDeck = false;
	bool orbitalLayer = false;
	double income = 0.0;              // metal a second (extractors)
	std::vector<PlanetOrder> orders;
	std::vector<DVec3> path;
	std::vector<double> decks;
	size_t pathAt = 0;
	bool routing = false;             // waits for a route search
	int stuck = 0;
	std::vector<int> reload;          // frame each weapon may fire again
	int target = -1;
	std::vector<int> queue;           // a factory's: unit definition ids
	int building = -1;                // unit being made
	int transitUntil = -1, transitGate = -1;
	CommandEngineFlight flight;
	int carrier = -1, passenger = -1;
	double ammunitionProgress = 0;
	int ammunitionCooldown = 0;
	int factoryReadyFrame = 0;
	int stockpileQueued = 0, stockpileFrames = 0, stockpileReady = 0;
	int impactDeathFrame = -1;
	bool dead = false;
};

// Attached to its incoming missile so deleting another shot cannot retarget this flight.
struct PlanetInterceptor {
	int launcher = -1, team = -1, weapon = -1;
	DVec3 position, previousTarget;   // relative to the defended planet
	bool Active() const { return launcher >= 0; }
};

struct PlanetShot { int planet = 0, weapon = -1, team = 0, owner = -1, target = -1, arrives = 0; DVec3 from, to; double fromAltitude = 0, toAltitude = 0;
	int launchPlanet = -1, launched = 0, leave = 0, enter = 0;
	PlanetInterceptor defense;
};

struct PlanetTeam {
	double metal = 1000, energy = 1000, metalStorage = 1000, energyStorage = 1000;
	double metalIncome = 0, energyIncome = 0, metalUse = 0, energyUse = 0;
	bool ai = false, lost = false;
};

struct PlanetEvent { enum Kind : uint8_t { Shot, Hit, Death, Crater, Created, Finished, Departed, Arrived, TeamLost, GameOver, PlanetContact, UnloadBlocked, MissileIntercepted, PlanetDestroyed, PlanetWeaponFired }; Kind kind; int frame, planet, unit, weapon; DVec3 at; double altitude, size; DVec3 from; double fromAltitude; int otherPlanet = -1; };

struct PlanetSighting {
	int team, planet, definition;
	DVec3 direction, front;
	double altitude, health, progress;
};

struct PlanetWreck {
	int planet = -1, feature = -1;
	DVec3 direction, front;
	double remaining = 1;
};

class PlanetSim {
public:
	std::vector<Planet> planets;
	std::vector<PlanetGate> gates;
	std::vector<PlanetTeam> teams;
	std::map<int, PlanetUnit> units;          // by id: the order everything is done in
	std::vector<PlanetShot> shots;
	std::vector<PlanetEvent> events;          // of the last step
	DefTable defs;
	double wind = 10.0, extractorRadius = 90.0, gravity = 100.0;
	int frame = 0;
	int winner = -1;                          // team, or -2 when all have lost
	uint64_t rng = 0x9E3779B97F4A7C15ull;

	bool LoadDefs(std::string_view defsText, std::string_view combatText, std::string& error);
	int Spawn(std::string_view def, int team, int planet, const DVec3& at, bool finished = true);
	int StartImperialDelta(int team, int planet, const DVec3& direction, const DVec3& front, double metal, double energy);
	int StartImperialCommander(std::string_view spec, int team, int planet, const DVec3& direction, const DVec3& front, double metal, double energy);
	// Puts the order in place of what the unit does, or behind it. "" or why not.
	std::string Give(int team, int unit, PlanetOrder order, bool queued = false);
	std::string Queue(int team, int factory, std::string_view def, int count = 1);
	std::string CancelProduction(int team, int factory, std::string_view def, int count, bool cancelActive = false);
	// Why a building may not be put there, "" when it may.
	std::string BuildError(const UnitDef& def, int planet, const DVec3& at, int team = -1) const;
	enum EradicationRule { Enabled = 1, Factories = 2, Fabricators = 4, SupportCommanders = 8 };
	bool SetEradicationRules(int rules);
	void AddStartSite(int planet, DVec3 place);
	bool SetRequiredThrust(int planet, int power);
	int RequiredThrust(int planet) const;
	int ThrustController(int planet) const;
	int SmashTarget(int planet) const;
	const char* SmashPhase(int planet) const;
	std::string OrderPlanetSmash(int team, int engine, int destination);
	bool SetOrbit(int planet, const CommandEngineOrbit& orbit);
	bool SetPaOrbit(int planet, int parent, double mass, float periapsis, float apoapsis,
	                float angle, float meanMotion, float timeOffset);
	DVec3 PlanetCenter(int planet) const;
	int DestructionFrame(int planet) const;
	bool PlanetDestroyed(int planet) const;
	int ImpactCredit(int planet) const;
	int WorldbreakerFireFrame(int unit) const;
	std::string GiveWorldOrder(int team, int unit, int destination, PlanetOrder order, bool queued = false);
	DVec3 SystemPosition(const PlanetUnit& unit) const;
	enum class Contact { Hidden, Radar, Sight };
	static constexpr int FogSize = 48;
	uint8_t FogValue(int team, int planet, int face, int x, int y) const;
	bool LoadSensors(std::string_view text, std::string& error);
	const std::map<std::pair<int,int>, PlanetSighting>& Sightings() const { return sightings_; }
	bool SeesWreck(int viewer, const PlanetWreck& wreck) const;
	const std::map<int, PlanetWreck>& Wrecks() const { return wrecks_; }
	const std::map<std::pair<int,int>, PlanetWreck>& RememberedWrecks() const { return rememberedWrecks_; }
	Contact ContactFor(int team, const PlanetUnit& target) const;
	bool VisibleTo(int team, const PlanetUnit& target) const;
	bool HasCelestialSight(int team) const;
	bool SeesPosition(int team, int planet, DVec3 local, float targetRadius, bool orbital) const;
	bool SetAlliance(int first, int second);
	bool Allied(int first, int second) const;
	bool HasWon(int team) const;
	int StrategicMount(const UnitDef& def) const;
	std::string QueueMissile(int team, int unit);
	std::string LaunchMissile(int team, int unit, int destination, DVec3 aim);
	DVec3 MissilePosition(const PlanetShot& shot) const;
	void Step();
	uint64_t StateHash() const;
	uint64_t NetworkHash() const;
	std::string Save() const;
	bool Load(const std::string& data, std::string& error);
	double UnitRadius(const PlanetUnit& u) const { return planets[size_t(u.planet)].radius + u.altitude; }

private:
	std::set<std::pair<int,int>> allies_;
	std::map<int, SensorDef> sensors_;
	std::set<int> unpoweredSensors_;
	std::map<std::pair<int,int>, PlanetSighting> sightings_;
	void UpdateSightings();
	struct TerrainEye {
		int team, planet, cell;
		double reach;
		bool operator==(const TerrainEye&) const = default;
	};
	struct FogMap {
		std::array<uint8_t, 6*FogSize*FogSize/8> explored{};
		std::array<uint32_t, 6*FogSize*FogSize> visible{};
	};
	std::map<std::pair<int,int>, FogMap> fogMaps_;
	std::map<int,TerrainEye> terrainEyes_;
	std::map<int, PlanetWreck> wrecks_;
	std::map<std::pair<int,int>, PlanetWreck> rememberedWrecks_;
	void UpdateWrecks();
	void LeaveWreck(const PlanetUnit& unit);
	void UpdateTerrainVision(bool remember);
	void ApplyTerrainEye(const TerrainEye& eye, bool add, bool remember);
	bool Underwater(const UnitDef& def, int planet, double altitude) const;
	std::string EncodeState(bool forNetwork) const;
	struct TerrainDigest { uint64_t revision = 0, hash = 0; };
	mutable std::map<size_t, TerrainDigest> terrainHashes_;
	std::vector<std::pair<int,DVec3>> startSites_;
	bool AiBuildNear(PlanetUnit& builder, const std::string& name);
	bool PlanPlanetaryStrategy(PlanetUnit& commander, const std::set<int>& commandWorlds, PlanetUnit* seen);
	int eradicationRules_ = 0;
	bool CountsForSurvival(const PlanetUnit& unit) const;
	std::map<int, CommandEngineOrbit> orbits_;
	std::map<int, CommandEngineOrbit> alternateOrbits_;  // Earlier orbits supplied by this same map.
	bool LoadWithOrbits(const std::string& data, std::string& error);
	std::string OrbitSettings() const;
	struct SmashCourse {
		int team, target;
		DVec3 position, velocity, thrustDirection;
		CommandEngineDeparture departure{};
		CommandEngineTransferArc arc{};
	};
	std::map<int, int> requiredThrust_;
	std::map<int, SmashCourse> courses_;
	void AdvanceSmashCourses();
	DVec3 PlanetCenterAt(int planet, int at) const;
	bool AdvanceTransfer(int planet, SmashCourse& course, const std::map<int,DVec3>& centers);
	bool PlanDeparture(int planet, int frame, CommandEngineDeparture& plan) const;
	std::map<int, int> destructionFrames_;
	std::map<int, int> impactCredits_;
	void UpdatePlanetContacts();
	struct Worldbreaker { int planet, fireFrame; };
	std::map<int, Worldbreaker> worldbreakers_;
	void UpdateWorldbreakers();
	void ScheduleImpact(int planet, bool killCommandersNow = false);
	void RemoveImpactUnit(PlanetUnit& unit);
	bool LaunchFlight(PlanetUnit& unit, const PlanetOrder& order);
	mutable std::vector<double> heights_;              // [move class]
	std::vector<std::vector<PlanetPathCache>> passable_;   // [planet][rules]
	std::vector<int> routeQueue_;
	int nextId_ = 1;

	Contact DetectPosition(int team, int planet, DVec3 local, float targetRadius, bool orbital, const PlanetUnit* target = nullptr) const;
	PlanetMoveRules RulesOf(const UnitDef& def) const;
	PlanetPathCache& CacheOf(int planet, const UnitDef& def);
	double Ground(const PlanetUnit& u) const;
	bool CanCarry(const PlanetUnit& carrier, const PlanetUnit& passenger) const;
	bool BoardingAvailable(const PlanetUnit& ship, const PlanetUnit& passenger) const;
	void Board(PlanetUnit& ship, PlanetUnit& passenger);
	bool CanSetDown(int planet, const PlanetUnit& carrier, const PlanetUnit& passenger, DVec3 at) const;
	void SetDown(PlanetUnit& carrier, PlanetUnit& passenger, DVec3 at);
	void Stockpile(PlanetUnit& silo);
	bool InterceptMissile(PlanetShot& shot);
	void Economy();
	struct ConstructionRequest {
		double part = 0.0;
		int factory = -1;
		bool ammunition = false;
		double metalCost = 0, energyCost = 0;
		double toolEnergyAdjustment = 0;
	};
	using ConstructionRequests = std::map<int, ConstructionRequest>;
	void Think(PlanetUnit& u, ConstructionRequests& requests);
	void Walk(PlanetUnit& u, const DVec3& goal, double near);
	void FollowPath(PlanetUnit& u);
	bool DeckUnder(int planet, const DVec3& at, double& altitude) const;
	int DisintegratorMount(const UnitDef& def) const;
	bool AdvanceDisintegrator(const PlanetShot& shot);
	double GroundAttackRange(const UnitDef& def) const;
	void Weapons(PlanetUnit& u);
	void RequestConstruction(const PlanetUnit& builder, const PlanetUnit& target, ConstructionRequests& requests);
	void SettleConstruction(ConstructionRequests& requests);
	void Factory(PlanetUnit& u, ConstructionRequests& requests);
	void Separate();
	void Land(const PlanetShot& shot);
	void Damage(PlanetUnit& u, double amount, int byTeam);
	void Kill(PlanetUnit& u);
	bool Explode(int planet, const DVec3& at, double altitude, int weapon, int team, int owner);
	bool Sees(const PlanetUnit& from, const PlanetUnit& to, double lift) const;
	void Ai(int team);
	void CheckWinner();
	uint32_t Random();
	double ArcDistance(const DVec3& a, const DVec3& b, double radius) const;
};

}  // namespace commandsim
