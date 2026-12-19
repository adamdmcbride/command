// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// barsim_run's line-of-sight side: the scenario's "los" key switches the
// Sim's line of sight on (mod rules and unit sensor values from the file
// "sensorDefs" names), and every trace line gets the rows the oracle widget
// records for it (sim/oracle/barsim_oracle.lua, losRows):
//   "la" (first line): the ally teams the rows are for
//   "lu": [unit index, cloaked, position error vector x y z, losStatus per ally team]
//   "lr": radar error size per ally team
//   "lg": [ally team, hex digits] when that ally team's sample grid changed
//         (bits: 1 LOS, 2 air LOS, 4 radar, 8 jammed; at ground height)
//   "le": [type, unit id, ally team] per enter / leave / cloak / seismic event
// "los": true | {"grid": [x0, z0, x1, z1, step], "allyTeams": [..],
//   "allyTeamCount": n, "mip": [los, air, radar], "globalLos": [ally team, ..]}
#pragma once

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/json.h"
#include "barsim/data_file.h"
#include "barsim/sim.h"

namespace barsim {

struct LosTrace {
	bool on = false;
	bool first = true;
	std::vector<int> allyTeams;
	bool hasGrid = false;
	float gx0 = 0, gz0 = 0, gx1 = 0, gz1 = 0, gstep = 1;
	std::map<int, std::string> gridLast;
};

inline bool LosSetup(const Json& scenario, const std::string& sensorDefsPath, Sim& sim, LosTrace& lt, std::string& error) {
	const Json& spec = scenario["los"];
	if (spec.IsNull() || (spec.type == Json::Type::Bool && !spec.boolean)) return true;
	LosConfig config;
	// BAR's modrules.lua, unless the sensor definitions file says otherwise
	config.losMipLevel = 3;
	config.airMipLevel = 4;
	config.radarMipLevel = 3;
	if (!sensorDefsPath.empty()) {
		std::string text;
		if (!barsim::ReadDataFile(sensorDefsPath, text)) { error = "los: cannot read " + sensorDefsPath; return false; }
		Json root;
		if (!Json::Parse(text, root, error)) return false;
		const Json& rules = root["modRules"];
		if (rules.IsObject()) {
			config.losMipLevel = rules.Int("losMipLevel", config.losMipLevel);
			config.airMipLevel = rules.Int("airMipLevel", config.airMipLevel);
			config.radarMipLevel = rules.Int("radarMipLevel", config.radarMipLevel);
			config.requireSonarUnderWater = rules.Bool("requireSonarUnderWater", true);
			config.alwaysVisibleOverridesCloaked = rules.Bool("alwaysVisibleOverridesCloaked", false);
			config.decloakRequiresLineOfSight = rules.Bool("decloakRequiresLineOfSight", false);
			config.separateJammers = rules.Bool("separateJammers", true);
		}
		if (!sim.LoadSensorDefsJsonText(text, error)) return false;
	}
	int count = 0;
	for (const Json& pair : scenario["allyTeams"].array) {
		if (pair.array.size() == 2) count = std::max(count, int(pair.array[1].number) + 1);
	}
	if (spec.IsObject()) {
		const Json& mip = spec["mip"];
		if (mip.IsArray() && mip.array.size() == 3) {
			config.losMipLevel = int(mip.array[0].number);
			config.airMipLevel = int(mip.array[1].number);
			config.radarMipLevel = int(mip.array[2].number);
		}
		count = std::max(count, spec.Int("allyTeamCount", 0));
		for (const Json& at : spec["allyTeams"].array) {
			lt.allyTeams.push_back(int(at.number));
			count = std::max(count, int(at.number) + 1);
		}
		const Json& grid = spec["grid"];
		if (grid.IsArray() && grid.array.size() == 5 && grid.array[4].number > 0) {
			lt.hasGrid = true;
			lt.gx0 = float(grid.array[0].number); lt.gz0 = float(grid.array[1].number);
			lt.gx1 = float(grid.array[2].number); lt.gz1 = float(grid.array[3].number);
			lt.gstep = float(grid.array[4].number);
		}
	}
	config.numAllyTeams = std::max(count, 1);
	if (!sim.EnableLos(config)) { error = "los: could not switch line of sight on"; return false; }
	if (spec.IsObject()) {
		for (const Json& at : spec["globalLos"].array) sim.SetGlobalLos(int(at.number), true);
	}
	if (lt.allyTeams.empty()) {
		for (int at = 0; at < config.numAllyTeams; ++at) lt.allyTeams.push_back(at);
	}
	lt.on = true;
	return true;
}

inline void LosWriteRows(std::FILE* out, Sim& sim, LosTrace& lt, const std::vector<int>& unitIdOfIndex) {
	if (!lt.on) return;
	if (lt.first) {
		lt.first = false;
		std::fprintf(out, ",\"la\":[");
		for (size_t i = 0; i < lt.allyTeams.size(); ++i) std::fprintf(out, "%s%d", i ? "," : "", lt.allyTeams[i]);
		std::fprintf(out, "]");
	}
	std::fprintf(out, ",\"lu\":[");
	bool firstRow = true;
	for (size_t index = 0; index < unitIdOfIndex.size(); ++index) {
		const Unit* u = sim.GetUnit(unitIdOfIndex[index]);
		if (u == nullptr) continue;
		std::fprintf(out, "%s[%d,%d,%.9g,%.9g,%.9g", firstRow ? "" : ",", int(index), int(u->los.isCloaked), double(u->posErrorVector.x),
		             double(u->posErrorVector.y), double(u->posErrorVector.z));
		// (Spring.GetUnitLosState(unit, allyTeam, true) for a handle with full read)
		for (const int at : lt.allyTeams) std::fprintf(out, ",%u", sim.UnitLosStatus(*u, at));
		std::fprintf(out, "]");
		firstRow = false;
	}
	std::fprintf(out, "],\"lr\":[");
	for (size_t i = 0; i < lt.allyTeams.size(); ++i) std::fprintf(out, "%s%.9g", i ? "," : "", double(sim.GetAllyTeamRadarErrorSize(lt.allyTeams[i])));
	std::fprintf(out, "]");
	if (lt.hasGrid) {
		std::string rows;
		for (const int at : lt.allyTeams) {
			std::string digits;
			for (float z = lt.gz0; z <= lt.gz1; z += lt.gstep) {
				for (float x = lt.gx0; x <= lt.gx1; x += lt.gstep) {
					const Vec3 pos(x, sim.GetMap().HeightReal(x, z), z);
					const int bits = int(sim.IsPosInLos(pos, at)) + 2 * int(sim.IsPosInAirLos(pos, at)) + 4 * int(sim.IsPosInRadar(pos, at))
					                 + 8 * int(sim.IsPosInJammer(pos, at));
					digits += "0123456789abcdef"[bits];
				}
			}
			auto it = lt.gridLast.find(at);
			if (it == lt.gridLast.end() || it->second != digits) {
				lt.gridLast[at] = digits;
				rows += (rows.empty() ? "[" : ",[") + std::to_string(at) + ",\"" + digits + "\"]";
			}
		}
		if (!rows.empty()) std::fprintf(out, ",\"lg\":[%s]", rows.c_str());
	}
	const std::vector<LosEvent> events = sim.TakeLosEvents();
	if (!events.empty()) {
		std::fprintf(out, ",\"le\":[");
		for (size_t i = 0; i < events.size(); ++i) std::fprintf(out, "%s[%d,%d,%d]", i ? "," : "", int(events[i].type), events[i].unit, events[i].allyTeam);
		std::fprintf(out, "]");
	}
}

}  // namespace barsim
