// Command Engine, Skirmish AI host (GPL v2 or later).
//
//   barsim_ai_probe HOST LIBRARY AI_DATA_DIR [GAME_VFS_ROOT] [FRAMES] [LUA_CONSTANTS_JSON]
//
// Runs one native AI on a tiny flat match (one unit of a made-up definition)
// for FRAMES frames (default 30) and prints which callback entries it called
// and how often, stubs marked: the first measure of what an AI needs
// (architecture doc 4.3, "tracing stub"). Not a match: the AI sees none of
// BAR's definitions here, so it may give up early; what it asked until then
// is the answer.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ai_host/ai_events.h"
#include "ai_host/ai_link.h"
#include "barsim/sim.h"

namespace {
const char* kDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}
  ],
  "unitDefs": [
    {"id": 1, "name": "armcom", "health": 3000, "speed": 37, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "turnInPlace": true, "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 2000}
  ]
})";
}  // namespace

const char* AihEntryName(int index);   // link/ai_link.cpp

int main(int argc, char** argv) {
	if (argc < 4) {
		std::fprintf(stderr, "usage: barsim_ai_probe HOST LIBRARY AI_DATA_DIR [GAME_VFS_ROOT] [FRAMES]\n");
		return 2;
	}
	const int frames = argc > 5 ? std::atoi(argv[5]) : 30;
	barsim::Sim sim;
	barsim::DefTable defs;
	std::string error;
	if (!defs.LoadJsonText(kDefs, error) || !sim.Init(barsim::Map::Flat(128, 128, 20.0f), defs, error)) {
		std::fprintf(stderr, "sim: %s\n", error.c_str());
		return 1;
	}
	sim.AddTeam(0);
	sim.AddTeam(1);
	sim.SetAllyTeam(1, 1);
	const int com = sim.CreateUnit(1, 0, 500.0f, 500.0f, 0, &error);

	aih::AiLinkConfig cfg;
	cfg.hostExecutable = argv[1];
	cfg.library = argv[2];
	cfg.dataDir = argv[3];
	if (argc > 4) cfg.vfsRoots.push_back(argv[4]);
	if (argc > 6) {
		cfg.gameConstants = argv[6];
		cfg.luaDefsDir = std::string(argv[6]).substr(0, std::string(argv[6]).find_last_of('/'));
	}
	cfg.writeDir = std::string(std::getenv("HOME") != nullptr ? std::getenv("HOME") : "/tmp") + "/ai-write";
	cfg.team = 0;
	cfg.info = {{"shortName", "BARb"}, {"version", "stable"}, {"name", "BARbarIAn"}, {"interfaceShortName", "C"}, {"interfaceVersion", "0.1"}};
	cfg.options = {{"random_seed", "1"}, {"profile", "dev"}, {"game_config", "true"}};
	aih::AiLink link(sim, cfg);
	aih::AiEvents events(sim);
	const bool started = link.Start();
	std::printf("started: %s%s\n", started ? "yes" : "no ", started ? "" : link.Error().c_str());
	if (started) {
		events.Add(&link);
		if (com >= 0) { events.UnitCreated(*sim.GetUnit(com), -1); events.UnitFinished(*sim.GetUnit(com)); }
		for (int f = 0; f < frames && link.Running(); ++f) {
			sim.Step();
			events.Update(sim.Frame());
			for (const aih::AiNetPacket& p : link.TakePackets()) {
				std::printf("frame %d packet kind %d unit %d cmd %d params %zu\n", sim.Frame(), int(p.kind), p.unitId, p.cmdId, p.params.size());
			}
		}
		std::printf("ran to frame %d, AI %s\n", sim.Frame(), link.Running() ? "running" : ("stopped: " + link.Error()).c_str());
	}
	const std::vector<uint64_t>& calls = link.Calls();
	const std::vector<uint64_t>& stubs = link.Stubs().Counts();
	int used = 0, stubbed = 0;
	for (size_t i = 0; i < calls.size(); ++i) {
		if (calls[i] == 0) continue;
		++used;
		if (stubs[i] != 0) ++stubbed;
		std::printf("%s\t%llu\t%s\n", AihEntryName(int(i)), static_cast<unsigned long long>(calls[i]), stubs[i] != 0 ? "stub" : "implemented");
	}
	std::printf("entries called: %d, of them stubs: %d\n", used, stubbed);
	if (link.Running()) link.Stop(0);
	return 0;
}
