// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The economy and construction part of a unit definition and the mod rules,
// read from the exported defs.json. Every field has the engine's default, so
// small hand-written definition files (the tests) keep loading.
#include "barsim/defs.h"
#include "barsim/build.h"

#include <algorithm>

namespace barsim {

void DefTable::LoadUnitEconomy(const Json& entry, UnitDef& ud) {
	// UnitDef.cpp: metalUpkeep falls back to metalUse, energyUpkeep to energyUse
	ud.upkeep = {entry.Float("metalUpkeep", entry.Float("metalUse", 0.0f)),
	             entry.Float("energyUpkeep", entry.Float("energyUse", 0.0f))};
	ud.resourceMake = {entry.Float("metalMake", 0.0f), entry.Float("energyMake", 0.0f)};
	ud.makesResources = {entry.Float("makesMetal", 0.0f), 0.0f};
	ud.windGenerator = {0.0f, entry.Float("windGenerator", 0.0f)};
	ud.tidalGenerator = {0.0f, entry.Float("tidalGenerator", 0.0f)};
	ud.storage = {entry.Float("metalStorage", 0.0f), entry.Float("energyStorage", 0.0f)};
	ud.harvestStorage = {entry.Float("harvestMetalStorage", entry.Float("harvestStorage", 0.0f)),
	                     entry.Float("harvestEnergyStorage", 0.0f)};
	ud.extractsMetal = entry.Float("extractsMetal", 0.0f);
	ud.extractRange = entry.Float("extractRange", 0.0f);
	ud.activateWhenBuilt = entry.Bool("activateWhenBuilt", false);
	ud.onoffable = entry.Bool("onOffable", entry.Bool("onoffable", false));
	ud.cloakCost = entry.Float("cloakCost", 0.0f);
	ud.cloakCostMoving = entry.Float("cloakCostMoving", ud.cloakCost);
	// already per slow update in the export (the engine scales them on load)
	ud.autoHeal = entry.Float("autoHeal", 0.0f);
	ud.idleAutoHeal = entry.Float("idleAutoHeal", 10.0f * (15.0f / 30.0f));
	ud.idleTime = entry.Int("idleTime", 600);
	ud.power = std::max(1.0e-3f, entry.Float("power", ud.metalCost + (ud.energyCost / 60.0f)));

	ud.buildSpeed = entry.Float("buildSpeed", entry.Float("workerTime", 0.0f));
	ud.buildDistance = std::max(38.0f, entry.Float("buildDistance", 128.0f));
	ud.repairSpeed = entry.Float("repairSpeed", ud.buildSpeed);
	ud.reclaimSpeed = entry.Float("reclaimSpeed", ud.buildSpeed);
	ud.resurrectSpeed = entry.Float("resurrectSpeed", ud.buildSpeed);
	ud.captureSpeed = entry.Float("captureSpeed", ud.buildSpeed);
	ud.terraformSpeed = entry.Float("terraformSpeed", ud.buildSpeed);

	ud.isImmobile = entry.Bool("isImmobile", ud.moveDef < 0 && ud.speed <= 0.0f);
	ud.yardmap = entry.Str("yardmap", "");
	// hand-written definitions: anything immobile is a building
	ud.isBuilding = entry.Bool("isBuilding", ud.isImmobile);
	ud.isBuilder = entry.Bool("isBuilder", entry.Bool("builder", false) && ud.buildSpeed > 0.0f && ud.buildDistance > 0.0f);
	ud.isMobileBuilder = entry.Bool("isMobileBuilder", ud.isBuilder && !ud.isImmobile);
	ud.isStaticBuilder = entry.Bool("isStaticBuilder", ud.isBuilder && ud.isImmobile);
	ud.isExtractor = entry.Bool("isExtractor", ud.extractsMetal > 0.0f && ud.extractRange > 0.0f);

	ud.canRestore = entry.Bool("canRestore", ud.isBuilder) && (ud.terraformSpeed > 0.0f);
	ud.canRepair = entry.Bool("canRepair", ud.isBuilder) && (ud.repairSpeed > 0.0f);
	ud.canReclaim = entry.Bool("canReclaim", ud.isBuilder) && (ud.reclaimSpeed > 0.0f);
	ud.canCapture = entry.Bool("canCapture", false) && (ud.captureSpeed > 0.0f);
	ud.canResurrect = entry.Bool("canResurrect", false) && (ud.resurrectSpeed > 0.0f);
	ud.canAssist = entry.Bool("canAssist", ud.isBuilder);
	ud.canBeAssisted = entry.Bool("canBeAssisted", true);
	ud.canSelfRepair = entry.Bool("canSelfRepair", false);
	ud.reclaimable = entry.Bool("reclaimable", true);
	ud.capturable = entry.Bool("capturable", true);
	ud.repairable = entry.Bool("repairable", true);
	ud.fullHealthFactory = entry.Bool("fullHealthFactory", false);

	ud.levelGround = entry.Bool("levelGround", true);
	ud.maxHeightDif = entry.Float("maxHeightDif", 0.0f);
	ud.maxSlopeDeg = Clamp(entry.Float("maxSlope", 0.0f), 0.0f, 89.0f);
	ud.minWaterDepth = entry.Float("minWaterDepth", -10e6f);
	ud.maxWaterDepth = entry.Float("maxWaterDepth", +10e6f);
	ud.waterline = entry.Float("waterline", 0.0f);
	ud.floatOnWater = entry.Bool("floatOnWater", false);
	ud.needGeo = entry.Bool("needGeo", false);
	ud.buildeeBuildRadius = entry.Float("buildeeBuildRadius", -1.0f);

	ud.collidable = entry.Bool("collidable", entry.Bool("blocking", true));
	ud.canGuard = entry.Bool("canGuard", true);
	ud.canFight = entry.Bool("canFight", true);
	ud.canPatrol = entry.Bool("canPatrol", true);
	ud.canRepeat = entry.Bool("canRepeat", true);
	ud.canAttack = entry.Bool("canAttack", true);
	ud.canFireControl = entry.Bool("canFireControl", true);
	ud.canKamikaze = entry.Bool("canKamikaze", false);
	ud.numWeapons = entry.Int("numWeapons", 0);
	// UnitDef.cpp: a unit that cannot move defaults to manoeuvre, one that can
	// to "none" (it takes its builder's); never above roam
	ud.moveState = std::min(entry.Int("moveState", ((ud.canMove || ud.moveDef >= 0) && ud.speed > 0.0f) ? -1 : 1), 2);
	ud.fireState = std::min(entry.Int("fireState", ud.canFireControl ? -1 : 2), 3);
	ud.buildRange3D = entry.Bool("buildRange3D", false);
	// (the exported "maxRepairSpeed" is repairSpeed: LuaUnitDefs.cpp answers that
	// one for both. No unit of BAR's sets it: 1e20)
	ud.maxRepairSpeed = entry.Float("rawMaxRepairSpeed", 1e20f);
	ud.maxThisUnit = entry.Int("maxThisUnit", 32000);
	// UnitDef::CreateYardMap (yardmap.cpp); a 'g' or 'j' square also means the
	// unit needs a geothermal vent
	ud.yardmapCells = CreateYardMap(ud.yardmap, ud.xsize, ud.zsize);
	for (const char c : ud.yardmap) {
		if (c == 'g' || c == 'G' || c == 'j' || c == 'J') ud.needGeo = true;
	}

	ud.buildOptionNames.clear();
	for (const Json& option : entry["buildOptions"].array) {
		if (option.IsString()) ud.buildOptionNames.push_back(option.string);
	}
	// tags (unit_tags.cpp); none in BAR's data
	ud.declaredTags.clear();
	for (const Json& tag : entry["tags"].array) {
		if (tag.IsString()) ud.declaredTags.push_back(tag.string);
	}
	if (entry["faction"].IsString()) ud.declaredTags.push_back(entry["faction"].string);
	ud.buildTags = entry.Str("buildTags", "");
	ud.transportTags = entry.Str("transportTags", "");
}

void DefTable::ResolveBuildOptions() {
	for (UnitDef& ud : unitDefs) {
		ud.buildOptions.clear();
		for (const std::string& name : ud.buildOptionNames) {
			const UnitDef* built = FindByName(name);
			if (built != nullptr) ud.buildOptions.push_back(built->id);
		}
	}
	// the tagged options come after (ResolveTags)
}

void DefTable::LoadModRules(const Json& root) {
	modRules = GameRules();
	hasModRules = root.Has("modRules") && root["modRules"].IsObject();
	if (!hasModRules) return;

	const Json& m = root["modRules"];
	GameRules& r = modRules;
	r.constructionDecay = m.Bool("constructionDecay", r.constructionDecay);
	r.constructionDecayTime = m.Int("constructionDecayTime", r.constructionDecayTime);   // frames, as the engine holds it
	r.constructionDecaySpeed = m.Float("constructionDecaySpeed", r.constructionDecaySpeed);
	r.multiReclaim = m.Int("multiReclaim", r.multiReclaim);
	r.reclaimMethod = m.Int("reclaimMethod", r.reclaimMethod);
	r.reclaimUnitMethod = m.Int("reclaimUnitMethod", r.reclaimUnitMethod);
	r.reclaimUnitEnergyCostFactor = m.Float("reclaimUnitEnergyCostFactor", r.reclaimUnitEnergyCostFactor);
	r.reclaimUnitEfficiency = m.Float("reclaimUnitEfficiency", r.reclaimUnitEfficiency);
	r.reclaimFeatureEnergyCostFactor = m.Float("reclaimFeatureEnergyCostFactor", r.reclaimFeatureEnergyCostFactor);
	r.reclaimUnitDrainHealth = m.Bool("reclaimUnitDrainHealth", r.reclaimUnitDrainHealth);
	r.reclaimAllowEnemies = m.Bool("reclaimAllowEnemies", r.reclaimAllowEnemies);
	r.reclaimAllowAllies = m.Bool("reclaimAllowAllies", r.reclaimAllowAllies);
	r.repairEnergyCostFactor = m.Float("repairEnergyCostFactor", r.repairEnergyCostFactor);
	r.resurrectEnergyCostFactor = m.Float("resurrectEnergyCostFactor", r.resurrectEnergyCostFactor);
	r.captureEnergyCostFactor = m.Float("captureEnergyCostFactor", r.captureEnergyCostFactor);
	r.paralyzeOnMaxHealth = m.Bool("paralyzeOnMaxHealth", r.paralyzeOnMaxHealth);
	r.paralyzeDeclineRate = m.Float("paralyzeDeclineRate", r.paralyzeDeclineRate);
	r.nativeExcessSharing = m.Bool("nativeExcessSharing", r.nativeExcessSharing);
	r.useYardmapsForQueuedBuildOverlap = m.Bool("useYardmapsForQueuedBuildOverlap", r.useYardmapsForQueuedBuildOverlap);
	LoadAirModRules(m, r);
}

void DefTable::ApplyModRules(GameRules& rules) const {
	const GameRules& m = modRules;
	ApplyAirModRules(m, rules);
	rules.constructionDecay = m.constructionDecay;
	rules.constructionDecayTime = m.constructionDecayTime;
	rules.constructionDecaySpeed = m.constructionDecaySpeed;
	rules.multiReclaim = m.multiReclaim;
	rules.reclaimMethod = m.reclaimMethod;
	rules.reclaimUnitMethod = m.reclaimUnitMethod;
	rules.reclaimUnitEnergyCostFactor = m.reclaimUnitEnergyCostFactor;
	rules.reclaimUnitEfficiency = m.reclaimUnitEfficiency;
	rules.reclaimFeatureEnergyCostFactor = m.reclaimFeatureEnergyCostFactor;
	rules.reclaimUnitDrainHealth = m.reclaimUnitDrainHealth;
	rules.reclaimAllowEnemies = m.reclaimAllowEnemies;
	rules.reclaimAllowAllies = m.reclaimAllowAllies;
	rules.repairEnergyCostFactor = m.repairEnergyCostFactor;
	rules.resurrectEnergyCostFactor = m.resurrectEnergyCostFactor;
	rules.captureEnergyCostFactor = m.captureEnergyCostFactor;
	rules.paralyzeOnMaxHealth = m.paralyzeOnMaxHealth;
	rules.paralyzeDeclineRate = m.paralyzeDeclineRate;
	rules.nativeExcessSharing = m.nativeExcessSharing;
	rules.useYardmapsForQueuedBuildOverlap = m.useYardmapsForQueuedBuildOverlap;
}

}  // namespace barsim
