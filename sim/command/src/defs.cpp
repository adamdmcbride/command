// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "commandsim/defs.h"
#include "commandsim/planet_silo.h"

#include <algorithm>
#include <array>

namespace commandsim {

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
// match regardless of case (Command writes "footprintx" and "slopeMod" side by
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
	md.overrideUnitWaterline = t.Bool("overrideUnitWaterline", true);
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

float MoveDef::FootprintMaxInteriorRadius() const {
	return (float(std::max(xsize, zsize)) * 0.5f * float(SQUARE_SIZE)) * 1.0f;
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
	if (!root.IsObject() || !root.HasSimSchema("defs.v1")) {
		error = "defs: expected schema commandsim.defs.v1";
		return false;
	}
	moveDefs.clear();
	unitDefs.clear();
	idToIndex_.clear();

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
		// the model radius; definitions written by hand (tests) may leave it out
		ud.radius = entry.Float("radius", float(std::max(ud.xsize, ud.zsize)) * float(SQUARE_SIZE) * 0.5f);
		ud.height = entry.Float("height", ud.radius);
		ud.separationDistance = std::max(0.0f, float(int(entry.Float("separationDistance", 0.0f))));
		ud.pushResistant = entry.Bool("pushResistant", false);
		ud.isFactory = entry.Bool("isFactory", false);
		ud.scriptName = entry.Str("scriptName", "");
		ud.modelName = entry.Str("modelName", "");
		ud.maxWeaponReload = entry.Float("maxWeaponReload", 0.0f);
		ud.radarDistance = entry.Float("radarDistance", 0.0f);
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
	LoadModRules(root);
	return true;
}

// Build 124731 delta_v_engine. Command advanced strategic builders stand in
// for PA's advanced fabrication group. Existing definition IDs are preserved.
void DefTable::AddHalleyDefinition() {
	if (FindByName("delta_v_engine")) return;
	UnitDef engine;
	engine.id = int(idToIndex_.size());
	engine.name = "delta_v_engine";
	engine.health = 20000;
	engine.metalCost = engine.buildTime = 40000;
	engine.xsize = engine.zsize = 6;
	engine.radius = 25;
	engine.height = 43;
	engine.isBuilding = engine.isImmobile = true;
	for (auto& builder : unitDefs) {
		const auto& options = builder.buildOptionNames;
		if (std::find(options.begin(), options.end(), "armsilo") == options.end() &&
		    std::find(options.begin(), options.end(), "corsilo") == options.end() &&
		    std::find(options.begin(), options.end(), "legsilo") == options.end()) continue;
		builder.buildOptionNames.push_back(engine.name);
		builder.buildOptions.push_back(engine.id);
	}
	idToIndex_.push_back(int(unitDefs.size()));
	unitDefs.push_back(std::move(engine));
}

void DefTable::AddWorldbreakerDefinition() {
	if (FindByName("worldbreaker")) return;
	UnitDef device;
	device.id = int(idToIndex_.size());
	device.name = "worldbreaker";
	device.health = 15000;
	device.metalCost = device.buildTime = 80000;
	device.radius = 25;
	device.height = 43;
	device.xsize = device.zsize = 6;
	device.isBuilding = device.isImmobile = true;
	for (auto& builder : unitDefs) {
		const auto& options = builder.buildOptionNames;
		if (std::none_of(options.begin(), options.end(), [](const std::string& option) {
			return option == "armsilo" || option == "corsilo" || option == "legsilo";
		})) continue;
		builder.buildOptions.push_back(device.id);
		builder.buildOptionNames.push_back(device.name);
	}
	idToIndex_.push_back(int(unitDefs.size()));
	unitDefs.push_back(std::move(device));
}

void DefTable::AddPlanetSiloDefinitions() {
	for (const auto& spec : PlanetSilos) {
		const auto* platform = FindByName(spec.platform);
		if (!platform || !CombatOf(*platform) || FindByName(spec.name)) continue;
		UnitDef silo = *platform;
		silo.id = int(idToIndex_.size());
		silo.name = spec.name;
		silo.health = spec.health;
		silo.buildTime = silo.metalCost = spec.structureMetal;
		silo.energyCost = 0;
		for (auto& builder : unitDefs) {
			const auto& options = builder.buildOptionNames;
			if (std::find(options.begin(), options.end(), "delta_v_engine") == options.end()) continue;
			builder.buildOptions.push_back(silo.id);
			builder.buildOptionNames.push_back(silo.name);
		}
		idToIndex_.push_back(int(unitDefs.size()));
		unitDefs.push_back(std::move(silo));
	}
}

void DefTable::AddPlanetEconomyDefinitions() {
	for (const auto& spec : PlanetEconomyStructures) {
		const auto* platform = FindByName(spec.armPlatform);
		if (!platform || FindByName(spec.name)) continue;
		UnitDef structure;
		structure.id = int(idToIndex_.size());
		structure.name = spec.name;
		structure.health = spec.health;
		structure.buildTime = structure.metalCost = spec.structureMetal;
		structure.resourceMake.energy = spec.energyIncome;
		structure.metalPerDeposit = spec.metalPerDeposit;
		structure.isExtractor = spec.metalPerDeposit > 0;
		structure.storage.energy = spec.energyStorage;
		structure.storage.metal = spec.metalStorage;
		structure.isBuilding = structure.isImmobile = true;
		structure.modelName = platform->modelName;
		structure.radius = platform->radius;
		structure.height = platform->height;
		structure.xsize = platform->xsize;
		structure.zsize = platform->zsize;
		structure.floatOnWater = spec.metalPerDeposit > 0;
		structure.maxWaterDepth = structure.floatOnWater ? 1e30f : platform->maxWaterDepth;
		structure.maxHeightDif = platform->maxHeightDif;
		for (auto& builder : unitDefs) {
			if (!std::any_of(builder.buildOptionNames.begin(), builder.buildOptionNames.end(),
			                 [&](const auto& n) { return n == spec.armPlatform || n == spec.corePlatform || n == spec.legionPlatform; })) continue;
			builder.buildOptions.push_back(structure.id);
			builder.buildOptionNames.push_back(structure.name);
		}
		idToIndex_.push_back(int(unitDefs.size()));
		unitDefs.push_back(std::move(structure));
	}
}

void DefTable::AddPlanetProductionDefinitions() {
	// Append each product with its factory. Saved matches refer to these numeric IDs.
	const auto add = [&](const char* productName, const char* factoryName, const char* productModel, const char* factoryModel,
	                     const PlanetCombatProductSpec& spec, const PlanetFactorySpec& tool,
	                     const std::array<std::string_view, 3>& buildOptions) {
		const auto* model = FindByName(productModel);
		const auto* platform = FindByName(factoryModel);
		if (!model || !platform || FindByName(productName) || FindByName(factoryName)) return;
		// Stock map distances are expressed in PA units. Planetary gameplay uses eight elmos per PA unit.
		constexpr float scale = 8.0f;
		UnitDef product;
		product.id = int(idToIndex_.size());
		product.name = productName;
		product.modelName = model->modelName;
		product.moveDef = model->moveDef;
		product.canMove = true;
		product.canFly = spec.aircraft;
		if (spec.aircraft) product.air = model->air;
		product.health = spec.health;
		product.metalCost = product.buildTime = spec.metal;
		product.energyCost = float(tool.EnergyFor(spec.metal));
		product.speed = spec.speed * scale;
		product.maxAcc = spec.acceleration * scale / 900;
		product.maxDec = spec.brake * scale / 900;
		product.turnRate = spec.turn * 65536 / (360 * 30);
		product.radius = spec.radius * scale;
		product.height = spec.height * scale;
		product.sightDistance = spec.sight * scale;
		WeaponDef gun;
		gun.name = product.name + "_ammo";
		gun.type = spec.seeking ? WeaponType::MissileLauncher : WeaponType::Cannon;
		gun.tracks = spec.seeking;
		if (spec.aircraft) gun.typeName = "MissileLauncher";
		gun.damages = {spec.damage};
		gun.range = spec.range * scale;
		gun.reload = 1 / spec.rateOfFire;
		gun.projectileSpeed = spec.velocity * scale / 30;
		gun.flightTime = spec.lifetime * 30;
		gun.damageAreaOfEffect = spec.splash * scale;
		gun.craterAreaOfEffect = gun.craterMult = 0;
		CombatUnitDef attack;
		attack.name = product.name;
		attack.maxWeaponRange = gun.range;
		UnitDefWeapon mount;
		mount.def = int(combat.weaponDefs.size());
		mount.onlyTargetNames = {spec.aircraft ? "vtol" : "surface"};
		attack.weapons.push_back(mount);
		product.combat = int(combat.units.size());
		product.numWeapons = 1;
		combat.weaponDefs.push_back(std::move(gun));
		combat.units.push_back(std::move(attack));

		UnitDef factory;
		factory.id = product.id + 1;
		factory.name = factoryName;
		factory.health = tool.health;
		factory.metalCost = factory.buildTime = tool.metal;
		factory.buildSpeed = tool.metalPerSecond;
		factory.sightDistance = tool.sight * scale;
		factory.isFactory = factory.isBuilding = factory.isImmobile = factory.isBuilder = true;
		factory.radius = platform->radius;
		factory.height = platform->height;
		factory.xsize = tool.width;
		factory.zsize = tool.length;
		factory.floatOnWater = spec.aircraft;
		factory.maxWaterDepth = spec.aircraft ? 1e30f : 0;
		factory.maxHeightDif = platform->maxHeightDif;
		factory.modelName = platform->modelName;
		factory.buildOptionNames = {product.name};
		factory.buildOptions = {product.id};
		if (const auto* ant = FindByName("tank_light_laser"); ant && factory.name == "vehicle_factory_adv") {
			factory.buildOptionNames.push_back(ant->name);
			factory.buildOptions.push_back(ant->id);
		}
		for (auto& builder : unitDefs) {
			const auto& options = builder.buildOptionNames;
			if (!(spec.aircraft && IsImperialCommander(builder.name)) && !std::any_of(options.begin(), options.end(), [&](const auto& name) {
				return std::find(buildOptions.begin(), buildOptions.end(), name) != buildOptions.end();
			})) continue;
			builder.buildOptions.push_back(factory.id);
			builder.buildOptionNames.push_back(factory.name);
		}
		idToIndex_.push_back(int(unitDefs.size()));
		unitDefs.push_back(std::move(product));
		idToIndex_.push_back(int(unitDefs.size()));
		unitDefs.push_back(std::move(factory));
	};
	add("tank_light_laser", "vehicle_factory", "armflash", "armvp", Ant, VehicleFactory, {"armvp", "corvp", "legvp"});
	add("tank_heavy_armor", "vehicle_factory_adv", "armbull", "armavp", Vanguard, AdvancedVehicleFactory,
	    {"armavp", "coravp", "legavp"});
	// Keep the historical commander IDs before appending new production pairs.
	AddPlanetCommanderDefinition();
	add("fighter", "air_factory", "armfig", "armap", Hummingbird, AirFactory, {"armap", "corap", "legap"});
}

void DefTable::AddPlanetCommanderDefinition() {
	const auto* delta = FindByName("imperial_delta");
	if (!delta) {
		const auto* model = FindByName("armcom");
		if (!model) return;
		const auto& spec = ImperialDelta;
		constexpr float scale = 8;
		UnitDef commander;
		commander.id = int(idToIndex_.size());
		commander.name = "imperial_delta";
		commander.modelName = model->modelName;
		commander.moveDef = model->moveDef; // amphibious planetary navigation
		commander.isMobileBuilder = commander.isBuilder = commander.canMove = true;
		commander.canRepair = commander.canAssist = commander.canReclaim = true;
		commander.health = spec.health;
		commander.metalCost = commander.buildTime = spec.metal;
		commander.radius = spec.radius * scale;
		commander.height = spec.height * scale;
		commander.sightDistance = spec.sight * scale;
		commander.speed = spec.speed * scale;
		commander.maxAcc = spec.acceleration * scale / 900;
		commander.maxDec = commander.maxAcc;
		commander.turnRate = spec.turn * 65536 / (360 * 30);
		commander.buildDistance = spec.buildRange * scale;
		commander.buildSpeed = spec.metalPerSecond;
		commander.storage.metal = spec.metalStorage;
		commander.storage.energy = spec.energyStorage;
		commander.resourceMake.metal = spec.metalIncome;
		commander.resourceMake.energy = spec.energyIncome;
		for (const char* name : ImperialDeltaBuildOptions) {
			if (const auto* option = FindByName(name)) {
				commander.buildOptionNames.push_back(name);
				commander.buildOptions.push_back(option->id);
			}
		}
		WeaponDef gun;
		gun.name = "base_commander_ammo_bullet";
		gun.typeName = "MissileLauncher";
		gun.type = WeaponType::MissileLauncher;
		gun.tracks = true;
		gun.damages = {spec.damage};
		gun.range = spec.range * scale;
		gun.reload = 1 / spec.rateOfFire;
		gun.projectileSpeed = spec.velocity * scale / 30;
		gun.flightTime = spec.lifetime * 30;
		gun.damageAreaOfEffect = gun.craterAreaOfEffect = gun.craterMult = 0;
		CombatUnitDef attack;
		attack.name = commander.name;
		attack.maxWeaponRange = gun.range;
		UnitDefWeapon mount;
		mount.def = int(combat.weaponDefs.size());
		mount.onlyTargetNames = {"surface"};
		attack.weapons.push_back(mount);
		commander.combat = int(combat.units.size());
		commander.numWeapons = 1;
		combat.weaponDefs.push_back(std::move(gun));
		combat.units.push_back(std::move(attack));
		idToIndex_.push_back(int(unitDefs.size()));
		unitDefs.push_back(std::move(commander));
		delta = &unitDefs.back();
	}
	if (FindByName("imperial_invictus")) return;
	// Both installed Imperial definitions inherit the same physics, economy,
	// build arm and weapons. Keep distinct stable unit names in saved matches.
	UnitDef invictus = *delta;
	invictus.id = int(idToIndex_.size());
	invictus.name = "imperial_invictus";
	idToIndex_.push_back(int(unitDefs.size()));
	unitDefs.push_back(std::move(invictus));
}

void DefTable::AddDeepSpaceRadarDefinition() {
	if (FindByName("deep_space_radar")) return;
	UnitDef radar;
	radar.id = int(idToIndex_.size());
	radar.name = "deep_space_radar";
	radar.health = 750;
	radar.metalCost = radar.buildTime = 600;
	radar.upkeep.energy = 150;
	radar.sightDistance = 70;
	radar.xsize = radar.zsize = 4;
	radar.radius = 20;
	radar.height = 15.2f;
	radar.isBuilding = radar.isImmobile = true;
	if (const auto* model = FindByName("armarad")) radar.modelName = model->modelName;
	for (auto& fab : unitDefs) {
		if (!fab.isBuilder || fab.isImmobile || fab.name.ends_with("com")) continue;
		const bool buildsRadar = std::any_of(fab.buildOptionNames.begin(), fab.buildOptionNames.end(), [](const auto& option) {
			return option == "armrad" || option == "corrad" || option == "armarad" || option == "corarad" || option == "legrad";
		});
		if (buildsRadar) { fab.buildOptions.push_back(radar.id); fab.buildOptionNames.push_back(radar.name); }
	}
	idToIndex_.push_back(int(unitDefs.size()));
	unitDefs.push_back(std::move(radar));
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
	if (!root.IsObject() || !root.HasSimSchema("feature_defs.v1")) {
		error = "feature defs: expected schema commandsim.feature_defs.v1";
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

}  // namespace commandsim
