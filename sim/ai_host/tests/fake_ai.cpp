// Command Engine, Skirmish AI host (GPL v2 or later).
//
// A Skirmish AI library for the host's own tests: it exports Recoil's three
// entry points and does a fixed, small thing with the interface, so a test
// can see every hop (process, callbacks with arrays and strings, events,
// a command with a ret_ field) without BARb.
//
//   EVENT_INIT          reads its team, the frame, an option and the height map size
//   EVENT_UNIT_CREATED  remembers the unit
//   EVENT_UPDATE        on frame 1: orders every remembered unit to move to
//                       (option "goal_x", 0, 100) with COMMAND_UNIT_MOVE and logs
//                       what getTeamUnits and Unit_getPos answered
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ExternalAI/Interface/AISCommands.h"
#include "ExternalAI/Interface/AISEvents.h"
#include "ExternalAI/Interface/SSkirmishAICallback.h"
#include "System/ExportDefines.h"

namespace {
const SSkirmishAICallback* g_cb = nullptr;
int g_id = -1;
std::vector<int> g_units;
float g_goalX = 300.0f;

void Log(const std::string& s) { g_cb->Log_log(g_id, s.c_str()); }
}  // namespace

extern "C" {

EXPORT(int) init(int skirmishAIId, const struct SSkirmishAICallback* callback) {
	g_cb = callback;
	g_id = skirmishAIId;
	return 0;
}

EXPORT(int) release(int /*skirmishAIId*/) { return 0; }

EXPORT(int) handleEvent(int skirmishAIId, int topic, const void* data) {
	switch (topic) {
	case EVENT_INIT: {
		const char* gx = g_cb->SkirmishAI_OptionValues_getValueByKey(skirmishAIId, "goal_x");
		if (gx != nullptr) g_goalX = float(std::atof(gx));
		const int heights = g_cb->Map_getHeightMap(skirmishAIId, nullptr, 0);
		Log("init team " + std::to_string(g_cb->SkirmishAI_getTeamId(skirmishAIId)) + " frame " +
		    std::to_string(g_cb->Game_getCurrentFrame(skirmishAIId)) + " heights " + std::to_string(heights));
		return 0;
	}
	case EVENT_UNIT_CREATED:
		g_units.push_back(static_cast<const SUnitCreatedEvent*>(data)->unit);
		return 0;
	case EVENT_UPDATE: {
		if (static_cast<const SUpdateEvent*>(data)->frame != 1) return 0;
		const int n = g_cb->getTeamUnits(skirmishAIId, nullptr, 1 << 20);
		std::vector<int> ids(size_t(n > 0 ? n : 0));
		g_cb->getTeamUnits(skirmishAIId, ids.data(), int(ids.size()));
		for (const int id : g_units) {
			float pos[3] = {-1.0f, -1.0f, -1.0f};
			g_cb->Unit_getPos(skirmishAIId, id, pos);
			float to[3] = {g_goalX, 0.0f, 100.0f};
			SMoveUnitCommand move;
			move.unitId = id;
			move.groupId = -1;
			move.options = 0;
			move.timeOut = 0x7fffffff;
			move.toPos_posF3 = to;
			const int ret = g_cb->Engine_handleCommand(skirmishAIId, COMMAND_TO_ID_ENGINE, -1, COMMAND_UNIT_MOVE, &move);
			Log("unit " + std::to_string(id) + " at " + std::to_string(int(pos[0])) + "," + std::to_string(int(pos[2])) +
			    " of " + std::to_string(n) + " move " + std::to_string(ret));
		}
		SSendResourcesCommand share;
		share.resourceId = 0;
		share.amount = 5.0f;
		share.receivingTeamId = 1;
		share.ret_isExecuted = false;
		const int ret = g_cb->Engine_handleCommand(skirmishAIId, COMMAND_TO_ID_ENGINE, -1, COMMAND_SEND_RESOURCES, &share);
		Log("share " + std::to_string(ret) + " " + (share.ret_isExecuted ? "done" : "refused"));
		return 0;
	}
	default:
		return 0;
	}
}

}  // extern "C"
