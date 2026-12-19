// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// barsim_run's aircraft rows: "av" (scenario key "air") and the smoothed height
// mesh ("smoothMesh"), as the oracle widget writes them (airRows,
// dumpSmoothMesh in sim/oracle/barsim_oracle.lua).
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "barsim/json.h"
#include "barsim/sim.h"

namespace barsim {

// smoothMesh {"frames": [...], "offset": [x, z]}: after the step of frame f,
// <trace path's directory>/native_smoothmesh_<f + 1>.f32 (the oracle reads
// frame f's result at the start of the next)
inline void AirDumpSmoothMesh(const Sim& sim, const Json& scenario, const std::string& outPath, int f) {
	if (!scenario.Has("smoothMesh")) return;
	const Json& spec = scenario["smoothMesh"];
	for (const Json& want : spec["frames"].array) {
		if (int(want.number) != f + 1) continue;
		const size_t slash = outPath.find_last_of('/');
		const std::string path = (slash == std::string::npos ? std::string() : outPath.substr(0, slash + 1)) + "native_smoothmesh_" + std::to_string(f + 1) + ".f32";
		std::FILE* out = std::fopen(path.c_str(), "wb");
		if (out == nullptr) return;
		const std::vector<Json>& off = spec["offset"].array;
		const float ox = off.size() >= 2 ? float(off[0].number) : 0.0f, oz = off.size() >= 2 ? float(off[1].number) : 0.0f;
		const Map& m = sim.GetMap();
		for (float z = oz; z <= m.MaxZ(); z += 16.0f) {
			for (float x = ox; x <= m.MaxX(); x += 16.0f) {
				const float h = sim.SmoothMesh().GetHeight(x, z);
				std::fwrite(&h, sizeof h, 1, out);
			}
		}
		std::fclose(out);
	}
}

// aircraft the Sim cannot fly yet: "unsupportedDefs" of the trace
inline bool AirUnsupported(const UnitDef&) { return false; }

// "av": a row per aircraft (see airRows in the oracle widget)
inline void AirWriteRows(std::FILE* out, const Sim& sim, const std::vector<int>& units, const std::vector<int>& created) {
	std::string rows;
	char buf[900];
	const auto row = [&](int key, int id) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr || !u->isAir) return;
		const AirMover& a = u->air;
		const Vec3 mid = sim.GetUnitMidPos(u->id);
		const double S = 1048576.0, V = 1024.0;
		std::snprintf(buf, sizeof buf,
		              "%s[%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d]",
		              rows.empty() ? "" : ",", key, int(a.aircraftState), double(a.wantedHeight), double(a.currentBank) * S, double(a.currentPitch) * S,
		              double(u->pos.x), double(u->pos.y), double(u->pos.z), double(u->speed.x) * V, double(u->speed.y) * V, double(u->speed.z) * V,
		              double(u->frontdir.x) * S, double(u->frontdir.y) * S, double(u->frontdir.z) * S, double(u->updir.x) * S, double(u->updir.y) * S,
		              double(u->updir.z) * S, double(u->rightdir.x) * S, double(u->rightdir.y) * S, double(u->rightdir.z) * S,
		              double(mid.x), double(mid.y), double(mid.z), double(u->mover.goalPos.x), double(u->mover.goalPos.y), double(u->mover.goalPos.z),
		              int(u->queue.size()));
		rows += buf;
	};
	for (size_t i = 0; i < units.size(); ++i) row(int(i), units[i]);
	for (size_t k = 0; k < created.size(); ++k) row(1000 + int(k), created[k]);
	if (!rows.empty()) std::fprintf(out, ",\"av\":[%s]", rows.c_str());
}

// "tr": who carries whom (see transportRows in the oracle widget)
inline void TransportWriteRows(std::FILE* out, const Sim& sim, const std::vector<int>& units, const std::vector<int>& created) {
	std::string rows;
	const auto row = [&](int key, int id) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr) return;
		rows += (rows.empty() ? "[" : ",[") + std::to_string(key) + "," + std::to_string(u->tr.transporterId);
		if (u->def->IsTransportUnit()) {
			for (const TransportedUnit& tu : u->tr.transported) rows += "," + std::to_string(tu.unitId);
		}
		rows += "]";
	};
	for (size_t i = 0; i < units.size(); ++i) row(int(i), units[i]);
	for (size_t k = 0; k < created.size(); ++k) row(1000 + int(k), created[k]);
	if (!rows.empty()) std::fprintf(out, ",\"tr\":[%s]", rows.c_str());
}

}  // namespace barsim
