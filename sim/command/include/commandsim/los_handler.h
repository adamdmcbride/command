// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Line of sight, radar and the other sensors: Recoil's CLosMap, SLosInstance,
// ILosType and CLosHandler (Sim/Misc/LosMap.{h,cpp}, LosHandler.{h,cpp}), with
// the same names, plus what a unit carries for them (CUnit's sensor members,
// losStatus, cloak state). The code is in core/src/los_map.cpp (the maps and
// the terrain ray cast), los_handler.cpp (instances and the update schedule),
// unit_los.cpp (CUnit's side: UpdateLosStatus, InLos / InRadar, the error
// position, events) and cloak.cpp. See "Line of sight and radar" in
// sim/README.md.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "commandsim/fmath.h"

namespace commandsim {

// CUnit::losStatus bits beyond the four in commandsim/weapon.h: the masks a
// script sets to keep the engine from updating a bit (Unit.h)
constexpr unsigned LOS_MASK_SHIFT = 4;
constexpr unsigned LOS_STATE_BITS = 0x0f;       // LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR
constexpr unsigned LOS_ALL_MASK_BITS = 0xf0;    // the four *_MASK bits

constexpr int MAX_UNIT_SENSOR_RADIUS = 32768;

// What a unit definition says about sensing and cloaking (UnitDef.cpp). Read
// from sensor_defs.json (sim/oracle/export_sensor_defs.py); a definition
// without an entry gets what the other definition files carry.
struct SensorDef {
	float losRadius = 0.0f;         // sightDistance, elmos
	float airLosRadius = 0.0f;      // airSightDistance (default 1.5 * losRadius)
	int radarRadius = 0;
	int sonarRadius = 0;
	int jammerRadius = 0;
	int sonarJamRadius = 0;
	int seismicRadius = 0;
	float seismicSignature = 0.0f;
	float losHeight = 20.0f;        // sightEmitHeight
	float radarHeight = 20.0f;      // radarEmitHeight (default losHeight)
	bool stealth = false;
	bool sonarStealth = false;
	bool targfac = false;           // isTargetingUpgrade: halves the ally team's radar error while switched on
	bool leavesGhost = false;
	bool canCloak = false;
	bool startCloaked = false;
	bool decloakSpherical = true;
	bool decloakOnFire = true;
	float decloakDistance = 0.0f;   // minCloakDistance
	float cloakCost = 0.0f;
	float cloakCostMoving = 0.0f;
};

bool ReadSensorDefs(std::string_view text, std::map<int, SensorDef>& destination, std::string& error);

// modrules.lua "sensors" (ModInfo.cpp; the defaults are the engine's) and what
// the match setup decides.
struct LosConfig {
	int losMipLevel = 1;
	int airMipLevel = 1;
	int radarMipLevel = 2;
	bool requireSonarUnderWater = true;
	bool alwaysVisibleOverridesCloaked = false;
	bool decloakRequiresLineOfSight = false;
	bool separateJammers = true;
	bool ghostedBuildings = true;   // GameSetup: ModOptions GhostedBuildings
	// teamHandler.ActiveAllyTeams(): ally teams are 0 .. n-1 (Gaia's included)
	int numAllyTeams = 2;
};

struct SLosInstance {
	// hash properties
	int id = -1;
	int allyteam = -1;
	int radius = -1;
	int basePosX = 0, basePosY = 0;
	float baseHeight = -1.0f;

	// working data
	int refCount = 0;
	struct RLE { int start; unsigned length; };
	std::vector<RLE> squares;

	// helpers
	int hashAllyteam = -1;          // the ally team the instance is filed under (GetHashNum's)
	enum TLosStatus { NONE = 0, NEW = 1, REACTIVATE = 2, RECALC = 4, REMOVE = 8 };
	int status = NONE;
	bool isCached = false;
	bool isQueuedForUpdate = false;
	bool isQueuedForTerraform = false;
};

// map containing counts of how many units have line of sight to each square
class CLosMap {
public:
	void Init(int sizeX, int sizeY, int mapx, int mapy, const std::vector<float>* ctrHeightMap, const std::vector<float>* mipHeightMap);

	// circular area: air LOS, sonar, jammers, seismic
	void AddCircle(const SLosInstance& instance, int amount);
	// what the terrain lets through: LOS, radar
	void AddRaycast(const SLosInstance& instance, int amount);
	void PrepareRaycast(SLosInstance& instance) const;

	int At(int x, int y) const {
		x = std::clamp(x, 0, sizeX - 1);
		y = std::clamp(y, 0, sizeY - 1);
		return losmap[size_t(y) * size_t(sizeX) + size_t(x)];
	}
	const std::vector<uint16_t>& GetLosMap() const { return losmap; }

	int sizeX = 0, sizeY = 0;

private:
	void LosAdd(SLosInstance& instance) const;
	void UnsafeLosAdd(SLosInstance& instance) const;
	void SafeLosAdd(SLosInstance& instance) const;
	void AddSquaresToInstance(SLosInstance& li, const std::vector<char>& losRaySquares) const;

	int mapx = 0, mapy = 0;
	std::vector<uint16_t> losmap;
	const std::vector<float>* ctrHeightMap = nullptr;
	const std::vector<float>* mipHeightMap = nullptr;
};

class ILosType {
public:
	enum LosAlgoType { LOS_ALGO_RAYCAST, LOS_ALGO_CIRCLE };
	enum LosType {
		LOS_TYPE_LOS,
		LOS_TYPE_AIRLOS,
		LOS_TYPE_RADAR,
		LOS_TYPE_SONAR,
		LOS_TYPE_JAMMER,
		LOS_TYPE_SEISMIC,
		LOS_TYPE_SONAR_JAMMER,
		LOS_TYPE_COUNT
	};

	void Init(int mipLevel, LosType type, int mapx, int mapy, int numAllyTeams, const std::vector<float>* ctrHeightMap,
	          const std::vector<float>* mipHeightMap);
	void AddAllyTeam();

	void PosToSquare(const Vec3& pos, int& x, int& y) const { x = ToInt(pos.x * invDiv); y = ToInt(pos.z * invDiv); }
	bool InSight(const Vec3& pos, int allyTeam) const {
		if (allyTeam < 0 || size_t(allyTeam) >= losMaps.size()) return false;
		int x, y;
		PosToSquare(pos, x, y);
		return losMaps[size_t(allyTeam)].At(x, y) != 0;
	}

	// ILosType::UpdateUnit after its early exits: `uli` is the unit's instance
	// id for this type (-1 = none), `hashAllyteam` the unit's ally team,
	// `allyteam` the one whose map the instance counts on
	void UpdateUnit(int& uli, int hashAllyteam, int allyteam, int radius, float height, int baseX, int baseY);
	void RemoveUnit(int& uli, bool delayed, int frameNum);
	void Update(int frameNum);
	// the rectangle is in heightmap squares (x1, z1, x2, z2), as RecalcArea has it
	void UpdateHeightMapSynced(int x1, int z1, int x2, int z2, int frameNum);

	// state digest, in a fixed order
	void Hash(uint64_t& h) const;
	size_t NumInstances() const { return instances.size() - freeIDs.size(); }

	int mipLevel = 0;
	int mipDiv = 0;
	float invDiv = 0.0f;
	int sizeX = 0, sizeY = 0;
	LosType type = LOS_TYPE_LOS;
	LosAlgoType algoType = LOS_ALGO_RAYCAST;
	std::vector<CLosMap> losMaps;
	// bumped whenever a map of that ally team changed (for a client's texture)
	std::vector<uint32_t> mapRevision;

private:
	void LosAdd(SLosInstance& instance);
	void LosRemove(SLosInstance& instance);
	void RefInstance(int id);
	void UnrefInstance(int id);
	void AddInstanceToCache(int id);
	void UpdateInstanceStatus(int id, SLosInstance::TLosStatus status, int frameNum);
	static SLosInstance::TLosStatus OptimizeInstanceUpdate(SLosInstance& instance);
	int CreateInstance();
	void DeleteInstance(int id);

	struct Key {
		int allyteam, x, y, radius;
		bool operator<(const Key& o) const {
			if (allyteam != o.allyteam) return allyteam < o.allyteam;
			if (x != o.x) return x < o.x;
			if (y != o.y) return y < o.y;
			return radius < o.radius;
		}
	};
	struct DelayedInstance { int instance; int timeoutTime; };

	int mapx = 0, mapy = 0;
	const std::vector<float>* ctrHeightMap = nullptr;
	const std::vector<float>* mipHeightMap = nullptr;
	int frameNum_ = 0;

	// Recoil files instances under a hash of (ally team, base square, radius)
	// in an unordered map; the key itself, ordered, serves here (the order
	// only decides in which order instances are redone after a terrain
	// change, which does not change the maps)
	std::map<Key, std::vector<int>> instanceHashes;
	std::deque<SLosInstance> instances;
	std::vector<int> freeIDs;

	std::deque<DelayedInstance> delayedDeleteQue;
	std::deque<DelayedInstance> delayedTerraQue;
	std::deque<int> losUpdate;
	std::deque<int> losCache;
	std::vector<int> losRemove, losAdd, losDeleted, losRecalc;

	static constexpr int CACHE_SIZE = 4096;
};

// CUnit's sensor members, losStatus and cloak state.
struct UnitLosState {
	std::array<int, ILosType::LOS_TYPE_COUNT> los{{-1, -1, -1, -1, -1, -1, -1}};   // SLosInstance ids
	int realLosRadius = 0, realAirLosRadius = 0;
	int losRadius = 0, airLosRadius = 0;      // 0 until the unit is finished (ChangeLos)
	int radarRadius = 0, sonarRadius = 0, jammerRadius = 0, sonarJamRadius = 0, seismicRadius = 0;
	float seismicSignature = 0.0f;
	bool stealth = false, sonarStealth = false;
	bool alwaysVisible = false;
	bool leavesGhost = false;
	bool wantCloak = false, isCloaked = false;
	bool targfacCounted = false;              // this unit is why its ally team's radar error is halved right now
	bool inited = false;
	float decloakDistance = 0.0f;
	std::vector<uint8_t> losStatus;           // per ally team: state bits | mask bits << 4
	std::vector<uint8_t> posErrorBit;         // per ally team (CUnit::posErrorMask), default 1
};

// What happened to visibility since the last TakeLosEvents(), in order.
struct LosEvent {
	enum Type : uint8_t { EnteredLos, LeftLos, EnteredRadar, LeftRadar, Cloaked, Decloaked, SeismicPing };
	Type type = EnteredLos;
	int frame = 0;
	int unit = -1;
	int allyTeam = -1;                         // -1 for Cloaked / Decloaked
	Vec3 pos;                                  // SeismicPing: where the ally team hears it
	float strength = 0.0f;                     // SeismicPing
};

// CLosHandler
struct LosHandler {
	bool enabled = false;
	LosConfig config;
	std::array<ILosType, ILosType::LOS_TYPE_COUNT> types;   // indexed by ILosType::LosType
	std::vector<uint8_t> globalLOS;                         // per ally team
	float baseRadarErrorSize = 96.0f;
	float baseRadarErrorMult = 2.0f;
	std::vector<float> radarErrorSizes;                     // per ally team
	// CReadMap::mipCenterHeightMaps: [0] is half the heightmap's resolution
	std::array<std::vector<float>, 6> mipCenterHeightMaps;
	std::map<int, SensorDef> sensorDefs;                    // by unit definition id
	std::vector<LosEvent> events;

	ILosType& los() { return types[ILosType::LOS_TYPE_LOS]; }
	ILosType& airLos() { return types[ILosType::LOS_TYPE_AIRLOS]; }
	ILosType& radar() { return types[ILosType::LOS_TYPE_RADAR]; }
	ILosType& sonar() { return types[ILosType::LOS_TYPE_SONAR]; }
	ILosType& jammer() { return types[ILosType::LOS_TYPE_JAMMER]; }
	ILosType& seismic() { return types[ILosType::LOS_TYPE_SEISMIC]; }
	ILosType& sonarJammer() { return types[ILosType::LOS_TYPE_SONAR_JAMMER]; }
	const ILosType& los() const { return types[ILosType::LOS_TYPE_LOS]; }
	const ILosType& airLos() const { return types[ILosType::LOS_TYPE_AIRLOS]; }
	const ILosType& radar() const { return types[ILosType::LOS_TYPE_RADAR]; }
	const ILosType& sonar() const { return types[ILosType::LOS_TYPE_SONAR]; }
	const ILosType& jammer() const { return types[ILosType::LOS_TYPE_JAMMER]; }
	const ILosType& seismic() const { return types[ILosType::LOS_TYPE_SEISMIC]; }
	const ILosType& sonarJammer() const { return types[ILosType::LOS_TYPE_SONAR_JAMMER]; }
};

// The mip levels of the center heightmap (CReadMap::UpdateMipHeightmaps), for
// the inclusive rectangle of squares CReadMap::UpdateHeightMapSynced passes on.
void UpdateMipHeightmaps(const std::vector<float>& centerHeightMap, std::array<std::vector<float>, 6>& mips, int mapx, int mapy,
                         int x1, int z1, int x2, int z2);

}  // namespace commandsim
