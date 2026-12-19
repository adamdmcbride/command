// Command Engine, Skirmish AI host (GPL v2 or later).
//
// The definition entries of the AI interface. Recoil answers them from its
// UnitDef / WeaponDef / FeatureDef objects; the same objects are what its Lua
// UnitDefs / WeaponDefs / FeatureDefs tables expose member for member, and
// the oracle exported those tables (sim/data.nosync/lua/lua_*defs.json). So:
//
//   - 263 plain member reads are answered by aih_defs::Value with the Lua key
//     tools/def_fields.py found for the member (generated/def_fields.tsv);
//   - the entries below are written by hand from SSkirmishAICallbackImpl.cpp.
//
// What stays out is in generated/def_fields_unmapped.tsv and README.md.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/data_file.h"

#include "ai_host/ai_link.h"
#include "ai_host/wire.h"
#include "barsim/json.h"
#include "barsim/sim.h"

#include "ExternalAI/Interface/SSkirmishAICallback.h"

#define AIH_IMPL(name) name

namespace {

struct DefTables {
	barsim::Json root[3];                  // the three exported files
	barsim::Json exportRoot;               // the oracle's AI definition export, when given
	const barsim::Json* exported[3] = {nullptr, nullptr, nullptr};
	std::map<int, const barsim::Json*> byId[3];
	std::map<std::string, int> byName[3];   // lower-case names (Recoil's handlers look up lower case)
	std::vector<int> ids[3];                // ascending
	bool loaded = false;
};

std::string Lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return s;
}

// (one per link while it lives: a later match's link may come at the same address)
std::map<const aih::AiLink*, DefTables>& AllTables() {
	static std::map<const aih::AiLink*, DefTables> all;
	return all;
}

DefTables& Tables() {
	aih::AiLink* link = aih::AiLink::Current();
	DefTables& t = AllTables()[link];
	if (t.loaded || link == nullptr) return t;
	t.loaded = true;
	static const char* const kFiles[3] = {"lua_unitdefs.json", "lua_weapondefs.json", "lua_featuredefs.json"};
	for (int i = 0; i < 3; ++i) {
		const std::string path = link->Config().luaDefsDir + "/" + kFiles[i];
		std::string text, error;
		barsim::ReadDataFile(path, text);
		if (!barsim::Json::Parse(text, t.root[i], error)) {
			std::fprintf(stderr, "[ai link] %s: %s\n", path.c_str(), error.c_str());
			continue;
		}
		for (const barsim::Json& d : t.root[i].array) {
			const int id = d.Int("id", -1);
			if (id < 0) continue;
			t.byId[i][id] = &d;
			t.byName[i][Lower(d.Str("name", ""))] = id;
			t.ids[i].push_back(id);
		}
		std::sort(t.ids[i].begin(), t.ids[i].end());
	}
	if (!link->Config().defExport.empty()) {
		std::string text, error;
		barsim::ReadDataFile(link->Config().defExport, text);
		if (!barsim::Json::Parse(text, t.exportRoot, error) || t.exportRoot.Str("schema", "") != "barsim.ai_def_export.v1") {
			std::fprintf(stderr, "[ai link] %s: not a definition export (%s)\n", link->Config().defExport.c_str(), error.c_str());
		} else {
			static const char* const kTables[3] = {"unit", "weapon", "feature"};
			// (features are the map's: an export from another map's match answers them wrong)
			for (int i = 0; i < (link->Config().defExportFeatures ? 3 : 2); ++i) t.exported[i] = &t.exportRoot[kTables[i]];
		}
	}
	return t;
}

const barsim::Json& Null() {
	static const barsim::Json none;
	return none;
}

const barsim::Json* Def(int table, int id) {
	DefTables& t = Tables();
	const auto it = t.byId[table].find(id);
	return it == t.byId[table].end() ? nullptr : it->second;
}

// a unit definition's weapon mount (Lua's weapons table, from 1 in Lua, from 0 here)
const barsim::Json* Mount(int unitDefId, int mount) {
	const barsim::Json* d = Def(0, unitDefId);
	if (d == nullptr) return nullptr;
	const barsim::Json& w = (*d)["weapons"];
	return (mount >= 0 && size_t(mount) < w.array.size()) ? &w.array[size_t(mount)] : nullptr;
}

template <typename T> int FillIds(const std::vector<T>& from, int* ids, int max) {
	const int real = int(from.size());
	if (ids == nullptr) return real;
	const int n = std::min(real, max);
	for (int i = 0; i < n; ++i) ids[i] = int(from[size_t(i)]);
	return n;
}

}  // namespace

namespace aih_defs {

void ForgetLink(const aih::AiLink* link) { AllTables().erase(link); }

extern const char* const kZero;
const char* const kZero = "=0";

const barsim::Json& Value(int table, int defId, const char* key, const char* sub) {
	static barsim::Json zero = [] { barsim::Json z; z.type = barsim::Json::Type::Number; z.number = 0.0; return z; }();
	if (key == kZero) return zero;
	const barsim::Json* d = Def(table, defId);
	if (d == nullptr || key == nullptr) return Null();
	const barsim::Json& from = (sub != nullptr) ? (*d)[sub] : *d;
	return from[key];
}

const barsim::Json* Exported(int table, int defId, const char* entry) {
	DefTables& t = Tables();
	if (table < 0 || table > 2 || t.exported[table] == nullptr) return nullptr;
	const barsim::Json& def = (*t.exported[table])[std::to_string(defId)];
	if (!def.IsObject()) return nullptr;
	const barsim::Json& v = def[entry];
	return v.IsNull() && !def.Has(entry) ? nullptr : &v;
}

const barsim::Json& At(const barsim::Json& array, int index) {
	return (index >= 0 && size_t(index) < array.array.size()) ? array.array[size_t(index)] : Null();
}

const barsim::Json& ExportRoot() { return Tables().exportRoot; }

// the export writes a float that is not finite as "nan", "inf", "-inf"
float AsF32(const barsim::Json& v) {
	if (v.IsString()) return v.string == "nan" ? std::nanf("") : (v.string == "inf" ? INFINITY : (v.string == "-inf" ? -INFINITY : 0.0f)); return v.IsNumber() ? float(v.number) : (v.type == barsim::Json::Type::Bool ? (v.boolean ? 1.0f : 0.0f) : 0.0f); }
int AsI32(const barsim::Json& v) { return v.IsNumber() ? int(v.number) : (v.type == barsim::Json::Type::Bool ? int(v.boolean) : 0); }
short AsI16(const barsim::Json& v) { return short(AsI32(v)); }
bool AsBool(const barsim::Json& v) { return v.type == barsim::Json::Type::Bool ? v.boolean : (v.IsNumber() && v.number != 0.0); }
const char* AsStr(const barsim::Json& v) { return v.IsString() ? aih::Intern(v.string) : (v.IsNull() ? nullptr : ""); }

}  // namespace aih_defs

namespace aih_impl {

// ---- the lists ----

// CAICallback::GetUnitDefList: ids 1..NumUnitDefs
int AIH_IMPL(getUnitDefs)(int /*skirmishAIId*/, int* unitDefIds, int unitDefIds_sizeMax) {
	return FillIds(Tables().ids[0], unitDefIds, unitDefIds_sizeMax);
}
int AIH_IMPL(getUnitDefByName)(int /*skirmishAIId*/, const char* unitName) {
	const auto& m = Tables().byName[0];
	const auto it = (unitName != nullptr) ? m.find(Lower(unitName)) : m.end();
	return it == m.end() ? -1 : it->second;
}
// weaponDefHandler->NumWeaponDefs(): ids 0..n-1
int AIH_IMPL(getWeaponDefs)(int /*skirmishAIId*/) { return int(Tables().ids[1].size()); }
int AIH_IMPL(getWeaponDefByName)(int /*skirmishAIId*/, const char* weaponDefName) {
	const auto& m = Tables().byName[1];
	const auto it = (weaponDefName != nullptr) ? m.find(Lower(weaponDefName)) : m.end();
	return it == m.end() ? -1 : it->second;
}
// skirmishAiCallback_getFeatureDefs: the size counts Recoil's dummy definition 0,
// the ids written start after it. (Recoil then reads one past the end for the
// last slot; that slot is left as the AI had it here.)
int AIH_IMPL(getFeatureDefs)(int /*skirmishAIId*/, int* featureDefIds, int featureDefIds_sizeMax) {
	const std::vector<int>& ids = Tables().ids[2];
	const int real = int(ids.size()) + 1;
	if (featureDefIds == nullptr) return real;
	const int n = std::min(real, featureDefIds_sizeMax);
	for (int i = 0; i < n && size_t(i) < ids.size(); ++i) featureDefIds[i] = ids[size_t(i)];
	return n;
}

// CResourceHandler: Metal (0) and Energy (1), optimum FLT_MAX both
int AIH_IMPL(getResources)(int /*skirmishAIId*/) { return 2; }
int AIH_IMPL(getResourceByName)(int /*skirmishAIId*/, const char* resourceName) {
	if (resourceName == nullptr) return -1;
	if (std::string(resourceName) == "Metal") return 0;
	if (std::string(resourceName) == "Energy") return 1;
	return -1;
}
const char* AIH_IMPL(Resource_getName)(int /*skirmishAIId*/, int resourceId) {
	return resourceId == 0 ? "Metal" : (resourceId == 1 ? "Energy" : "");
}
float AIH_IMPL(Resource_getOptimum)(int /*skirmishAIId*/, int /*resourceId*/) { return 3.40282347e+38f; }

// ---- unit definitions ----

int AIH_IMPL(UnitDef_getBuildOptions)(int /*skirmishAIId*/, int unitDefId, int* unitDefIds, int unitDefIds_sizeMax) {
	std::vector<int> bo;
	if (const barsim::Json* x = aih_defs::Exported(0, unitDefId, "UnitDef_getBuildOptions")) {
		for (const barsim::Json& v : x->array) bo.push_back(int(v.number));
	} else if (const barsim::Json* d = Def(0, unitDefId)) {
		for (const barsim::Json& v : (*d)["buildOptions"].array) bo.push_back(int(v.number));
	}
	return FillIds(bo, unitDefIds, unitDefIds_sizeMax);
}

// The yard map per facing, as Recoil turns it; only from the oracle's export
int AIH_IMPL(UnitDef_getYardMap)(int /*skirmishAIId*/, int unitDefId, int facing, short* yardMap, int yardMap_sizeMax) {
	const barsim::Json* x = aih_defs::Exported(0, unitDefId, "UnitDef_getYardMap");
	if (x == nullptr) return 0;
	const barsim::Json& f = aih_defs::At(*x, std::max(0, std::min(facing, 3)));
	const int real = int(f.array.size());
	if (yardMap == nullptr) return real;
	const int n = std::min(real, yardMap_sizeMax);
	for (int i = 0; i < n; ++i) yardMap[i] = short(f.array[size_t(i)].number);
	return n;
}

// CCategoryHandler, from the oracle's export of the 32 bits' names (a name
// Recoil has not seen gets no bit here; Recoil would give it the next free one)
namespace {
int CategoryFlag(const std::string& name) {
	const barsim::Json& cats = aih_defs::ExportRoot()["categories"];
	const std::string lower = Lower(name);
	for (size_t i = 0; i < cats.array.size() && i < 32; ++i) {
		if (cats.array[i].IsString() && !cats.array[i].string.empty() && Lower(cats.array[i].string) == lower) return int(1u << i);
	}
	return 0;
}
}  // namespace
int AIH_IMPL(Game_getCategoryFlag)(int /*skirmishAIId*/, const char* categoryName) { return categoryName ? CategoryFlag(categoryName) : 0; }
// CCategoryHandler::GetCategories: the flags of the space-separated names, or'ed
int AIH_IMPL(Game_getCategoriesFlag)(int /*skirmishAIId*/, const char* categoryNames) {
	if (categoryNames == nullptr) return 0;
	std::istringstream in{std::string(categoryNames)};
	std::string name;
	int flags = 0;
	while (in >> name) flags |= CategoryFlag(name);
	return flags;
}
// the first name of the lowest bit set
void AIH_IMPL(Game_getCategoryName)(int /*skirmishAIId*/, int categoryFlag, char* name, int name_sizeMax) {
	const barsim::Json& cats = aih_defs::ExportRoot()["categories"];
	std::string found;
	for (int i = 0; i < 32 && found.empty(); ++i) {
		if ((unsigned(categoryFlag) & (1u << i)) != 0 && size_t(i) < cats.array.size()) found = cats.array[size_t(i)].string;
	}
	if (name != nullptr && name_sizeMax > 0) {
		const size_t n = std::min(found.size(), size_t(name_sizeMax - 1));
		std::memcpy(name, found.data(), n);
		name[n] = '\0';
	}
}

// GetUnitDefRadius / Height: the model's (Lua's radius and height push the same)
float AIH_IMPL(UnitDef_getRadius)(int /*skirmishAIId*/, int unitDefId) { return aih_defs::AsF32(aih_defs::Value(0, unitDefId, "radius", nullptr)); }
float AIH_IMPL(UnitDef_getHeight)(int /*skirmishAIId*/, int unitDefId) { return aih_defs::AsF32(aih_defs::Value(0, unitDefId, "height", nullptr)); }

namespace {
int WeaponIdByName(const barsim::Json& name) {
	if (!name.IsString() || name.string.empty()) return -1;
	const auto& m = Tables().byName[1];
	const auto it = m.find(Lower(name.string));
	return it == m.end() ? -1 : it->second;
}
int IdOrMinusOne(const barsim::Json& v) { return v.IsNumber() ? int(v.number) : -1; }
}  // namespace

int AIH_IMPL(UnitDef_getDeathExplosion)(int /*skirmishAIId*/, int unitDefId) { return WeaponIdByName(aih_defs::Value(0, unitDefId, "deathExplosion", nullptr)); }
int AIH_IMPL(UnitDef_getSelfDExplosion)(int /*skirmishAIId*/, int unitDefId) { return WeaponIdByName(aih_defs::Value(0, unitDefId, "selfDExplosion", nullptr)); }
int AIH_IMPL(UnitDef_getShieldDef)(int /*skirmishAIId*/, int unitDefId) { return IdOrMinusOne(aih_defs::Value(0, unitDefId, "shieldWeaponDef", nullptr)); }
int AIH_IMPL(UnitDef_getStockpileDef)(int /*skirmishAIId*/, int unitDefId) { return IdOrMinusOne(aih_defs::Value(0, unitDefId, "stockpileWeaponDef", nullptr)); }
int AIH_IMPL(UnitDef_getDecoyDef)(int /*skirmishAIId*/, int unitDefId) { return IdOrMinusOne(aih_defs::Value(0, unitDefId, "decoyDef", nullptr)); }

// pathType != -1U: Lua's moveDef table has an id then
bool AIH_IMPL(UnitDef_isMoveDataAvailable)(int /*skirmishAIId*/, int unitDefId) {
	const barsim::Json& md = aih_defs::Value(0, unitDefId, "moveDef", nullptr);
	return md.IsObject() && md["id"].IsNumber();
}

int AIH_IMPL(UnitDef_getWeaponMounts)(int /*skirmishAIId*/, int unitDefId) {
	const barsim::Json* d = Def(0, unitDefId);
	return d == nullptr ? 0 : int((*d)["weapons"].array.size());
}
int AIH_IMPL(UnitDef_WeaponMount_getWeaponDef)(int /*skirmishAIId*/, int unitDefId, int weaponMountId) {
	const barsim::Json* m = Mount(unitDefId, weaponMountId);
	return m == nullptr ? -1 : m->Int("weaponDef", -1);
}
// Lua pushes slavedTo - 1 + LUA_WEAPON_BASE_INDEX (1): Recoil's own number
int AIH_IMPL(UnitDef_WeaponMount_getSlavedTo)(int /*skirmishAIId*/, int unitDefId, int weaponMountId) {
	const barsim::Json* m = Mount(unitDefId, weaponMountId);
	return m == nullptr ? 0 : m->Int("slavedTo", 0);
}
void AIH_IMPL(UnitDef_WeaponMount_getMainDir)(int /*skirmishAIId*/, int unitDefId, int weaponMountId, float* return_posF3_out) {
	const barsim::Json* m = Mount(unitDefId, weaponMountId);
	if (return_posF3_out == nullptr) return;
	return_posF3_out[0] = m ? m->Float("mainDirX", 0.0f) : 0.0f;
	return_posF3_out[1] = m ? m->Float("mainDirY", 0.0f) : 0.0f;
	return_posF3_out[2] = m ? m->Float("mainDirZ", 0.0f) : 0.0f;
}
float AIH_IMPL(UnitDef_WeaponMount_getMaxAngleDif)(int /*skirmishAIId*/, int unitDefId, int weaponMountId) {
	const barsim::Json* m = Mount(unitDefId, weaponMountId);
	return m == nullptr ? 0.0f : m->Float("maxAngleDif", 0.0f);
}
const char* AIH_IMPL(UnitDef_WeaponMount_getName)(int /*skirmishAIId*/, int /*unitDefId*/, int /*weaponMountId*/) { return ""; }   // always "" in Recoil

// ShallowCopyKeyValPairs over spring::unordered_map: Recoil's order is its hash
// order, which the export does not keep; here the keys come sorted (gap)
namespace {
int CustomParams(int table, int defId, const char** keys, const char** values) {
	static const char* const kEntry[3] = {"UnitDef_getCustomParams", "WeaponDef_getCustomParams", "FeatureDef_getCustomParams"};
	if (const barsim::Json* x = aih_defs::Exported(table, defId, kEntry[table])) {
		// Recoil's own order (its hash map's)
		if (keys != nullptr && values != nullptr) {
			for (size_t i = 0; i < x->array.size(); ++i) {
				keys[i] = aih::Intern(aih_defs::At(x->array[i], 0).string);
				values[i] = aih::Intern(aih_defs::At(x->array[i], 1).string);
			}
		}
		return int(x->array.size());
	}
	const barsim::Json* d = Def(table, defId);
	if (d == nullptr) return 0;
	const barsim::Json& ps = (*d)["customParams"];
	if (keys != nullptr && values != nullptr) {
		size_t i = 0;
		for (const auto& kv : ps.object) {
			keys[i] = aih::Intern(kv.first);
			values[i] = aih::Intern(kv.second.IsString() ? kv.second.string : std::to_string(kv.second.number));
			++i;
		}
	}
	return int(ps.object.size());
}
}  // namespace
int AIH_IMPL(UnitDef_getCustomParams)(int /*skirmishAIId*/, int unitDefId, const char** keys, const char** values) { return CustomParams(0, unitDefId, keys, values); }
int AIH_IMPL(WeaponDef_getCustomParams)(int /*skirmishAIId*/, int weaponDefId, const char** keys, const char** values) { return CustomParams(1, weaponDefId, keys, values); }
int AIH_IMPL(FeatureDef_getCustomParams)(int /*skirmishAIId*/, int featureDefId, const char** keys, const char** values) { return CustomParams(2, featureDefId, keys, values); }

// fixed answers in Recoil 2026.06.08
float AIH_IMPL(UnitDef_getTurnInPlaceDistance)(int /*skirmishAIId*/, int /*unitDefId*/) { return 0.0f; }
bool AIH_IMPL(UnitDef_isAirBase)(int /*skirmishAIId*/, int /*unitDefId*/) { return false; }
float AIH_IMPL(WeaponDef_getCameraShake)(int /*skirmishAIId*/, int /*weaponDefId*/) { return 0.0f; }
int AIH_IMPL(WeaponDef_getOnlyTargetCategory)(int /*skirmishAIId*/, int /*weaponDefId*/) { return int(0xFFFFFFFFu); }
bool AIH_IMPL(WeaponDef_isDropped)(int /*skirmishAIId*/, int /*weaponDefId*/) { return false; }

// the damage per armour type, in Recoil's type order: only from the oracle's export
int AIH_IMPL(WeaponDef_Damage_getTypes)(int /*skirmishAIId*/, int weaponDefId, float* types, int types_sizeMax) {
	const barsim::Json* x = aih_defs::Exported(1, weaponDefId, "WeaponDef_Damage_getTypes");
	if (x == nullptr) return 0;
	const int real = int(x->array.size());
	if (types == nullptr) return real;
	const int n = std::min(real, types_sizeMax);
	for (int i = 0; i < n; ++i) types[i] = aih_defs::AsF32(x->array[size_t(i)]);
	return n;
}
// AIVAL_NUMDAMAGETYPES (the armour types the game defines); -1 without the export, as Recoil's failure
int AIH_IMPL(WeaponDef_getNumDamageTypes)(int /*skirmishAIId*/) {
	const barsim::Json& n = aih_defs::ExportRoot()["WeaponDef_getNumDamageTypes"];
	return n.IsNumber() ? int(n.number) : -1;
}

// projectilespeed * GAME_SPEED (Lua's projectilespeed is the member: elmos a frame)
float AIH_IMPL(WeaponDef_getMaxVelocity)(int /*skirmishAIId*/, int weaponDefId) {
	return aih_defs::AsF32(aih_defs::Value(1, weaponDefId, "projectilespeed", nullptr)) * 30.0f;
}

}  // namespace aih_impl
