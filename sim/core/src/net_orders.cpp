// BAR native simulation core (GPL v2 or later).
//
// Lockstep orders (barsim/net_orders.h).
#include "barsim/net_orders.h"

#include <cmath>

namespace barsim {

namespace {

bool ParamOk(float v) { return v >= -PlayerAction::MAX_PARAM && v <= PlayerAction::MAX_PARAM; }   // (false for NaN)
bool UnitOk(int id) { return id >= 0 && id < RECOIL_MAX_UNITS; }

constexpr int MAX_COMMAND = 1 << 24;

bool CommandOk(const Command& c) {
	if ((c.options & OPT_INTERNAL) != 0) return false;
	if (c.id < -MAX_COMMAND || c.id > MAX_COMMAND) return false;   // (-id is a definition's number)
	if (c.numParams < 0 || c.numParams > Command::MAX_PARAMS) return false;
	for (int i = 0; i < c.numParams; ++i) if (!ParamOk(c.params[i])) return false;
	return true;
}

// the order inside a CMD_INSERT: its id and options come as parameters, and
// must be whole numbers a cast can take (and no internal bit either)
bool InsertOk(const Command& c) {
	if (c.id != CMD_INSERT) return true;
	if (c.numParams < 3) return false;
	const auto whole = [](float v) { return v == std::floor(v); };
	if (!whole(c.params[0]) || !whole(c.params[1]) || !whole(c.params[2])) return false;
	if (c.params[2] < 0.0f || c.params[2] > 255.0f || (ToInt(c.params[2]) & OPT_INTERNAL) != 0) return false;
	return ToInt(c.params[1]) != CMD_INSERT;
}

}  // namespace

PlayerAction PlayerAction::Order(std::vector<int> unitIds, const Command& command) {
	PlayerAction a;
	a.kind = Kind::UnitOrders;
	a.units = std::move(unitIds);
	a.command = command;
	return a;
}

bool EncodeAction(const PlayerAction& a, lockstep::Bytes& out) {
	lockstep::ByteWriter w;
	w.U8(uint8_t(a.kind));
	const auto units = [&]() {
		if (a.units.size() > PlayerAction::MAX_UNITS) return false;
		w.Varint(uint32_t(a.units.size()));
		for (const int id : a.units) {
			if (!UnitOk(id)) return false;
			w.U16(uint16_t(id));
		}
		return true;
	};
	switch (a.kind) {
		case PlayerAction::Kind::UnitOrders:
			if (!CommandOk(a.command) || !InsertOk(a.command) || !units()) return false;
			w.I32(a.command.id);
			w.U8(a.command.options);
			w.U8(uint8_t(a.command.numParams));
			for (int i = 0; i < a.command.numParams; ++i) w.F32(a.command.params[i]);
			break;
		case PlayerAction::Kind::ShareResources:
			if (a.toTeam < 0 || a.toTeam > 255 || !ParamOk(a.metal) || !ParamOk(a.energy)) return false;
			w.U8(uint8_t(a.toTeam)); w.F32(a.metal); w.F32(a.energy);
			break;
		case PlayerAction::Kind::GiveUnits:
			if (a.toTeam < 0 || a.toTeam > 255) return false;
			w.U8(uint8_t(a.toTeam));
			if (!units()) return false;
			break;
		case PlayerAction::Kind::ShareLevel:
			if (!ParamOk(a.metal) || !ParamOk(a.energy)) return false;
			w.F32(a.metal); w.F32(a.energy);
			break;
		case PlayerAction::Kind::LuaMessage:
		case PlayerAction::Kind::AiPacket:
			if (a.message.size() > PlayerAction::MAX_MESSAGE) return false;
			w.Text(a.message);
			break;
		case PlayerAction::Kind::Resign:
		case PlayerAction::Kind::Take:
			break;
		case PlayerAction::Kind::Presence:
			w.U8(a.away ? 1 : 0);
			break;
		case PlayerAction::Kind::StartPosition:
			if (a.ready < 0 || a.ready > 4 || !ParamOk(a.metal) || !ParamOk(a.energy)) return false;
			w.U8(uint8_t(a.ready)); w.F32(a.metal); w.F32(a.energy);
			break;
		default:
			return false;
	}
	if (w.out.size() > lockstep::MAX_ORDER_BYTES) return false;
	out.insert(out.end(), w.out.begin(), w.out.end());
	return true;
}

bool DecodeAction(const uint8_t* data, size_t size, PlayerAction& out) {
	out = PlayerAction();
	lockstep::ByteReader r(data, size);
	const uint8_t kind = r.U8();
	const auto units = [&]() {
		const uint32_t n = r.Count(PlayerAction::MAX_UNITS, 2);
		if (!r.Ok()) return false;
		out.units.reserve(n);
		for (uint32_t i = 0; i < n; ++i) {
			const int id = r.U16();
			if (!UnitOk(id)) return false;
			out.units.push_back(id);
		}
		return r.Ok();
	};
	switch (PlayerAction::Kind(kind)) {
		case PlayerAction::Kind::UnitOrders: {
			out.kind = PlayerAction::Kind::UnitOrders;
			if (!units()) return false;
			out.command.id = r.I32();
			out.command.options = r.U8();
			const int n = r.U8();
			if (!r.Ok() || n > Command::MAX_PARAMS) return false;
			for (int i = 0; i < n; ++i) out.command.PushParam(r.F32());
			return r.Done() && CommandOk(out.command) && InsertOk(out.command);
		}
		case PlayerAction::Kind::ShareResources:
			out.kind = PlayerAction::Kind::ShareResources;
			out.toTeam = r.U8(); out.metal = r.F32(); out.energy = r.F32();
			return r.Done() && ParamOk(out.metal) && ParamOk(out.energy);
		case PlayerAction::Kind::GiveUnits:
			out.kind = PlayerAction::Kind::GiveUnits;
			out.toTeam = r.U8();
			return units() && r.Done();
		case PlayerAction::Kind::ShareLevel:
			out.kind = PlayerAction::Kind::ShareLevel;
			out.metal = r.F32(); out.energy = r.F32();
			return r.Done() && ParamOk(out.metal) && ParamOk(out.energy);
		case PlayerAction::Kind::LuaMessage:
			out.kind = PlayerAction::Kind::LuaMessage;
			return r.Text(out.message, PlayerAction::MAX_MESSAGE) && r.Done();
		case PlayerAction::Kind::Resign:
			out.kind = PlayerAction::Kind::Resign;
			return r.Done();
		case PlayerAction::Kind::AiPacket:
			out.kind = PlayerAction::Kind::AiPacket;
			return r.Text(out.message, PlayerAction::MAX_MESSAGE) && r.Done();
		case PlayerAction::Kind::Take:
			out.kind = PlayerAction::Kind::Take;
			return r.Done();
		case PlayerAction::Kind::Presence: {
			out.kind = PlayerAction::Kind::Presence;
			const int away = r.U8();
			out.away = away == 1;
			return r.Done() && (away == 0 || away == 1);
		}
		case PlayerAction::Kind::StartPosition:
			out.kind = PlayerAction::Kind::StartPosition;
			out.ready = r.U8(); out.metal = r.F32(); out.energy = r.F32();
			return r.Done() && out.ready <= 4 && ParamOk(out.metal) && ParamOk(out.energy);
	}
	return false;
}

void PlayerActionHost::ShareResources(Sim& sim, int fromTeam, int toTeam, float metal, float energy) {
	const Team* from = sim.GetTeam(fromTeam);
	if (from == nullptr) return;
	metal = std::min(std::max(0.0f, metal), from->res.metal);
	energy = std::min(std::max(0.0f, energy), from->res.energy);
	if (metal > 0.0f) sim.ShareTeamResource(fromTeam, toTeam, 'm', metal);
	if (energy > 0.0f) sim.ShareTeamResource(fromTeam, toTeam, 'e', energy);
}

void PlayerActionHost::ShareLevel(Sim& sim, int team, float metal, float energy) {
	sim.SetTeamShareLevel(team, "m", metal);
	sim.SetTeamShareLevel(team, "e", energy);
}

int ApplyAction(Sim& sim, PlayerActionHost& host, int player, int team, const PlayerAction& a) {
	host.ActingPlayer(player);
	sim.SetActingPlayer(player);
	if (a.kind == PlayerAction::Kind::LuaMessage) {
		host.LuaMessage(player, a.message);
		return 1;
	}
	if (a.kind == PlayerAction::Kind::AiPacket) {
		host.AiPacket(player, a.message);
		return 1;
	}
	if (a.kind == PlayerAction::Kind::Presence) {          // (an observer's too, as in BAR)
		host.Presence(player, a.away);
		return 1;
	}
	if (team < 0 || sim.GetTeam(team) == nullptr) return 0;
	switch (a.kind) {
		case PlayerAction::Kind::UnitOrders: {
			int taken = 0;
			for (const int id : a.units) {
				const Unit* u = sim.GetUnit(id);
				if (u == nullptr || u->team != team) continue;
				taken += int(sim.GiveOrder(id, a.command));
			}
			return taken;
		}
		case PlayerAction::Kind::ShareResources:
			if (a.toTeam == team || sim.GetTeam(a.toTeam) == nullptr) return 0;
			host.ShareResources(sim, team, a.toTeam, a.metal, a.energy);
			return 1;
		case PlayerAction::Kind::GiveUnits: {
			if (a.toTeam == team || sim.GetTeam(a.toTeam) == nullptr) return 0;
			int given = 0;
			for (const int id : a.units) {
				const Unit* u = sim.GetUnit(id);
				if (u == nullptr || u->team != team || u->isDead) continue;
				given += int(sim.ChangeUnitTeam(id, a.toTeam, false));
			}
			return given;
		}
		case PlayerAction::Kind::ShareLevel:
			host.ShareLevel(sim, team, std::min(std::max(0.0f, a.metal), 1.0f), std::min(std::max(0.0f, a.energy), 1.0f));
			return 1;
		case PlayerAction::Kind::StartPosition:
			return int(host.StartPosition(player, team, a.ready, a.metal, a.energy));
		case PlayerAction::Kind::Resign:
			sim.ReleaseDirectControlOf(player);
			host.Resigned(player);
			return 1;
		case PlayerAction::Kind::Take: {
			// TakeActionExecutor: every allied team that no player plays (one who left,
			// an AI's) gives everything it has to the taker's (CTeam::GiveEverythingTo)
			int taken = 0;
			const int ally = sim.AllyTeamOf(team);
			for (const int other : sim.TeamIds()) {
				const Team* t = sim.GetTeam(other);
				if (other == team || t == nullptr || t->isDead || !sim.AllyTeamsAllied(sim.AllyTeamOf(other), ally)) continue;
				if (host.TeamHasPlayer(other)) continue;
				taken += int(sim.GiveEverythingTo(other, team));
			}
			return taken;
		}
		default:
			return 0;
	}
}

}  // namespace barsim
