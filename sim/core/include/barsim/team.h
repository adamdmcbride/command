// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Team economy state (Recoil's CTeam), the metal map (CMetalMap), the wind
// and tidal source (EnvResourceHandler) and the resource part of a unit
// (CUnit's resource members, CExtractorBuilding). The functions that work on
// them are Sim members; see team.cpp, economy.cpp and extractor.cpp.
#pragma once

#include <cstdint>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/resource.h"

namespace barsim {

constexpr int TEAM_SLOWUPDATE_RATE = 30;
constexpr int WIND_UPDATE_RATE = 15 * GAME_SPEED;        // a new wind target every 15 s
constexpr float METAL_MAP_SQUARE_SIZE = float(SQUARE_SIZE * 2);

// TeamStatistics (Sim/Misc/TeamStatistics.h): a match's totals of one team. A
// copy is kept every 15 seconds (CTeam::statHistory); the last entry is the
// running one.
struct TeamStatistics {
	int frame = 0;
	float metalUsed = 0.0f, energyUsed = 0.0f;
	float metalProduced = 0.0f, energyProduced = 0.0f;
	float metalExcess = 0.0f, energyExcess = 0.0f;
	float metalReceived = 0.0f, energyReceived = 0.0f;   // from allies
	float metalSent = 0.0f, energySent = 0.0f;           // to allies
	float damageDealt = 0.0f, damageReceived = 0.0f;
	int unitsProduced = 0;
	int unitsDied = 0;
	int unitsReceived = 0;
	int unitsSent = 0;
	int unitsCaptured = 0;
	int unitsOutCaptured = 0;
	int unitsKilled = 0;

	static constexpr int STATS_PERIOD = 15;   // seconds between two entries
};

// One team's resources. Income, expense and pull accumulate over a team
// interval (TEAM_SLOWUPDATE_RATE frames); the "Prev" members hold the last
// finished interval, which is what a client shows.
struct Team {
	int teamNum = -1;
	bool active = false;               // exists in this match (has been set up or owns a unit)
	bool isDead = false;
	float incomeMultiplier = 1.0f;
	// CTeam::maxUnits: how many units the team may have. Recoil gives every
	// team min(the MaxUnits mod option, 32000 / number of teams, Gaia counted).
	int maxUnits = 32000;

	SResourcePack res;
	SResourcePack resStorage{1000000.0f, 1000000.0f};

	SResourcePack resPull, resPrevPull;
	SResourcePack resIncome, resPrevIncome;
	SResourcePack resExpense, resPrevExpense;
	SResourcePack resShare{0.99f, 0.95f};  // share what is above this fraction of storage
	SResourcePack resDelayedShare;         // income that did not fit; offered to allies at the next team update
	// UPSTREAM-SYNC 3f7e6497b (2026.09.03): what did not fit is summed over a frame first
	// (frameExcess, set from the engine version), then handed to gadget:ResourceExcess or added
	// to resDelayedShare (Sim::HandleFrameExcess)
	SResourcePack resExcessThisFrame;
	bool frameExcess = false;
	SResourcePack resSent, resPrevSent;
	SResourcePack resReceived, resPrevReceived;
	SResourcePack resPrevExcess;           // what was lost at the last team update

	std::vector<TeamStatistics> statHistory{TeamStatistics()};
	int nextHistoryEntry = 0;
	TeamStatistics& CurrentStats() { return statHistory.back(); }
	const TeamStatistics& CurrentStats() const { return statHistory.back(); }

	bool HaveResources(const SResourcePack& amount) const { return res >= amount; }
	void AddResources(SResourcePack amount, bool useIncomeMultiplier = true);
	bool UseResources(const SResourcePack& amount);

	void AddMetal(float amount, bool useIncomeMultiplier = true);
	void AddEnergy(float amount, bool useIncomeMultiplier = true);
	bool UseMetal(float amount);
	bool UseEnergy(float amount);

	void ResetResourceState();
};

// Metal per metal square (two heightmap squares wide) and how deep each
// square is already being extracted.
class MetalMap {
public:
	// `amounts` holds sizeX * sizeZ values, row-major: what the engine's
	// GetMetalAmount returns (map byte * maxMetal). Empty = no metal anywhere.
	void Init(int sizeX, int sizeZ, std::vector<float> amounts);

	float GetMetalAmount(int x, int z) const;
	// CMetalMap::SetMetalAmount. Recoil keeps a byte per square and a scale
	// (the map's maxMetal): the amount is rounded down to a whole number of
	// steps of that scale, 255 at most. With no scale set (SetMetalScale) the
	// amount is kept as given.
	void SetMetalAmount(int x, int z, float m);
	void SetMetalScale(float scale) { metalScale_ = scale; hasScale_ = true; }
	bool HasMetalScale() const { return hasScale_; }
	float MetalScale() const { return metalScale_; }
	// Raises the square's extraction depth to `toDepth` and returns how much
	// of that was still free (0 if something already extracts that deep).
	float RequestExtraction(int x, int z, float toDepth);
	void RemoveExtraction(int x, int z, float depth);
	float GetMetalExtraction(int x, int z) const;

	int GetSizeX() const { return sizeX_; }
	int GetSizeZ() const { return sizeZ_; }
	const std::vector<float>& ExtractionMap() const { return extractionMap_; }
	const std::vector<float>& DistributionMap() const { return distributionMap_; }

private:
	std::vector<float> distributionMap_;
	std::vector<float> extractionMap_;
	int sizeX_ = 0;
	int sizeZ_ = 0;
	float metalScale_ = 1.0f;
	bool hasScale_ = false;
};

struct MetalSquareOfControl {
	int x = 0;
	int z = 0;
	float extractionDepth = 0.0f;
};

// Wind and tidal strength (Recoil's EnvResourceHandler). The wind target is
// drawn from the synced random stream (barsim/synced_rng.h).
struct EnvResourceState {
	float curTidalStrength = 0.0f;
	float curWindStrength = 0.0f;
	float minWindStrength = 0.0f;
	float maxWindStrength = 0.0f;      // 0 = no wind on this map; nothing is drawn or updated
	Vec3 curWindDir{1.0f, 0.0f, 0.0f};
	Vec3 curWindVec;
	Vec3 newWindVec;
	Vec3 oldWindVec;
	int windDirTimer = 0;
	std::vector<int> allGeneratorIDs;  // wind generators, for the script wind callback
	std::vector<int> newGeneratorIDs;
};

// The resource part of a unit.
struct UnitEconomy {
	// script-set resourcing (Spring.SetUnitResourcing): conditional = only
	// while activated, and the make only if the use succeeded
	SResourcePack resourcesCondUse, resourcesCondMake;
	SResourcePack resourcesUncondUse, resourcesUncondMake;

	// what the unit made and used over its last two slow updates (= per
	// second), for display; the I members collect the current one
	SResourcePack resourcesUse, resourcesMake;
	SResourcePack resourcesUseI, resourcesMakeI;
	SResourcePack resourcesUseOld, resourcesMakeOld;

	SResourcePack storage;             // what this unit currently adds to its team's storage
	SResourcePack harvestStorage;
	SResourcePack harvested;

	float metalExtract = 0.0f;         // metal an extractor makes per second (before the 0.5 per slow update)

	// CExtractorBuilding
	bool isExtractor = false;
	float extractionRange = 0.0f;
	float extractionDepth = 0.0f;
	std::vector<MetalSquareOfControl> metalAreaOfControl;
	std::vector<int> neighbours;       // ids of extractors whose range overlaps this one's
};

}  // namespace barsim
