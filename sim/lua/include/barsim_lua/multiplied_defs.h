// BAR native simulation: definitions for a match with BAR's multiplier mod
// options. Follows Recoil's rules (GPL v2 or later).
//
// BAR's multipliers (multiplier_maxvelocity, multiplier_weapondamage, ... in
// modoptions.lua) change the raw unit and weapon tables in its own Lua
// (gamedata/alldefs_post.lua), before Recoil turns them into UnitDefs and
// WeaponDefs. This runs that Lua natively (LuaHost::RunDefsParser, the same
// float Lua as Recoil's), resolves what the multipliers touch the way Recoil's
// UnitDef / WeaponDef constructors do, and writes the shared definition files
// with those values, by definition name. Everything a multiplier does not
// touch stays as it is in the base files.
//
// The base files must be what the same Lua gives without the multipliers: the
// resolver checks that first, field by field (a mismatch is reported and the
// call fails), so a multiplied match never mixes rules.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "barsim/json.h"

namespace barsim::lua {

struct MultipliedDefsSpec {
	std::string vfsDir;                 // the unpacked archives (HostConfig::vfsDir)
	// the definitions the multipliers apply to: defs.json, combat_defs.json,
	// sensor_defs.json in dataDir, lua_unitdefs.json, lua_weapondefs.json and
	// lua_constants.json in luaDir
	std::string dataDir;
	std::string luaDir;
	// the mod options the base files were made with (a variant's: Legion,
	// Raptors, ...; empty for BAR's own) and the match's, which add multipliers
	std::map<std::string, std::string> baseModOptions;
	std::map<std::string, std::string> modOptions;
	// where the patched files go: defs.json, combat_defs.json,
	// sensor_defs.json, lua/lua_unitdefs.json, lua/lua_weapondefs.json
	std::string outDir;
	// Optional: Recoil's own answers to the AI interface's definition entries
	// for the base definitions (sim/ai_host's BarsimDefExport, the file a native
	// AI such as BARb reads first). Given, it is patched the same way and written
	// as outDir/ai_def_export.json: every entry a multiplier reaches (sensor
	// ranges, speeds, build power, storage and income, weapon range, speed,
	// damage per armor type, shields, custom params), each checked against the
	// resolved base value first.
	std::string aiDefExport;
};

struct MultipliedDefsReport {
	int changedFields = 0;              // values written that differ from the base files
	int checkedFields = 0;              // base values the resolver reproduced
	std::vector<std::string> mismatches;   // "file def field: resolved vs base" (the self-check)
	std::vector<std::string> changes;   // "file def field: base -> new" (all of them)
};

// The mod options BAR reads as multipliers (modoptions.lua), with the range its
// menu allows. A match whose multipliers are all 1 needs nothing of this.
struct MultiplierOption {
	const char* key;
	float min, max;
};
const std::vector<MultiplierOption>& MultiplierOptions();
bool HasMultipliers(const std::map<std::string, std::string>& modOptions);

// Writes the patched files to spec.outDir (it must exist; lua/ is made).
// False with a reason when BAR's Lua fails, a file is missing or the base files
// are not what the Lua gives without the multipliers (report.mismatches).
bool MakeMultipliedDefs(const MultipliedDefsSpec& spec, MultipliedDefsReport& report, std::string& error);

// The parser's raw tables, resolved field by field (tools, tests)
bool ResolveRawDefs(const Json& raw, const Json& baseCombat, Json& units, Json& weapons, std::string& error);

// JSON text: numbers as the shortest form that reads back to the same double;
// strings byte for byte (only quotes, backslashes and control bytes escaped).
std::string JsonText(const Json& v);

}  // namespace barsim::lua
