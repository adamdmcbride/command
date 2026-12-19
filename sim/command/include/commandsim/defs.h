// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Game definitions the simulation runs on. They are loaded from a JSON file
// exported from Command's own data (see sim/oracle/), never hand-written.
#pragma once

#include <string>
#include <vector>

#include "commandsim/air_defs.h"
#include "commandsim/fmath.h"
#include "commandsim/json.h"
#include "commandsim/map.h"
#include "commandsim/resource.h"
#include "commandsim/weapon_defs.h"

namespace commandsim {

struct MoveDef {
	enum SpeedModClass { Tank = 0, KBot = 1, Hover = 2, Ship = 3 };

	std::string name;
	SpeedModClass speedModClass = KBot;
	int xsize = 1, zsize = 1;     // footprint in squares, always odd
	int xsizeh = 0, zsizeh = 0;
	float height = 1.0f;          // for passing above or below others in water
	float depth = 0.0f;           // max water depth (min depth for ships)
	float maxSlope = 1.0f;        // 0..1, same scale as Map::slope
	float slopeMod = 0.0f;
	float crushStrength = 10.0f;
	bool isSubmarine = false;
	bool followGround = true;
	bool allowRawMovement = false;    // may drive a straight line when it is clear
	bool avoidMobilesOnPath = true;   // steer around moving units
	bool allowTerrainCollisions = true;
	bool overrideUnitWaterline = true;
	float waterline = 3.4028235e38f;  // depth the hull sits at; only for floaters
	float depthModMinHeight = 0.0f;
	float depthModMaxHeight = 3.4028235e38f;
	float depthModMaxScale = 3.4028235e38f;
	float depthModQuaCoeff = 0.0f;
	float depthModLinCoeff = 0.1f;
	float depthModConCoeff = 1.0f;

	// Builds a MoveDef from one raw entry of Command's gamedata/movedefs.lua,
	// applying the same defaults and conversions as the engine.
	static MoveDef FromRaw(const Json& table);

	float GetDepthMod(float height) const;
	bool FloatOnWater() const { return speedModClass == Hover || speedModClass == Ship; }
	// Radius of the smallest circle that contains the footprint.
	float FootprintMinExteriorRadius() const;
	// Radius of the largest circle the footprint contains.
	float FootprintMaxInteriorRadius() const;
	// 0 for a square footprint, toward 1 the more elongated it is.
	float FootprintAxisStretchFactor() const;
};

struct UnitDef {
	int id = -1;
	std::string name;
	float health = 100.0f;
	float speed = 0.0f;           // elmos per second
	float rSpeed = 0.0f;          // reverse speed, elmos per second
	float turnRate = 0.0f;        // heading units per frame
	float maxAcc = 0.5f;          // elmos per frame^2
	float maxDec = 0.5f;
	bool turnInPlace = true;
	float turnInPlaceSpeedLimit = 0.0f;
	float turnInPlaceAngleLimit = 0.0f;
	bool upright = false;         // stays vertical instead of tilting to the slope
	float upDirSmoothing = 0.0f;
	int xsize = 2, zsize = 2;     // footprint in squares
	int moveDef = -1;             // index into DefTable::moveDefs; -1 = immobile
	bool canMove = false;
	bool canFly = false;          // an aircraft (no move class)
	AirDef air;                   // what it says about flying (air_defs.h)
	float metalCost = 0.0f;
	float energyCost = 0.0f;
	float buildTime = 0.0f;
	float mass = 100.0f;
	float rollingResistanceCoefficient = 0.05f;
	float atmosphericDragCoefficient = 1.0f;
	float radius = 0.0f;          // model radius
	float height = 0.0f;          // model height
	float separationDistance = 0.0f;  // gap units of this kind keep to others
	bool pushResistant = false;
	bool isFactory = false;
	// unit script (see unit_script.h): the engine's VFS paths, any case
	std::string scriptName;       // e.g. scripts/Units/ARMCK.cob; Lua scripts end in .lua
	std::string modelName;        // e.g. Units/ARMCK.s3o (under objects3d/)
	float maxWeaponReload = 0.0f; // longest weapon reload in seconds, 0 = unarmed
	float radarDistance = 0.0f;
	float sightDistance = 0.0f;   // UnitDef::losRadius in elmos (CUnit::losRadius is its integer part)

	// Economy (Recoil's UnitDef members of the same names). Amounts are per
	// second; a unit's slow update, twice a second, applies half of each.
	SResourcePack upkeep;             // metalUpkeep/energyUpkeep: used while activated; negative = made while activated
	SResourcePack resourceMake;       // metalMake/energyMake: made always, activated or not
	SResourcePack makesResources;     // makesMetal: made while activated and the upkeep was paid
	SResourcePack windGenerator;      // energy only: income is the wind strength, capped at this
	SResourcePack tidalGenerator;     // energy only: income is this times the map's tidal strength
	SResourcePack storage;            // added to the team's storage while the finished unit lives
	SResourcePack harvestStorage;
	float metalPerDeposit = 0.0f;    // fixed production at an occupied TITANS metal site
	float extractsMetal = 0.0f;       // extraction depth of a metal extractor
	float extractRange = 0.0f;        // the map's extractor radius, 0 for non-extractors
	bool activateWhenBuilt = false;
	bool onoffable = false;
	float cloakCost = 0.0f;           // energy per second while cloaked (cloaking is not simulated yet)
	float cloakCostMoving = 0.0f;
	float autoHeal = 0.0f;            // health per slow update
	float idleAutoHeal = 0.0f;        // health per slow update once idle for idleTime frames
	int idleTime = 600;
	float power = 0.0f;

	// Construction (builder.cpp, builder_cai.cpp, build_placement.cpp).
	float buildSpeed = 0.0f;          // workerTime
	float buildDistance = 128.0f;
	float repairSpeed = 0.0f;
	float reclaimSpeed = 0.0f;
	float resurrectSpeed = 0.0f;
	float captureSpeed = 0.0f;
	float terraformSpeed = 0.0f;
	bool canAssist = false;
	bool canBeAssisted = true;
	bool canRepair = false;
	bool canSelfRepair = false;
	bool canReclaim = false;
	bool canResurrect = false;
	bool canCapture = false;
	bool canRestore = false;
	bool reclaimable = true;
	bool capturable = true;
	bool repairable = true;
	bool fullHealthFactory = false;
	bool levelGround = true;
	float maxHeightDif = 0.0f;        // 40 * tan(maxSlope)
	float maxSlopeDeg = 0.0f;         // raw maxSlope in degrees (buildings)
	float minWaterDepth = -10e6f;
	float maxWaterDepth = 10e6f;
	float waterline = 0.0f;
	bool floatOnWater = false;
	bool needGeo = false;
	bool isBuilder = false;           // has build power and a build distance
	bool isBuilding = false;          // immobile with a yardmap
	bool isImmobile = false;
	bool isExtractor = false;         // extractsMetal > 0 on a map with an extractor radius
	bool isMobileBuilder = false;
	bool isStaticBuilder = false;
	float buildeeBuildRadius = -1.0f; // radius builders must reach; negative = the model radius
	std::string yardmap;              // raw yardmap string from the unit file
	// the same as xsize * zsize YardmapStates (build.h), facing south; empty
	// when the definition has no yardmap (the whole footprint blocks then)
	std::vector<uint8_t> yardmapCells;
	bool collidable = true;           // "blocking" in the unit file
	bool canGuard = true;
	// orders and states (CCommandAI::AllowedCommand, CUnit::PostInit)
	bool canFight = true;
	bool canPatrol = true;
	bool canRepeat = true;
	bool canAttack = true;
	bool canFireControl = true;
	bool canKamikaze = false;
	int numWeapons = 0;
	int combat = -1;                  // index into DefTable::combat.units, -1 = no combat definitions loaded
	int moveState = -1;               // MOVESTATE_NONE: the builder's, else manoeuvre
	int fireState = -1;               // FIRESTATE_NONE: the factory's, else fire at will
	bool buildRange3D = false;
	float maxRepairSpeed = 1e20f;
	int maxThisUnit = 32000;
	std::vector<std::string> buildOptionNames;  // what it can build, in the engine's order
	std::vector<int> buildOptions;    // the same as unit definition ids (unknown names dropped)

	bool IsMobileGround() const { return moveDef >= 0; }
	// UnitDef::IsAirUnit and its kinds
	bool IsAirUnit() const { return moveDef < 0 && canFly; }
	bool cantBeTransported = false;
	bool transportByEnemy = true;
	bool IsTransportUnit() const { return air.transportCapacity > 0; }
	bool IsHoveringAirUnit() const { return IsAirUnit() && (isBuilder || IsTransportUnit() || air.hoverAttack); }
	bool IsStrafingAirUnit() const { return IsAirUnit() && !(isBuilder || IsTransportUnit() || air.hoverAttack); }
	// Recoil creates a CExtractorBuilding for exactly these.
	bool RequiresMetalSite() const { return extractsMetal > 0 || metalPerDeposit > 0; }
	bool IsExtractorBuilding() const { return isBuilding && isExtractor && !isBuilder; }
};

// A kind of map feature: tree, rock, wreck, geothermal vent. Exported from the
// engine's FeatureDefs (see sim/oracle/).
struct FeatureDef {
	int id = -1;
	std::string name;
	std::string model;
	float mass = 1.0f;
	float health = 0.1f;
	float crushResistance = 1.0f;     // a move class crushes it when its crushStrength is at least this
	int xsize = 2, zsize = 2;         // footprint in squares
	bool collidable = true;           // "blocking" in Command's files
	bool destructable = true;
	bool reclaimable = true;
	bool autoreclaim = true;          // area reclaim and FIGHT orders pick it up ("autoreclaimable")
	bool geoThermal = false;
	bool upright = false;
	bool floating = false;            // does not sink in water (CFeature::UpdateVelocity)
	float metal = 0.0f;
	float energy = 0.0f;
	float reclaimTime = 1.0f;
	float radius = 0.0f;              // model radius
	float height = 0.0f;              // model height
	int deathFeature = -1;            // index into DefTable::featureDefs, -1 = leaves nothing

	// Command's tree rule (gfx_tree_feller.lua): worth energy only.
	bool IsTree() const { return metal == 0.0f && energy > 0.0f; }
};

// Rules that vary per game or per map rather than per unit.
struct GameRules {
	float waterDamageCost = 1.0f;     // speed factor for ground units in water
	bool noHoverWaterMove = false;
	float atmosphereDensity = 1.2f * 0.25f;   // mapinfo atmosphere.fluidDensity default
	float waterDensity = 960.0f * 0.25f;      // mapinfo water.fluidDensity default

	// modrules.lua, movement section. Defaults are Command's values.
	bool allowUnitCollisionOverlap = false;
	bool allowCrushingAlliedUnits = true;
	bool allowPushingEnemyUnits = false;
	bool allowSepAxisCollisionTest = false;
	float maxCollisionPushMultiplier = 1.0f;
	int unitQuadPositionUpdateRate = 3;               // engine default
	int groundUnitCollisionAvoidanceUpdateRate = 3;   // engine default

	// modrules.lua as the engine resolved it (the Game.* constants), read from
	// the "modRules" object of defs.json. Defaults are Command's values.
	bool constructionDecay = true;            // abandoned build frames decay
	int constructionDecayTime = 270;          // frames without build power before decay starts
	float constructionDecaySpeed = 0.03f;
	int multiReclaim = 1;
	int reclaimMethod = 0;                    // features: 0 gradual, 1 all at the end, n in n chunks
	int reclaimUnitMethod = 1;                // units: same scale
	float reclaimUnitEnergyCostFactor = 0.0f;
	float reclaimUnitEfficiency = 1.0f;
	float reclaimFeatureEnergyCostFactor = 0.0f;
	bool reclaimUnitDrainHealth = true;
	bool reclaimAllowEnemies = true;
	bool reclaimAllowAllies = true;
	float repairEnergyCostFactor = 0.0f;
	float resurrectEnergyCostFactor = 0.5f;
	float captureEnergyCostFactor = 0.0f;
	bool paralyzeOnMaxHealth = true;
	float paralyzeDeclineRate = 40.0f;
	bool nativeExcessSharing = true;          // the engine shares a team's surplus with its allies
	bool allowAircraftToLeaveMap = true;      // (allowAirPlanesToLeaveMap)
	bool allowAircraftToHitGround = true;
	bool enableSmoothMesh = true;
	int smoothMeshResDivider = 2;             // engine defaults; Command sets neither
	int smoothMeshSmoothRadius = 40;

	// Map resource constants. A negative extractor radius means "use each
	// definition's own extractRange" (the export bakes the map's value in).
	float extractorRadius = -1.0f;
};

class DefTable {
public:
	std::vector<MoveDef> moveDefs;
	std::vector<UnitDef> unitDefs;    // dense; look up with Find()
	std::vector<FeatureDef> featureDefs;  // optional; look up with FindFeatureDef()
	int largestFootprintSizeH = 0;    // largest half footprint among the move classes, in squares

	// Loads {"schema":"commandsim.defs.v1","moveDefs":[...],"unitDefs":[...]}.
	bool LoadJson(const Json& root, std::string& error);
	bool LoadJsonText(std::string_view text, std::string& error);

	// Loads {"schema":"commandsim.feature_defs.v1","featureDefs":[...]}. Separate
	// from the unit file; a sim without it simply has no features.
	bool LoadFeatureDefsJson(const Json& root, std::string& error);
	bool LoadFeatureDefsJsonText(std::string_view text, std::string& error);
	// Index into featureDefs, or -1. Names are lower case, as in the engine.
	int FindFeatureDef(std::string_view name) const;

	// Weapons, armor classes, hit volumes and the units' combat fields
	// ({"schema":"commandsim.combatdefs.v1", ...}, weapon_defs.cpp). Optional and
	// loaded after the unit definitions; without it units have no weapons.
	CombatDefs combat;
	bool LoadCombatDefsJson(const Json& root, std::string& error);
	bool LoadCombatDefsJsonText(std::string_view text, std::string& error);
	const CombatUnitDef* CombatOf(const UnitDef& ud) const {
		return (ud.combat >= 0 && size_t(ud.combat) < combat.units.size()) ? &combat.units[size_t(ud.combat)] : nullptr;
	}

	const UnitDef* Find(int unitDefId) const;
	const UnitDef* FindByName(std::string_view name) const;
	void AddWorldbreakerDefinition();
	void AddDeepSpaceRadarDefinition();
	void AddPlanetSiloDefinitions();
	void AddPlanetEconomyDefinitions();
	void AddPlanetProductionDefinitions();
	void AddPlanetCommanderDefinition();
	int FindMoveDef(std::string_view name) const;
	void AddHalleyDefinition();  // planetary ruleset, before any units are spawned

	// The mod rules found in the definitions file (see GameRules); Command's
	// defaults when the file has none. ApplyModRules copies them over the mod
	// part of `rules` and leaves the map part alone.
	GameRules modRules;
	bool hasModRules = false;
	void ApplyModRules(GameRules& rules) const;

private:
	// defs_economy.cpp
	static void LoadUnitEconomy(const Json& entry, UnitDef& ud);
	static void LoadUnitAir(const Json& entry, UnitDef& ud);   // defs_air.cpp
	static void LoadAirModRules(const Json& m, GameRules& r);
	static void ApplyAirModRules(const GameRules& m, GameRules& rules);
	void ResolveBuildOptions();
	void LoadModRules(const Json& root);

	std::vector<int> idToIndex_;
};

// Terrain speed multiplier for a move class at a square. The directional
// overload makes uphill slower than downhill; `dir` must be a flat unit vector.
float SquareSpeedMod(const MoveDef& md, const Map& map, const GameRules& rules, int sx, int sz);
float SquareSpeedMod(const MoveDef& md, const Map& map, const GameRules& rules, int sx, int sz, const Vec3& dir);
inline float PosSpeedMod(const MoveDef& md, const Map& map, const GameRules& rules, const Vec3& pos, const Vec3& dir) {
	return SquareSpeedMod(md, map, rules, ToSquare(pos.x / float(SQUARE_SIZE)), ToSquare(pos.z / float(SQUARE_SIZE)), dir);
}

GameRules RulesForMap(const Map& map);

}  // namespace commandsim
