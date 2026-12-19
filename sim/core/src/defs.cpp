// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "barsim/defs.h"

#include <algorithm>
#include <map>

namespace barsim {

namespace {

constexpr int FOOTPRINT_SCALE = 2;      // footprint units -> heightmap squares
constexpr float FLOAT_MAX = 3.4028235e38f;
constexpr float DEG_TO_RAD = PI / 180.0f;

float DegreesToMaxSlope(float degrees) {
	const float deg = Clamp(degrees, 0.0f, 60.0f) * 1.5f;
	return 1.0f - Cos(deg * DEG_TO_RAD);
}

std::string Lower(std::string s) {
	for (char& c : s) {
		if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return s;
}

// Raw game definition tables are read the way the engine reads them: keys
// match regardless of case (BAR writes "footprintx" and "slopeMod" side by
// side). Raw wraps one table and looks keys up case-insensitively.
struct Raw {
	const Json* table;

	const Json* Find(std::string_view key) const {
		if (table == nullptr || !table->IsObject()) return nullptr;
		for (const auto& entry : table->object) {
			if (entry.first.size() != key.size()) continue;
			bool same = true;
			for (size_t i = 0; i < key.size() && same; ++i) {
				char a = entry.first[i], b = key[i];
				if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
				if (b >= 'A' && b <= 'Z') b = char(b - 'A' + 'a');
				same = (a == b);
			}
			if (same) return &entry.second;
		}
		return nullptr;
	}
	float Float(std::string_view key, float fallback) const {
		const Json* v = Find(key);
		if (v == nullptr) return fallback;
		if (v->type == Json::Type::Number) return float(v->number);
		if (v->type == Json::Type::Bool) return v->boolean ? 1.0f : 0.0f;
		return fallback;
	}
	int Int(std::string_view key, int fallback) const {
		const Json* v = Find(key);
		if (v == nullptr) return fallback;
		if (v->type == Json::Type::Number) return int(v->number);
		if (v->type == Json::Type::Bool) return v->boolean ? 1 : 0;
		return fallback;
	}
	bool Bool(std::string_view key, bool fallback) const {
		const Json* v = Find(key);
		if (v == nullptr) return fallback;
		if (v->type == Json::Type::Bool) return v->boolean;
		if (v->type == Json::Type::Number) return v->number != 0.0;
		return fallback;
	}
	std::string Str(std::string_view key, std::string_view fallback) const {
		const Json* v = Find(key);
		return (v != nullptr && v->type == Json::Type::String) ? v->string : std::string(fallback);
	}
	Raw Sub(std::string_view key) const { return Raw{Find(key)}; }
};

MoveDef::SpeedModClass ParseSpeedModClass(const std::string& name, const Raw& table) {
	const int explicitClass = table.Int("speedModClass", -1);
	if (explicitClass != -1) return MoveDef::SpeedModClass(std::clamp(explicitClass, 0, 3));
	if (name.find("boat") != std::string::npos) return MoveDef::Ship;
	if (name.find("ship") != std::string::npos) return MoveDef::Ship;
	if (name.find("hover") != std::string::npos) return MoveDef::Hover;
	if (name.find("tank") != std::string::npos) return MoveDef::Tank;
	return MoveDef::KBot;
}

float GroundSpeedMod(const MoveDef& md, const GameRules& rules, float height, float slope) {
	if (slope > md.maxSlope) return 0.0f;      // too steep
	if (-height > md.depth) return 0.0f;       // too deep
	float speedMod = 1.0f / (1.0f + slope * md.slopeMod);
	speedMod *= (height < 0.0f) ? rules.waterDamageCost : 1.0f;
	speedMod *= md.GetDepthMod(height);
	return speedMod;
}

float GroundSpeedMod(const MoveDef& md, const GameRules& rules, float height, float slope, float dirSlopeMod) {
	if (slope > md.maxSlope) return 0.0f;
	if (-height > md.depth) return 0.0f;
	// downhill neither speeds a unit up nor slows it down
	float speedMod = 1.0f / (1.0f + std::max(0.0f, slope * dirSlopeMod) * md.slopeMod);
	speedMod *= (height < 0.0f) ? rules.waterDamageCost : 1.0f;
	speedMod *= md.GetDepthMod(height);
	return speedMod;
}

float HoverSpeedMod(const MoveDef& md, const GameRules& rules, float height, float slope) {
	if (height < 0.0f) return rules.noHoverWaterMove ? 0.0f : 1.0f;
	if (slope > md.maxSlope) return 0.0f;
	return 1.0f / (1.0f + slope * md.slopeMod);
}

float HoverSpeedMod(const MoveDef& md, const GameRules& rules, float height, float slope, float dirSlopeMod) {
	if (height < 0.0f) return rules.noHoverWaterMove ? 0.0f : 1.0f;
	if (slope > md.maxSlope) return 0.0f;
	return 1.0f / (1.0f + std::max(0.0f, slope * dirSlopeMod) * md.slopeMod);
}

float ShipSpeedMod(const MoveDef& md, float height) {
	return (-height < md.depth) ? 0.0f : 1.0f;
}

float ShipSpeedMod(const MoveDef& md, float height, float dirSlopeMod) {
	if (height >= 0.0f || (dirSlopeMod >= 0.0f && -height < md.depth)) return 0.0f;
	return 1.0f;
}

}  // namespace

MoveDef MoveDef::FromRaw(const Json& table) {
	const Raw t{&table};
	MoveDef md;
	md.name = Lower(t.Str("name", ""));
	md.crushStrength = t.Float("crushStrength", 10.0f);

	const Raw depthMod = t.Sub("depthModParams");
	const float minWaterDepth = t.Float("minWaterDepth", -1e6f);
	const float maxWaterDepth = t.Float("maxWaterDepth", 1e6f);

	md.speedModClass = ParseSpeedModClass(md.name, t);
	switch (md.speedModClass) {
		case Tank:
		case KBot: {
			md.depthModMinHeight = std::max(0.00f, depthMod.Float("minHeight", 0.0f));
			md.depthModMaxHeight = depthMod.Float("maxHeight", FLOAT_MAX);
			md.depthModMaxScale = std::max(0.01f, depthMod.Float("maxScale", FLOAT_MAX));
			md.depthModQuaCoeff = std::max(0.00f, depthMod.Float("quadraticCoeff", 0.0f));
			md.depthModLinCoeff = std::max(0.00f, depthMod.Float("linearCoeff", t.Float("depthMod", 0.1f)));
			md.depthModConCoeff = std::max(0.00f, depthMod.Float("constantCoeff", 1.0f));
			md.depthModMaxHeight = std::max(md.depthModMinHeight, md.depthModMaxHeight);
			md.depth = maxWaterDepth;
			md.maxSlope = DegreesToMaxSlope(t.Float("maxSlope", 60.0f));
			break;
		}
		case Hover: {
			md.depth = maxWaterDepth;
			md.maxSlope = DegreesToMaxSlope(t.Float("maxSlope", 15.0f));
			break;
		}
		case Ship: {
			md.depth = minWaterDepth;
			md.isSubmarine = t.Bool("subMarine", false);
			break;
		}
	}

	md.allowRawMovement = t.Bool("allowRawMovement", false);
	md.avoidMobilesOnPath = t.Bool("avoidMobilesOnPath", true);
	md.allowTerrainCollisions = t.Bool("allowTerrainCollisions", true);
	md.slopeMod = t.Float("slopeMod", 4.0f / (md.maxSlope + 0.001f));
	md.followGround = (md.speedModClass == Tank || md.speedModClass == KBot);

	const int xsizeDef = std::max(1, t.Int("footprintX", 1));
	const int zsizeDef = std::max(1, t.Int("footprintZ", xsizeDef));
	// mobile footprints are forced odd so they have one center square
	md.xsize = xsizeDef * FOOTPRINT_SCALE;
	md.zsize = zsizeDef * FOOTPRINT_SCALE;
	md.xsize -= (md.xsize & 1) ? 0 : 1;
	md.zsize -= (md.zsize & 1) ? 0 : 1;
	md.xsizeh = md.xsize >> 1;
	md.zsizeh = md.zsize >> 1;
	{
		const int defaultHeight = (md.xsize * SQUARE_SIZE) >> ((md.speedModClass != KBot) ? 1 : 0);
		md.height = float(std::max(1, t.Int("height", defaultHeight)));
	}

	if (md.FloatOnWater()) {
		int defaultWaterline = 0;
		if (md.isSubmarine) defaultWaterline = md.xsize * SQUARE_SIZE;
		else if (md.speedModClass == Ship) defaultWaterline = 1;
		const int w = t.Int("waterline", defaultWaterline);
		md.waterline = float(w < 0 ? -w : w);
		// (read for floating classes only: the others keep true, as in Recoil)
		md.overrideUnitWaterline = t.Bool("overrideUnitWaterline", true);
	}

	// (MoveDef::MoveDef, after the waterline; lane M)
	{
		const Raw mults = t.Sub("speedModMults");
		md.speedModMults[SPEEDMOD_MOBILE_BUSY_MULT] = std::max(0.01f, mults.Float("mobileBusyMult", 1.0f));
		md.speedModMults[SPEEDMOD_MOBILE_IDLE_MULT] = std::max(0.01f, mults.Float("mobileIdleMult", 1.0f));
		md.speedModMults[SPEEDMOD_MOBILE_MOVE_MULT] = std::max(0.01f, mults.Float("mobileMoveMult", 1.0f));
		md.heatMapping = t.Bool("heatMapping", false);
		md.flowMapping = t.Bool("flowMapping", true);
		md.heatMod = t.Float("heatMod", (1.0f / float(GAME_SPEED * 2)) * 0.25f);
		md.flowMod = t.Float("flowMod", 1.0f);
		md.heatProduced = t.Int("heatProduced", GAME_SPEED * 2);
		md.isSubmersible = (md.isSubmarine || (md.followGround && md.depth > md.height));
		md.isSubmersibleOld = md.isSubmersible;
		md.hasUnderwaterCollision = (md.isSubmersible || (md.waterline > 0.0f && maxWaterDepth > md.waterline));
		md.allowDirectionalPathing = t.Bool("allowDirectionalPathing", false);
		md.preferShortestPath = t.Bool("preferShortestPath", false);
	}
	return md;
}

float MoveDef::GetDepthMod(float height) const {
	// heights above the band are dry; below it the unit cannot move at all
	if (height > -depthModMinHeight) return 1.0f;
	if (height < -depthModMaxHeight) return 0.0f;
	const float depthBelow = -height;
	const float scale = Clamp(depthModQuaCoeff * depthBelow * depthBelow + depthModLinCoeff * depthBelow + depthModConCoeff,
	                          0.01f, depthModMaxScale);
	return 1.0f / scale;
}

float MoveDef::FootprintMinExteriorRadius() const {
	return (Sqrt(float(xsize * xsize + zsize * zsize)) * 0.5f * float(SQUARE_SIZE)) * 1.0f;
}

float MoveDef::FootprintAxisStretchFactor() const {
	const int d = xsize - zsize;
	return float(d < 0 ? -d : d) * 1.0f / float(xsize + zsize);
}

bool DefTable::LoadJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	return LoadJson(root, error);
}

bool DefTable::LoadJson(const Json& root, std::string& error) {
	if (!root.IsObject() || root.Str("schema", "") != "barsim.defs.v1") {
		error = "defs: expected schema barsim.defs.v1";
		return false;
	}
	moveDefs.clear();
	unitDefs.clear();
	idToIndex_.clear();
	// 07086f19b: the largest footprint is the new definitions', not a
	// table loaded before (a host that runs several matches in one process)
	largestFootprintSizeH = 0;

	std::vector<int> pathTypes;
	for (const Json& entry : root["moveDefs"].array) {
		MoveDef md = MoveDef::FromRaw(entry);
		largestFootprintSizeH = std::max(largestFootprintSizeH, std::max(md.xsizeh, md.zsizeh));
		if (md.name.empty()) { error = "defs: moveDef without a name"; return false; }
		pathTypes.push_back(entry.Int("pathType", -1));
		moveDefs.push_back(std::move(md));
	}
	// "pathType": the engine's numbers (MoveDefHandler goes by the order
	// gamedata/movedefs.lua gives, not by the export's). The pathfinder works
	// through its layers in that order. Either none has one, or they are a
	// numbering of all of them.
	if (std::any_of(pathTypes.begin(), pathTypes.end(), [](int t) { return t != -1; })) {
		std::vector<MoveDef> ordered(moveDefs.size());
		std::vector<bool> taken(moveDefs.size(), false);
		for (size_t i = 0; i < moveDefs.size(); ++i) {
			const int t = pathTypes[i];
			if (t < 0 || size_t(t) >= moveDefs.size() || taken[size_t(t)]) { error = "defs: the moveDefs' pathType values are not a numbering"; return false; }
			taken[size_t(t)] = true;
			ordered[size_t(t)] = std::move(moveDefs[i]);
		}
		moveDefs = std::move(ordered);
	}

	for (const Json& entry : root["unitDefs"].array) {
		UnitDef ud;
		ud.id = entry.Int("id", -1);
		ud.name = entry.Str("name", "");
		if (ud.id < 0 || ud.name.empty()) { error = "defs: unitDef needs id and name"; return false; }
		ud.health = entry.Float("health", 100.0f);
		ud.speed = entry.Float("speed", 0.0f);
		ud.rSpeed = entry.Float("rSpeed", 0.0f);
		ud.turnRate = entry.Float("turnRate", 0.0f);
		ud.maxAcc = entry.Float("maxAcc", 0.5f);
		ud.maxDec = entry.Float("maxDec", ud.maxAcc);
		ud.turnInPlace = entry.Bool("turnInPlace", true);
		ud.turnInPlaceSpeedLimit = entry.Float("turnInPlaceSpeedLimit", 0.0f);
		ud.turnInPlaceAngleLimit = entry.Float("turnInPlaceAngleLimit", 0.0f);
		ud.upright = entry.Bool("upright", false);
		ud.upDirSmoothing = Clamp(entry.Float("upDirSmoothing", 0.0f), 0.0f, 0.95f);
		ud.xsize = std::max(1, entry.Int("xsize", 2));
		ud.zsize = std::max(1, entry.Int("zsize", 2));
		ud.canMove = entry.Bool("canMove", false);
		ud.canFly = entry.Bool("canFly", false);
		ud.metalCost = entry.Float("metalCost", 0.0f);
		ud.energyCost = entry.Float("energyCost", 0.0f);
		ud.buildTime = entry.Float("buildTime", 0.0f);
		ud.mass = Clamp(entry.Float("mass", ud.metalCost), 1e-3f, 1e6f);
		ud.rollingResistanceCoefficient = entry.Float("rollingResistanceCoefficient", 0.05f);
		ud.atmosphericDragCoefficient = entry.Float("atmosphericDragCoefficient", 1.0f);
		ud.groundFrictionCoefficient = entry.Float("groundFrictionCoefficient", 0.01f);
		ud.slideTolerance = entry.Float("slideTolerance", 0.0f);
		// the model radius; definitions written by hand (tests) may leave it out
		ud.radius = entry.Float("radius", float(std::max(ud.xsize, ud.zsize)) * float(SQUARE_SIZE) * 0.5f);
		ud.height = entry.Float("height", ud.radius);
		ud.separationDistance = std::max(0.0f, float(int(entry.Float("separationDistance", 0.0f))));
		ud.pushResistant = entry.Bool("pushResistant", false);
		ud.buildingMask = uint16_t(entry.Int("buildingMask", 1));
		ud.isFactory = entry.Bool("isFactory", false);
		ud.scriptName = entry.Str("scriptName", "");
		ud.modelName = entry.Str("modelName", "");
		ud.maxWeaponReload = entry.Float("maxWeaponReload", 0.0f);
		ud.sightDistance = entry.Float("sightDistance", 0.0f);

		const std::string moveDefName = Lower(entry.Str("moveDef", ""));
		if (!moveDefName.empty()) {
			ud.moveDef = FindMoveDef(moveDefName);
			if (ud.moveDef < 0) {
				error = "defs: unit " + ud.name + " names unknown moveDef " + moveDefName;
				return false;
			}
		}
		// economy and construction fields (defs_economy.cpp)
		LoadUnitEconomy(entry, ud);
		LoadUnitAir(entry, ud);

		if (ud.id >= int(idToIndex_.size())) idToIndex_.resize(size_t(ud.id) + 1, -1);
		if (idToIndex_[size_t(ud.id)] != -1) { error = "defs: duplicate unitDef id " + std::to_string(ud.id); return false; }
		idToIndex_[size_t(ud.id)] = int(unitDefs.size());
		unitDefs.push_back(std::move(ud));
	}
	// build options name other definitions; the mod rules ride in the same file
	ResolveBuildOptions();
	if (!ResolveTags(error, false)) return false;
	LoadModRules(root);

	// Recoil's tags of BAR's scavenger copies (UseRecoilExactData)
	exactUnits_.clear();
	{
		const std::vector<Json>& entries = root["unitDefs"].array;
		std::map<std::string, size_t> byName;
		for (size_t i = 0; i < entries.size(); ++i) byName.emplace(entries[i].Str("name", ""), i);
		for (size_t i = 0; i < entries.size(); ++i) {
			const Json& entry = entries[i];
			const std::string name = entry.Str("name", "");
			if (name.size() <= 5 || name.compare(name.size() - 5, 5, "_scav") != 0) continue;
			const auto base = byName.find(name.substr(0, name.size() - 5));
			if (base == byName.end()) continue;
			const Json& original = entries[base->second];
			const bool slope = !entry.Has("maxSlope") && original.Has("maxSlope");
			const bool push = !entry.Has("pushResistant") && original.Has("pushResistant");
			if (!slope && !push) continue;
			const UnitDef& ud = unitDefs[i];
			ExactUnit fix{i, {ud.maxSlopeDeg, ud.maxSlopeDeg}, {ud.pushResistant, ud.pushResistant}};
			if (slope) fix.maxSlopeDeg[1] = Clamp(original.Float("maxSlope", 0.0f), 0.0f, 89.0f);
			if (push) fix.pushResistant[1] = original.Bool("pushResistant", false);
			exactUnits_.push_back(fix);
		}
	}
	return true;
}

const UnitDef* DefTable::Find(int unitDefId) const {
	if (unitDefId < 0 || unitDefId >= int(idToIndex_.size())) return nullptr;
	const int index = idToIndex_[size_t(unitDefId)];
	return index < 0 ? nullptr : &unitDefs[size_t(index)];
}

bool DefTable::LoadFeatureDefsJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	return LoadFeatureDefsJson(root, error);
}

bool DefTable::LoadFeatureDefsJson(const Json& root, std::string& error) {
	if (!root.IsObject() || root.Str("schema", "") != "barsim.feature_defs.v1") {
		error = "feature defs: expected schema barsim.feature_defs.v1";
		return false;
	}
	featureDefs.clear();
	std::vector<std::string> deathNames;
	for (const Json& entry : root["featureDefs"].array) {
		FeatureDef fd;
		fd.id = entry.Int("id", -1);
		fd.name = entry.Str("name", "");
		if (fd.name.empty()) { error = "feature defs: featureDef needs a name"; return false; }
		fd.model = entry.Str("model", "");
		fd.mass = entry.Float("mass", 1.0f);
		fd.health = entry.Float("health", 0.1f);
		// the engine's default: as hard to crush as it is heavy
		fd.crushResistance = entry.Float("crushResistance", fd.mass);
		fd.xsize = entry.Int("xsize", 2);
		fd.zsize = entry.Int("zsize", 2);
		fd.collidable = entry.Bool("blocking", true);
		fd.destructable = entry.Bool("destructable", true);
		fd.reclaimable = entry.Bool("reclaimable", fd.destructable);
		fd.autoreclaim = entry.Bool("autoreclaim", fd.reclaimable);
		fd.geoThermal = entry.Bool("geoThermal", false);
		fd.upright = entry.Bool("upright", false);
		fd.floating = entry.Bool("floating", false);
		fd.metal = entry.Float("metal", 0.0f);
		fd.energy = entry.Float("energy", 0.0f);
		fd.reclaimTime = entry.Float("reclaimTime", 1.0f);
		fd.radius = entry.Float("radius", 0.0f);
		fd.height = entry.Float("height", 0.0f);
		deathNames.push_back(entry.Str("deathFeature", ""));
		featureDefs.push_back(std::move(fd));
	}
	for (size_t i = 0; i < featureDefs.size(); ++i) {
		if (!deathNames[i].empty()) featureDefs[i].deathFeature = FindFeatureDef(deathNames[i]);
	}
	return true;
}

int DefTable::FindFeatureDef(std::string_view name) const {
	for (size_t i = 0; i < featureDefs.size(); ++i) {
		if (featureDefs[i].name == name) return int(i);
	}
	return -1;
}

const UnitDef* DefTable::FindByName(std::string_view name) const {
	for (const UnitDef& ud : unitDefs) {
		if (ud.name == name) return &ud;
	}
	return nullptr;
}

int DefTable::FindMoveDef(std::string_view name) const {
	for (size_t i = 0; i < moveDefs.size(); ++i) {
		if (moveDefs[i].name == name) return int(i);
	}
	return -1;
}

GameRules RulesForMap(const Map& map) {
	GameRules rules;
	// water this damaging counts as impassable for the affected classes
	rules.noHoverWaterMove = (map.waterDamage >= 1e4f);
	rules.waterDamageCost = (map.waterDamage >= 1e3f) ? 0.0f : (1.0f / (1.0f + map.waterDamage * 0.1f));
	return rules;
}

float SquareSpeedMod(const MoveDef& md, const Map& map, const GameRules& rules, int sx, int sz) {
	if (!map.SquareInMap(sx, sz)) return 0.0f;
	const size_t accurate = size_t(sx) + size_t(sz) * map.mapx;
	const size_t half = size_t(sx >> 1) + size_t(sz >> 1) * map.hmapx;
	const TerrainType& tt = map.terrainTypes[map.typeMap[half]];
	const float height = map.maxHeight[accurate];
	const float slope = map.slope[half];
	switch (md.speedModClass) {
		case MoveDef::Tank: return GroundSpeedMod(md, rules, height, slope) * tt.tankSpeed;
		case MoveDef::KBot: return GroundSpeedMod(md, rules, height, slope) * tt.kbotSpeed;
		case MoveDef::Hover: return HoverSpeedMod(md, rules, height, slope) * tt.hoverSpeed;
		case MoveDef::Ship: return ShipSpeedMod(md, height) * tt.shipSpeed;
	}
	return 0.0f;
}

float SquareSpeedMod(const MoveDef& md, const Map& map, const GameRules& rules, int sx, int sz, const Vec3& dir) {
	if (!map.SquareInMap(sx, sz)) return 0.0f;
	const size_t accurate = size_t(sx) + size_t(sz) * map.mapx;
	const size_t half = size_t(sx >> 1) + size_t(sz >> 1) * map.hmapx;
	const TerrainType& tt = map.terrainTypes[map.typeMap[half]];
	const float height = map.maxHeight[accurate];
	const float slope = map.slope[half];
	// negative for downhill, positive for uphill
	const float dirSlopeMod = -(dir.x * map.normal2Dx[accurate] + dir.z * map.normal2Dz[accurate]);
	switch (md.speedModClass) {
		case MoveDef::Tank: return GroundSpeedMod(md, rules, height, slope, dirSlopeMod) * tt.tankSpeed;
		case MoveDef::KBot: return GroundSpeedMod(md, rules, height, slope, dirSlopeMod) * tt.kbotSpeed;
		case MoveDef::Hover: return HoverSpeedMod(md, rules, height, slope, dirSlopeMod) * tt.hoverSpeed;
		case MoveDef::Ship: return ShipSpeedMod(md, height, dirSlopeMod) * tt.shipSpeed;
	}
	return 0.0f;
}

}  // namespace barsim
