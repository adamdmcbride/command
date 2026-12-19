// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Loads combat_defs.json (sim/oracle/barsim_oracle.lua, exportCombatDefs):
// weapon definitions, armor classes, unit weapon mounts and combat fields, hit
// volumes. See barsim/weapon_defs.h.
#include "barsim/weapon_defs.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "barsim/defs.h"

namespace barsim {

namespace {

// shield.startingPower per weapon definition (the engine does not show it)

// The engine's Lua prints nine decimals at most, so a value below 2^-7 comes
// out of the export coarser than a float. What the engine made out of a whole
// number (WeaponDef.cpp: AccuracyToSin; scaleValue(TAANG2RAD * INV_GAME_SPEED))
// is made again here.
constexpr float PRINT_EXACT_FROM = 1.0f / 128.0f;
constexpr float PRINT_EPS = 6e-10f;

float ExactSine(float v) {
	if (!(v > 0.0f) || v >= PRINT_EXACT_FROM) return v;
	// sin(x) = x - x^3 / 6: near enough to find the whole number
	const double x = double(v) + double(v) * double(v) * double(v) / 6.0;
	const float raw = float(int(x * double(0xafff) / 3.14159265358979 + 0.5));
	const float exact = Sin(raw * PI / 0xafff);
	return (Fabs(exact - v) <= PRINT_EPS) ? exact : v;
}

float ExactTurnRate(float v) {
	if (!(v > 0.0f) || v >= PRINT_EXACT_FROM) return v;
	constexpr float TAANG2RAD = PI / 32768.0f;
	constexpr float INV_GAME_SPEED = 1.0f / float(GAME_SPEED);
	constexpr float scale = TAANG2RAD * INV_GAME_SPEED;
	const float raw = float(int(double(v) / double(scale) + 0.5));
	const float exact = raw * scale;
	return (Fabs(exact - v) <= PRINT_EPS) ? exact : v;
}

struct TypeName { WeaponType type; const char* name; };
constexpr TypeName kTypeNames[] = {
	{WeaponType::Cannon, "Cannon"}, {WeaponType::LaserCannon, "LaserCannon"}, {WeaponType::BeamLaser, "BeamLaser"},
	{WeaponType::MissileLauncher, "MissileLauncher"}, {WeaponType::EmgCannon, "EmgCannon"}, {WeaponType::Flame, "Flame"},
	{WeaponType::StarburstLauncher, "StarburstLauncher"}, {WeaponType::TorpedoLauncher, "TorpedoLauncher"},
	{WeaponType::DGun, "DGun"}, {WeaponType::LightningCannon, "LightningCannon"}, {WeaponType::Melee, "Melee"},
	{WeaponType::Shield, "Shield"}, {WeaponType::Rifle, "Rifle"}, {WeaponType::AircraftBomb, "AircraftBomb"},
	{WeaponType::NoWeapon, "NoWeapon"},
};

std::string Lower(std::string_view s) {
	std::string out(s);
	for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

std::vector<std::string> Names(const Json& list) {
	std::vector<std::string> out;
	for (const Json& entry : list.array) {
		if (entry.IsString()) out.push_back(Lower(entry.string));
	}
	return out;
}

CollisionVolumeDef LoadVolume(const Json& v) {
	CollisionVolumeDef cv;
	if (!v.IsObject()) return cv;
	cv.present = true;
	// CollisionVolume: "ellipsoid", "cylinder", "box", "sphere"; the cylinder's
	// axis is not exposed, a definition's "CylX/CylY/CylZ" gives it (rawType)
	const std::string type = Lower(v.Str("type", "sphere"));
	if (type == "ellipsoid") cv.type = CollisionVolumeDef::Ellipsoid;
	else if (type == "cylinder") cv.type = CollisionVolumeDef::Cylinder;
	else if (type == "box") cv.type = CollisionVolumeDef::Box;
	else cv.type = CollisionVolumeDef::Sphere;
	cv.scales = Vec3(v.Float("scaleX", 1.0f), v.Float("scaleY", 1.0f), v.Float("scaleZ", 1.0f));
	cv.offsets = Vec3(v.Float("offsetX", 0.0f), v.Float("offsetY", 0.0f), v.Float("offsetZ", 0.0f));
	cv.boundingRadius = v.Float("boundingRadius", 1.0f);
	cv.defaultToSphere = v.Bool("defaultToSphere", false);
	cv.defaultToFootPrint = v.Bool("defaultToFootPrint", false);
	cv.defaultToPieceTree = v.Bool("defaultToPieceTree", false);
	return cv;
}

ModelBounds LoadModel(const Json& m) {
	ModelBounds b;
	if (!m.IsObject() || !m.Has("midy")) return b;
	b.present = true;
	b.mins = Vec3(m.Float("minx", 0.0f), m.Float("miny", 0.0f), m.Float("minz", 0.0f));
	b.maxs = Vec3(m.Float("maxx", 0.0f), m.Float("maxy", 0.0f), m.Float("maxz", 0.0f));
	b.mid = Vec3(m.Float("midx", 0.0f), m.Float("midy", 0.0f), m.Float("midz", 0.0f));
	return b;
}

// A cylinder's axis read back from its resolved scales: Recoil's
// CollisionVolume::FixTypeAndScale makes the two cross-section scales equal,
// so the one scale that differs is the axis (0 = x, 1 = y, 2 = z); -1 when all
// three are equal (any axis fits). The exported scales are Recoil's resolved
// ones (LuaUtils::PushColVolTable: GetScales). From Codex's
// patches/sim/generated-cylinder-axis.patch (3ec8f7933).
int CylinderAxisFromScales(const Vec3& s) {
	if (s.y == s.z && s.x != s.y) return 0;
	if (s.x == s.z && s.y != s.x) return 1;
	if (s.x == s.y && s.z != s.x) return 2;
	return -1;
}

// a raw file value that may be a bool, a number or "true"/"1"
bool RawBool(const Json& entry, std::string_view key, bool fallback) {
	const Json& v = entry[key];
	if (v.type == Json::Type::Bool) return v.boolean;
	if (v.IsNumber()) return v.number != 0.0;
	if (v.IsString()) { const std::string s = Lower(v.string); return s == "true" || s == "1"; }
	return fallback;
}

}  // namespace

const char* WeaponTypeName(WeaponType type) {
	for (const TypeName& t : kTypeNames) if (t.type == type) return t.name;
	return "Unknown";
}

WeaponType WeaponTypeFromName(std::string_view name) {
	for (const TypeName& t : kTypeNames) if (name == t.name) return t.type;
	return WeaponType::Unknown;
}

bool CombatDefs::LoadJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	return LoadJson(root, error);
}

bool CombatDefs::LoadJson(const Json& root, std::string& error) {
	if (root.Str("schema", "") != "barsim.combatdefs.v1") { error = "combat defs: expected schema barsim.combatdefs.v1"; return false; }
	*this = CombatDefs();

	for (const Json& name : root["armorTypes"].array) armorTypes.push_back(Lower(name.string));
	if (armorTypes.empty()) armorTypes.push_back("default");

	// Category bits. Recoil's CCategoryHandler hands out bits in the order
	// names are first met while loading, which nothing exposes; only whether
	// two masks share a bit matters, so the names are numbered alphabetically.
	std::set<std::string> categoryNames;
	for (const Json& w : root["weaponDefs"].array) for (const std::string& n : Names(w["onlyTargetCategories"])) categoryNames.insert(n);
	for (const Json& u : root["units"].array) {
		for (const std::string& n : Names(u["modCategories"])) categoryNames.insert(n);
		for (const std::string& n : Names(u["noChaseCategories"])) categoryNames.insert(n);
		for (const Json& w : u["weapons"].array) {
			for (const std::string& n : Names(w["badTargets"])) categoryNames.insert(n);
			for (const std::string& n : Names(w["onlyTargets"])) categoryNames.insert(n);
		}
	}
	categories.assign(categoryNames.begin(), categoryNames.end());
	if (categories.size() > 32) { error = "combat defs: more than 32 categories"; return false; }

	for (const Json& e : root["weaponDefs"].array) {
		WeaponDef wd;
		wd.id = e.Int("id", -1);
		wd.name = Lower(e.Str("name", ""));
		wd.typeName = e.Str("type", "");
		wd.type = WeaponTypeFromName(wd.typeName);
		for (const Json& d : e["damages"].array) wd.damages.push_back(float(d.number));
		wd.impulseFactor = e.Float("impulseFactor", 1.0f);
		wd.impulseBoost = e.Float("impulseBoost", 0.0f);
		wd.craterMult = e.Float("craterMult", 1.0f);
		wd.craterBoost = e.Float("craterBoost", 0.0f);
		wd.paralyzeDamageTime = e.Float("paralyzeDamageTime", 10.0f);
		wd.damageAreaOfEffect = e.Float("damageAreaOfEffect", 4.0f);
		wd.craterAreaOfEffect = e.Float("craterAreaOfEffect", 4.0f);
		wd.edgeEffectiveness = e.Float("edgeEffectiveness", 0.0f);
		wd.explosionSpeed = e.Float("explosionSpeed", 0.0f);
		wd.dynDamageExp = e.Float("dynDamageExp", 0.0f);
		wd.dynDamageMin = e.Float("dynDamageMin", 0.0f);
		wd.dynDamageRange = e.Float("dynDamageRange", 0.0f);
		wd.dynDamageInverted = e.Bool("dynDamageInverted", false);

		wd.range = e.Float("range", 10.0f);
		wd.heightMod = e.Float("heightMod", 0.2f);
		wd.targetBorder = e.Float("targetBorder", 0.0f);
		wd.cylinderTargeting = e.Float("cylinderTargeting", 0.0f);
		wd.proximityPriority = e.Float("proximityPriority", 1.0f);
		wd.heightBoostFactor = e.Float("heightBoostFactor", -1.0f);
		wd.maxAngle = e.Float("maxAngle", 0.0f);
		wd.fireTolerance = e.Float("raw_firetolerance", 3640.0f);
		wd.turret = e.Bool("turret", false);
		wd.onlyForward = e.Bool("onlyForward", false);
		wd.fixedLauncher = RawBool(e, "raw_fixedlauncher", false);
		wd.highTrajectory = e.Int("highTrajectory", 2);
		wd.allowNonBlockingAim = RawBool(e, "raw_allownonblockingaim", false);
		wd.noAutoTarget = e.Bool("noAutoTarget", false);
		wd.manualFire = e.Bool("manualFire", false);
		wd.canAttackGround = e.Bool("canAttackGround", true);
		wd.sweepFire = e.Bool("sweepFire", false);
		wd.onlyTargetCategoryNames = Names(e["onlyTargetCategories"]);
		wd.onlyTargetCategory = wd.onlyTargetCategoryNames.empty() ? 0xffffffffu : CategoryMask(wd.onlyTargetCategoryNames);

		wd.accuracy = ExactSine(e.Float("accuracy", 0.0f));
		wd.sprayAngle = ExactSine(e.Float("sprayAngle", 0.0f));
		wd.movingAccuracy = ExactSine(e.Float("movingAccuracy", 0.0f));
		wd.targetMoveError = e.Float("targetMoveError", 0.0f);
		wd.leadLimit = e.Float("leadLimit", -1.0f);
		wd.leadBonus = e.Float("leadBonus", 0.0f);
		wd.predictBoost = e.Float("predictBoost", 0.0f);
		wd.ownerExpAccWeight = e.Float("raw_ownerexpaccweight", 0.0f);

		wd.reload = e.Float("reload", 1.0f);
		wd.salvoDelay = e.Float("salvoDelay", 0.1f);
		wd.salvoSize = e.Int("salvoSize", 1);
		wd.projectilesPerShot = e.Int("projectiles", 1);
		wd.windup = e.Float("windup", 0.0f);
		wd.energyCost = e.Float("energyCost", 0.0f);
		wd.metalCost = e.Float("metalCost", 0.0f);
		wd.stockpile = e.Bool("stockpile", false);
		wd.stockpileTime = e.Float("stockpileTime", 30.0f);
		wd.waterWeapon = e.Bool("waterWeapon", false);
		wd.fireSubmersed = RawBool(e, "raw_firesubmersed", wd.waterWeapon);
		wd.subMissile = RawBool(e, "raw_submissile", false);
		wd.paralyzer = e.Bool("paralyzer", false);
		wd.impactOnly = e.Bool("impactOnly", false);
		wd.noSelfDamage = e.Bool("noSelfDamage", false);
		wd.noExplode = e.Bool("noExplode", false);
		wd.selfExplode = e.Bool("selfExplode", false);
		wd.targetable = e.Int("targetable", 0);
		wd.interceptor = e.Int("interceptor", 0);
		wd.interceptSolo = e.Bool("interceptSolo", true);
		wd.coverageRange = e.Float("coverageRange", 0.0f);

		wd.projectileSpeed = e.Float("projectilespeed", 0.0f);
		wd.startVelocity = e.Float("startvelocity", 0.0f);
		wd.weaponAcceleration = e.Float("weaponAcceleration", 0.0f);
		wd.turnRate = ExactTurnRate(e.Float("turnRate", 0.0f));
		wd.flightTime = e.Float("flightTime", 0.0f);
		wd.trajectoryHeight = e.Float("trajectoryHeight", 0.0f);
		wd.wobble = ExactTurnRate(e.Float("wobble", 0.0f));
		wd.dance = e.Float("dance", 0.0f);
		wd.myGravity = e.Float("myGravity", 0.0f);
		wd.gravityAffected = e.Bool("gravityAffected", false);
		wd.tracks = e.Bool("tracks", false);
		wd.uptime = e.Float("uptime", 0.0f);
		wd.collisionSize = e.Float("collisionSize", 0.05f);
		wd.size = e.Float("size", 0.0f);
		wd.sizeGrowth = e.Float("sizeGrowth", 0.0f);
		wd.duration = e.Float("duration", 0.05f);
		wd.falloffRate = e.Float("raw_fallOffRate", e.Float("raw_falloffrate", 0.5f));
		wd.fireStarter = e.Float("fireStarter", 0.0f);
		wd.waterBounce = e.Bool("waterbounce", false);
		wd.groundBounce = e.Bool("groundbounce", false);
		wd.bounceSlip = e.Float("groundslip", 1.0f);
		wd.bounceRebound = e.Float("bouncerebound", 1.0f);
		wd.numBounce = e.Int("numbounce", -1);

		wd.beamTime = e.Float("beamtime", 1.0f);
		wd.beamBurst = e.Bool("beamburst", false);
		wd.beamTTL = e.Int("beamTTL", 0);
		wd.minIntensity = e.Float("minIntensity", 0.0f);
		wd.intensity = e.Float("intensity", 0.0f);
		wd.largeBeamLaser = e.Bool("largeBeamLaser", false);
		wd.laserHardStop = e.Bool("laserHardStop", false);

		wd.avoidFriendly = e.Bool("avoidFriendly", true);
		wd.avoidFeature = e.Bool("avoidFeature", true);
		wd.avoidNeutral = e.Bool("avoidNeutral", false);
		wd.avoidGround = RawBool(e, "raw_avoidground", true);
		wd.avoidCloaked = RawBool(e, "raw_avoidcloaked", false);
		wd.noEnemyCollide = e.Bool("noEnemyCollide", false);
		wd.noFriendlyCollide = e.Bool("noFriendlyCollide", false);
		wd.noFeatureCollide = e.Bool("noFeatureCollide", false);
		wd.noNeutralCollide = e.Bool("noNeutralCollide", false);
		wd.noFireBaseCollide = e.Bool("noFireBaseCollide", true);
		wd.noNonTargetCollide = e.Bool("noNonTargetCollide", false);
		wd.noGroundCollide = e.Bool("noGroundCollide", false);

		wd.isShield = e.Bool("isShield", false);
		wd.shieldRadius = e.Float("shieldRadius", 0.0f);
		wd.shieldPower = e.Float("shieldPower", 0.0f);
		wd.shieldPowerRegen = e.Float("shieldPowerRegen", 0.0f);
		wd.shieldPowerRegenEnergy = e.Float("shieldPowerRegenEnergy", 0.0f);
		wd.shieldEnergyUse = e.Float("shieldEnergyUse", 0.0f);
		wd.shieldRechargeDelay = e.Int("shieldRechargeDelay", 0);
		wd.shieldRepulser = e.Bool("shieldRepulser", false);
		wd.smartShield = e.Bool("smartShield", false);
		wd.exteriorShield = e.Bool("exteriorShield", false);
		wd.shieldStartingPower = e.Float("shieldStartingPower", 0.0f);
		wd.shieldInterceptType = e.Int("shieldInterceptType", 0);
		wd.interceptedByShieldType = e.Int("interceptedByShieldType", 0);
		wd.shieldForce = e.Float("shieldForce", 0.0f);
		wd.shieldMaxSpeed = e.Float("shieldMaxSpeed", 0.0f);
		if (wd.isShield) wd.type = WeaponType::Shield;

		// WeaponDef::WeaponDef: what it derives from the tags
		// (TAANG2RAD = math::PI / COBSCALE_HALF)
		wd.maxFireAngle = Cos(wd.fireTolerance * (PI / 32768.0f));
		wd.salvoWindupFrames = int(wd.windup * float(GAME_SPEED) + 0.5f);
		wd.collisionFlags = 0;
		wd.collisionFlags |= (1u << 0) * unsigned(wd.noEnemyCollide);      // Collision::NOENEMIES
		wd.collisionFlags |= (1u << 1) * unsigned(wd.noFriendlyCollide);   // NOFRIENDLIES
		wd.collisionFlags |= (1u << 2) * unsigned(wd.noFeatureCollide);    // NOFEATURES
		wd.collisionFlags |= (1u << 3) * unsigned(wd.noNeutralCollide);    // NONEUTRALS
		wd.collisionFlags |= (1u << 4) * unsigned(wd.noFireBaseCollide);   // NOFIREBASES
		wd.collisionFlags |= (1u << 5) * unsigned(wd.noNonTargetCollide);  // NONONTARGETS
		wd.collisionFlags |= (1u << 6) * unsigned(wd.noGroundCollide);     // NOGROUND
		// NOCLOAKED (collideCloaked, a tag Lua does not show: BAR's file; SIM-WEAP)
		wd.collisionFlags |= (1u << 7) * unsigned(!RawBool(e, "raw_collidecloaked", true));
		// BAR's customParams (unit_preaim)
		wd.preaimRange = e.Float("cp_preaim_range", 0.0f);
		wd.excludePreaim = e.Bool("cp_exclude_preaim", false);
		weaponDefs.push_back(std::move(wd));
	}

	for (const Json& e : root["units"].array) {
		CombatUnitDef cu;
		cu.name = Lower(e.Str("name", ""));
		for (const Json& w : e["weapons"].array) {
			UnitDefWeapon udw;
			udw.defName = Lower(w.Str("def", ""));
			udw.def = FindWeaponDef(udw.defName);
			udw.slavedTo = w.Int("slavedTo", 0);
			udw.maxMainDirAngleDif = w.Float("maxAngleDif", -1.0f);
			udw.mainDir = Vec3(w.Float("mainDirX", 0.0f), w.Float("mainDirY", 0.0f), w.Float("mainDirZ", 1.0f));
			udw.badTargetNames = Names(w["badTargets"]);
			udw.onlyTargetNames = Names(w["onlyTargets"]);
			udw.badTargetCat = CategoryMask(udw.badTargetNames);
			udw.onlyTargetCat = udw.onlyTargetNames.empty() ? 0xffffffffu : CategoryMask(udw.onlyTargetNames);
			udw.onlyTargetTags = w.Str("onlyTargetTags", "");
			udw.badTargetTags = w.Str("badTargetTags", "");
			// an ordered list: the first is preferred, the others are bad targets
			const std::vector<Json>& order = w["targetPriorityTags"].array;
			if (!order.empty()) {
				std::string all, later;
				for (size_t k = 0; k < order.size(); ++k) {
					if (!order[k].IsString()) continue;
					const std::string term = "(" + order[k].string + ")";
					all += (all.empty() ? "" : " | ") + term;
					if (k > 0) later += (later.empty() ? "" : " | ") + term;
				}
				udw.onlyTargetTags = udw.onlyTargetTags.empty() ? all : "(" + udw.onlyTargetTags + ") & (" + all + ")";
				if (!later.empty()) {
					const std::string bad = "(" + later + ") - (" + order[0].string + ")";
					udw.badTargetTags = udw.badTargetTags.empty() ? bad : "(" + udw.badTargetTags + ") | (" + bad + ")";
				}
			}
			// UnitDefWeapon's own tags, from BAR's unit file by mount number
			for (const Json& m : e["raw"]["weaponmounts"].array) {
				if (m.Int("index", 0) != int(cu.weapons.size()) + 1) continue;
				udw.weaponAimAdjustPriority = m.Float("weaponaimadjustpriority", udw.weaponAimAdjustPriority);
				udw.fastAutoRetargeting = RawBool(m, "fastautoretargeting", udw.fastAutoRetargeting);
				udw.fastQueryPointUpdate = RawBool(m, "fastquerypointupdate", udw.fastQueryPointUpdate);
				udw.accurateLeading = m.Int("accurateleading", udw.accurateLeading);
				udw.burstControlWhenOutOfArc = m.Int("burstcontrolwhenoutofarc", udw.burstControlWhenOutOfArc);
			}
			cu.weapons.push_back(std::move(udw));
		}
		cu.armorType = e.Int("armorType", 0);
		cu.armoredMultiple = e.Float("armoredMultiple", 1.0f);
		cu.categoryNames = Names(e["modCategories"]);
		cu.noChaseCategoryNames = Names(e["noChaseCategories"]);
		cu.category = CategoryMask(cu.categoryNames);
		cu.noChaseCategory = CategoryMask(cu.noChaseCategoryNames);
		cu.canAttack = e.Bool("canAttack", true);
		cu.canFight = e.Bool("canFight", true);
		cu.canManualFire = e.Bool("canManualFire", false);
		cu.canKamikaze = e.Bool("canKamikaze", false);
		cu.canAttackWater = e.Bool("canAttackWater", false);
		cu.kamikazeDist = e.Float("kamikazeDist", 0.0f);
		cu.kamikazeUseLOS = e.Bool("kamikazeUseLOS", false);
		cu.strafeToAttack = e.Bool("strafeToAttack", false);
		cu.stopToAttack = e.Bool("stopToAttack", false);
		cu.hideDamage = e.Bool("hideDamage", false);
		const Json& raw = e["raw"];
		cu.holdSteady = RawBool(raw, "holdsteady", false);
		cu.decloakOnFire = RawBool(raw, "decloakonfire", true);
		cu.usePieceCollisionVolumes = RawBool(raw, "usepiececollisionvolumes", false);
		cu.highTrajectoryType = e.Int("highTrajectoryType", 0);
		cu.maxWeaponRange = e.Float("maxWeaponRange", 0.0f);
		cu.selfDCountdown = e.Int("selfDCountdown", 5);
		cu.selfDCountdownSeconds = e.Float("selfDCountdown", 5.0f);
		cu.canSelfD = e.Bool("canSelfDestruct", true);
		cu.selfDExplosion = Lower(e.Str("selfDExplosion", ""));
		cu.deathExplosion = Lower(e.Str("deathExplosion", ""));
		cu.corpse = Lower(e.Str("corpse", ""));
		cu.selfDExplosionDef = FindWeaponDef(cu.selfDExplosion);
		cu.deathExplosionDef = FindWeaponDef(cu.deathExplosion);
		cu.autoHeal = e.Float("autoHeal", 0.0f);
		cu.idleAutoHeal = e.Float("idleAutoHeal", 0.0f);
		cu.idleTime = e.Int("idleTime", 0);
		cu.capturable = e.Bool("capturable", true);
		cu.repairable = e.Bool("repairable", true);
		cu.collide = e.Bool("collide", true);
		cu.mass = e.Float("mass", 0.0f);
		cu.seismicSignature = e.Float("seismicSignature", 0.0f);
		cu.losHeight = e.Float("losHeight", 0.0f);
		cu.power = e.Float("power", 0.0f);
		cu.minCollisionSpeed = e.Float("minCollisionSpeed", 1.0f);
		cu.flankingBonusMode = e.Int("flankingBonusMode", 0);
		cu.flankingBonusMax = e.Float("flankingBonusMax", 1.0f);
		cu.flankingBonusMin = e.Float("flankingBonusMin", 1.0f);
		cu.flankingBonusMobilityAdd = e.Float("flankingBonusMobilityAdd", 0.01f);
		cu.flankingBonusDir = Vec3(e.Float("flankingBonusDirX", 1.0f), e.Float("flankingBonusDirY", 0.0f), e.Float("flankingBonusDirZ", 0.0f));
		cu.collisionVolume = LoadVolume(e["collisionVolume"]);
		// the cylinder's axis: "CylX", "CylY", "CylZ" in the unit's file
		if (cu.collisionVolume.type == CollisionVolumeDef::Cylinder) {
			const std::string rawType = Lower(raw.Str("collisionvolumetype", "cylz"));
			cu.collisionVolume.primaryAxis = (rawType.size() >= 4 && rawType[3] == 'x') ? 0 : ((rawType.size() >= 4 && rawType[3] == 'y') ? 1 : 2);
		}
		cu.model = LoadModel(e["model"]);
		cu.objectify = e.Bool("objectify", false);
		// SIM-WEAP: flares
		cu.canDropFlare = e.Bool("canDropFlare", false);
		cu.flareReloadTime = e.Float("flareReloadTime", 5.0f);
		cu.flareDelay = e.Float("flareDelay", 0.3f);
		cu.flareEfficiency = e.Float("flareEfficiency", 0.5f);
		cu.flareDropVector = Vec3(e.Float("flareDropVectorX", 0.0f), e.Float("flareDropVectorY", 0.0f), e.Float("flareDropVectorZ", 0.0f));
		cu.flareTime = e.Int("flareTime", 3 * GAME_SPEED);
		cu.flareSalvoSize = e.Int("flareSalvoSize", 4);
		cu.flareSalvoDelay = e.Int("flareSalvoDelay", 0);
		units.push_back(std::move(cu));
	}

	for (const Json& e : root["features"].array) {
		CombatFeatureDef cf;
		cf.name = Lower(e.Str("name", ""));
		cf.maxHealth = e.Float("maxHealth", 0.0f);
		cf.destructable = e.Bool("destructable", true);
		cf.burnable = e.Bool("burnable", false);
		cf.resurrectable = e.Int("resurrectable", -1);
		cf.deathFeature = Lower(e.Str("deathFeature", ""));
		cf.collisionVolume = LoadVolume(e["collisionVolume"]);
		cf.model = LoadModel(e["model"]);
		features.push_back(std::move(cf));
	}

	loaded = true;
	return true;
}

int CombatDefs::FindWeaponDef(std::string_view name) const {
	if (name.empty()) return -1;
	for (size_t i = 0; i < weaponDefs.size(); ++i) {
		if (weaponDefs[i].name == name) return int(i);
	}
	return -1;
}

const WeaponDef* CombatDefs::WeaponDefById(int engineId) const {
	for (const WeaponDef& wd : weaponDefs) if (wd.id == engineId) return &wd;
	return nullptr;
}

const CombatUnitDef* CombatDefs::FindUnit(std::string_view name) const {
	for (const CombatUnitDef& cu : units) if (cu.name == name) return &cu;
	return nullptr;
}

const CombatFeatureDef* CombatDefs::FindFeature(std::string_view name) const {
	for (const CombatFeatureDef& cf : features) if (cf.name == name) return &cf;
	return nullptr;
}

int CombatDefs::ArmorTypeByName(std::string_view name) const {
	for (size_t i = 0; i < armorTypes.size(); ++i) if (armorTypes[i] == name) return int(i);
	return -1;
}

uint32_t CombatDefs::CategoryBit(std::string_view name) const {
	for (size_t i = 0; i < categories.size(); ++i) if (categories[i] == name) return 1u << i;
	return 0;
}

uint32_t CombatDefs::CategoryMask(const std::vector<std::string>& names) const {
	uint32_t mask = 0;
	for (const std::string& n : names) mask |= CategoryBit(n);
	return mask;
}

std::vector<std::pair<WeaponType, int>> CombatDefs::UnitsPerWeaponType() const {
	std::map<WeaponType, int> counts;
	for (const CombatUnitDef& cu : units) {
		std::set<WeaponType> types;
		for (const UnitDefWeapon& w : cu.weapons) if (w.def >= 0) types.insert(weaponDefs[size_t(w.def)].type);
		for (const WeaponType t : types) ++counts[t];
	}
	return {counts.begin(), counts.end()};
}

// DefTable: the combat definitions, joined to the unit definitions by name.
bool DefTable::LoadCombatDefsJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	return LoadCombatDefsJson(root, error);
}

bool DefTable::LoadCombatDefsJson(const Json& root, std::string& error) {
	if (!combat.LoadJson(root, error)) return false;

	// Recoil's tags of BAR's scavenger copies (UseRecoilExactData):
	// the unit files' tags ("raw") of "<name>" for a "<name>_scav" without
	// them, and decloakonfire = true (gamedata/scavengers/unitdef_post.lua)
	exactCombatUnits_.clear();
	{
		const std::vector<Json>& entries = root["units"].array;
		std::map<std::string, size_t> byName;
		for (size_t i = 0; i < entries.size(); ++i) byName.emplace(Lower(entries[i].Str("name", "")), i);
		std::vector<std::pair<size_t, Json>> fixed;   // unit index, the tags it takes
		for (size_t i = 0; i < entries.size(); ++i) {
			const std::string name = Lower(entries[i].Str("name", ""));
			if (name.size() <= 5 || name.compare(name.size() - 5, 5, "_scav") != 0 || entries[i]["raw"].IsObject()) continue;
			const auto base = byName.find(name.substr(0, name.size() - 5));
			if (base == byName.end() || !entries[base->second]["raw"].IsObject()) continue;
			Json raw = entries[base->second]["raw"];
			Json on;
			on.type = Json::Type::Bool;
			on.boolean = true;
			bool replaced = false;
			for (auto& [key, value] : raw.object) if (key == "decloakonfire") { value = on; replaced = true; }
			if (!replaced) raw.object.emplace_back("decloakonfire", std::move(on));
			fixed.emplace_back(i, std::move(raw));
		}
		// a cylinder with no unit-file axis and no original to take it from
		// (a unit made by a game's Lua without a file): the axis its resolved
		// scales give (CylinderAxisFromScales), which is the one Recoil used
		std::vector<std::pair<size_t, int>> axes;   // unit index, axis
		for (size_t i = 0; i < entries.size() && i < combat.units.size(); ++i) {
			const CollisionVolumeDef& cv = combat.units[i].collisionVolume;
			if (cv.type != CollisionVolumeDef::Cylinder || entries[i]["raw"].Has("collisionvolumetype")) continue;
			if (std::any_of(fixed.begin(), fixed.end(), [i](const auto& f) { return f.first == i; })) continue;
			const int axis = CylinderAxisFromScales(cv.scales);
			if (axis >= 0 && axis != cv.primaryAxis) axes.emplace_back(i, axis);
		}
		for (const auto& [i, axis] : axes) {
			CombatUnitDef exact = combat.units[i];
			exact.collisionVolume.primaryAxis = axis;
			exactCombatUnits_.push_back({i, {combat.units[i], std::move(exact)}});
		}
		if (!fixed.empty()) {
			Json withTags = root;
			for (auto& [key, value] : withTags.object) {
				if (key != "units") continue;
				for (auto& [i, raw] : fixed) {
					Json& unit = value.array[i];
					unit.object.erase(std::remove_if(unit.object.begin(), unit.object.end(), [](const auto& kv) { return kv.first == "raw"; }), unit.object.end());
					unit.object.emplace_back("raw", std::move(raw));
				}
			}
			CombatDefs exact;
			if (!exact.LoadJson(withTags, error)) return false;
			for (const auto& f : fixed) exactCombatUnits_.push_back({f.first, {combat.units[f.first], exact.units[f.first]}});
		}
	}

	for (UnitDef& ud : unitDefs) {
		ud.combat = -1;
		std::string lower = ud.name;
		for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
		for (size_t i = 0; i < combat.units.size(); ++i) {
			if (combat.units[i].name == lower) { ud.combat = int(i); break; }
		}
	}
	// the combat categories are tags too, and target tags become category bits
	ResolveBuildOptions();
	if (!ResolveTags(error, true)) return false;
	return ResolveTargetTags(error);
}

void DefTable::UseRecoilExactData(bool on) {
	for (const ExactCombatUnit& f : exactCombatUnits_) combat.units[f.index] = f.def[on ? 1 : 0];
	for (const ExactUnit& f : exactUnits_) {
		unitDefs[f.index].maxSlopeDeg = f.maxSlopeDeg[on ? 1 : 0];
		unitDefs[f.index].pushResistant = f.pushResistant[on ? 1 : 0];
	}
}

}  // namespace barsim
