// Command Engine, Skirmish AI host (GPL v2 or later).
//
// Engine_handleCommand on the match's side: Recoil 2026.06.08's
// skirmishAiCallback_Engine_handleCommand (SSkirmishAICallbackImpl.cpp),
// AISCommands.cpp's newCommand and CAICallback's GiveOrder, SendResources,
// SendUnits and SendStartPos. An order never touches the Sim here: it becomes
// the packet Recoil sends (AiNetPacket), and the match applies it before the
// next frame like a recorded one. Path, Lua, cheat, figure and debug drawing
// topics answer as Recoil does without them, and are counted (Unsupported()).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "ai_host/ai_link.h"
#include "barsim/sim.h"

#include "ExternalAI/Interface/AISCommands.h"

namespace aih_link {

namespace {

// Recoil's command ids (Sim/Units/CommandAI/Command.h), as they go on the wire
constexpr int R_CMD_STOP = 0, R_CMD_WAIT = 5, R_CMD_TIMEWAIT = 6, R_CMD_DEATHWAIT = 7, R_CMD_SQUADWAIT = 8,
	R_CMD_GATHERWAIT = 9, R_CMD_MOVE = 10, R_CMD_PATROL = 15, R_CMD_FIGHT = 16, R_CMD_ATTACK = 20, R_CMD_GUARD = 25,
	R_CMD_GROUPADD = 36, R_CMD_GROUPCLEAR = 37, R_CMD_REPAIR = 40, R_CMD_FIRE_STATE = 45, R_CMD_MOVE_STATE = 50,
	R_CMD_SETBASE = 55, R_CMD_SELFD = 65, R_CMD_LOAD_UNITS = 75, R_CMD_LOAD_ONTO = 76, R_CMD_UNLOAD_UNITS = 80,
	R_CMD_UNLOAD_UNIT = 81, R_CMD_ONOFF = 85, R_CMD_RECLAIM = 90, R_CMD_CLOAK = 95, R_CMD_STOCKPILE = 100,
	R_CMD_MANUALFIRE = 105, R_CMD_RESTORE = 110, R_CMD_REPEAT = 115, R_CMD_TRAJECTORY = 120, R_CMD_RESURRECT = 125,
	R_CMD_CAPTURE = 130, R_CMD_AUTOREPAIRLEVEL = 135, R_CMD_IDLEMODE = 145;
// CUnitHandler::MaxUnits() with Recoil's defaults; a feature id goes in an
// order as this plus the id (CMD_RECLAIM of a feature)
constexpr int kRecoilMaxUnits = 32000;

std::map<int, uint64_t>& UnsupportedTopics() {
	static std::map<int, uint64_t> counts;
	return counts;
}

// Recoil's Command, as far as the wire carries it
struct WireCommand {
	int id = 0;
	uint8_t options = 0;
	int timeOut = 0x7fffffff;
	std::vector<float> params;
	WireCommand() = default;
	WireCommand(int i, short opts) : id(i), options(uint8_t(opts)) {}
	WireCommand(int i, short opts, float p) : id(i), options(uint8_t(opts)) { params.push_back(p); }
	void PushPos(const float* p) { if (p == nullptr) return; params.push_back(p[0]); params.push_back(p[1]); params.push_back(p[2]); }
	void PushParam(float p) { params.push_back(p); }
};

template <typename C> void Common(const C* cmd, WireCommand& c) { c.timeOut = cmd->timeOut; }

// AISCommands.cpp newCommand, case for case
bool NewCommand(void* data, int topic, WireCommand& c) {
	switch (topic) {
	case COMMAND_UNIT_BUILD: {
		auto* cmd = static_cast<SBuildUnitCommand*>(data);
		c = WireCommand(-cmd->toBuildUnitDefId, cmd->options); Common(cmd, c);
		if (cmd->buildPos_posF3 != nullptr) c.PushPos(cmd->buildPos_posF3);
		if (cmd->facing != UNIT_COMMAND_BUILD_NO_FACING) c.PushParam(float(cmd->facing));
	} break;
	case COMMAND_UNIT_STOP: { auto* cmd = static_cast<SStopUnitCommand*>(data); c = WireCommand(R_CMD_STOP, cmd->options); Common(cmd, c); } break;
	case COMMAND_UNIT_WAIT: { auto* cmd = static_cast<SWaitUnitCommand*>(data); c = WireCommand(R_CMD_WAIT, cmd->options); Common(cmd, c); } break;
	case COMMAND_UNIT_WAIT_TIME: { auto* cmd = static_cast<STimeWaitUnitCommand*>(data); c = WireCommand(R_CMD_TIMEWAIT, cmd->options, float(cmd->time)); Common(cmd, c); } break;
	case COMMAND_UNIT_WAIT_DEATH: { auto* cmd = static_cast<SDeathWaitUnitCommand*>(data); c = WireCommand(R_CMD_DEATHWAIT, cmd->options, float(cmd->toDieUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_WAIT_SQUAD: { auto* cmd = static_cast<SSquadWaitUnitCommand*>(data); c = WireCommand(R_CMD_SQUADWAIT, cmd->options, float(cmd->numUnits)); Common(cmd, c); } break;
	case COMMAND_UNIT_WAIT_GATHER: { auto* cmd = static_cast<SGatherWaitUnitCommand*>(data); c = WireCommand(R_CMD_GATHERWAIT, cmd->options); Common(cmd, c); } break;
	case COMMAND_UNIT_MOVE: { auto* cmd = static_cast<SMoveUnitCommand*>(data); c = WireCommand(R_CMD_MOVE, cmd->options); Common(cmd, c); c.PushPos(cmd->toPos_posF3); } break;
	case COMMAND_UNIT_PATROL: { auto* cmd = static_cast<SPatrolUnitCommand*>(data); c = WireCommand(R_CMD_PATROL, cmd->options); Common(cmd, c); c.PushPos(cmd->toPos_posF3); } break;
	case COMMAND_UNIT_FIGHT: { auto* cmd = static_cast<SFightUnitCommand*>(data); c = WireCommand(R_CMD_FIGHT, cmd->options); Common(cmd, c); c.PushPos(cmd->toPos_posF3); } break;
	case COMMAND_UNIT_ATTACK: { auto* cmd = static_cast<SAttackUnitCommand*>(data); c = WireCommand(R_CMD_ATTACK, cmd->options, float(cmd->toAttackUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_ATTACK_AREA: {
		auto* cmd = static_cast<SAttackAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_ATTACK, cmd->options); Common(cmd, c); c.PushPos(cmd->toAttackPos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_GUARD: { auto* cmd = static_cast<SGuardUnitCommand*>(data); c = WireCommand(R_CMD_GUARD, cmd->options, float(cmd->toGuardUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_GROUP_ADD: { auto* cmd = static_cast<SGroupAddUnitCommand*>(data); c = WireCommand(R_CMD_GROUPADD, cmd->options, float(cmd->toGroupId)); Common(cmd, c); } break;
	case COMMAND_UNIT_GROUP_CLEAR: { auto* cmd = static_cast<SGroupClearUnitCommand*>(data); c = WireCommand(R_CMD_GROUPCLEAR, cmd->options); Common(cmd, c); } break;
	case COMMAND_UNIT_REPAIR: { auto* cmd = static_cast<SRepairUnitCommand*>(data); c = WireCommand(R_CMD_REPAIR, cmd->options, float(cmd->toRepairUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_SET_FIRE_STATE: { auto* cmd = static_cast<SSetFireStateUnitCommand*>(data); c = WireCommand(R_CMD_FIRE_STATE, cmd->options, float(cmd->fireState)); Common(cmd, c); } break;
	case COMMAND_UNIT_SET_MOVE_STATE: { auto* cmd = static_cast<SSetMoveStateUnitCommand*>(data); c = WireCommand(R_CMD_MOVE_STATE, cmd->options, float(cmd->moveState)); Common(cmd, c); } break;
	case COMMAND_UNIT_SET_BASE: { auto* cmd = static_cast<SSetBaseUnitCommand*>(data); c = WireCommand(R_CMD_SETBASE, cmd->options); Common(cmd, c); c.PushPos(cmd->basePos_posF3); } break;
	case COMMAND_UNIT_SELF_DESTROY: { auto* cmd = static_cast<SSelfDestroyUnitCommand*>(data); c = WireCommand(R_CMD_SELFD, cmd->options); Common(cmd, c); } break;
	case COMMAND_UNIT_LOAD_UNITS: {
		auto* cmd = static_cast<SLoadUnitsUnitCommand*>(data);
		c = WireCommand(R_CMD_LOAD_UNITS, cmd->options); Common(cmd, c);
		for (int i = 0; i < cmd->toLoadUnitIds_size; ++i) c.PushParam(float(cmd->toLoadUnitIds[i]));
	} break;
	case COMMAND_UNIT_LOAD_UNITS_AREA: {
		auto* cmd = static_cast<SLoadUnitsAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_LOAD_UNITS, cmd->options); Common(cmd, c); c.PushPos(cmd->pos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_LOAD_ONTO: { auto* cmd = static_cast<SLoadOntoUnitCommand*>(data); c = WireCommand(R_CMD_LOAD_ONTO, cmd->options, float(cmd->transporterUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_UNLOAD_UNITS_AREA: {
		auto* cmd = static_cast<SUnloadUnitsAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_UNLOAD_UNITS, cmd->options); Common(cmd, c); c.PushPos(cmd->toPos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_UNLOAD_UNIT: {
		auto* cmd = static_cast<SUnloadUnitCommand*>(data);
		c = WireCommand(R_CMD_UNLOAD_UNIT, cmd->options); Common(cmd, c); c.PushPos(cmd->toPos_posF3); c.PushParam(float(cmd->toUnloadUnitId));
	} break;
	case COMMAND_UNIT_SET_ON_OFF: { auto* cmd = static_cast<SSetOnOffUnitCommand*>(data); c = WireCommand(R_CMD_ONOFF, cmd->options, cmd->on ? 1.0f : 0.0f); Common(cmd, c); } break;
	case COMMAND_UNIT_RECLAIM_UNIT: { auto* cmd = static_cast<SReclaimUnitUnitCommand*>(data); c = WireCommand(R_CMD_RECLAIM, cmd->options, float(cmd->toReclaimUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_RECLAIM_FEATURE: {
		auto* cmd = static_cast<SReclaimFeatureUnitCommand*>(data);
		c = WireCommand(R_CMD_RECLAIM, cmd->options, float(kRecoilMaxUnits + cmd->toReclaimFeatureId)); Common(cmd, c);
	} break;
	case COMMAND_UNIT_RECLAIM_AREA: {
		auto* cmd = static_cast<SReclaimAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_RECLAIM, cmd->options); Common(cmd, c); c.PushPos(cmd->pos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_CLOAK: { auto* cmd = static_cast<SCloakUnitCommand*>(data); c = WireCommand(R_CMD_CLOAK, cmd->options, cmd->cloak ? 1.0f : 0.0f); Common(cmd, c); } break;
	case COMMAND_UNIT_STOCKPILE: { auto* cmd = static_cast<SStockpileUnitCommand*>(data); c = WireCommand(R_CMD_STOCKPILE, cmd->options); Common(cmd, c); } break;
	case COMMAND_UNIT_D_GUN: { auto* cmd = static_cast<SDGunUnitCommand*>(data); c = WireCommand(R_CMD_MANUALFIRE, cmd->options, float(cmd->toAttackUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_D_GUN_POS: { auto* cmd = static_cast<SDGunPosUnitCommand*>(data); c = WireCommand(R_CMD_MANUALFIRE, cmd->options); Common(cmd, c); c.PushPos(cmd->pos_posF3); } break;
	case COMMAND_UNIT_RESTORE_AREA: {
		auto* cmd = static_cast<SRestoreAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_RESTORE, cmd->options); Common(cmd, c); c.PushPos(cmd->pos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_SET_REPEAT: { auto* cmd = static_cast<SSetRepeatUnitCommand*>(data); c = WireCommand(R_CMD_REPEAT, cmd->options, cmd->repeat ? 1.0f : 0.0f); Common(cmd, c); } break;
	case COMMAND_UNIT_SET_TRAJECTORY: { auto* cmd = static_cast<SSetTrajectoryUnitCommand*>(data); c = WireCommand(R_CMD_TRAJECTORY, cmd->options, float(cmd->trajectory)); Common(cmd, c); } break;
	case COMMAND_UNIT_RESURRECT: { auto* cmd = static_cast<SResurrectUnitCommand*>(data); c = WireCommand(R_CMD_RESURRECT, cmd->options, float(cmd->toResurrectFeatureId)); Common(cmd, c); } break;
	case COMMAND_UNIT_RESURRECT_AREA: {
		auto* cmd = static_cast<SResurrectAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_RESURRECT, cmd->options); Common(cmd, c); c.PushPos(cmd->pos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_CAPTURE: { auto* cmd = static_cast<SCaptureUnitCommand*>(data); c = WireCommand(R_CMD_CAPTURE, cmd->options, float(cmd->toCaptureUnitId)); Common(cmd, c); } break;
	case COMMAND_UNIT_CAPTURE_AREA: {
		auto* cmd = static_cast<SCaptureAreaUnitCommand*>(data);
		c = WireCommand(R_CMD_CAPTURE, cmd->options); Common(cmd, c); c.PushPos(cmd->pos_posF3); c.PushParam(cmd->radius);
	} break;
	case COMMAND_UNIT_SET_AUTO_REPAIR_LEVEL: { auto* cmd = static_cast<SSetAutoRepairLevelUnitCommand*>(data); c = WireCommand(R_CMD_AUTOREPAIRLEVEL, cmd->options, float(cmd->autoRepairLevel)); Common(cmd, c); } break;
	case COMMAND_UNIT_SET_IDLE_MODE: { auto* cmd = static_cast<SSetIdleModeUnitCommand*>(data); c = WireCommand(R_CMD_IDLEMODE, cmd->options, float(cmd->idleMode)); Common(cmd, c); } break;
	case COMMAND_UNIT_CUSTOM: {
		auto* cmd = static_cast<SCustomUnitCommand*>(data);
		c = WireCommand(cmd->cmdId, cmd->options); Common(cmd, c);
		for (int i = 0; i < cmd->params_size; ++i) c.PushParam(cmd->params[i]);
	} break;
	default:
		return false;
	}
	return true;
}

// CAICallback::GiveOrder: the checks, then SendAICommand
int GiveOrder(aih::AiLink& link, int unitId, const WireCommand& c, int aiCommandId) {
	if (unitId < 0 || unitId >= kRecoilMaxUnits) return -1;          // CHECK_UNITID
	const barsim::Unit* u = link.GetSim().GetUnit(unitId);
	if (u == nullptr) return -3;
	if (u->team != link.Team()) return -5;
	aih::AiNetPacket p;
	p.kind = aih::AiNetPacket::Kind::AiCommand;
	p.player = link.Config().hostPlayer;
	p.aiInstance = link.Config().skirmishAIId;
	p.team = link.Team();
	p.unitId = unitId;
	p.cmdId = c.id;
	p.aiCommandId = aiCommandId;
	p.timeOut = c.timeOut;
	p.options = c.options;
	p.params = c.params;
	link.QueuePacket(std::move(p));
	return 0;
}

bool TeamAlive(const barsim::Sim& sim, int team) {
	const barsim::Team* t = sim.GetTeam(team);
	return t != nullptr && !t->isDead;
}

int Unsupported(int topic, int answer) {
	++UnsupportedTopics()[topic];
	return answer;
}

}  // namespace

const std::map<int, uint64_t>& UnsupportedCommandTopics() { return UnsupportedTopics(); }

// AISCommands.cpp extractAICommandTopic: the AI's name of an engine order
int ExtractAICommandTopic(const barsim::Command& c) {
	const int n = c.numParams;
	switch (c.id) {
	case R_CMD_STOP: return COMMAND_UNIT_STOP;
	case R_CMD_WAIT: return COMMAND_UNIT_WAIT;
	case R_CMD_TIMEWAIT: return COMMAND_UNIT_WAIT_TIME;
	case R_CMD_DEATHWAIT: return COMMAND_UNIT_WAIT_DEATH;
	case R_CMD_SQUADWAIT: return COMMAND_UNIT_WAIT_SQUAD;
	case R_CMD_GATHERWAIT: return COMMAND_UNIT_WAIT_GATHER;
	case R_CMD_MOVE: return COMMAND_UNIT_MOVE;
	case R_CMD_PATROL: return COMMAND_UNIT_PATROL;
	case R_CMD_FIGHT: return COMMAND_UNIT_FIGHT;
	case R_CMD_ATTACK: return n < 3 ? COMMAND_UNIT_ATTACK : COMMAND_UNIT_ATTACK_AREA;
	case R_CMD_GUARD: return COMMAND_UNIT_GUARD;
	case R_CMD_GROUPADD: return COMMAND_UNIT_GROUP_ADD;
	case R_CMD_GROUPCLEAR: return COMMAND_UNIT_GROUP_CLEAR;
	case R_CMD_REPAIR: return COMMAND_UNIT_REPAIR;
	case R_CMD_FIRE_STATE: return COMMAND_UNIT_SET_FIRE_STATE;
	case R_CMD_MOVE_STATE: return COMMAND_UNIT_SET_MOVE_STATE;
	case R_CMD_SETBASE: return COMMAND_UNIT_SET_BASE;
	case R_CMD_SELFD: return COMMAND_UNIT_SELF_DESTROY;
	case R_CMD_LOAD_UNITS: return n < 3 ? COMMAND_UNIT_LOAD_UNITS : COMMAND_UNIT_LOAD_UNITS_AREA;
	case R_CMD_LOAD_ONTO: return COMMAND_UNIT_LOAD_ONTO;
	case R_CMD_UNLOAD_UNITS: return COMMAND_UNIT_UNLOAD_UNITS_AREA;
	case R_CMD_UNLOAD_UNIT: return COMMAND_UNIT_UNLOAD_UNIT;
	case R_CMD_ONOFF: return COMMAND_UNIT_SET_ON_OFF;
	case R_CMD_RECLAIM:
		if (n < 3 || n == 5) return (n > 0 && c.params[0] < float(kRecoilMaxUnits)) ? COMMAND_UNIT_RECLAIM_UNIT : COMMAND_UNIT_RECLAIM_FEATURE;
		return COMMAND_UNIT_RECLAIM_AREA;
	case R_CMD_CLOAK: return COMMAND_UNIT_CLOAK;
	case R_CMD_STOCKPILE: return COMMAND_UNIT_STOCKPILE;
	case R_CMD_MANUALFIRE: return n < 3 ? COMMAND_UNIT_D_GUN : COMMAND_UNIT_D_GUN_POS;
	case R_CMD_RESTORE: return COMMAND_UNIT_RESTORE_AREA;
	case R_CMD_REPEAT: return COMMAND_UNIT_SET_REPEAT;
	case R_CMD_TRAJECTORY: return COMMAND_UNIT_SET_TRAJECTORY;
	case R_CMD_RESURRECT: return n < 3 ? COMMAND_UNIT_RESURRECT : COMMAND_UNIT_RESURRECT_AREA;
	case R_CMD_CAPTURE: return (n < 3 || n == 5) ? COMMAND_UNIT_CAPTURE : COMMAND_UNIT_CAPTURE_AREA;
	case R_CMD_AUTOREPAIRLEVEL: return COMMAND_UNIT_SET_AUTO_REPAIR_LEVEL;
	case R_CMD_IDLEMODE: return COMMAND_UNIT_SET_IDLE_MODE;
	default: return c.id < 0 ? COMMAND_UNIT_BUILD : COMMAND_UNIT_CUSTOM;
	}
}

int HandleCommand(aih::AiLink& link, int toId, int commandId, int topic, void* data) {
	(void)toId;
	barsim::Sim& sim = link.GetSim();
	switch (topic) {
	case COMMAND_SEND_START_POS: {
		auto* cmd = static_cast<SSendStartPosCommand*>(data);
		aih::AiNetPacket p;
		p.kind = aih::AiNetPacket::Kind::StartPos;
		p.player = link.Config().hostPlayer;
		p.team = link.Team();
		p.ready = cmd->ready;
		if (cmd->pos_posF3 != nullptr) std::memcpy(p.pos, cmd->pos_posF3, sizeof(p.pos));
		link.QueuePacket(std::move(p));
		return 0;
	}
	case COMMAND_SEND_TEXT_MESSAGE: {
		// CAICallback::SendTextMsg: the game's own text commands, then the log
		auto* cmd = static_cast<SSendTextMessageCommand*>(data);
		std::fprintf(stderr, "<SkirmishAI (team %d)>: %s\n", link.Team(), cmd->text != nullptr ? cmd->text : "");
		return 0;
	}
	case COMMAND_SET_LAST_POS_MESSAGE:
		return 0;   // eventHandler.LastMessagePosition: the interface's
	case COMMAND_SEND_RESOURCES: {
		auto* cmd = static_cast<SSendResourcesCommand*>(data);
		const int from = link.Team(), to = cmd->receivingTeamId;
		const bool ok = from != to && TeamAlive(sim, to) && TeamAlive(sim, from);
		int ret = -4;
		float metal = 0.0f, energy = 0.0f;
		if (cmd->resourceId == 0) { metal = cmd->amount; ret = -2; }
		else if (cmd->resourceId == 1) { energy = cmd->amount; ret = -3; }
		cmd->ret_isExecuted = false;
		if (ret != -4 && ok) {
			// capped to what the team has (CAICallback::SendResources)
			const barsim::Team* t = sim.GetTeam(from);
			metal = std::max(0.0f, std::min(metal, t->res.metal));
			energy = std::max(0.0f, std::min(energy, t->res.energy));
			aih::AiNetPacket p;
			p.kind = aih::AiNetPacket::Kind::AiShare;
			p.player = link.Config().hostPlayer;
			p.aiInstance = link.Config().skirmishAIId;
			p.team = from;
			p.toTeam = to;
			p.metal = metal;
			p.energy = energy;
			link.QueuePacket(std::move(p));
			cmd->ret_isExecuted = true;
		}
		return ret;
	}
	case COMMAND_SEND_UNITS: {
		auto* cmd = static_cast<SSendUnitsCommand*>(data);
		const int from = link.Team(), to = cmd->receivingTeamId;
		cmd->ret_sentUnits = 0;
		if (from == to || !TeamAlive(sim, to) || !TeamAlive(sim, from)) return 0;
		std::vector<int> sent;
		for (int i = 0; i < cmd->unitIds_size; ++i) {
			const int id = cmd->unitIds[i];
			const barsim::Unit* u = sim.GetUnit(id);
			if (u != nullptr && u->team == from) {
				sent.push_back(id);
				GiveOrder(link, id, WireCommand(R_CMD_STOP, 0), -1);
			}
		}
		if (!sent.empty()) {
			aih::AiNetPacket p;
			p.kind = aih::AiNetPacket::Kind::AiShare;
			p.player = link.Config().hostPlayer;
			p.aiInstance = link.Config().skirmishAIId;
			p.team = from;
			p.toTeam = to;
			p.units = sent;
			link.QueuePacket(std::move(p));
		}
		cmd->ret_sentUnits = int(sent.size());
		return 0;
	}
	// groups: Recoil keeps them in the unsynced uiGroupHandlers (CreateGroup
	// answers a new id); not kept here yet, so -1 and counted
	case COMMAND_GROUP_CREATE: static_cast<SCreateGroupCommand*>(data)->ret_groupId = -1; return Unsupported(topic, 0);
	case COMMAND_GROUP_ERASE: return Unsupported(topic, 0);
	// COMMAND_GROUP_ADD_UNIT / REMOVE_UNIT: "unused" in AISCommands.h, no struct; refused below
	// the AI's own path requests (pathManager->RequestPath, unsynced): next
	case COMMAND_PATH_INIT: static_cast<SInitPathCommand*>(data)->ret_pathId = 0; return Unsupported(topic, 0);
	case COMMAND_PATH_GET_APPROXIMATE_LENGTH: static_cast<SGetApproximateLengthPathCommand*>(data)->ret_approximatePathLength = -1.0f; return Unsupported(topic, 0);
	case COMMAND_PATH_GET_NEXT_WAYPOINT: return Unsupported(topic, 0);
	case COMMAND_PATH_FREE: return Unsupported(topic, 0);
	// LuaRules / LuaUI unsynced RecvSkirmishAIMessage: lane L (unsynced Lua)
	case COMMAND_CALL_LUA_RULES:
	case COMMAND_CALL_LUA_UI:
		return Unsupported(topic, 0);
	// cheats (only with gs->cheatEnabled; they change synced state directly in Recoil)
	case COMMAND_CHEATS_SET_MY_INCOME_MULTIPLIER:
	case COMMAND_CHEATS_GIVE_ME_RESOURCE:
		return Unsupported(topic, -1);
	case COMMAND_CHEATS_GIVE_ME_NEW_UNIT:
		static_cast<SGiveMeNewUnitCheatCommand*>(data)->ret_newUnitId = -1;
		return Unsupported(topic, -1);
	case COMMAND_TRACE_RAY:
		static_cast<STraceRayCommand*>(data)->ret_hitUnitId = -1;
		return Unsupported(topic, 0);
	case COMMAND_TRACE_RAY_FEATURE:
		static_cast<SFeatureTraceRayCommand*>(data)->ret_hitFeatureId = -1;
		return Unsupported(topic, 0);
	case COMMAND_PAUSE:
		return Unsupported(topic, 0);
	default:
		break;
	}
	// drawing (map points, lines, figures, debug graphs and textures): no
	// effect on play; answered as done
	if ((topic >= COMMAND_DRAWER_POINT_ADD && topic <= COMMAND_DRAWER_POINT_REMOVE) ||
	    (topic >= COMMAND_DRAWER_ADD_NOTIFICATION && topic <= COMMAND_DRAWER_FIGURE_DELETE) ||
	    (topic >= COMMAND_DEBUG_DRAWER_GRAPH_SET_POS && topic <= COMMAND_DEBUG_DRAWER_OVERLAYTEXTURE_SET_LABEL)) {
		if (topic == COMMAND_DRAWER_FIGURE_CREATE_SPLINE) static_cast<SCreateSplineFigureDrawerCommand*>(data)->ret_newFigureGroupId = 0;
		if (topic == COMMAND_DRAWER_FIGURE_CREATE_LINE) static_cast<SCreateLineFigureDrawerCommand*>(data)->ret_newFigureGroupId = 0;
		if (topic == COMMAND_DEBUG_DRAWER_OVERLAYTEXTURE_ADD) static_cast<SAddOverlayTextureDrawerDebugCommand*>(data)->ret_overlayTextureId = 0;
		return 0;
	}
	WireCommand c;
	if (!NewCommand(data, topic, c)) return Unsupported(topic, -1);
	const SStopUnitCommand* common = static_cast<const SStopUnitCommand*>(data);
	// a group's order: CAICallback::GiveGroupOrder does nothing and answers 0
	if (common->unitId < 0) return 0;
	return GiveOrder(link, common->unitId, c, commandId);
}

}  // namespace aih_link
