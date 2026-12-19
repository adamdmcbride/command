// BAR native simulation: definitions under BAR's multiplier mod options.
// Follows Recoil's rules (GPL v2 or later). See multiplied_defs.h.
#include "barsim_lua/multiplied_defs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <filesystem>
#include <system_error>
#include <unordered_map>

#include "barsim_lua/host.h"
#include "barsim/data_file.h"

namespace barsim::lua {

namespace {

// ---------------------------------------------------------------------------
// JSON text

void WriteNumber(std::string& out, double n) {
	if (!std::isfinite(n)) { out += "null"; return; }
	char buf[40];
	if (n == std::floor(n) && std::fabs(n) < 1e15) {
		std::snprintf(buf, sizeof(buf), "%.0f", n);
		out += buf;
		return;
	}
	for (int precision = 9; precision <= 17; precision++) {
		std::snprintf(buf, sizeof(buf), "%.*g", precision, n);
		if (std::strtod(buf, nullptr) == n) break;
	}
	out += buf;
}

void WriteString(std::string& out, const std::string& s) {
	out += '"';
	for (unsigned char c : s) {
		switch (c) {
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\t': out += "\\t"; break;
			case '\r': out += "\\r"; break;
			default:
				if (c < 0x20) {
					char buf[8];
					std::snprintf(buf, sizeof(buf), "\\u%04x", c);
					out += buf;
				} else {
					out += char(c);
				}
		}
	}
	out += '"';
}

void Write(std::string& out, const Json& v) {
	switch (v.type) {
		case Json::Type::Null: out += "null"; break;
		case Json::Type::Bool: out += v.boolean ? "true" : "false"; break;
		case Json::Type::Number: WriteNumber(out, v.number); break;
		case Json::Type::String: WriteString(out, v.string); break;
		case Json::Type::Array:
			out += '[';
			for (size_t i = 0; i < v.array.size(); i++) {
				if (i != 0) out += ',';
				Write(out, v.array[i]);
			}
			out += ']';
			break;
		case Json::Type::Object:
			out += '{';
			for (size_t i = 0; i < v.object.size(); i++) {
				if (i != 0) out += ',';
				WriteString(out, v.object[i].first);
				out += ':';
				Write(out, v.object[i].second);
			}
			out += '}';
			break;
	}
}

bool ReadJson(const std::string& path, Json& out, std::string& error) {
	std::string text;
	if (!ReadDataFile(path, text)) { error = "missing " + path; return false; }
	std::string err;
	if (!Json::Parse(text, out, err)) { error = path + ": " + err; return false; }
	return true;
}

bool WriteJson(const std::string& path, const Json& v, std::string& error) {
	const std::string tmp = path + ".tmp";
	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		if (!out) { error = "cannot write " + tmp; return false; }
		const std::string text = JsonText(v);
		out.write(text.data(), std::streamsize(text.size()));
		if (!out) { error = "cannot write " + tmp; return false; }
	}
	if (std::rename(tmp.c_str(), path.c_str()) != 0) { error = "cannot rename " + tmp; return false; }
	return true;
}

Json* Field(Json& obj, const std::string& key) {
	for (auto& kv : obj.object) if (kv.first == key) return &kv.second;
	return nullptr;
}
const Json* Field(const Json& obj, const std::string& key) {
	for (const auto& kv : obj.object) if (kv.first == key) return &kv.second;
	return nullptr;
}

Json Number(double n) {
	Json j;
	j.type = Json::Type::Number;
	j.number = n;
	return j;
}

// ---------------------------------------------------------------------------
// LuaTable reads, as Recoil's (lower-cased keys; a number or a numeric string)

bool RawNumber(const Json* t, const char* key, float& out) {
	if (t == nullptr || !t->IsObject()) return false;
	const Json* v = Field(*t, key);
	if (v == nullptr) return false;
	if (v->IsNumber()) { out = float(v->number); return true; }
	if (v->IsString()) {
		// (lua_isnumber: a string that is a whole number literal)
		const char* s = v->string.c_str();
		char* end = nullptr;
		const double d = std::strtod(s, &end);
		if (end == s) return false;
		while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') end++;
		if (*end != '\0') return false;
		out = float(d);
		return true;
	}
	return false;
}
float GetFloat(const Json* t, const char* key, float def) {
	float v = def;
	return RawNumber(t, key, v) ? v : def;
}
// LuaTable::GetInt: lua_toint of the number (truncated)
int GetInt(const Json* t, const char* key, int def) {
	float v = 0.0f;
	return RawNumber(t, key, v) ? int(v) : def;
}
const Json* SubTable(const Json* t, const char* key) {
	if (t == nullptr || !t->IsObject()) return nullptr;
	const Json* v = Field(*t, key);
	return (v != nullptr && v->IsObject()) ? v : nullptr;
}

}  // namespace

std::string JsonText(const Json& v) {
	std::string out;
	Write(out, v);
	return out;
}

const std::vector<MultiplierOption>& MultiplierOptions() {
	// BAR's modoptions.lua: key, min, max (each defaults to 1)
	static const std::vector<MultiplierOption> options = {
		{"multiplier_resourceincome", 0.1f, 10.0f}, {"multiplier_metalextraction", 0.1f, 10.0f},
		{"multiplier_energyconversion", 0.1f, 2.0f}, {"multiplier_energyproduction", 0.1f, 10.0f},
		{"multiplier_maxvelocity", 0.1f, 10.0f}, {"multiplier_turnrate", 0.1f, 10.0f},
		{"multiplier_builddistance", 0.5f, 10.0f}, {"multiplier_buildpower", 0.1f, 10.0f},
		{"multiplier_losrange", 0.5f, 10.0f}, {"multiplier_radarrange", 0.5f, 10.0f},
		{"multiplier_weaponrange", 0.5f, 10.0f}, {"multiplier_weapondamage", 0.1f, 10.0f},
		{"multiplier_shieldpower", 0.1f, 10.0f},
	};
	return options;
}

bool HasMultipliers(const std::map<std::string, std::string>& modOptions) {
	for (const MultiplierOption& o : MultiplierOptions()) {
		const auto it = modOptions.find(o.key);
		if (it == modOptions.end() || it->second.empty()) continue;
		if (std::strtod(it->second.c_str(), nullptr) != 1.0) return true;
	}
	return false;
}

namespace {

// ---------------------------------------------------------------------------
// Recoil's constructors, for the fields BAR's multipliers reach

constexpr float GAME_SPEED = 30.0f;
constexpr float INV_GAME_SPEED = 1.0f / GAME_SPEED;

struct Value {
	bool isInt = false;
	float f = 0.0f;
	int i = 0;
	double AsDouble() const { return isInt ? double(i) : double(f); }
};
using Fields = std::map<std::string, Value>;

Value F(float f) { Value v; v.f = f; return v; }
Value I(int i) { Value v; v.isInt = true; v.i = i; return v; }

// WeaponDef: what the multipliers reach. `aoe` is damageAreaOfEffect and
// `type` the weapon type, which they leave alone (from the base files).
void ResolveWeapon(const Json& w, float aoe, const std::string& type, const std::unordered_map<std::string, int>& armorIndex,
                   int armorTypes, Fields& out, std::vector<float>& damages) {
	const float range = GetFloat(&w, "range", 10.0f);
	out["range"] = F(range);
	// WEAPONTAG(dynDamageRange): 0 = the weapon's range (WeaponDef::WeaponDef)
	const float dynRange = GetFloat(&w, "dyndamagerange", 0.0f);
	out["dynDamageRange"] = F(dynRange > 0.0f ? dynRange : range);
	// WEAPONTAG(projectilespeed).externalName("weaponVelocity").fallbackName("maxVelocity")
	//   .defaultValue(0).maximumValue(1e6f / GAME_SPEED).scaleValue(1 / GAME_SPEED); at least 0.01
	float speed = 0.0f;
	if (!RawNumber(&w, "weaponvelocity", speed)) speed = GetFloat(&w, "maxvelocity", 0.0f);
	speed *= INV_GAME_SPEED;
	speed = std::min(speed, 1e6f / GAME_SPEED);
	out["projectilespeed"] = F(std::max(speed, 0.01f));
	// WEAPONTAG(uptime).externalName("weaponTimer")
	out["uptime"] = F(GetFloat(&w, "weapontimer", 0.0f));
	// WEAPONTAG(int, flighttime).scaleValue(GAME_SPEED)
	out["flightTime"] = I(int(GetFloat(&w, "flighttime", 0.0f) * GAME_SPEED));

	// damages: "default" for every armor type, then the others by name
	// (LuaTable::GetMap: in key order); DamageArrayHandler::GetTypeFromName
	const Json* dmg = SubTable(&w, "damage");
	const float defDamage = GetFloat(dmg, "default", 1.0f);
	damages.assign(size_t(armorTypes), defDamage);
	if (dmg != nullptr) {
		std::vector<std::pair<std::string, float>> sorted;
		for (const auto& kv : dmg->object) {
			float v = 0.0f;
			if (kv.first == "default" || !RawNumber(dmg, kv.first.c_str(), v)) continue;
			sorted.emplace_back(kv.first, v);
		}
		std::sort(sorted.begin(), sorted.end());
		for (const auto& kv : sorted) {
			const auto it = armorIndex.find(kv.first);
			if (it == armorIndex.end() || it->second <= 0 || it->second >= armorTypes) continue;
			damages[size_t(it->second)] = kv.second;
		}
	}
	// WeaponDef::WeaponDef: size, explosionSpeed from the default damage
	const float tempSize = 2.0f + std::min(defDamage * 0.0025f, aoe * 0.1f);
	float size = GetFloat(&w, "size", tempSize);
	if (type == "EmgCannon") size = GetFloat(&w, "size", 3.0f);
	out["size"] = F(size);
	const float gd = std::max(30.0f, defDamage / 20.0f);
	const float defExpSpeed = (8.0f + (gd * 2.5f)) / (9.0f + (std::sqrt(gd) * 0.7f)) * 0.5f;
	out["explosionSpeed"] = F(GetFloat(&w, "explosionspeed", defExpSpeed));

	// WEAPONTAG(shieldPower).externalName("shield.power").fallbackName("shieldPower"), ...
	const Json* shield = SubTable(&w, "shield");
	const auto shieldTag = [&](const char* inner, const char* outer) {
		float v = 0.0f;
		if (RawNumber(shield, inner, v)) return v;
		return GetFloat(&w, outer, 0.0f);
	};
	out["shieldPower"] = F(shieldTag("power", "shieldpower"));
	out["shieldPowerRegen"] = F(shieldTag("powerregen", "shieldpowerregen"));
	out["shieldPowerRegenEnergy"] = F(shieldTag("powerregenenergy", "shieldpowerregenenergy"));
	out["shieldStartingPower"] = F(shieldTag("startingpower", "shieldstartingpower"));
}

// UnitDef: what the multipliers reach
void ResolveUnit(const Json& u, Fields& out) {
	const float los = GetFloat(&u, "sightdistance", 0.0f);
	out["sightDistance"] = F(los);
	out["airSightDistance"] = F(GetFloat(&u, "airsightdistance", 1.5f * los));
	out["radarDistance"] = I(GetInt(&u, "radardistance", 0));
	out["sonarDistance"] = I(GetInt(&u, "sonardistance", 0));

	const float speed = std::fabs(GetFloat(&u, "speed", std::fabs(GetFloat(&u, "maxvelocity", 0.0f) * GAME_SPEED)));
	out["speed"] = F(speed);
	const float maxAcc = std::fabs(GetFloat(&u, "maxacc", GetFloat(&u, "acceleration", 0.5f)));
	out["maxAcc"] = F(maxAcc);
	out["maxDec"] = F(std::fabs(GetFloat(&u, "maxdec", GetFloat(&u, "brakerate", maxAcc))));
	const float turnRate = GetFloat(&u, "turnrate", 0.0f);
	out["turnRate"] = F(turnRate);
	{
		// UnitDef::UnitDef: turnInPlaceSpeedLimit
		float t = turnRate / 65536.0f;                  // SPRING_CIRCLE_DIVS
		t *= (6.28318530717958647692f * 8.0f);          // math::TWOPI * SQUARE_SIZE
		t /= std::max(speed / GAME_SPEED, 1.0f);
		out["turnInPlaceSpeedLimit"] = F(GetFloat(&u, "turninplacespeedlimit", std::min(speed, t)));
	}

	out["buildDistance"] = F(std::max(38.0f, GetFloat(&u, "builddistance", 128.0f)));
	const float buildSpeed = GetFloat(&u, "workertime", 0.0f);
	out["buildSpeed"] = F(buildSpeed);
	out["repairSpeed"] = F(GetFloat(&u, "repairspeed", buildSpeed));
	out["maxRepairSpeed"] = out["repairSpeed"];
	out["reclaimSpeed"] = F(GetFloat(&u, "reclaimspeed", buildSpeed));
	out["resurrectSpeed"] = F(GetFloat(&u, "resurrectspeed", buildSpeed));
	out["captureSpeed"] = F(GetFloat(&u, "capturespeed", buildSpeed));
	out["terraformSpeed"] = F(GetFloat(&u, "terraformspeed", buildSpeed));

	out["metalStorage"] = F(GetFloat(&u, "metalstorage", 0.0f));
	out["energyStorage"] = F(GetFloat(&u, "energystorage", 0.0f));
	out["extractsMetal"] = F(GetFloat(&u, "extractsmetal", 0.0f));
	out["windGenerator"] = F(GetFloat(&u, "windgenerator", 0.0f));
	out["tidalGenerator"] = F(GetFloat(&u, "tidalgenerator", 0.0f));
	out["energyUpkeep"] = F(GetFloat(&u, "energyupkeep", GetFloat(&u, "energyuse", 0.0f)));
	const float energyMake = GetFloat(&u, "energymake", 0.0f);
	out["energyMake"] = F(energyMake);
	out["totalEnergyOut"] = F(energyMake);
}

// the same value in other files' names
const char* Alias(const std::string& field) {
	if (field == "losRadius") return "sightDistance";
	if (field == "airLosRadius") return "airSightDistance";
	if (field == "radarRadius") return "radarDistance";
	if (field == "sonarRadius") return "sonarDistance";
	return field.c_str();
}

struct Resolved {
	std::map<std::string, Fields> units, weapons;
	std::map<std::string, std::vector<float>> damages;
	std::map<std::string, std::map<std::string, std::string>> unitParams, weaponParams;
};

std::map<std::string, std::string> StringParams(const Json* t) {
	std::map<std::string, std::string> out;
	const Json* cp = SubTable(t, "customparams");
	if (cp == nullptr) return out;
	for (const auto& kv : cp->object) if (kv.second.IsString()) out[kv.first] = kv.second.string;
	return out;
}

bool Resolve(const Json& raw, const Json& baseCombat, Resolved& r, std::string& error) {
	const Json* units = SubTable(&raw, "unitdefs");
	const Json* weapons = SubTable(&raw, "weapondefs");
	if (units == nullptr || weapons == nullptr) { error = "defs.lua returned no unitdefs or weapondefs"; return false; }

	// DamageArrayHandler: the armor classes as the base files number them,
	// each unit by its class
	std::unordered_map<std::string, int> armorIndex;
	const Json& types = baseCombat["armorTypes"];
	const int armorTypes = int(types.array.size());
	for (int i = 0; i < armorTypes; i++) armorIndex[types.array[size_t(i)].string] = i;
	const Json* armor = SubTable(&raw, "armordefs");
	if (armor != nullptr) {
		for (const auto& cls : armor->object) {
			const auto it = armorIndex.find(cls.first);
			if (it == armorIndex.end() || !cls.second.IsObject()) continue;
			for (const auto& member : cls.second.object) {
				if (!member.second.IsString()) continue;
				std::string name = member.second.string;
				for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
				armorIndex.emplace(name, it->second);
			}
		}
	}
	// what the multipliers leave: damageAreaOfEffect and the type, by name
	std::unordered_map<std::string, std::pair<float, std::string>> fixed;
	for (const Json& w : baseCombat["weaponDefs"].array) {
		fixed[w.Str("name", "")] = {w.Float("damageAreaOfEffect", 0.0f), w.Str("type", "")};
	}
	for (const auto& kv : weapons->object) {
		if (!kv.second.IsObject()) continue;
		const auto it = fixed.find(kv.first);
		if (it == fixed.end()) continue;              // (not a WeaponDef of the base files)
		ResolveWeapon(kv.second, it->second.first, it->second.second, armorIndex, armorTypes, r.weapons[kv.first], r.damages[kv.first]);
		r.weaponParams[kv.first] = StringParams(&kv.second);
	}
	for (const auto& kv : units->object) {
		if (!kv.second.IsObject()) continue;
		Fields& f = r.units[kv.first];
		ResolveUnit(kv.second, f);
		r.unitParams[kv.first] = StringParams(&kv.second);
		// UnitDef::ParseWeaponsTable: the longest range of its weapons
		float maxRange = 0.0f;
		if (const Json* list = SubTable(&kv.second, "weapons")) {
			for (const auto& slot : list->object) {
				std::string name = slot.second.Str("name", "");
				for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
				const auto w = r.weapons.find(name);
				if (w != r.weapons.end()) maxRange = std::max(maxRange, w->second["range"].f);
			}
		}
		f["maxWeaponRange"] = F(maxRange);
	}
	return true;
}

// ---------------------------------------------------------------------------
// patching

bool Same(const Value& a, const Value& b) { return a.isInt == b.isInt && (a.isInt ? a.i == b.i : a.f == b.f); }

// a base file's number against the resolved one: the base files hold floats
// written with nine decimals
bool Matches(const Json& base, const Value& v) {
	if (!base.IsNumber()) return false;
	if (v.isInt) return base.number == double(v.i);
	return float(base.number) == v.f || std::fabs(base.number - double(v.f)) <= 5e-10 * std::max(1.0, std::fabs(base.number));
}

std::string Show(double d) {
	char buf[40];
	std::snprintf(buf, sizeof(buf), "%.9g", d);
	return buf;
}

struct Patcher {
	const Resolved& before;
	const Resolved& after;
	MultipliedDefsReport& report;

	void Field(const std::string& file, const std::string& def, const std::string& name, Json& value, const Value& was,
	           const Value& now) {
		report.checkedFields++;
		if (!Matches(value, was)) {
			report.mismatches.push_back(file + " " + def + " " + name + ": resolved " + Show(was.AsDouble()) + " vs base " +
			                            (value.IsNumber() ? Show(value.number) : std::string("(not a number)")));
			return;
		}
		if (Same(was, now)) return;
		report.changedFields++;
		report.changes.push_back(file + " " + def + " " + name + ": " + Show(value.number) + " -> " + Show(now.AsDouble()));
		value = Json();
		value.type = Json::Type::Number;
		value.number = now.AsDouble();
	}

	void Params(const std::string& file, const std::string& def, Json& obj,
	            const std::map<std::string, std::map<std::string, std::string>>& b,
	            const std::map<std::string, std::map<std::string, std::string>>& a) {
		Json* cp = barsim::lua::Field(obj, "customParams");
		const auto ib = b.find(def), ia = a.find(def);
		if (cp == nullptr || !cp->IsObject() || ib == b.end() || ia == a.end()) return;
		for (auto& kv : cp->object) {
			const auto vb = ib->second.find(kv.first), va = ia->second.find(kv.first);
			if (vb == ib->second.end() || va == ia->second.end() || vb->second == va->second) continue;
			if (!kv.second.IsString() || kv.second.string != vb->second) {
				report.mismatches.push_back(file + " " + def + " customParams." + kv.first + ": resolved " + vb->second + " vs base " +
				                            (kv.second.IsString() ? kv.second.string : std::string("(not a string)")));
				continue;
			}
			report.changedFields++;
			report.changes.push_back(file + " " + def + " customParams." + kv.first + ": " + vb->second + " -> " + va->second);
			kv.second.string = va->second;
		}
	}

	// every resolved field the definition object holds
	void Def(const std::string& file, Json& obj, bool weapon, bool params) {
		const std::string def = obj.Str("name", "");
		const auto& mb = weapon ? before.weapons : before.units;
		const auto& ma = weapon ? after.weapons : after.units;
		const auto ib = mb.find(def), ia = ma.find(def);
		if (ib == mb.end() || ia == ma.end()) return;
		for (auto& kv : obj.object) {
			const char* alias = Alias(kv.first);
			const auto vb = ib->second.find(alias), va = ia->second.find(alias);
			if (vb == ib->second.end() || va == ia->second.end()) continue;
			Field(file, def, kv.first, kv.second, vb->second, va->second);
		}
		if (weapon) {
			const std::vector<float>& db = before.damages.at(def);
			const std::vector<float>& da = after.damages.at(def);
			if (Json* d = barsim::lua::Field(obj, "damages")) {
				if (d->IsArray()) {
					for (size_t i = 0; i < d->array.size() && i < db.size(); i++) {
						Field(file, def, "damages[" + std::to_string(i) + "]", d->array[i], F(db[i]), F(da[i]));
					}
				} else if (d->IsObject()) {
					for (size_t i = 0; i < db.size(); i++) {
						if (Json* v = barsim::lua::Field(*d, "#" + std::to_string(i))) Field(file, def, "damages.#" + std::to_string(i), *v, F(db[i]), F(da[i]));
					}
				}
			}
			// combat_defs: tonumber(customParams.preaim_range)
			if (Json* pre = barsim::lua::Field(obj, "cp_preaim_range")) {
				const auto pb = before.weaponParams.at(def).find("preaim_range");
				const auto pa = after.weaponParams.at(def).find("preaim_range");
				if (pb != before.weaponParams.at(def).end() && pa != after.weaponParams.at(def).end()) {
					Field(file, def, "cp_preaim_range", *pre, F(float(std::strtod(pb->second.c_str(), nullptr))),
					      F(float(std::strtod(pa->second.c_str(), nullptr))));
				}
			}
		}
		if (params) Params(file, def, obj, weapon ? before.weaponParams : before.unitParams, weapon ? after.weaponParams : after.unitParams);
	}

	void List(const std::string& file, Json& list, bool weapon, bool params) {
		for (Json& obj : list.array) if (obj.IsObject()) Def(file, obj, weapon, params);
	}

	// Recoil's AI answers (BarsimDefExport): "unit" and "weapon" by definition id,
	// entry -> value; a resource entry is [metal, energy]. Each entry a resolved
	// field reaches, with the factor Recoil's callback applies.
	struct Entry { const char* entry; const char* field; int resource; float scale; };

	void ExportValue(const std::string& def, const Fields& b, const Fields& a, Json& entries, const Entry& e) {
		Json* v = barsim::lua::Field(entries, e.entry);
		if (v == nullptr) return;
		if (e.resource >= 0) {
			if (!v->IsArray() || size_t(e.resource) >= v->array.size()) return;
			v = &v->array[size_t(e.resource)];
		}
		const auto vb = b.find(e.field), va = a.find(e.field);
		if (vb == b.end() || va == a.end()) return;
		const auto scaled = [&](const Value& x) { return x.isInt ? x : F(x.f * e.scale); };
		Field("ai_def_export.json", def, e.entry, *v, scaled(vb->second), scaled(va->second));
	}

	// custom params as Recoil lists them: [[key, value], ...] in its own order
	void ExportParams(const std::string& def, Json& entries, const char* entry, const std::map<std::string, std::string>& b,
	                  const std::map<std::string, std::string>& a) {
		Json* list = barsim::lua::Field(entries, entry);
		if (list == nullptr || !list->IsArray()) return;
		for (Json& pair : list->array) {
			if (!pair.IsArray() || pair.array.size() != 2 || !pair.array[0].IsString() || !pair.array[1].IsString()) continue;
			const auto vb = b.find(pair.array[0].string), va = a.find(pair.array[0].string);
			if (vb == b.end() || va == a.end() || vb->second == va->second) continue;
			report.checkedFields++;
			if (pair.array[1].string != vb->second) {
				report.mismatches.push_back(std::string("ai_def_export.json ") + def + " " + entry + "." + pair.array[0].string + ": resolved " +
				                            vb->second + " vs base " + pair.array[1].string);
				continue;
			}
			report.changedFields++;
			report.changes.push_back(std::string("ai_def_export.json ") + def + " " + entry + "." + pair.array[0].string + ": " + vb->second +
			                         " -> " + va->second);
			pair.array[1].string = va->second;
		}
		// (a key only the multiplied tables have would need Recoil's hash order: none so far)
		for (const auto& kv : a) {
			if (b.find(kv.first) == b.end()) report.mismatches.push_back(std::string("ai_def_export.json ") + def + " " + entry + "." + kv.first + ": new key");
		}
	}

	void Export(Json& exp, const Json& luaUnits, const Json& luaWeapons) {
		static const Entry kUnit[] = {
			{"UnitDef_getLosRadius", "sightDistance", -1, 1.0f}, {"UnitDef_getAirLosRadius", "airSightDistance", -1, 1.0f},
			{"UnitDef_getRadarRadius", "radarDistance", -1, 1.0f}, {"UnitDef_getSonarRadius", "sonarDistance", -1, 1.0f},
			{"UnitDef_getSpeed", "speed", -1, 1.0f}, {"UnitDef_getMaxAcceleration", "maxAcc", -1, 1.0f},
			{"UnitDef_getMaxDeceleration", "maxDec", -1, 1.0f}, {"UnitDef_getTurnRate", "turnRate", -1, 1.0f},
			{"UnitDef_getTurnInPlaceSpeedLimit", "turnInPlaceSpeedLimit", -1, 1.0f}, {"UnitDef_getBuildDistance", "buildDistance", -1, 1.0f},
			{"UnitDef_getBuildSpeed", "buildSpeed", -1, 1.0f}, {"UnitDef_getRepairSpeed", "repairSpeed", -1, 1.0f},
			{"UnitDef_getReclaimSpeed", "reclaimSpeed", -1, 1.0f}, {"UnitDef_getResurrectSpeed", "resurrectSpeed", -1, 1.0f},
			{"UnitDef_getCaptureSpeed", "captureSpeed", -1, 1.0f}, {"UnitDef_getTerraformSpeed", "terraformSpeed", -1, 1.0f},
			{"UnitDef_getMaxWeaponRange", "maxWeaponRange", -1, 1.0f},
			{"UnitDef_getStorage", "metalStorage", 0, 1.0f}, {"UnitDef_getStorage", "energyStorage", 1, 1.0f},
			{"UnitDef_getExtractsResource", "extractsMetal", 0, 1.0f}, {"UnitDef_getUpkeep", "energyUpkeep", 1, 1.0f},
			{"UnitDef_getResourceMake", "totalEnergyOut", 1, 1.0f},
			{"UnitDef_getWindResourceGenerator", "windGenerator", 1, 1.0f}, {"UnitDef_getTidalResourceGenerator", "tidalGenerator", 1, 1.0f},
		};
		static const Entry kWeapon[] = {
			{"WeaponDef_getRange", "range", -1, 1.0f}, {"WeaponDef_getDynDamageRange", "dynDamageRange", -1, 1.0f},
			{"WeaponDef_getProjectileSpeed", "projectilespeed", -1, 1.0f}, {"WeaponDef_getMaxVelocity", "projectilespeed", -1, GAME_SPEED},
			{"WeaponDef_getUpTime", "uptime", -1, 1.0f}, {"WeaponDef_getFlightTime", "flightTime", -1, 1.0f},
			{"WeaponDef_getSize", "size", -1, 1.0f}, {"WeaponDef_getExplosionSpeed", "explosionSpeed", -1, 1.0f},
			{"WeaponDef_Shield_getPower", "shieldPower", -1, 1.0f}, {"WeaponDef_Shield_getPowerRegen", "shieldPowerRegen", -1, 1.0f},
			{"WeaponDef_Shield_getStartingPower", "shieldStartingPower", -1, 1.0f},
			{"WeaponDef_Shield_getPowerRegenResource", "shieldPowerRegenEnergy", 1, 1.0f},
		};
		const auto names = [](const Json& list) {
			std::map<std::string, std::string> out;
			for (const Json& d : list.array) out[std::to_string(d.Int("id", -1))] = d.Str("name", "");
			return out;
		};
		const std::map<std::string, std::string> unitNames = names(luaUnits), weaponNames = names(luaWeapons);
		if (Json* units = barsim::lua::Field(exp, "unit")) {
			for (auto& kv : units->object) {
				const auto n = unitNames.find(kv.first);
				if (n == unitNames.end() || !kv.second.IsObject()) continue;
				const auto ib = before.units.find(n->second), ia = after.units.find(n->second);
				if (ib == before.units.end() || ia == after.units.end()) continue;
				for (const Entry& e : kUnit) ExportValue(n->second, ib->second, ia->second, kv.second, e);
				ExportParams(n->second, kv.second, "UnitDef_getCustomParams", before.unitParams.at(n->second), after.unitParams.at(n->second));
			}
		}
		if (Json* weapons = barsim::lua::Field(exp, "weapon")) {
			for (auto& kv : weapons->object) {
				const auto n = weaponNames.find(kv.first);
				if (n == weaponNames.end() || !kv.second.IsObject()) continue;
				const auto ib = before.weapons.find(n->second), ia = after.weapons.find(n->second);
				if (ib == before.weapons.end() || ia == after.weapons.end()) continue;
				for (const Entry& e : kWeapon) ExportValue(n->second, ib->second, ia->second, kv.second, e);
				// the damage per armor type, in Recoil's type order
				if (Json* d = barsim::lua::Field(kv.second, "WeaponDef_Damage_getTypes"); d != nullptr && d->IsArray()) {
					const std::vector<float>& db = before.damages.at(n->second);
					const std::vector<float>& da = after.damages.at(n->second);
					for (size_t i = 0; i < d->array.size() && i < db.size(); i++) {
						Field("ai_def_export.json", n->second, "WeaponDef_Damage_getTypes[" + std::to_string(i) + "]", d->array[i], F(db[i]), F(da[i]));
					}
				}
				ExportParams(n->second, kv.second, "WeaponDef_getCustomParams", before.weaponParams.at(n->second), after.weaponParams.at(n->second));
			}
		}
	}
};

}  // namespace

bool ResolveRawDefs(const Json& raw, const Json& baseCombat, Json& units, Json& weapons, std::string& error) {
	Resolved r;
	if (!Resolve(raw, baseCombat, r, error)) return false;
	const auto put = [](const std::map<std::string, Fields>& from, Json& into) {
		into = Json();
		into.type = Json::Type::Object;
		for (const auto& def : from) {
			Json obj;
			obj.type = Json::Type::Object;
			for (const auto& kv : def.second) obj.object.emplace_back(kv.first, Number(kv.second.AsDouble()));
			into.object.emplace_back(def.first, std::move(obj));
		}
	};
	put(r.units, units);
	put(r.weapons, weapons);
	return true;
}

bool MakeMultipliedDefs(const MultipliedDefsSpec& spec, MultipliedDefsReport& report, std::string& error) {
	report = MultipliedDefsReport();
	Json defs, combat, sensors, luaUnits, luaWeapons;
	if (!ReadJson(spec.dataDir + "/defs.json", defs, error) || !ReadJson(spec.dataDir + "/combat_defs.json", combat, error) ||
	    !ReadJson(spec.dataDir + "/sensor_defs.json", sensors, error) || !ReadJson(spec.luaDir + "/lua_unitdefs.json", luaUnits, error) ||
	    !ReadJson(spec.luaDir + "/lua_weapondefs.json", luaWeapons, error)) {
		return false;
	}
	Resolved before, after;
	for (int pass = 0; pass < 2; pass++) {
		HostConfig config;
		config.vfsDir = spec.vfsDir;
		config.luaDefsDir = spec.luaDir;
		config.modOptions = (pass == 0) ? spec.baseModOptions : spec.modOptions;
		Json raw;
		if (!LuaHost::RunDefsParser(config, raw, error)) return false;
		if (!Resolve(raw, combat, pass == 0 ? before : after, error)) return false;
	}
	Patcher patch{before, after, report};
	if (Json* list = Field(defs, "unitDefs")) patch.List("defs.json", *list, false, false);
	if (Json* list = Field(combat, "units")) patch.List("combat_defs.json", *list, false, false);
	if (Json* list = Field(combat, "weaponDefs")) patch.List("combat_defs.json", *list, true, false);
	if (Json* list = Field(sensors, "units")) patch.List("sensor_defs.json", *list, false, false);
	Json aiExport;
	if (!spec.aiDefExport.empty()) {
		if (!ReadJson(spec.aiDefExport, aiExport, error)) return false;
		if (aiExport.Str("schema", "") != "barsim.ai_def_export.v1") { error = spec.aiDefExport + ": not a definition export"; return false; }
		patch.Export(aiExport, luaUnits, luaWeapons);   // (by id: the Lua files before they are patched)
	}
	patch.List("lua_unitdefs.json", luaUnits, false, true);
	patch.List("lua_weapondefs.json", luaWeapons, true, true);
	if (!report.mismatches.empty()) {
		error = std::to_string(report.mismatches.size()) + " base values are not what BAR's Lua gives without the multipliers";
		return false;
	}
	std::error_code there;   // (there already is no error; a folder that cannot be made fails below)
	std::filesystem::create_directory(spec.outDir + "/lua", there);
	return WriteJson(spec.outDir + "/defs.json", defs, error) && WriteJson(spec.outDir + "/combat_defs.json", combat, error) &&
	       WriteJson(spec.outDir + "/sensor_defs.json", sensors, error) &&
	       WriteJson(spec.outDir + "/lua/lua_unitdefs.json", luaUnits, error) &&
	       WriteJson(spec.outDir + "/lua/lua_weapondefs.json", luaWeapons, error) &&
	       (spec.aiDefExport.empty() || WriteJson(spec.outDir + "/ai_def_export.json", aiExport, error));
}

}  // namespace barsim::lua
