// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A unit's weapons (Recoil's CWeapon and its subclasses) and what a unit
// itself keeps for them (CUnit::curTarget and friends). The functions are Sim
// members with CWeapon's names: weapon.cpp (creation, slow-update draws),
// weapon_base.cpp (Update, aiming, firing, targets), weapon_targeting.cpp
// (TestTarget, TestRange, line of fire, GenerateWeaponTargets), trace_ray.cpp,
// weapon_beam.cpp (CBeamLaser), weapon_cannon.cpp (CCannon),
// weapon_missile.cpp (CMissileLauncher, CLaserCannon), weapon_projectile.cpp.
#pragma once

#include <cstdint>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/weapon_defs.h"

namespace barsim {

// SWeaponTarget (Sim/Weapons/WeaponTarget.h). Units and projectiles are named
// by id.
struct WeaponTarget {
	enum Type : uint8_t { None, Unit, Pos, Intercept };
	Type type = None;                 // indicates if we have a target and what type
	bool isUserTarget = false;
	bool isAutoTarget = false;
	bool isManualFire = false;
	int unitId = -1;                  // if type == Unit: the targeted unit
	int interceptId = -1;             // if type == Intercept: the projectile we target for interception
	Vec3 groundPos;                   // if type == Pos: the ground position

	static WeaponTarget OfUnit(int unitId, bool userTarget = false, bool autoTarget = false) {
		WeaponTarget t;
		t.type = Unit; t.isUserTarget = userTarget; t.isAutoTarget = autoTarget; t.unitId = unitId;
		return t;
	}
	static WeaponTarget OfPos(const Vec3& p, bool userTarget = false, bool autoTarget = false) {
		WeaponTarget t;
		t.type = Pos; t.isUserTarget = userTarget; t.isAutoTarget = autoTarget; t.groundPos = p;
		return t;
	}
	bool operator!=(const WeaponTarget& other) const {
		if (type != other.type) return true;
		if (isUserTarget != other.isUserTarget) return true;
		if (isAutoTarget != other.isAutoTarget) return true;
		if (isManualFire != other.isManualFire) return true;
		switch (type) {
			case None: return false;
			case Unit: return (unitId != other.unitId);
			case Pos: return !groundPos.Equals(other.groundPos);   // float3::operator!=
			case Intercept: return (interceptId != other.interceptId);
		}
		return false;
	}
	bool operator==(const WeaponTarget& other) const { return !(*this != other); }
};

// UnitDefWeapon::burstControlWhenOutOfArc
constexpr int BURST_CONTROL_OUT_OF_ARC_HOLD = 1;

struct Weapon {
	int def = -1;                     // index into CombatDefs::weaponDefs; -1 = no definition loaded for it
	WeaponType type = WeaponType::Unknown;
	// CWeapon::SlowUpdate draws these from the synced stream; they are what
	// makes a shot miss (accuracy) and mis-lead a moving target
	Vec3 errorVector;
	Vec3 errorVectorAdd;
	float predictSpeedMod = 1.0f;     // how the weapon predicts the speed of the units goes -> 1 when experience increases

	// ---- CWeapon, in its order ----
	int slavedTo = -1;                // weapon number whose target this one copies, -1 = none
	int weaponNum = -1;               // ordering among owner's weapons
	int aimFromPiece = -1;            // script pieces
	int muzzlePiece = -1;
	int reaimTime = GAME_SPEED >> 1;  // time between successive reaims in ticks
	int reloadTime = 1;               // time between successive fires in ticks
	int reloadStatus = 0;             // next tick the weapon can fire again
	int salvoDelay = 0;               // delay between shots in a salvo
	int salvoSize = 1;                // number of shots in a salvo
	int projectilesPerShot = 1;       // number of projectiles per shot
	int nextSalvo = 0;                // when the next shot in the current salvo will fire
	int salvoLeft = 0;                // number of shots left in current salvo
	int salvoWindup = 0;              // delay before first shot (in frames)
	int ttl = 1;                      // flight time for most projectile type weapons except for Starburst
	float range = 1.0f;
	float projectileSpeed = 1.0f;
	float accuracyError = 0.0f;       // inaccuracy of whole salvo
	float sprayAngle = 0.0f;          // inaccuracy of individual shots inside salvo
	bool hasBlockShot = false;        // set when the script has a BlockShot() function for this weapon
	bool hasTargetWeight = false;     // set when there's a TargetWeight() function for this weapon
	bool angleGood = false;           // set when script indicated ready to fire
	bool avoidTarget = false;         // set when the script wants the weapon to pick a new target
	bool onlyForward = false;         // can only fire in the forward direction of the unit
	bool doTargetGroundPos = false;
	bool noAutoTarget = false;
	uint32_t badTargetCategory = 0;   // targets in this category get a lot lower targeting priority
	uint32_t onlyTargetCategory = 0xffffffffu;
	float buildPercent = 0.0f;        // stockpile
	int numStockpiled = 0;
	int numStockpileQued = 0;
	int lastAimedFrame = 0;           // when the last AimWeapon script callin was performed
	int lastTargetRetry = -100;       // when we last recalculated target selection
	float maxForwardAngleDif = 0.0f;  // for onlyForward/!turret weapons
	float maxMainDirAngleDif = -1.0f; // for !onlyForward/turret weapons, max. angle from <mainDir> the weapon can aim
	float heightBoostFactor = -1.0f;  // controls cannon range height boost
	float autoTargetRangeBoost = 0.0f;
	unsigned avoidFlags = 0;
	unsigned collisionFlags = 0;
	Vec3 relAimFromPos{0.0f, 1.0f, 0.0f};        // aimFromPos relative to the unit
	Vec3 aimFromPos;                             // absolute weapon pos
	Vec3 relWeaponMuzzlePos{0.0f, 1.0f, 0.0f};   // position of the firepoint
	Vec3 weaponMuzzlePos;
	Vec3 weaponDir;
	Vec3 mainDir{0.0f, 0.0f, 1.0f};              // main aiming-direction of weapon
	Vec3 wantedDir{0.0f, 1.0f, 0.0f};            // norm(currentTargetPos - weaponMuzzlePos)
	Vec3 lastRequestedDir{0.0f, -1.0f, 0.0f};    // last angle we called the script with
	Vec3 salvoError;                             // error vector for the whole salvo
	float muzzleFlareSize = 1.0f;
	float weaponAimAdjustPriority = 1.0f;
	bool fastAutoRetargeting = false;
	bool fastQueryPointUpdate = false;
	int accurateLeading = 0;
	int burstControlWhenOutOfArc = 0;
	WeaponTarget currentTarget;
	Vec3 currentTargetPos;
	// projectiles that are on the way to our interception zone
	// (interceptors only: CInterceptHandler::Update adds, their death removes)
	std::vector<int> incomingProjectileIDs;

	// ---- CPlasmaRepulser ----
	bool shieldEnabled = true;
	float shieldCurPower = 0.0f;
	int shieldRechargeDelay = 0;                 // frames
	Vec3 shieldLastMuzzlePos;
	Vec3 shieldDeltaMuzzlePos;
	std::vector<int> shieldQuads;
	// a repulsor (shield.repulser): the projectiles it is pushing now
	// (CPlasmaRepulser::repulsedProjectiles; each one's death takes it off)
	std::vector<int> shieldRepulsed;

	// ---- CBeamLaser ----
	float salvoDamageMult = 1.0f;
	Vec3 oldDir;
	// CBeamLaser::SweepFireState (sweepFire): hashed only for a weapon that sweeps
	bool sweepFire = false;                      // its definition's sweepFire (not state)
	bool sweepFiring = false;
	bool sweepDamageAllies = false;
	Vec3 sweepInitPos, sweepGoalPos;             // 3D
	Vec3 sweepInitDir, sweepGoalDir, sweepCurrDir, sweepTempDir;
	float sweepInitDst = 0.0f, sweepGoalDst = 0.0f; // 2D
	float sweepCurrDst = 0.0f;                   // 3D (!)
	float sweepStartAngle = 0.0f;                // radians
	// ---- CCannon ----
	Vec3 lastTargetVec;                          // cached input for GetWantedDir
	Vec3 lastLaunchDir{0.0f, -1.0f, 0.0f};       // cached result for GetWantedDir
	float rangeBoostFactor = 1.0f;               // this is used to keep range true to range tag
	float gravity = 0.0f;                        // projectile gravity
	bool dropTorpedoes = false;                  // a torpedo launcher of an aircraft (CBombDropper with useTorps)
	bool IsBombDropper() const { return type == WeaponType::AircraftBomb || dropTorpedoes; }
	bool highTrajectory = false;                 // indicates high trajectory on/off state
	// ---- CMissileLauncher (nothing of its own), CLaserCannon (range rounded) ----

	// NOT RECOIL: a weapon type whose firing is not ported runs everything
	// up to the point of fire and stops there; this counts the salvos it
	// would have fired (the synced stream leaves Recoil's at the first)
	int unportedSalvos = 0;

	// CNoWeapon::SlowUpdate does nothing and CPlasmaRepulser's (shields) does
	// not draw; every other weapon class runs CWeapon::SlowUpdate
	bool DrawsOnSlowUpdate() const { return type != WeaponType::NoWeapon && type != WeaponType::Shield; }
	bool HaveTarget() const { return currentTarget.type != WeaponTarget::None; }
	bool HaveUnitTarget() const { return currentTarget.type == WeaponTarget::Unit; }
	bool HavePosTarget() const { return currentTarget.type == WeaponTarget::Pos; }

	// What its vectors were last worked out from (Sim::WeaponUpdateWeaponVectors),
	// so that a weapon on a unit that stands still keeps them. Derived, not synced.
	struct VectorSource {
		uint64_t model = 0;           // LocalModel::Version; 0: work them out
		int aimFromPiece = -1, muzzlePiece = -1;
		Vec3 pos, frontdir, rightdir, updir;
		Vec3 aimFromPos;              // before the test against the ground
	};
	VectorSource vectorSource;
};

// What CUnit keeps for its weapons.
struct UnitWeaponState {
	WeaponTarget curTarget;           // CUnit::curTarget: what an order told the unit to attack
	int lastFireWeapon = 0;           // frame a weapon last fired
	float reloadSpeed = 1.0f;         // grows with experience
	float maxRange = 0.0f;            // the longest of its weapons' ranges
	bool useHighTrajectory = false;   // CMD_TRAJECTORY
	float lastMuzzleFlameSize = 0.0f;
	Vec3 lastMuzzleFlameDir{0.0f, 1.0f, 0.0f};
	bool weaponsInited = false;
	// CUnit::lastFlareDrop and incomingMissiles (SIM-WEAP): only a unit that can
	// drop flares keeps them, and only its are hashed
	bool flares = false;              // its definition's canDropFlare (not state)
	int lastFlareDrop = 0;
	int incomingMissiles[8] = {-1, -1, -1, -1, -1, -1, -1, -1};   // MAX_INCOMING_MISSILES; projectile ids, -1 = free
};

// CUnit::losStatus bits (Sim/Units/Unit.h)
enum {
	LOS_INLOS      = (1 << 0),  // the unit is currently in the los of the allyteam
	LOS_INRADAR    = (1 << 1),  // the unit is currently in radar from the allyteam
	LOS_PREVLOS    = (1 << 2),  // the unit has previously been in los from the allyteam
	LOS_CONTRADAR  = (1 << 3),  // the unit has continuously been in radar since it was last inlos by the allyteam
};

}  // namespace barsim
