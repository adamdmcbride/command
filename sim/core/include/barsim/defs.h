// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Game definitions the simulation runs on. They are loaded from a JSON file
// exported from BAR's own data (see sim/oracle/), never hand-written.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "barsim/air_defs.h"
#include "barsim/fmath.h"
#include "barsim/json.h"
#include "barsim/map.h"
#include "barsim/resource.h"
#include "barsim/weapon_defs.h"

namespace barsim {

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
	// lane M (R-0277): the rest of Recoil's MoveDef keys. BAR sets none of
	// them. The speed-mod multipliers and the heat and flow keys are read by
	// HAPFS only; allowDirectionalPathing too (IPathManager::
	// AllowDirectionalPathing is false for QTPFS: MoveDefHandler::PostSimInit
	// clears it there). preferShortestPath is QTPFS's NodeLayer::useShortestPath.
	enum { SPEEDMOD_MOBILE_BUSY_MULT = 0, SPEEDMOD_MOBILE_IDLE_MULT = 1, SPEEDMOD_MOBILE_MOVE_MULT = 2, SPEEDMOD_MOBILE_NUM_MULTS = 3 };
	float speedModMults[SPEEDMOD_MOBILE_NUM_MULTS + 1] = {1.0f, 1.0f, 1.0f, 0.0f};
	bool heatMapping = false;
	bool flowMapping = true;
	float heatMod = (1.0f / (30 * 2)) * 0.25f;
	float flowMod = 1.0f;
	int heatProduced = 30 * 2;
	bool allowDirectionalPathing = false;
	bool preferShortestPath = false;
	// isSubmarine, or a ground class that may go deeper than it is tall
	bool isSubmersible = false;
	// a0d4241b1 (2026.09.03): isSubmersible, or a floater whose hull sits above
	// its deepest water (waterline > 0 && maxWaterDepth > waterline): Recoil's
	// hasUnderwaterCollision. Sim::SetEngineVersion picks one of the two.
	bool isSubmersibleOld = false;
	bool hasUnderwaterCollision = false;
	bool IsComplexSubmersible() const { return isSubmersible && overrideUnitWaterline; }

	// Builds a MoveDef from one raw entry of BAR's gamedata/movedefs.lua,
	// applying the same defaults and conversions as the engine.
	static MoveDef FromRaw(const Json& table);

	float GetDepthMod(float height) const;
	bool FloatOnWater() const { return speedModClass == Hover || speedModClass == Ship; }
	// Radius of the smallest circle that contains the footprint.
	float FootprintMinExteriorRadius() const;
	// Radius of the largest circle the footprint contains.
	float FootprintMaxInteriorRadius() const { return (float(std::max(xsize, zsize)) * 0.5f * float(SQUARE_SIZE)) * 1.0f; }
	// 0 for a square footprint, toward 1 the more elongated it is.
	float FootprintAxisStretchFactor() const;
};

// NOT RECOIL: what a game hands in of its units' Lua scripts, for a Sim that does not run them.
struct ScriptTurn { float to = 0.0f, speed = 0.0f; };   // degrees or elmos; a second
// A factory's script: how long it takes to open (factory.cpp).
struct ScriptedFactory {
	int openFrames = 0;                 // its sleeps, after its moves if it waits on them
	bool waitsOnMoves = false;
	const char* door = "";              // the pieces that move along x
	const char* crane = "";
	ScriptTurn doorOpen{}, doorClosed{}, craneOpen{}, craneClosed{}, craneFar{}, craneNear{}, craneIdle{};
};
// A walking builder's script: the arm it must turn before it builds (builder.cpp).
struct ScriptedArm { ScriptTurn walk[13], stand, build, rest; };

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
	float groundFrictionCoefficient = 0.01f;   // skids and drops (Recoil's default; BAR sets none)
	float slideTolerance = 0.0f;              // 0: a slope never starts a skid (BAR sets none)
	float radius = 0.0f;          // model radius
	float height = 0.0f;          // model height
	float separationDistance = 0.0f;  // gap units of this kind keep to others
	bool pushResistant = false;
	uint16_t buildingMask = 1;   // UnitDef::buildingMask (raw tag; 1 = normal building)
	bool isFactory = false;
	// unit script (see unit_script.h): the engine's VFS paths, any case
	const ScriptedFactory* scriptedFactory = nullptr;
	const ScriptedArm* scriptedArm = nullptr;
	std::string scriptName;       // e.g. scripts/Units/ARMCK.cob; Lua scripts end in .lua
	std::string modelName;        // e.g. Units/ARMCK.s3o (under objects3d/)
	float maxWeaponReload = 0.0f; // longest weapon reload in seconds, 0 = unarmed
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
	std::vector<int> buildOptions;    // the same as unit definition ids (unknown names dropped), then the tagged ones
	// Tags (unit_tags.cpp, WP-PA-15): what a tag expression over units matches.
	// Each unit carries its name, its "faction", the "tags" its definition
	// declares, its kind (factory, builder, building, air, transport), its
	// combat categories once those are loaded, and "builtby:<builder>" for
	// every builder whose buildOptions name it. A builder also builds every
	// unit that "buildTags" matches or that declares "builtby:<its name>",
	// after its named options, in definition order. BAR's data declares none,
	// so its lists are the named ones exactly.
	std::vector<std::string> tags;    // lower case, sorted, unique
	std::vector<std::string> declaredTags;   // "tags" (and "faction") as the definition gives them
	std::string buildTags;            // a tag expression, empty = none
	std::string transportTags;        // a tag expression: only what it matches may be carried
	std::vector<int> transportable;   // transportTags resolved: unit definition ids, sorted
	bool HasTransportTags() const { return !transportTags.empty(); }

	bool IsMobileGround() const { return moveDef >= 0; }
	// UnitDef::IsAirUnit and its kinds
	bool IsAirUnit() const { return moveDef < 0 && canFly; }
	bool cantBeTransported = false;
	bool transportByEnemy = true;
	bool IsTransportUnit() const { return air.transportCapacity > 0; }
	bool IsHoveringAirUnit() const { return IsAirUnit() && (isBuilder || IsTransportUnit() || air.hoverAttack); }
	bool IsStrafingAirUnit() const { return IsAirUnit() && !(isBuilder || IsTransportUnit() || air.hoverAttack); }
	// Recoil creates a CExtractorBuilding for exactly these.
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
	bool collidable = true;           // "blocking" in BAR's files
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

	// BAR's tree rule (gfx_tree_feller.lua): worth energy only.
	bool IsTree() const { return metal == 0.0f && energy > 0.0f; }
};

// Rules that vary per game or per map rather than per unit.
struct GameRules {
	float waterDamageCost = 1.0f;     // speed factor for ground units in water
	bool noHoverWaterMove = false;
	float atmosphereDensity = 1.2f * 0.25f;   // mapinfo atmosphere.fluidDensity default
	float waterDensity = 960.0f * 0.25f;      // mapinfo water.fluidDensity default

	// modrules.lua, movement section. Defaults are BAR's values.
	bool allowUnitCollisionOverlap = false;
	bool allowCrushingAlliedUnits = true;
	bool allowPushingEnemyUnits = false;
	bool allowSepAxisCollisionTest = false;
	float maxCollisionPushMultiplier = 1.0f;
	int unitQuadPositionUpdateRate = 3;               // engine default
	int groundUnitCollisionAvoidanceUpdateRate = 3;   // engine default

	// modrules.lua as the engine resolved it (the Game.* constants), read from
	// the "modRules" object of defs.json. Defaults are BAR's values.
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
	int smoothMeshResDivider = 2;             // engine defaults; BAR sets neither
	int smoothMeshSmoothRadius = 40;
	// 1c63435d8 (2026.09.03): modrules system.forcedMapGravityStrength, when a
	// number, overrides the map's gravity (elmos/s^2); negative when unset
	float forcedMapGravityStrength = -1.0f;
	// 3929fd229 (2026.11.06): modrules construction.useYardmapsForQueuedBuildOverlap
	bool useYardmapsForQueuedBuildOverlap = false;
	bool hasForcedMapGravity = false;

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

	// Loads {"schema":"barsim.defs.v1","moveDefs":[...],"unitDefs":[...]}.
	bool LoadJson(const Json& root, std::string& error);
	bool LoadJsonText(std::string_view text, std::string& error);

	// Loads {"schema":"barsim.feature_defs.v1","featureDefs":[...]}. Separate
	// from the unit file; a sim without it simply has no features.
	bool LoadFeatureDefsJson(const Json& root, std::string& error);
	bool LoadFeatureDefsJsonText(std::string_view text, std::string& error);
	// Index into featureDefs, or -1. Names are lower case, as in the engine.
	int FindFeatureDef(std::string_view name) const;

	// Weapons, armor classes, hit volumes and the units' combat fields
	// ({"schema":"barsim.combatdefs.v1", ...}, weapon_defs.cpp). Optional and
	// loaded after the unit definitions; without it units have no weapons.
	CombatDefs combat;
	bool LoadCombatDefsJson(const Json& root, std::string& error);
	bool LoadCombatDefsJsonText(std::string_view text, std::string& error);
	const CombatUnitDef* CombatOf(const UnitDef& ud) const {
		return (ud.combat >= 0 && size_t(ud.combat) < combat.units.size()) ? &combat.units[size_t(ud.combat)] : nullptr;
	}

	// A tag expression (unit_tags.cpp): tags joined by '|' (or), '&' (and)
	// and '-' (and not), read left to right with no precedence; parentheses
	// group. `out[i]` is 1 when unitDefs[i] matches. A tag no unit carries is
	// an error unless `unknownMatchesNothing`.
	bool MatchTags(std::string_view expr, std::vector<uint8_t>& out, std::string& error, bool unknownMatchesNothing = false) const;
	bool HasTag(const UnitDef& ud, std::string_view tag) const;
	// marks the units with `tag` (lower case) in `out`; false when none has it
	bool MarkTag(const std::string& tag, std::vector<uint8_t>& out) const;
	bool CanCarry(const UnitDef& transport, int unitDefId) const {
		return !transport.HasTransportTags() || std::binary_search(transport.transportable.begin(), transport.transportable.end(), unitDefId);
	}

	const UnitDef* Find(int unitDefId) const;
	const UnitDef* FindByName(std::string_view name) const;
	int FindMoveDef(std::string_view name) const;

	// The mod rules found in the definitions file (see GameRules); BAR's
	// defaults when the file has none. ApplyModRules copies them over the mod
	// part of `rules` and leaves the map part alone.
	GameRules modRules;
	bool hasModRules = false;
	void ApplyModRules(GameRules& rules) const;

	// Recoil's data for what the export lacks (Sim::Init calls it with on; off
	// is the data as loaded). BAR's scavengers copy every unit definition as
	// "<name>_scav" (gamedata/unitdefs_post.lua, createScavengerUnitDefs)
	// after the unit files were read, so the tags the export reads from those
	// files are missing from the copies, which Recoil gives the tags of their
	// originals (a table.copy): the hit volume's cylinder axis, holdsteady,
	// usepiececollisionvolumes, the weapon mounts' own tags, maxslope and
	// pushresistant (and decloakonfire, which BAR's scavengers set to true).
	// With it on, a "<name>_scav" without them takes them from "<name>", and
	// any other cylinder without a unit-file axis takes the axis its resolved
	// scales give (Recoil's FixTypeAndScale leaves only the axis scale apart).
	void UseRecoilExactData(bool on);

private:
	// UseRecoilExactData: each corrected definition as loaded [0] and with
	// its original's tags [1]
	struct ExactCombatUnit { size_t index; CombatUnitDef def[2]; };
	struct ExactUnit { size_t index; float maxSlopeDeg[2]; bool pushResistant[2]; };
	std::vector<ExactCombatUnit> exactCombatUnits_;
	std::vector<ExactUnit> exactUnits_;

	// defs_economy.cpp
	static void LoadUnitEconomy(const Json& entry, UnitDef& ud);
	static void LoadUnitAir(const Json& entry, UnitDef& ud);   // defs_air.cpp
	static void LoadAirModRules(const Json& m, GameRules& r);
	static void ApplyAirModRules(const GameRules& m, GameRules& rules);
	void ResolveBuildOptions();
	void LoadModRules(const Json& root);
	// unit_tags.cpp
	bool ResolveTags(std::string& error, bool strict);
	bool ResolveTargetTags(std::string& error);
	std::vector<std::vector<int>> tagIndex_;           // tagNames_[i]'s units (indices into unitDefs)
	std::vector<std::string> tagNames_;                // sorted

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

}  // namespace barsim
