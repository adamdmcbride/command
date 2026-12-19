// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What combat reads from the game's definitions, as the engine resolved them
// (sim/oracle: combat_defs.json): armor classes, weapon definitions
// (Recoil's WeaponDef), a unit definition's weapon mounts (UnitDefWeapon) and
// its combat fields, hit volumes (CollisionVolume) and model midpoints for
// units and features. Loaded by DefTable::LoadCombatDefsJson; a DefTable
// without it has no weapons and the sim behaves as before.
//
// Values are in the engine's own units, as its Lua tables give them: speeds in
// elmos per frame, accelerations per frame squared, turn rates in radians per
// frame, reload / burst rate / beam time in seconds, angles as noted.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/json.h"

namespace barsim {

// Recoil's weapon classes (WeaponDef::type, CWeaponLoader::LoadWeapon).
enum class WeaponType : uint8_t {
	Unknown, Cannon, LaserCannon, BeamLaser, MissileLauncher, EmgCannon, Flame, StarburstLauncher,
	TorpedoLauncher, DGun, LightningCannon, Melee, Shield, Rifle, AircraftBomb, NoWeapon,
};
const char* WeaponTypeName(WeaponType type);
WeaponType WeaponTypeFromName(std::string_view name);

// CollisionVolume as a definition gives it (before it is fitted to a model).
struct CollisionVolumeDef {
	enum Shape : uint8_t { Ellipsoid = 0, Cylinder = 1, Box = 2, Sphere = 3 };
	bool present = false;
	Shape type = Sphere;
	int primaryAxis = 2;              // cylinders: 0 = x, 1 = y, 2 = z
	Vec3 scales{1.0f, 1.0f, 1.0f};    // full axis lengths
	Vec3 offsets;                     // from the model's midpoint
	float boundingRadius = 1.0f;
	bool defaultToSphere = false;
	bool defaultToFootPrint = false;
	bool defaultToPieceTree = false;  // usePieceCollisionVolumes
	bool useContHitTest = true;
};

// S3DModel's bounds: where a unit's midpoint is relative to its position.
struct ModelBounds {
	bool present = false;
	Vec3 mins, maxs, mid;
};

struct WeaponDef {
	int id = -1;                      // the engine's weapon definition id
	std::string name;                 // lower case: unit name .. "_" .. weapon key
	std::string typeName;
	WeaponType type = WeaponType::Unknown;

	// DamageArray
	std::vector<float> damages;       // per armor class
	float impulseFactor = 1.0f;
	float impulseBoost = 0.0f;
	float craterMult = 1.0f;
	float craterBoost = 0.0f;
	float paralyzeDamageTime = 10.0f; // seconds
	float damageAreaOfEffect = 4.0f;  // a radius (the tag's diameter halved)
	float craterAreaOfEffect = 4.0f;
	float edgeEffectiveness = 0.0f;
	float explosionSpeed = 0.0f;
	float dynDamageExp = 0.0f, dynDamageMin = 0.0f, dynDamageRange = 0.0f;
	bool dynDamageInverted = false;

	// targeting and aiming
	float range = 10.0f;
	float heightMod = 0.2f;
	float targetBorder = 0.0f;
	float cylinderTargeting = 0.0f;
	float proximityPriority = 1.0f;
	float heightBoostFactor = -1.0f;
	float maxAngle = 0.0f;            // "tolerance": as the engine exposes it
	float fireTolerance = 3640.0f;    // "firetolerance", TA angle units (BAR's file, else the engine's default)
	bool turret = false;
	bool onlyForward = false;
	bool fixedLauncher = false;
	int highTrajectory = 2;
	bool allowNonBlockingAim = false;
	bool noAutoTarget = false;
	bool manualFire = false;
	bool canAttackGround = true;
	bool sweepFire = false;
	std::vector<std::string> onlyTargetCategoryNames;
	uint32_t onlyTargetCategory = 0xffffffffu;

	// accuracy
	float accuracy = 0.0f;            // the sine the engine turns the tag into
	float sprayAngle = 0.0f;
	float movingAccuracy = 0.0f;
	float targetMoveError = 0.0f;
	float leadLimit = -1.0f;
	float leadBonus = 0.0f;
	float predictBoost = 0.0f;
	float ownerExpAccWeight = 0.0f;

	// firing
	float reload = 1.0f;              // seconds
	float salvoDelay = 0.1f;          // seconds ("burstRate")
	int salvoSize = 1;                // "burst"
	int projectilesPerShot = 1;       // "projectiles"
	float windup = 0.0f;
	float energyCost = 0.0f;
	float metalCost = 0.0f;
	bool stockpile = false;
	float stockpileTime = 30.0f;      // frames
	bool waterWeapon = false;
	bool fireSubmersed = false;
	bool subMissile = false;
	bool paralyzer = false;
	bool impactOnly = false;
	bool noSelfDamage = false;
	bool noExplode = false;
	bool selfExplode = false;         // "burnblow"
	int targetable = 0;
	int interceptor = 0;
	bool interceptSolo = true;
	float coverageRange = 0.0f;

	// projectile
	float projectileSpeed = 0.0f;     // elmos per frame
	float startVelocity = 0.0f;
	float weaponAcceleration = 0.0f;
	float turnRate = 0.0f;
	float flightTime = 0.0f;          // frames
	float trajectoryHeight = 0.0f;
	float wobble = 0.0f;
	float dance = 0.0f;
	float myGravity = 0.0f;
	bool gravityAffected = false;
	bool tracks = false;
	float uptime = 0.0f;
	float collisionSize = 0.05f;
	float size = 0.0f;
	float sizeGrowth = 0.0f;
	float duration = 0.05f;
	float falloffRate = 0.5f;         // "fallOffRate" (BAR's file, else the engine's default)
	float fireStarter = 0.0f;
	bool waterBounce = false, groundBounce = false;
	float bounceSlip = 1.0f, bounceRebound = 1.0f;
	int numBounce = -1;

	// beams
	float beamTime = 1.0f;            // seconds
	bool beamBurst = false;
	int beamTTL = 0;
	float minIntensity = 0.0f;
	float intensity = 0.0f;
	bool largeBeamLaser = false;
	bool laserHardStop = false;

	// what the weapon will not fire through, and what its projectile ignores
	bool avoidFriendly = true, avoidFeature = true, avoidNeutral = false, avoidGround = true, avoidCloaked = false;
	bool noEnemyCollide = false, noFriendlyCollide = false, noFeatureCollide = false, noNeutralCollide = false;
	bool noFireBaseCollide = true, noNonTargetCollide = false, noGroundCollide = false;

	// what WeaponDef's constructor derives (weapon_defs.cpp)
	float maxFireAngle = 0.0f;        // cos(firetolerance)
	int salvoWindupFrames = 0;        // int(windup * GAME_SPEED)
	unsigned collisionFlags = 0;      // Collision:: bits from the collide* tags
	// BAR's customParams the weapon gadgets read (raw file, absent: unset)
	float preaimRange = 0.0f;         // customparams.preaim_range
	bool excludePreaim = false;       // customparams.exclude_preaim

	// shields (part 2)
	bool isShield = false;
	float shieldRadius = 0.0f, shieldPower = 0.0f, shieldPowerRegen = 0.0f;
	float shieldStartingPower = 0.0f, shieldPowerRegenEnergy = 0.0f, shieldEnergyUse = 0.0f;
	int shieldRechargeDelay = 0;      // frames
	bool shieldRepulser = false, smartShield = false, exteriorShield = false;
	int shieldInterceptType = 0, interceptedByShieldType = 0;
	// SIM-WEAP: a repulsor's push (shield.force, shield.maxSpeed)
	float shieldForce = 0.0f, shieldMaxSpeed = 0.0f;

	float Damage(int armorType) const {
		return (armorType >= 0 && size_t(armorType) < damages.size()) ? damages[size_t(armorType)] : (damages.empty() ? 0.0f : damages[0]);
	}
};

// UnitDefWeapon: one weapon mount of a unit definition.
struct UnitDefWeapon {
	std::string defName;
	int def = -1;                     // index into CombatDefs::weaponDefs
	int slavedTo = 0;                 // 1-based weapon number it follows, 0 = none
	float maxMainDirAngleDif = -1.0f; // cosine of the half arc (-1 = all round)
	Vec3 mainDir{0.0f, 0.0f, 1.0f};
	std::vector<std::string> badTargetNames, onlyTargetNames;
	uint32_t badTargetCat = 0;
	uint32_t onlyTargetCat = 0xffffffffu;
	// tag expressions (unit_tags.cpp, WP-PA-15), each given its own category
	// bit at load; empty in BAR's data. "targetPriorityTags" (an ordered list)
	// sets both: the first entry is preferred, the rest are bad targets.
	std::string onlyTargetTags, badTargetTags;
	// the mount's own tags, which the engine does not show Lua (BAR's unit
	// files, "raw.weaponmounts" in the export; absent: the engine's defaults)
	float weaponAimAdjustPriority = 1.0f;
	bool fastAutoRetargeting = false;
	bool fastQueryPointUpdate = false;
	int accurateLeading = 0;
	int burstControlWhenOutOfArc = 0;
};

// A unit definition's combat side.
struct CombatUnitDef {
	std::string name;
	std::vector<UnitDefWeapon> weapons;
	int armorType = 0;
	float armoredMultiple = 1.0f;
	std::vector<std::string> categoryNames, noChaseCategoryNames;
	uint32_t category = 0;
	uint32_t noChaseCategory = 0;
	bool canAttack = true, canFight = true, canManualFire = false, canKamikaze = false, canAttackWater = false;
	float kamikazeDist = 0.0f;
	bool kamikazeUseLOS = false;      // lane M: GetEnemyUnits instead of GetEnemyUnitsNoLosTest
	bool strafeToAttack = false, stopToAttack = false, hideDamage = false, holdSteady = false, decloakOnFire = true;
	int highTrajectoryType = 0;
	float maxWeaponRange = 0.0f;
	int selfDCountdown = 5;
	float selfDCountdownSeconds = 5.0f;   // (2026.11.06: read as seconds, UnitDef::selfDCountdown float)
	bool canSelfD = true;              // UnitDef::canSelfD (canSelfDestruct)
	std::string selfDExplosion, deathExplosion, corpse;
	int selfDExplosionDef = -1, deathExplosionDef = -1;   // indices into weaponDefs
	float autoHeal = 0.0f, idleAutoHeal = 0.0f;           // per slow update, as the engine holds them
	int idleTime = 0;
	bool capturable = true, repairable = true, collide = true;
	float mass = 0.0f, seismicSignature = 0.0f, losHeight = 0.0f, power = 0.0f, minCollisionSpeed = 1.0f;
	int flankingBonusMode = 0;
	float flankingBonusMax = 1.0f, flankingBonusMin = 1.0f, flankingBonusMobilityAdd = 0.01f;
	Vec3 flankingBonusDir{1.0f, 0.0f, 0.0f};
	bool usePieceCollisionVolumes = false;
	CollisionVolumeDef collisionVolume;
	ModelBounds model;
	// BAR's customParams.objectify (walls, dragon's teeth): gadgets treat the
	// unit as scenery
	bool objectify = false;
	// SIM-WEAP: flares (UnitDef::canDropFlare and the rest, as LuaUnitDefs gives
	// them: flareTime and flareSalvoDelay in frames, flareReloadTime and
	// flareDelay in seconds)
	bool canDropFlare = false;
	float flareReloadTime = 5.0f, flareDelay = 0.3f, flareEfficiency = 0.5f;
	Vec3 flareDropVector;
	int flareTime = 3 * 30, flareSalvoSize = 4, flareSalvoDelay = 0;
	bool HasCategory(std::string_view name) const {
		for (const std::string& n : categoryNames) if (n == name) return true;
		return false;
	}
};

struct CombatFeatureDef {
	std::string name;
	float maxHealth = 0.0f;
	bool destructable = true, burnable = false;
	// FeatureDef::resurrectable: 0 = never, 1 = always, -1 = only as the first
	// wreck of a unit (not what a destroyed wreck leaves)
	int resurrectable = -1;
	std::string deathFeature;
	CollisionVolumeDef collisionVolume;
	ModelBounds model;
};

struct CombatDefs {
	bool loaded = false;
	std::vector<std::string> armorTypes;      // armor class names by index (0 = "default")
	std::vector<std::string> categories;      // category names by bit
	std::vector<WeaponDef> weaponDefs;
	std::vector<CombatUnitDef> units;
	std::vector<CombatFeatureDef> features;

	// {"schema":"barsim.combatdefs.v1", ...}; see sim/oracle/barsim_oracle.lua
	bool LoadJson(const Json& root, std::string& error);
	bool LoadJsonText(std::string_view text, std::string& error);

	int FindWeaponDef(std::string_view name) const;         // by name, lower case
	const WeaponDef* WeaponDefById(int engineId) const;
	const CombatUnitDef* FindUnit(std::string_view name) const;
	const CombatFeatureDef* FindFeature(std::string_view name) const;
	int ArmorTypeByName(std::string_view name) const;       // -1 = unknown
	// The bit of a category name (CCategoryHandler); 0 for an unknown one.
	uint32_t CategoryBit(std::string_view name) const;
	uint32_t CategoryMask(const std::vector<std::string>& names) const;
	// How many unit definitions mount a weapon of each type (for reports).
	std::vector<std::pair<WeaponType, int>> UnitsPerWeaponType() const;
};

}  // namespace barsim
