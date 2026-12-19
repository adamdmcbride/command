// Command Engine, Skirmish AI host (GPL v2 or later).
//
// The callback entries answered so far, each a port of Recoil 2026.06.08's
// skirmishAiCallback_<name> (rts/ExternalAI/SSkirmishAICallbackImpl.cpp) and
// the CAICallback member it calls (AICallback.cpp), over the Sim's public
// interface. Each one carries AIH_IMPL(<name>); sim/ai_host/tools/
// ai_callbacks.py finds them and routes the call here, every other entry to
// a counted stub. "Checked" in a comment means compared against the oracle
// (README.md, "Proof"); none is yet.
//
// What the AI may know follows CAICallback: its own ally team's units fully;
// another's only in line of sight (LOS_INLOS) or, for a position, radar too,
// with the radar error. The cheat callback (CAICheats, everything) applies
// when the start script allows cheats and the AI switched them on.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "ai_host/ai_link.h"
#include "barsim/json.h"
#include "barsim/data_file.h"
#include "barsim/build.h"
#include "barsim/los_handler.h"
#include "barsim/sim.h"
#include "barsim/team.h"

#include "ExternalAI/Interface/SSkirmishAICallback.h"

#define AIH_IMPL(name) name

namespace {

aih::AiLink& L() { return *aih::AiLink::Current(); }
barsim::Sim& S() { return L().GetSim(); }

constexpr int kRecoilMaxUnits = 32000;   // CHECK_UNITID: 0 <= id < unitHandler.MaxUnits()
bool CheckUnitId(int id) { return id >= 0 && id < kRecoilMaxUnits; }

const barsim::Unit* LiveUnit(int id) {
	if (!CheckUnitId(id)) return nullptr;
	const barsim::Unit* u = S().GetUnit(id);
	return (u != nullptr && !u->isDead) ? u : nullptr;
}

int MyTeam() { return L().Team(); }
int MyAlly() { return S().AllyTeamOf(MyTeam()); }
bool Allied(int allyA, int allyB) { return allyA == allyB; }   // teamHandler.Ally without SetAlly (lane R)

// CAICallback::GetInSensorRangeUnit: allied, or any of `losFlags` for our ally team
const barsim::Unit* InSensor(int id, unsigned losFlags) {
	const barsim::Unit* u = LiveUnit(id);
	if (u == nullptr) return nullptr;
	if (L().CheatsEnabled()) return u;
	if (Allied(u->allyTeam, MyAlly()) || (S().UnitLosStatus(*u, MyAlly()) & losFlags) != 0) return u;
	return nullptr;
}

// FilterUnitsVector over CUnitHandler::GetActiveUnits (the same order)
template <typename Pred> int FilterActive(int* ids, int max, Pred include) {
	int a = 0;
	if (max < 0) { ids = nullptr; max = kRecoilMaxUnits; }
	for (const int id : S().ActiveUnits()) {
		if (a >= max) break;
		const barsim::Unit* u = S().GetUnit(id);
		if (u == nullptr || !CheckUnitId(u->id)) continue;
		if (include(*u)) {
			if (ids != nullptr) ids[a] = u->id;
			++a;
		}
	}
	return a;
}

void Put3(float* out, const barsim::Vec3& v) {
	if (out == nullptr) return;
	out[0] = v.x; out[1] = v.y; out[2] = v.z;
}

const std::string* Lookup(const std::map<std::string, std::string>& m, const char* key) {
	if (key == nullptr) return nullptr;
	const auto it = m.find(key);
	return it == m.end() ? nullptr : &it->second;
}

// the n-th entry of a map in its (sorted) order, as CSkirmishAILibraryInfo keeps it
const std::pair<const std::string, std::string>* Nth(const std::map<std::string, std::string>& m, int n) {
	if (n < 0 || size_t(n) >= m.size()) return nullptr;
	auto it = m.begin();
	std::advance(it, n);
	return &*it;
}

// Recoil's Game table as the oracle exported it (sim/data.nosync/lua/
// lua_constants.json): what CModInfo holds. Read once per link.
std::map<const aih::AiLink*, barsim::Json>& ConstantsCache() {
	static std::map<const aih::AiLink*, barsim::Json> cache;
	return cache;
}

const barsim::Json& GameConstants() {
	std::map<const aih::AiLink*, barsim::Json>& cache = ConstantsCache();
	auto it = cache.find(&L());
	if (it == cache.end()) {
		barsim::Json root;
		std::string error;
		std::string text;
		barsim::ReadDataFile(L().Config().gameConstants, text);
		if (!L().Config().gameConstants.empty() && !barsim::Json::Parse(text, root, error)) {
			std::fprintf(stderr, "[ai link] %s: %s\n", L().Config().gameConstants.c_str(), error.c_str());
		}
		it = cache.emplace(&L(), std::move(root)).first;
	}
	static const barsim::Json none;
	const barsim::Json& game = it->second["Game"];
	return game.IsObject() ? game : none;
}
const char* GameStr(const char* key) {
	const barsim::Json& v = GameConstants()[key];
	return v.IsString() ? aih::Intern(v.string) : "";
}
float GameNum(const char* key) {
	const barsim::Json& v = GameConstants()[key];
	if (v.IsNumber()) return float(v.number);
	return v.type == barsim::Json::Type::Bool ? (v.boolean ? 1.0f : 0.0f) : 0.0f;
}

}  // namespace

namespace aih_link {

// (what was read for a link goes with it: a later match's link may come at the same address)
void ForgetLink(const aih::AiLink* link) { ConstantsCache().erase(link); }

namespace {
std::string Slashes(std::string path) {
	std::replace(path.begin(), path.end(), '\\', '/');
	return path;
}
}  // namespace

// File_getContent / File_getSize: CAICallback::ReadFile (CFileHandler,
// SPRING_VFS_RAW_FIRST): the game's files first (unpacked), then the AI's own
// folder. Names are matched without regard to case, as the VFS does.
bool ReadGameFile(aih::AiLink& link, const std::string& asked, std::string& bytes) {
	// (an AI built for Windows writes paths with backslashes; Recoil's file system takes both)
	const std::string name = Slashes(asked);
	if (name.empty() || name.find("..") != std::string::npos) return false;
	// an absolute path (what DataDirs_locatePath handed the AI): CFileHandler reads
	// it raw; here only inside the AI's own folder, its writable root or the game's files
	if (name[0] == '/' || (name.size() > 2 && name[1] == ':' && name[2] == '/')) {
		std::vector<std::string> allowed = link.Config().vfsRoots;
		allowed.push_back(link.Config().dataDir);
		allowed.push_back(link.Config().writeDir);
		for (const std::string& root : allowed) {
			if (root.empty() || name.compare(0, root.size(), Slashes(root)) != 0) continue;
			return barsim::ReadDataFile(name, bytes);
		}
		return false;
	}
	std::string lower = name;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	std::vector<std::string> roots = link.Config().vfsRoots;
	roots.push_back(link.Config().dataDir);
	for (const std::string& root : roots) {
		for (const std::string& candidate : {name, lower}) {
			if (!barsim::ReadDataFile(root + "/" + candidate, bytes)) continue;
			return true;
		}
	}
	return false;
}

}  // namespace aih_link

namespace aih_impl {

// ---- the engine's version: the oracle's (its build's VersionGenerated.h and
// SpringVersion in Game/GameVersion.cpp). Additional and Full depend on the
// build's flags (the oracle is a headless build) and stay stubs until a trace
// shows them. ----

const char* AIH_IMPL(Engine_Version_getMajor)(int /*skirmishAIId*/) { return "2026"; }
const char* AIH_IMPL(Engine_Version_getMinor)(int /*skirmishAIId*/) { return "06"; }
const char* AIH_IMPL(Engine_Version_getPatchset)(int /*skirmishAIId*/) { return "08"; }
const char* AIH_IMPL(Engine_Version_getCommits)(int /*skirmishAIId*/) { return ""; }
const char* AIH_IMPL(Engine_Version_getHash)(int /*skirmishAIId*/) { return ""; }
const char* AIH_IMPL(Engine_Version_getBranch)(int /*skirmishAIId*/) { return ""; }
const char* AIH_IMPL(Engine_Version_getBuildTime)(int /*skirmishAIId*/) { return ""; }   // always "" in Recoil
bool AIH_IMPL(Engine_Version_isRelease)(int /*skirmishAIId*/) { return true; }
const char* AIH_IMPL(Engine_Version_getNormal)(int /*skirmishAIId*/) { return "2026.06.08"; }
const char* AIH_IMPL(Engine_Version_getSync)(int /*skirmishAIId*/) { return "2026.06.08"; }

// ---- the game (CModInfo; skirmishAiCallback_Mod_*). The Lua names are
// LuaConstGame's for the same CModInfo members. Not in the Game table, so
// stubs for now: Mod_getFileName, Mod_getHash, flanking default, mip levels. ----

const char* AIH_IMPL(Mod_getHumanName)(int /*skirmishAIId*/) { return GameStr("modName"); }   // humanNameVersioned
const char* AIH_IMPL(Mod_getShortName)(int /*skirmishAIId*/) { return GameStr("modShortName"); }
const char* AIH_IMPL(Mod_getVersion)(int /*skirmishAIId*/) { return GameStr("modVersion"); }
const char* AIH_IMPL(Mod_getMutator)(int /*skirmishAIId*/) { return GameStr("modMutator"); }
const char* AIH_IMPL(Mod_getDescription)(int /*skirmishAIId*/) { return GameStr("modDesc"); }
bool AIH_IMPL(Mod_getConstructionDecay)(int /*skirmishAIId*/) { return GameNum("constructionDecay") != 0.0f; }
int AIH_IMPL(Mod_getConstructionDecayTime)(int /*skirmishAIId*/) { return int(GameNum("constructionDecayTime")); }
float AIH_IMPL(Mod_getConstructionDecaySpeed)(int /*skirmishAIId*/) { return GameNum("constructionDecaySpeed"); }
int AIH_IMPL(Mod_getMultiReclaim)(int /*skirmishAIId*/) { return int(GameNum("multiReclaim")); }
int AIH_IMPL(Mod_getReclaimMethod)(int /*skirmishAIId*/) { return int(GameNum("reclaimMethod")); }
int AIH_IMPL(Mod_getReclaimUnitMethod)(int /*skirmishAIId*/) { return int(GameNum("reclaimUnitMethod")); }
float AIH_IMPL(Mod_getReclaimUnitEnergyCostFactor)(int /*skirmishAIId*/) { return GameNum("reclaimUnitEnergyCostFactor"); }
float AIH_IMPL(Mod_getReclaimUnitEfficiency)(int /*skirmishAIId*/) { return GameNum("reclaimUnitEfficiency"); }
float AIH_IMPL(Mod_getReclaimFeatureEnergyCostFactor)(int /*skirmishAIId*/) { return GameNum("reclaimFeatureEnergyCostFactor"); }
bool AIH_IMPL(Mod_getReclaimAllowEnemies)(int /*skirmishAIId*/) { return GameNum("reclaimAllowEnemies") != 0.0f; }
bool AIH_IMPL(Mod_getReclaimAllowAllies)(int /*skirmishAIId*/) { return GameNum("reclaimAllowAllies") != 0.0f; }
float AIH_IMPL(Mod_getRepairEnergyCostFactor)(int /*skirmishAIId*/) { return GameNum("repairEnergyCostFactor"); }
float AIH_IMPL(Mod_getResurrectEnergyCostFactor)(int /*skirmishAIId*/) { return GameNum("resurrectEnergyCostFactor"); }
float AIH_IMPL(Mod_getCaptureEnergyCostFactor)(int /*skirmishAIId*/) { return GameNum("captureEnergyCostFactor"); }
int AIH_IMPL(Mod_getTransportGround)(int /*skirmishAIId*/) { return int(GameNum("transportGround")); }
int AIH_IMPL(Mod_getTransportHover)(int /*skirmishAIId*/) { return int(GameNum("transportHover")); }
int AIH_IMPL(Mod_getTransportShip)(int /*skirmishAIId*/) { return int(GameNum("transportShip")); }
int AIH_IMPL(Mod_getTransportAir)(int /*skirmishAIId*/) { return int(GameNum("transportAir")); }
int AIH_IMPL(Mod_getFireAtKilled)(int /*skirmishAIId*/) { return int(GameNum("fireAtKilled")); }
int AIH_IMPL(Mod_getFireAtCrashing)(int /*skirmishAIId*/) { return int(GameNum("fireAtCrashing")); }
bool AIH_IMPL(Mod_getRequireSonarUnderWater)(int /*skirmishAIId*/) { return GameNum("requireSonarUnderWater") != 0.0f; }

// ---- the AI itself (SkirmishAI_*, Log_*) ----

int AIH_IMPL(SkirmishAI_getTeamId)(int /*skirmishAIId*/) { return MyTeam(); }

int AIH_IMPL(SkirmishAI_Info_getSize)(int /*skirmishAIId*/) { return int(L().Config().info.size()); }
const char* AIH_IMPL(SkirmishAI_Info_getKey)(int /*skirmishAIId*/, int infoIndex) {
	const auto* kv = Nth(L().Config().info, infoIndex);
	return kv != nullptr ? kv->first.c_str() : nullptr;
}
const char* AIH_IMPL(SkirmishAI_Info_getValue)(int /*skirmishAIId*/, int infoIndex) {
	const auto* kv = Nth(L().Config().info, infoIndex);
	return kv != nullptr ? kv->second.c_str() : nullptr;
}
const char* AIH_IMPL(SkirmishAI_Info_getValueByKey)(int /*skirmishAIId*/, const char* const key) {
	// CSkirmishAILibraryInfo::GetInfo: "" for a key it does not have
	const std::string* v = Lookup(L().Config().info, key);
	return v != nullptr ? v->c_str() : "";
}

int AIH_IMPL(SkirmishAI_OptionValues_getSize)(int /*skirmishAIId*/) { return int(L().Config().options.size()); }
const char* AIH_IMPL(SkirmishAI_OptionValues_getKey)(int /*skirmishAIId*/, int optionIndex) {
	const auto* kv = Nth(L().Config().options, optionIndex);
	return kv != nullptr ? kv->first.c_str() : nullptr;
}
const char* AIH_IMPL(SkirmishAI_OptionValues_getValue)(int /*skirmishAIId*/, int optionIndex) {
	const auto* kv = Nth(L().Config().options, optionIndex);
	return kv != nullptr ? kv->second.c_str() : nullptr;
}
const char* AIH_IMPL(SkirmishAI_OptionValues_getValueByKey)(int /*skirmishAIId*/, const char* const key) {
	const std::string* v = Lookup(L().Config().options, key);
	return v != nullptr ? v->c_str() : nullptr;   // Recoil: nullptr for a key it does not have
}

void AIH_IMPL(Log_log)(int /*skirmishAIId*/, const char* const msg) {
	std::fprintf(stderr, "Skirmish AI <team %d>: %s\n", MyTeam(), msg != nullptr ? msg : "");
}

int AIH_IMPL(File_getSize)(int /*skirmishAIId*/, const char* fileName) {
	std::string bytes;
	if (fileName == nullptr || !aih_link::ReadGameFile(L(), fileName, bytes)) return -1;   // CFileHandler::FileSize of a missing file
	return int(bytes.size());
}

// ---- data folders (skirmishAiCallback_DataDirs_*). Recoil looks a path up in
// its data roots as AI/Skirmish/<shortName>/<version>/<relPath>; here the one
// read root is the AI's own folder (that path already) and the one writable
// root is Config().writeDir. ----

namespace {
bool PutPath(char* path, int path_sizeMax, const std::string& p) {
	if (path == nullptr || path_sizeMax <= 0) return false;
	const size_t n = std::min(p.size(), size_t(path_sizeMax - 1));
	std::memcpy(path, p.data(), n);
	path[n] = '\0';
	return n == p.size();
}
std::string AiRelPath(bool common) {
	const std::string* shortName = Lookup(L().Config().info, "shortName");
	const std::string* version = Lookup(L().Config().info, "version");
	return "AI/Skirmish/" + (shortName ? *shortName : std::string()) + "/" + (common ? std::string("common") : (version ? *version : std::string()));
}
}  // namespace

char AIH_IMPL(DataDirs_getPathSeparator)(int /*skirmishAIId*/) { return '/'; }
const char* AIH_IMPL(DataDirs_getConfigDir)(int /*skirmishAIId*/) { return aih::Intern(L().Config().dataDir); }
const char* AIH_IMPL(DataDirs_getWriteableDir)(int /*skirmishAIId*/) {
	const std::string dir = L().Config().writeDir + "/" + AiRelPath(false) + "/";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	return aih::Intern(dir);
}
int AIH_IMPL(DataDirs_Roots_getSize)(int /*skirmishAIId*/) { return L().Config().writeDir.empty() ? 1 : 2; }
bool AIH_IMPL(DataDirs_Roots_getDir)(int /*skirmishAIId*/, char* path, int path_sizeMax, int dirIndex) {
	if (dirIndex == 0 && !L().Config().writeDir.empty()) return PutPath(path, path_sizeMax, L().Config().writeDir + "/");
	return false;
}
bool AIH_IMPL(DataDirs_locatePath)(int /*skirmishAIId*/, char* path, int path_sizeMax, const char* const relPath, bool writeable,
                                   bool create, bool dir, bool common) {
	const std::string rel = relPath != nullptr ? relPath : "";
	std::error_code ec;
	if (writeable) {
		if (L().Config().writeDir.empty()) return false;
		const std::string p = L().Config().writeDir + "/" + AiRelPath(common) + "/" + rel;
		if (create) std::filesystem::create_directories(dir ? std::filesystem::path(p) : std::filesystem::path(p).parent_path(), ec);
		PutPath(path, path_sizeMax, p);
		return true;
	}
	// read: the AI's own folder (common files are beside it in Recoil; not kept here)
	const std::string p = L().Config().dataDir + "/" + rel;
	const bool there = dir ? std::filesystem::is_directory(p, ec) : std::filesystem::exists(p, ec);
	PutPath(path, path_sizeMax, p);
	return there;
}
bool AIH_IMPL(DataDirs_Roots_locatePath)(int skirmishAIId, char* path, int path_sizeMax, const char* const relPath, bool writeable, bool create, bool dir) {
	// a path below a data root ("AI/Skirmish/BARb/stable/..."): only the AI's own part is known here
	std::string rel = relPath != nullptr ? relPath : "";
	std::replace(rel.begin(), rel.end(), '\\', '/');
	const std::string mine = AiRelPath(false) + "/";
	if (rel.compare(0, mine.size(), mine) == 0) {
		return DataDirs_locatePath(skirmishAIId, path, path_sizeMax, rel.c_str() + mine.size(), writeable, create, dir, false);
	}
	if (writeable && !L().Config().writeDir.empty()) {
		const std::string p = L().Config().writeDir + "/" + rel;
		std::error_code ec;
		if (create) std::filesystem::create_directories(dir ? std::filesystem::path(p) : std::filesystem::path(p).parent_path(), ec);
		PutPath(path, path_sizeMax, p);
		return true;
	}
	return false;
}

// ---- teams and the game ----

const char* AIH_IMPL(Game_getSetupScript)(int /*skirmishAIId*/) { return aih::Intern(L().Config().setupScript); }
// Rules params live in the Lua host (synced, StateHash); the link has no
// view of them yet, so every lookup answers its default (gap: README.md).
float AIH_IMPL(Game_getRulesParamFloat)(int /*skirmishAIId*/, const char* /*gameRulesParamName*/, float defaultValue) { return defaultValue; }
const char* AIH_IMPL(Game_getRulesParamString)(int /*skirmishAIId*/, const char* /*gameRulesParamName*/, const char* defaultValue) {
	return defaultValue;
}

int AIH_IMPL(getNumTeams)(int /*skirmishAIId*/) { return int(S().TeamIds().size()); }   // teamHandler.ActiveTeams()
int AIH_IMPL(Game_getCurrentFrame)(int /*skirmishAIId*/) { return S().Frame(); }
int AIH_IMPL(Game_getMyTeam)(int /*skirmishAIId*/) { return MyTeam(); }
int AIH_IMPL(Game_getMyAllyTeam)(int /*skirmishAIId*/) { return MyAlly(); }
int AIH_IMPL(Game_getTeamAllyTeam)(int /*skirmishAIId*/, int otherTeamId) { return S().AllyTeamOf(otherTeamId); }
bool AIH_IMPL(Game_isAllied)(int /*skirmishAIId*/, int firstAllyTeamId, int secondAllyTeamId) { return Allied(firstAllyTeamId, secondAllyTeamId); }

int AIH_IMPL(Unit_getLimit)(int /*skirmishAIId*/) {
	const barsim::Team* t = S().GetTeam(MyTeam());
	return t != nullptr ? t->maxUnits : 0;
}

// ---- economy (resource 0 metal, 1 energy: resourceHandler's ids) ----

namespace {
float Pick(const barsim::SResourcePack& p, int resourceId) {
	if (resourceId == 0) return p.metal;
	if (resourceId == 1) return p.energy;
	return -1.0f;   // Recoil's answer for another resource id
}
const barsim::Team& MyTeamState() { return *S().GetTeam(MyTeam()); }
}  // namespace

float AIH_IMPL(Economy_getCurrent)(int /*skirmishAIId*/, int resourceId) { return Pick(MyTeamState().res, resourceId); }
float AIH_IMPL(Economy_getIncome)(int /*skirmishAIId*/, int resourceId) { return Pick(MyTeamState().resPrevIncome, resourceId); }
float AIH_IMPL(Economy_getUsage)(int /*skirmishAIId*/, int resourceId) { return Pick(MyTeamState().resPrevExpense, resourceId); }
float AIH_IMPL(Economy_getStorage)(int /*skirmishAIId*/, int resourceId) { return Pick(MyTeamState().resStorage, resourceId); }

// ---- units the AI may know ----

int AIH_IMPL(getTeamUnits)(int /*skirmishAIId*/, int* unitIds, int unitIds_sizeMax) {
	// skirmishAiCallback_getTeamUnits: note the bound is tested before the
	// first write, so a negative size gives 0, as in Recoil
	int a = 0;
	for (const int id : S().ActiveUnits()) {
		const barsim::Unit* u = S().GetUnit(id);
		if (u == nullptr || u->team != MyTeam()) continue;
		if (a >= unitIds_sizeMax) break;
		if (unitIds != nullptr) unitIds[a] = u->id;
		++a;
	}
	return a;
}

int AIH_IMPL(getFriendlyUnits)(int /*skirmishAIId*/, int* unitIds, int unitIds_sizeMax) {
	const int ally = MyAlly();
	return FilterActive(unitIds, unitIds_sizeMax, [ally](const barsim::Unit& u) { return Allied(u.allyTeam, ally) && !u.cs.neutral; });
}

int AIH_IMPL(getEnemyUnits)(int /*skirmishAIId*/, int* unitIds, int unitIds_sizeMax) {
	const int ally = MyAlly();
	if (L().CheatsEnabled()) {
		return FilterActive(unitIds, unitIds_sizeMax, [ally](const barsim::Unit& u) { return !Allied(u.allyTeam, ally) && !u.cs.neutral; });
	}
	return FilterActive(unitIds, unitIds_sizeMax, [ally](const barsim::Unit& u) {
		return !Allied(u.allyTeam, ally) && !u.cs.neutral && (S().UnitLosStatus(u, ally) & barsim::LOS_INLOS) != 0;
	});
}

int AIH_IMPL(getEnemyUnitsInRadarAndLos)(int /*skirmishAIId*/, int* unitIds, int unitIds_sizeMax) {
	const int ally = MyAlly();
	return FilterActive(unitIds, unitIds_sizeMax, [ally](const barsim::Unit& u) {
		return !Allied(u.allyTeam, ally) && !u.cs.neutral &&
		       (L().CheatsEnabled() || (S().UnitLosStatus(u, ally) & (barsim::LOS_INLOS | barsim::LOS_INRADAR)) != 0);
	});
}

int AIH_IMPL(Unit_getTeam)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = InSensor(unitId, barsim::LOS_INLOS);
	return u != nullptr ? u->team : -1;
}
int AIH_IMPL(Unit_getAllyTeam)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = InSensor(unitId, barsim::LOS_INLOS);
	return u != nullptr ? u->allyTeam : -1;
}

// CAICallback::GetUnitDef: allied, in sight, or a radar contact seen before
// (PREVLOS and CONTRADAR). Decoys (UnitDef::decoyDef) are not in the Sim's
// definitions yet: a decoy answers its own definition (gap, README.md).
int AIH_IMPL(Unit_getDef)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = LiveUnit(unitId);
	if (u == nullptr || u->def == nullptr) return -1;
	if (L().CheatsEnabled() || Allied(u->allyTeam, MyAlly())) return u->def->id;
	const unsigned los = S().UnitLosStatus(*u, MyAlly());
	const unsigned prev = barsim::LOS_PREVLOS | barsim::LOS_CONTRADAR;
	if ((los & barsim::LOS_INLOS) != 0 || (los & prev) == prev) return u->def->id;
	return -1;
}

float AIH_IMPL(Unit_getHealth)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = LiveUnit(unitId);
	if (u == nullptr) return -1.0f;
	if (L().CheatsEnabled() || Allied(u->allyTeam, MyAlly()) || (S().UnitLosStatus(*u, MyAlly()) & barsim::LOS_INLOS) != 0) return u->health;
	return -1.0f;
}

float AIH_IMPL(Unit_getMaxHealth)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = LiveUnit(unitId);
	if (u == nullptr) return -1.0f;
	if (L().CheatsEnabled() || Allied(u->allyTeam, MyAlly()) || (S().UnitLosStatus(*u, MyAlly()) & barsim::LOS_INLOS) != 0) return u->maxHealth;
	return -1.0f;
}

// CAICallback::GetUnitPos: in sight or radar, at CUnit::GetErrorPos (the
// midpoint plus the ally team's radar error)
void AIH_IMPL(Unit_getPos)(int /*skirmishAIId*/, int unitId, float* return_posF3_out) {
	const barsim::Unit* u = InSensor(unitId, barsim::LOS_INLOS | barsim::LOS_INRADAR);
	if (u == nullptr) { Put3(return_posF3_out, barsim::Vec3()); return; }
	if (L().CheatsEnabled()) { Put3(return_posF3_out, S().GetUnitMidPos(u->id)); return; }
	const barsim::Vec3 mid = S().GetUnitMidPos(u->id);
	const barsim::Vec3 err = S().UnitErrorVector(*u, MyAlly());
	Put3(return_posF3_out, barsim::Vec3(mid.x + err.x, mid.y + err.y, mid.z + err.z));
}

void AIH_IMPL(Unit_getVel)(int /*skirmishAIId*/, int unitId, float* return_posF3_out) {
	const barsim::Unit* u = InSensor(unitId, barsim::LOS_INLOS | barsim::LOS_INRADAR);
	Put3(return_posF3_out, u != nullptr ? u->speed : barsim::Vec3());
}

bool AIH_IMPL(Unit_isBeingBuilt)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = InSensor(unitId, barsim::LOS_INLOS);
	return u != nullptr && u->beingBuilt;
}

float AIH_IMPL(Unit_getBuildProgress)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = LiveUnit(unitId);
	if (u == nullptr) return -1.0f;
	if (L().CheatsEnabled() || Allied(u->allyTeam, MyAlly()) || (S().UnitLosStatus(*u, MyAlly()) & barsim::LOS_INLOS) != 0) return u->buildProgress;
	return -1.0f;
}

// ---- the map ----

int AIH_IMPL(Map_getWidth)(int /*skirmishAIId*/) { return S().GetMap().mapx; }
int AIH_IMPL(Map_getHeight)(int /*skirmishAIId*/) { return S().GetMap().mapy; }

// CAICallback::GetHeightMap: readMap->GetCenterHeightMapSynced, mapx * mapy
int AIH_IMPL(Map_getHeightMap)(int /*skirmishAIId*/, float* heights, int heights_sizeMax) {
	const std::vector<float>& c = S().GetMap().center;
	const int size = int(c.size());
	if (heights == nullptr) return size;
	const int n = std::min(size, heights_sizeMax);   // Recoil answers how many it wrote
	std::copy(c.begin(), c.begin() + std::max(0, n), heights);
	return n;
}

// CAICallback::GetCornersHeightMap: GetCornerHeightMapSynced, (mapx+1) * (mapy+1)
int AIH_IMPL(Map_getCornersHeightMap)(int /*skirmishAIId*/, float* cornerHeights, int cornerHeights_sizeMax) {
	const std::vector<float>& c = S().GetMap().corner;
	const int size = int(c.size());
	if (cornerHeights == nullptr) return size;
	const int n = std::min(size, cornerHeights_sizeMax);   // Recoil answers how many it wrote
	std::copy(c.begin(), c.begin() + std::max(0, n), cornerHeights);
	return n;
}

// CAICallback::GetSlopeMap: readMap->GetSlopeMapSynced(), hmapx * hmapy
int AIH_IMPL(Map_getSlopeMap)(int /*skirmishAIId*/, float* slopes, int slopes_sizeMax) {
	const std::vector<float>& c = S().GetMap().slope;
	const int size = int(c.size());
	if (slopes == nullptr) return size;
	const int n = std::min(size, slopes_sizeMax);
	std::copy(c.begin(), c.begin() + std::max(0, n), slopes);
	return n;
}
// CGround::GetHeightReal
float AIH_IMPL(Map_getElevationAt)(int /*skirmishAIId*/, float x, float z) { return S().GetMap().HeightReal(x, z); }
// mapInfo->water.damage (the Game table's waterDamage)
float AIH_IMPL(Map_getWaterDamage)(int /*skirmishAIId*/) { return GameNum("waterDamage"); }
// CTeam::GetSideName: the start script's side, as the match set it up (lower case)
const char* AIH_IMPL(Game_getTeamSide)(int /*skirmishAIId*/, int otherTeamId) {
	const auto it = L().Config().teamSides.find(otherTeamId);
	return it == L().Config().teamSides.end() ? nullptr : aih::Intern(it->second);
}

// teams 0..ActiveTeams-1 that are (not) in the AI's ally team (teamHandler.AlliedTeams)
namespace {
int Teams(int* ids, int max, bool allied) {
	int a = 0;
	const int n = int(S().TeamIds().size());
	for (int i = 0; i < n; ++i) {
		if ((S().AllyTeamOf(i) == MyAlly()) != allied) continue;
		if (ids != nullptr) { if (a >= max) break; ids[a] = i; }
		++a;
	}
	return a;
}
}  // namespace
int AIH_IMPL(getEnemyTeams)(int /*skirmishAIId*/, int* teamIds, int teamIds_sizeMax) { return Teams(teamIds, teamIds_sizeMax, false); }

// CAICallback::GetFeatures: the active features in the ally team's sight
// (CFeature::IsInLosForAllyTeam), by ascending id here (Recoil: its active set's order)
int AIH_IMPL(getFeatures)(int /*skirmishAIId*/, int* featureIds, int featureIds_sizeMax) {
	int a = 0;
	for (const int id : S().FeatureIds()) {
		if (a >= featureIds_sizeMax && !L().CheatsEnabled()) break;
		const barsim::Feature* f = S().GetFeature(id);
		if (f == nullptr) continue;
		if (!L().CheatsEnabled() && !S().IsPosInLos(f->pos, MyAlly())) continue;   // (alwaysVisible features: not kept by the Sim)
		if (featureIds != nullptr) { if (a >= featureIds_sizeMax) break; featureIds[a] = id; }
		++a;
	}
	return a;
}

// GET_SENSOR_MAP: the ally team's count map of one sensor (CLosHandler), as ints
namespace {
int SensorMap(int type, int* values, int max) {
	const barsim::LosHandler& los = S().Los();
	if (!los.enabled) return 0;
	const barsim::ILosType& t = los.types[size_t(type)];
	const int real = t.sizeX * t.sizeY;
	if (values == nullptr) return real;
	const int ally = MyAlly();
	if (ally < 0 || size_t(ally) >= t.losMaps.size()) return 0;
	const std::vector<uint16_t>& m = t.losMaps[size_t(ally)].GetLosMap();
	const int n = std::min(real, std::min(max, int(m.size())));
	for (int i = 0; i < n; ++i) values[i] = m[size_t(i)];
	return n;
}
}  // namespace
int AIH_IMPL(Map_getLosMap)(int /*skirmishAIId*/, int* losValues, int losValues_sizeMax) { return SensorMap(barsim::ILosType::LOS_TYPE_LOS, losValues, losValues_sizeMax); }
int AIH_IMPL(Map_getAirLosMap)(int /*skirmishAIId*/, int* airLosValues, int airLosValues_sizeMax) { return SensorMap(barsim::ILosType::LOS_TYPE_AIRLOS, airLosValues, airLosValues_sizeMax); }
int AIH_IMPL(Map_getRadarMap)(int /*skirmishAIId*/, int* radarValues, int radarValues_sizeMax) { return SensorMap(barsim::ILosType::LOS_TYPE_RADAR, radarValues, radarValues_sizeMax); }
int AIH_IMPL(Map_getSonarMap)(int /*skirmishAIId*/, int* sonarValues, int sonarValues_sizeMax) { return SensorMap(barsim::ILosType::LOS_TYPE_SONAR, sonarValues, sonarValues_sizeMax); }
int AIH_IMPL(Map_getSeismicMap)(int /*skirmishAIId*/, int* seismicValues, int seismicValues_sizeMax) { return SensorMap(barsim::ILosType::LOS_TYPE_SEISMIC, seismicValues, seismicValues_sizeMax); }
int AIH_IMPL(Map_getJammerMap)(int /*skirmishAIId*/, int* jammerValues, int jammerValues_sizeMax) { return SensorMap(barsim::ILosType::LOS_TYPE_JAMMER, jammerValues, jammerValues_sizeMax); }
int AIH_IMPL(Map_getSonarJammerMap)(int /*skirmishAIId*/, int* sonarJammerValues, int sonarJammerValues_sizeMax) {
	return SensorMap(barsim::ILosType::LOS_TYPE_SONAR_JAMMER, sonarJammerValues, sonarJammerValues_sizeMax);
}

// the metal map's bytes (CMetalMap: amount = byte * maxMetal)
int AIH_IMPL(Map_getResourceMapRaw)(int /*skirmishAIId*/, int resourceId, short* resources, int resources_sizeMax) {
	if (resourceId != 0) return 0;
	const barsim::MetalMap& mm = S().GetMetalMap();
	const int real = mm.GetSizeX() * mm.GetSizeZ();
	if (resources == nullptr || real <= 0) return real;
	const std::vector<float>& d = mm.DistributionMap();
	const float scale = mm.HasMetalScale() ? mm.MetalScale() : 1.0f;
	const int n = std::min(real, std::min(resources_sizeMax, int(d.size())));
	for (int i = 0; i < n; ++i) resources[i] = short(std::lround(d[size_t(i)] / scale));
	return n;
}
float AIH_IMPL(Map_getMaxResource)(int /*skirmishAIId*/, int resourceId) {
	const barsim::MetalMap& mm = S().GetMetalMap();
	return resourceId == 0 ? (mm.HasMetalScale() ? mm.MetalScale() : 0.0f) : -1.0f;
}
float AIH_IMPL(Map_getExtractorRadius)(int /*skirmishAIId*/, int resourceId) { return resourceId == 0 ? GameNum("extractorRadius") : -1.0f; }
float AIH_IMPL(Map_getMinWind)(int /*skirmishAIId*/) { return GameNum("windMin"); }
float AIH_IMPL(Map_getMaxWind)(int /*skirmishAIId*/) { return GameNum("windMax"); }
float AIH_IMPL(Map_getTidalStrength)(int /*skirmishAIId*/) { return GameNum("tidal"); }
int AIH_IMPL(Mod_getLosMipLevel)(int /*skirmishAIId*/) { return S().Los().config.losMipLevel; }
int AIH_IMPL(Mod_getAirMipLevel)(int /*skirmishAIId*/) { return S().Los().config.airMipLevel; }
int AIH_IMPL(Mod_getRadarMipLevel)(int /*skirmishAIId*/) { return S().Los().config.radarMipLevel; }
float AIH_IMPL(Team_getRulesParamFloat)(int /*skirmishAIId*/, int /*teamId*/, const char* /*teamRulesParamName*/, float defaultValue) { return defaultValue; }
const char* AIH_IMPL(Team_getRulesParamString)(int /*skirmishAIId*/, int /*teamId*/, const char* /*teamRulesParamName*/, const char* defaultValue) { return defaultValue; }
float AIH_IMPL(Unit_getRulesParamFloat)(int /*skirmishAIId*/, int /*unitId*/, const char* /*unitRulesParamName*/, float defaultValue) { return defaultValue; }
const char* AIH_IMPL(Unit_getRulesParamString)(int /*skirmishAIId*/, int /*unitId*/, const char* /*unitRulesParamName*/, const char* defaultValue) { return defaultValue; }

// CAICallback::CanBuildAt: Pos2BuildPos, then TestUnitBuildSquare, unsynced (gap:
// Recoil's test hides from the AI what its ally team cannot see; the Sim's has no ally team)
bool AIH_IMPL(Map_isPossibleToBuildAt)(int /*skirmishAIId*/, int unitDefId, float* pos_posF3, int facing) {
	if (pos_posF3 == nullptr) return false;
	const barsim::Vec3 bp = S().Pos2BuildPos(unitDefId, pos_posF3[0], pos_posF3[2], facing);
	return S().TestUnitBuildSquare(unitDefId, bp, facing, nullptr, false) != barsim::BUILDSQUARE_BLOCKED;
}
float AIH_IMPL(Map_getCurWind)(int /*skirmishAIId*/) { return S().Env().curWindStrength; }   // envResHandler.GetCurrentWindStrength
float AIH_IMPL(Economy_getPull)(int /*skirmishAIId*/, int resourceId) { return Pick(MyTeamState().resPrevPull, resourceId); }
float AIH_IMPL(Economy_getReceived)(int /*skirmishAIId*/, int resourceId) { return Pick(MyTeamState().resPrevReceived, resourceId); }
// CAICallback::IsUnitParalyzed: in sight, CUnit::IsStunned
bool AIH_IMPL(Unit_isParalyzed)(int /*skirmishAIId*/, int unitId) {
	const barsim::Unit* u = InSensor(unitId, barsim::LOS_INLOS);
	return u != nullptr && u->stunned;
}

// ---- cheats (CAICheats) ----

bool AIH_IMPL(Cheats_isEnabled)(int /*skirmishAIId*/) { return L().CheatsEnabled(); }
bool AIH_IMPL(Cheats_setEnabled)(int /*skirmishAIId*/, bool enable) {
	L().SetCheatsEnabled(enable);
	return L().CheatsEnabled() == enable;
}

}  // namespace aih_impl
