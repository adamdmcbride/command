// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Damage, death and what flies: hit volumes (Recoil's CollisionVolume), the
// damage array an explosion carries (DynDamageArray), explosions
// (CExplosionParams), craters (CBasicMapDamage), a unit's and a feature's
// combat state, and the events a client draws from. The functions that work
// on them are Sim members: collision_volume.cpp, damage.cpp, explosion.cpp,
// map_damage.cpp, unit_death.cpp, feature_damage.cpp, skid.cpp, projectile.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "barsim/sync_writes.h"
#include "barsim/fmath.h"
#include "barsim/weapon_defs.h"

namespace barsim {

struct UnitDef;

// CSolidObject::DamageType: negative "weapon definition ids" that say what
// did the damage when it was not a weapon.
constexpr int DAMAGE_EXPLOSION_WEAPON = 0;
constexpr int DAMAGE_EXPLOSION_DEBRIS = 1;
constexpr int DAMAGE_COLLISION_GROUND = 2;
constexpr int DAMAGE_COLLISION_OBJECT = 3;
constexpr int DAMAGE_EXTSOURCE_FIRE = 4;
constexpr int DAMAGE_EXTSOURCE_WATER = 5;
constexpr int DAMAGE_EXTSOURCE_KILLED = 6;
constexpr int DAMAGE_EXTSOURCE_CRUSHED = 7;
constexpr int DAMAGE_AIRCRAFT_CRASHED = 8;
constexpr int DAMAGE_NEGATIVE_HEALTH = 9;
constexpr int DAMAGE_SELFD_EXPIRED = 10;
constexpr int DAMAGE_KILLED_CHEAT = 11;
constexpr int DAMAGE_RECLAIMED = 12;
constexpr int DAMAGE_KILLED_OOB = 13;
constexpr int DAMAGE_TRANSPORT_KILLED = 14;
constexpr int DAMAGE_FACTORY_KILLED = 15;
constexpr int DAMAGE_FACTORY_CANCEL = 16;
constexpr int DAMAGE_UNIT_SCRIPT = 17;
constexpr int DAMAGE_KAMIKAZE_ACTIVATED = 18;
constexpr int DAMAGE_CONSTRUCTION_DECAY = 19;
constexpr int DAMAGE_TURNED_INTO_FEATURE = 20;
constexpr int DAMAGE_KILLED_LUA = 21;

constexpr float MAX_EXPLOSION_IMPULSE = 1e4f;       // GlobalConstants.h
constexpr int DIRECT_EXPLOSION_DAMAGE_SPEED_SCALE = 4;

// CMatrix44f, as far as hit volumes use it (column major: m[0..2] the x axis,
// m[4..6] y, m[8..10] z, m[12..14] the position).
struct Mat44 {
	float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

	Mat44() = default;
	Mat44(const Vec3& pos, const Vec3& x, const Vec3& y, const Vec3& z);
	Mat44& Translate(const Vec3& v);
	Mat44& InvertAffineInPlace();
	// operator*(float3): the point transformed
	Vec3 Mul(const Vec3& v) const;
	Mat44 Mul(const Mat44& o) const;   // this * o
};

// Recoil's CollisionVolume: the shape a unit or feature is hit on. Always
// centred on the object's midpoint plus its own offsets.
struct CollisionVolume {
	enum { TYPE_ELLIPSOID = 0, TYPE_CYLINDER = 1, TYPE_BOX = 2, TYPE_SPHERE = 3 };
	enum { AXIS_X = 0, AXIS_Y = 1, AXIS_Z = 2 };

	Vec3 fullAxisScales{2.0f, 2.0f, 2.0f};
	Vec3 halfAxisScales{1.0f, 1.0f, 1.0f};
	Vec3 halfAxisScalesSqr{1.0f, 1.0f, 1.0f};
	Vec3 halfAxisScalesInv{1.0f, 1.0f, 1.0f};
	Vec3 axisOffsets;
	float volumeBoundingRadius = 1.0f;
	float volumeBoundingRadiusSq = 1.0f;
	int volumeType = TYPE_SPHERE;
	int volumeAxes[3] = {AXIS_Z, AXIS_X, AXIS_Y};
	bool ignoreHits = false;
	bool useContHitTest = true;
	bool defaultToFootPrint = false;
	bool defaultToPieceTree = false;

	// what a definition gives, then CSolidObject's InitDefault with (radius,
	// height, footprint x, footprint z)
	void InitFromDef(const CollisionVolumeDef& def);
	bool InitDefault(float radius, float height, float xsize, float zsize);
	void InitSphere(float radius);
	void InitBox(const Vec3& scales, const Vec3& offsets = Vec3());
	void InitShape(const Vec3& scales, const Vec3& offsets, int vType, int tType, int pAxis);
	void SetAxisScales(const Vec3& scales);
	void FixTypeAndScale(Vec3& scales);
	void SetBoundingRadius();
	bool DefaultToSphere() const { return fullAxisScales.x == 1.0f && fullAxisScales.y == 1.0f && fullAxisScales.z == 1.0f; }

	// distance from a world-space point to the surface (0 inside); `mat` is the
	// object's transform (position, -right, up, front)
	float GetPointSurfaceDistance(const Mat44& mat, const Vec3& relMidPos, const Vec3& p) const;
	float GetPointSurfaceDistance(const Mat44& invVolumeMat, const Vec3& p) const;
	float GetCylinderDistance(const Vec3& pv, int axisA, int axisB, int axisC) const;
	float GetEllipsoidDistance(const Vec3& pv) const;
	static float Axis(const Vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
};

// CollisionQuery (Sim/Misc/CollisionHandler.h): where a ray segment enters
// and leaves a hit volume.
enum { CQ_POINT_NO_INT = 0, CQ_POINT_ON_RAY = 1, CQ_POINT_IN_VOL = 2 };
struct CollisionQuery {
	int b0 = CQ_POINT_NO_INT;           // non-zero if the ingress (b0) / egress (b1) point is on the segment
	int b1 = CQ_POINT_NO_INT;
	float t0 = 0.0f;                    // distance parameter of each
	float t1 = 0.0f;
	Vec3 p0;                            // the points themselves
	Vec3 p1;
	int hitPiece = -1;                  // local model piece (per-piece volumes), -1 = none

	bool SwapParams() {
		if (!AllHit() || ValidRay()) return false;
		{ const float t = t1; t1 = t0; t0 = t; }
		{ const Vec3 p = p1; p1 = p0; p0 = p; }
		{ const int b = b1; b1 = b0; b0 = b; }
		return true;
	}
	void Transform(const Mat44& m) {
		// transform intersection points (iff not a special
		// case, otherwise calling code should not use them)
		if (b0 == CQ_POINT_ON_RAY) p0 = m.Mul(p0);
		if (b1 == CQ_POINT_ON_RAY) p1 = m.Mul(p1);
	}
	void Reset() { *this = CollisionQuery{}; }
	// t0 > t1 can happen when intersecting cylinder endcaps
	bool ValidRay() const { return t0 <= t1; }
	bool InsideHit() const { return b0 == CQ_POINT_IN_VOL; }
	bool IngressHit() const { return b0 == CQ_POINT_ON_RAY; }
	bool EgressHit() const { return b1 == CQ_POINT_ON_RAY; }
	bool AllHit() const { return b0 != CQ_POINT_NO_INT && b1 != CQ_POINT_NO_INT; }
	bool AnyHit() const { return b0 != CQ_POINT_NO_INT || b1 != CQ_POINT_NO_INT; }
	Vec3 GetHitPos() const {
		if (IngressHit()) return p0;
		if (EgressHit()) return p1;
		if (InsideHit()) return p0;
		return Vec3();
	}
	// if the hit-position equals ZeroVector (an inside-hit), the projected
	// distance is to be 0 --> turn <pos> into a ZeroVector if InsideHit()
	float GetHitPosDist(const Vec3& pos, const Vec3& dir) const {
		const float d = dir.Dot(GetHitPos() - pos * float(1 - int(InsideHit())));
		return d > 0.0f ? d : 0.0f;
	}
};

constexpr float COLLISION_VOLUME_EPS = 0.0000000001f;

// DamageArray / DynDamageArray: damage per armor class and what scales with it.
struct DamageArray {
	static constexpr int MAX_ARMOR_TYPES = 32;
	std::array<float, MAX_ARMOR_TYPES> damages{};
	int numTypes = 1;
	int paralyzeDamageTime = 0;         // seconds; 0 = real damage
	float impulseFactor = 1.0f;
	float impulseBoost = 0.0f;
	float craterMult = 1.0f;
	float craterBoost = 0.0f;
	// DynDamageArray
	float craterAreaOfEffect = 4.0f;
	float damageAreaOfEffect = 4.0f;
	float edgeEffectiveness = 0.0f;
	float explosionSpeed = 1.0f;

	DamageArray() = default;
	explicit DamageArray(float damage) { damages.fill(damage); }
	static DamageArray FromWeaponDef(const WeaponDef& wd, int numArmorTypes);

	float GetDefault() const { return damages[0]; }
	float Get(int armorType) const { return (armorType >= 0 && armorType < MAX_ARMOR_TYPES) ? damages[size_t(armorType)] : damages[0]; }
	// DamageArray::operator*: scales the damages, nothing else
	DamageArray operator*(float mul) const {
		DamageArray da(*this);
		for (float& d : da.damages) d *= mul;
		return da;
	}
};

// CExplosionParams. Units and features are named by id (-1 = none).
struct ExplosionParams {
	Vec3 pos;
	Vec3 dir;
	DamageArray damages;
	int weaponDef = -1;                 // index into CombatDefs::weaponDefs; -1 = a piece of debris
	int ownerId = -1;
	int hitUnitId = -1;
	int hitFeatureId = -1;
	float craterAreaOfEffect = 0.0f;
	float damageAreaOfEffect = 0.0f;
	float edgeEffectiveness = 0.0f;
	float explosionSpeed = 0.0f;
	float gfxMod = 1.0f;
	float maxGroundDeformation = 0.0f;  // out
	bool impactOnly = false;
	bool ignoreOwner = false;
	bool damageGround = true;
	int projectileId = -1;
};

// CGameHelper::WaitingDamage: explosion damage that reaches its unit later
struct WaitingDamage {
	DamageArray damage;
	Vec3 impulse;
	int attackerId = -1;
	int targetId = -1;
	int weaponId = -1;                  // the engine's weapon definition id, or -DAMAGE_*
	int projectileId = -1;
};

// CBasicMapDamage: a crater being dug, a share of it per frame
struct MapDamageExplo {
	Vec3 pos;
	float strength = 0.0f;
	float radius = 0.0f;
	int ttl = 0;
	int x1 = 0, x2 = 0, y1 = 0, y2 = 0;
	std::vector<float> squares;         // height change per frame for each corner of the rectangle
	struct Building { int id = -1; float dif = 0.0f; int tx1 = 0, tx2 = 0, tz1 = 0, tz2 = 0; };
	std::vector<Building> buildings;
};
constexpr int EXPLOSION_LIFETIME = 10;
constexpr int CRATER_TABLE_SIZE = 200;

// What CUnit keeps for combat besides health (which Unit already has).
struct UnitCombatState {
	const CombatUnitDef* def = nullptr; // null without combat definitions
	// (read for every unit every frame; described where they used to stand, below)
	Vec3 midPos;
	Vec3 aimPos;
	Vec3 midAimSyncPos{-1.0e9f, -1.0e9f, -1.0e9f};
	bool skidding = false;
	bool flying = false;
	bool neutral = false;
	bool projCollidable = true;
	bool rayCollidable = true;
	float recentDamage = 0.0f;
	int restTime = 0;
	int selfDCountdown = 0;
	// UPSTREAM-SYNC e66036579 (2026.11.06): the frame the self-destruct goes off, 0 when no
	// countdown runs (CUnit::selfDTargetFrame; selfDCountdown stays 0 then)
	int selfDTargetFrame = 0;
	float flankingBonusMobility = 0.0f;
	float flankingBonusMobilityAdd = 0.0f;
	CollisionVolume colVol;
	// LocalModel::boundingVolume, the box a ray must cross before any piece is
	// tried: as the pieces stood at the unit's last slow update
	CollisionVolume modelBounds;
	bool modelBoundsSet = false;
	Vec3 relMidPos;                     // the model's midpoint in unit space
	Vec3 relAimPos;                     // where weapons aim at it, in unit space (CSolidObject::relAimPos)
	// CSolidObject::midPos / aimPos: the two in the world. Recoil does not
	// compute them from the position each time: every Move adds its delta to
	// them, and only a change of heading (or of the offsets) computes them
	// anew, so they drift from pos + offset by rounding while a unit walks.
	// midAimSyncPos is the position they were last brought along to: a
	// position changed past Sim::UnitMove makes the stored values stale and
	// UnitMidPos / UnitAimPos fall back to computing them.
	float height = 0.0f;                // model height
	int armorType = 0;
	float armoredMultiple = 1.0f;
	float curArmorMultiple = 1.0f;
	bool armoredState = false;          // the script's SET ARMORED
	int delayedWreckLevel = -1;
	bool blockHeightChanges = false;    // a structure: craters go round it and lift or lower it whole
	int lastAttackerId = -1;
	int lastAttackFrame = -200;
	int flankingBonusMode = 0;
	float flankingBonusAvgDamage = 1.0f;
	float flankingBonusDifDamage = 0.0f;
	Vec3 flankingBonusDir{1.0f, 0.0f, 0.0f};
	float experience = 0.0f;
	float power = 100.0f;
	int featureDef = -1;                // the corpse, index into DefTable::featureDefs
	// CSolidObject's collidable state bits besides the blocking one: whether
	// projectiles and rays (line of fire) meet it (Spring.SetUnitBlocking)
	// per-piece hit volumes (usePieceCollisionVolumes; one per model piece)
	// and the model's bounding box they are tried behind (LocalModel)
	mutable std::vector<CollisionVolume> pieceVols;   // (filled on first use)
	bool pieceVolsSet = false;          // a host changed one (Spring.SetUnitPieceCollisionVolumeData)
	int lastHitPiece = -1;              // SetLastHitPiece
	int lastHitPieceFrame = -1;
	// who killed it and with what, kept from KillUnit to the wreck (events)
	int killerId = -1;
	int killerWeaponId = 0;

	// CGroundMoveType: thrown by an impulse (skid.cpp)
	bool useHeading = true;
	float skidRotSpeed = 0.0f;
	float skidRotAccel = 0.0f;
	Vec3 skidRotVector{0.0f, 1.0f, 0.0f};
	Vec3 flatFrontDirSkid;
	float oldPhysStateSpeed = 0.0f;
	bool wasSkidding = false;
};

// What CFeature keeps for combat.
struct FeatureCombatState {
	CollisionVolume colVol;
	Vec3 relMidPos;
	// CSolidObject::midPos, carried along by every Move as for units (see
	// UnitCombatState::midPos); midSyncPos is the position it was last
	// brought along to
	Vec3 midPos;
	Vec3 midSyncPos{-1.0e9f, -1.0e9f, -1.0e9f};
	// (sync_writes.h: midPos and aimPos as Recoil's Moves add them up, step by step)
	SYNC_ONLY(Vec3 syncMid; Vec3 syncAim;)
	const UnitDef* udef = nullptr;      // the unit it can be resurrected into (a fresh wreck)
	float maxHealth = 0.0f;
	float speedX = 0.0f, speedZ = 0.0f; // wrecks keep the dead unit's speed (Feature::speedY is the third)
	bool moveXZ = false;                // movementMask: only wrecks of units move sideways
	bool velXZ = false;                 // velocityMask
	Vec3 frontdir{0.0f, 0.0f, 1.0f}, rightdir{-1.0f, 0.0f, 0.0f}, updir{0.0f, 1.0f, 0.0f};
	int buildFacing = 0;
	float resurrectProgress = 0.0f;
	int smokeTime = 0;
	int fireTime = 0;
	bool blockHeightChanges = false;
	bool projCollidable = true;         // CSTATE_BIT_PROJECTILES
	bool rayCollidable = true;          // CSTATE_BIT_QUADMAPRAYS
};

// Collision:: flags (Game/TraceRay.h): what a projectile or a ray ignores
enum {
	COLLISION_NOENEMIES    = 1 << 0,
	COLLISION_NOFRIENDLIES = 1 << 1,
	COLLISION_NOFEATURES   = 1 << 2,
	COLLISION_NONEUTRALS   = 1 << 3,
	COLLISION_NOFIREBASES  = 1 << 4, // ignored by raytraces; not added to avoidFlags
	COLLISION_NONONTARGETS = 1 << 5, // ignored by raytraces; not added to avoidFlags
	COLLISION_NOGROUND     = 1 << 6,
	COLLISION_NOCLOAKED    = 1 << 7,
	COLLISION_NOUNITS      = COLLISION_NOENEMIES | COLLISION_NOFRIENDLIES | COLLISION_NONEUTRALS
};

// CCollisionHandler::Intersect / Collision on a volume with its own matrix
// (collision_handler.cpp)
bool ColVolIntersect(const CollisionVolume& v, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* q);
// the same without the cheap test in front (ray_cull.h)
bool ColVolIntersectExact(const CollisionVolume& v, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* q);
bool ColVolCollision(const CollisionVolume& v, const Mat44& m, const Vec3& p);

// Projectiles (projectile.cpp). Only the pieces a dying unit throws so far
// (CPieceProjectile); weapon projectiles are the next step.
// (SIM-WEAP appended Emg, CEmgProjectile, and Flare, CFlareProjectile: a synced
// projectile that is neither a weapon's nor a piece)
enum class ProjectileType : uint8_t { Piece, Explosive, BeamLaser, Laser, Missile, FireBall, Starburst, Lightning, Flame, Torpedo, Emg, Flare };
// (the PF_* flags of a flying piece are in barsim/cob.h)

struct Projectile {
	int id = -1;
	ProjectileType type = ProjectileType::Piece;
	int ownerId = -1;
	int ownerDefId = 0;
	int allyTeam = -1;
	int teamId = -1;                  // CProjectile::teamID
	int weaponDef = -1;                 // the engine's weapon def id (WeaponDef::id, what Lua's WeaponDefs is keyed by); -1 for a piece
	Vec3 pos;
	Vec3 speed;
	float speedLen = 0.0f;              // speed.w
	Vec3 dir;
	Vec3 prevPos;                       // preFrameTra.t: where it was before this frame's Update
	float radius = 0.0f;
	float myGravity = 0.0f;
	bool checkCol = true;
	bool deleteMe = false;
	bool createMe = true;
	bool ignoreWater = false;
	bool weapon = false;                // a CWeaponProjectile
	unsigned collisionFlags = 0;        // Collision:: flags (the weapon definition's)
	int targetUnitId = -1;              // CWeaponProjectile::target, when it is a unit
	// CPieceProjectile
	int age = 0;
	int explFlags = 0;
	int piece = -1;                     // script piece of the owner
	Vec3 spinVec;
	float spinSpeed = 0.0f;
	float spinAngle = 0.0f;
	// CWeaponProjectile and its subclasses (weapon_projectile.cpp)
	int weaponDefIndex = -1;            // index into CombatDefs::weaponDefs (weaponDef above is the engine's id)
	int weaponNum = -1;                 // the owner's weapon that fired it
	int ttl = 0;
	int bounces = 0;
	bool hitscan = false;               // a beam: never moves, is never tested for collisions
	bool luaMoveCtrl = false;
	Vec3 startPos;
	Vec3 targetPos;
	float myRange = 0.0f;
	// CExplosiveProjectile
	float invTtl = 0.0f;
	float curTime = 0.0f;
	// CMissileProjectile / CLaserProjectile
	float maxSpeed = 0.0f;
	float extraHeight = 0.0f;
	float extraHeightDecay = 0.0f;
	int age2 = 0;                       // CMissileProjectile::age
	int numParts = 0;
	int extraHeightTime = 0;
	bool isDancing = false;
	bool isWobbling = false;
	int danceTime = 1;
	int wobbleTime = 1;
	Vec3 danceMove;
	Vec3 danceCenter;
	Vec3 wobbleDir;
	Vec3 wobbleDif;
	// CLaserProjectile
	float speedf = 0.0f;
	float maxLength = 0.0f;
	float curLength = 0.0f;
	float intensity = 0.0f;
	float intensityFalloff = 0.0f;
	int stayTime = 0;
	bool collided = false;
	// CFireBallProjectile (a D-gun's): its sparks; only how many there are
	// and how long each has left is synced (their places are not)
	int numSparks = 0;
	int sparkTtl[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	// CStarburstProjectile (maxSpeed and age2 above are its maxSpeed and missileAge)
	Vec3 aimError;
	float tracking = 0.0f;
	float maxGoodDif = 0.0f;
	float distanceToTravel = 0.0f;
	int uptime = 0;
	bool turnToTarget = true;
	// CTorpedoProjectile (tracking and maxSpeed above are its too)
	int nextBubble = 4;
	// CWeaponProjectile, bouncing (bounces above counts them)
	bool bounced = false;               // a bounce is scheduled for the next frame
	Vec3 bounceHitPos;
	float bounceSpeed = 0.0f;
	float bounceFraction = 0.0f;
	// CFlameProjectile (curTime, invTtl and radius above are its too)
	Vec3 spread;                        // added to its speed every frame
	float physLife = 0.0f;              // it collides while curTime <= physLife
	// CWeaponProjectile, interception (intercept_handler.cpp)
	bool targeted = false;              // an interceptable projectile with an interceptor projectile on the way (IsBeingIntercepted)
	int interceptTargetId = -1;         // CWeaponProjectile::target, when it is a projectile: what this interceptor flies at
	// SIM-WEAP. CWeaponProjectile::target, when a flare took it (SetTargetObject;
	// targetUnitId is then -1); hashed only when set
	int decoyFlareId = -1;
	bool ignoreTrackingError = false;   // CMissileProjectile::ignoreError (SetProjectileIgnoreTrackingError)
	// CFlareProjectile (type Flare; its sub-flares' places only draw and are not kept)
	int flareActivateFrame = 0;
	int flareDeathFrame = 0;
	int flareNumSubProjs = 0;
	int flareMaxSubProjs = 0;
	int flareLastSubProj = 0;
};

// What happened that a client shows and a trace records. Not synced state.
struct CombatEvent {
	enum Type : uint8_t {
		Explosion,          // weaponDef (engine id, or -DAMAGE_EXPLOSION_DEBRIS), pos, a = owner unit, f = damage area of effect
		UnitDamaged,        // a = unit, b = attacker, f = damage, weaponDef, c = paralyzer
		FeatureDamaged,     // a = feature, b = attacker, f = damage
		FeatureCreated,     // a = feature (a wreck or what a destroyed feature leaves), b = the unit or feature it came from
		ProjectileCreated,  // a = projectile id, b = owner
		ProjectileDestroyed,// a = projectile id
		Crater,             // pos, f = radius, g = strength
		SelfDestruct,       // a = unit, b = countdown in slow updates (0 = cancelled)
		PieceExploded,      // a = unit, b = script piece, c = flags; pos
		WeaponFired,        // a = owner unit, b = weapon number (from 0), c = target unit or -1, weaponDef (engine id), pos = muzzle, dir = fire direction, target = where it aims
		BeamFired,          // a = owner unit, b = projectile id, c = hit unit or -1, weaponDef (engine id), pos = beam start, target = beam end, dir = direction, f = length, g = hit feature or -1
		ScriptSfx,          // a unit script's EmitSfx: a = unit, b = script piece, c = sfx type (CUnitScript's SFX_*), pos = the piece's emit point, dir = its emit direction (world)
		StockpileChanged,   // a = unit, b = weapon number (from 0), c = missiles stockpiled now, f = stockpiled before, g = still queued
		ShieldHit,          // a projectile met a shield and died: a = the shield's unit, b = its weapon number (from 0), c = the projectile, weaponDef = the projectile's (engine id), pos = where on the sphere, f = the shield's power after it
		ProjectileIntercepted, // a = the intercepted projectile, b = the interceptor projectile, c = the interceptor's owner unit or -1, weaponDef = the intercepted projectile's (engine id), pos = where it was
	};
	Type type = Explosion;
	int frame = 0;
	int a = -1, b = -1, c = 0;
	int weaponDef = 0;
	float f = 0.0f, g = 0.0f;
	Vec3 pos;
	Vec3 dir;
	Vec3 target;                        // WeaponFired: where it aims; BeamFired: where the beam ends
};

}  // namespace barsim

#include "barsim/mat44.inl"
