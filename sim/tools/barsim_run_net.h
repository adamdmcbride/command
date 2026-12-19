// BAR native simulation: the runner's "net" block (sim/oracle/demo.py), a
// match's network packets frame by frame. What each does follows Recoil's
// NetCommands.cpp. Packets whose effect is not ported are counted and named.
#pragma once

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "barsim/json.h"
#include "barsim/sim.h"
#include "barsim_lua/host.h"

namespace barsim {

struct NetReplay {
	struct Player { int team = 0; bool spectator = false; };
	std::vector<Player> players;
	std::vector<std::vector<int>> selected;          // CSelectedUnitsHandler::netSelected
	struct SkirmishAI { int team, host, state; std::string name, luaAI; };
	std::map<int, SkirmishAI> skirmishAIs;
	std::map<int, const Json*> frames;
	const Json* before = nullptr;
	int godMode = 0;
	uint64_t applied = 0, orders = 0, refused = 0;
	std::map<std::string, uint64_t> unsupported;
	FILE* refusalLog = nullptr;   // --net-refusals=FILE (off by default)

	bool Setup(const Json& scenario) {
		const Json& net = scenario["net"];
		if (!net.IsObject()) return false;
		for (const Json& p : scenario["lua"]["players"].array) players.push_back({p.Int("team", 0), p.Bool("spectator", false)});
		if (players.empty()) players.push_back({scenario["lua"].Int("playerTeam", 0), scenario["lua"].Bool("spectator", false)});
		selected.resize(players.size());
		if (net["skirmishAIs"].IsArray()) {
			for (const Json& ai : net["skirmishAIs"].array)
				skirmishAIs.emplace(ai.Int("id", 0), SkirmishAI{ai.Int("team", 0), ai.Int("host", 0), 0, ai.Str("name", ""), ai.Str("luaAI", "")});
		} else {
			for (const Json& t : scenario["lua"]["teamSetup"].array) {
				if (!t.Bool("isAI", false)) continue;
				skirmishAIs.emplace(int(skirmishAIs.size()), SkirmishAI{t.Int("team", 0), 0, 0, t.Str("aiName", ""), t.Str("luaAI", "")});
			}
		}
		before = &net["before"];
		for (const Json& entry : net["frames"].array) if (entry.array.size() == 2) frames[int(entry.array[0].number)] = &entry.array[1];
		return true;
	}

	// NetCommands updates the team's AI registry before notifying synced Lua.
	void TeamAIChanged(lua::LuaHost* host, int team, int player, bool created) const {
		if (!host) return;
		int firstId = -1, firstHost = -1;
		std::string name, luaAI;
		for (const auto& [id, ai] : skirmishAIs) {
			if (ai.team != team) continue;
			if (firstId < 0) { firstId = id; firstHost = ai.host; name = ai.name; }
			if (luaAI.empty()) luaAI = ai.luaAI;
		}
		host->TeamAIChanged(team, firstId, firstHost, name, luaAI, player, created);
	}

	// CPlayer::CanControlTeam
	bool CanControl(const Sim& sim, int player, int team) const {
		const Player& p = players[size_t(player)];
		if (godMode != 0) {
			const bool allied = sim.AllyTeamOf(p.team) == sim.AllyTeamOf(team);
			return team == p.team || ((godMode & 1) != 0 && allied) || ((godMode & 2) != 0 && !allied);
		}
		return !p.spectator && p.team == team;
	}

	static Command MakeCommand(int id, int options, const Json& params, int timeOut, bool& fits) {
		Command c;
		c.id = id;
		c.options = uint8_t(options);
		c.timeOut = timeOut;
		fits = true;
		for (const Json& v : params.array) fits = c.PushParam(float(v.number)) && fits;
		return c;
	}

	void Give(Sim& sim, lua::LuaHost* host, int player, int unitId, const Command& c) {
		if (host != nullptr) host->SetActingPlayer(player);
		++orders;
		if (!sim.GiveOrder(unitId, c)) {
			++refused;
			// --net-refusals=FILE: one line per order the Sim did not take
			if (refusalLog != nullptr) {
				const Unit* u = sim.GetUnit(unitId);
				std::fprintf(refusalLog, "%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%d\t", sim.Frame() + 1, player, unitId,
				             (u != nullptr && u->def != nullptr) ? u->def->name.c_str() : "-", c.id, int(c.options),
				             u != nullptr ? int(u->beingBuilt) : -1, u != nullptr ? int(u->isDead) : -1, u != nullptr ? int(u->queue.size()) : -1);
				for (int i = 0; i < c.numParams; ++i) std::fprintf(refusalLog, "%s%.9g", i > 0 ? "," : "", double(c.params[i]));
				std::fprintf(refusalLog, "\n");
			}
		}
		if (host != nullptr) host->SetActingPlayer(0);
	}

	// CSelectedUnitsHandler::AINetOrder
	void AINetOrder(Sim& sim, lua::LuaHost* host, int player, int aiTeam, int unitId, const Command& c) {
		const Unit* u = sim.GetUnit(unitId);
		if (u == nullptr) return;
		if ((aiTeam == 255) ? !CanControl(sim, player, u->team) : (aiTeam != u->team)) return;
		Give(sim, host, player, unitId, c);
	}

	void Apply(Sim& sim, lua::LuaHost* host, const Json& a, int gaiaTeam) {
		if (a.array.empty()) return;
		const std::string kind = a.array[0].string;
		const auto num = [&a](size_t i) { return (i < a.array.size()) ? a.array[i].number : 0.0; };
		// saturated, as the binding reads them (barsim_native_ai.cpp): a recorded AI
		// order's time-out is INT_MAX, written "2.14748365e+09" (%.9g), one past
		// INT_MAX; a plain cast is undefined there (arm64 saturates, x86_64 gave
		// INT_MIN, and the same record played another match: CX-PORT-3)
		const auto integer = [&num](size_t i) { return int(std::clamp(num(i), double(INT_MIN), double(INT_MAX))); };
		static const Json none;
		const auto at = [&a](size_t i) -> const Json& { return (i < a.array.size()) ? a.array[i] : none; };
		++applied;
		if (kind == "randseed" || kind == "startplaying") return;
		if (kind == "startpos") {
			if (host != nullptr) host->StartPosition(integer(1), integer(2), integer(3), Vec3(float(num(4)), float(num(5)), float(num(6))));
			return;
		}
		const int player = integer(1);
		if (player < 0 || size_t(player) >= players.size()) return;
		if (kind == "ai_created") {
			const int id = integer(2), team = integer(3);
			if (sim.GetTeam(team) == nullptr) return;
			skirmishAIs.emplace(id, SkirmishAI{team, player, 0, at(4).string, ""});
			TeamAIChanged(host, team, player, true);
		} else if (kind == "ai_state") {
			const auto it = skirmishAIs.find(integer(2));
			if (it == skirmishAIs.end()) return;
			constexpr int kReloading = 30, kDead = 60; // ESkirmishAIStatus
			const int team = it->second.team, oldState = it->second.state;
			it->second.state = integer(3);
			// An AI that dies while reloading keeps its registry entry.
			if (it->second.state == kDead && oldState != kReloading) {
				skirmishAIs.erase(it);
				TeamAIChanged(host, team, player, false);
			}
		} else if (kind == "select") {
			std::vector<int> ids;
			for (const Json& v : at(2).array) {
				const Unit* u = sim.GetUnit(int(v.number));
				if (u != nullptr && CanControl(sim, player, u->team)) ids.push_back(u->id);
			}
			selected[size_t(player)] = ids;
		} else if (kind == "command") {
			// CSelectedUnitsHandlerAI::GiveCommandNet
			const std::vector<int> ids = selected[size_t(player)];
			if (ids.empty()) return;
			bool fits = true;
			const Command c = MakeCommand(integer(2), integer(4), at(5), integer(3), fits);
			const bool moveLike = (c.id == CMD_MOVE || c.id == CMD_FIGHT);
			const bool area = c.id == CMD_ATTACK && (c.numParams == 6 || (c.numParams == 4 && c.params[3] > 0.001f));
			const bool group = ids.size() > 1 && ((moveLike && c.numParams == 6) || (c.id == CMD_MOVE && (c.options & OPT_ALT) != 0) ||
				((c.options & OPT_CONTROL) != 0 && (moveLike || c.id == CMD_PATROL)));
			if (!fits || area || group) {
				unsupported[!fits ? "order with many parameters" : (area ? "area attack by a group" : "group move (ALT, CTRL or a front)")]++;
				return;
			}
			for (const int id : ids) {
				const Unit* u = sim.GetUnit(id);
				if (u != nullptr && CanControl(sim, player, u->team)) Give(sim, host, player, id, c);
			}
		} else if (kind == "aicommand") {
			bool fits = true;
			const Command c = MakeCommand(integer(4), integer(6), at(7), integer(5), fits);
			if (!fits) unsupported["order with many parameters"]++; else AINetOrder(sim, host, player, integer(2), integer(3), c);
		} else if (kind == "aicommands") {
			std::vector<Command> commands;
			for (const Json& c : at(4).array) {
				bool fits = c.array.size() == 3;
				if (fits) commands.push_back(MakeCommand(int(c.array[0].number), int(c.array[1].number), c.array[2], 0x7fffffff, fits));
				if (!fits) { unsupported["order with many parameters"]++; return; }
			}
			const std::vector<Json>& units = at(3).array;
			if (at(2).boolean) {
				for (size_t i = 0; i < units.size() && i < commands.size(); ++i) AINetOrder(sim, host, player, 255, int(units[i].number), commands[i]);
			} else {
				for (const Command& c : commands) for (const Json& u : units) AINetOrder(sim, host, player, 255, int(u.number), c);
			}
		} else if (kind == "luamsg") {
			// LUA_HANDLE_ORDER_RULES; LuaUI's are the interface's business
			if (integer(2) == 100 && host != nullptr) {
				std::string msg;
				Latin1(at(4).string, msg);
				host->RecvLuaMsg(msg, player);
			} else if (integer(2) == 300) {
				unsupported["message to LuaGaia"]++;
			}
		} else if (kind == "share") {
			const int from = players[size_t(player)].team, to = integer(2);
			if (sim.GetTeam(to) == nullptr || sim.GetTeam(from) == nullptr) return;
			if (host != nullptr) host->ShareResources(from, to, float(num(4)), float(num(5)));
			if (at(3).boolean) {
				for (const int id : selected[size_t(player)]) {
					const Unit* u = sim.GetUnit(id);
					if (u != nullptr && u->team == from && !u->isDead && !u->crashing) sim.ChangeUnitTeam(id, to, false);
				}
				selected[size_t(player)].clear();
			}
		} else if (kind == "aishare") {
			if (sim.GetTeam(integer(2)) != nullptr && sim.GetTeam(integer(3)) != nullptr && host != nullptr) host->ShareResources(integer(2), integer(3), float(num(4)), float(num(5)));
		} else if (kind == "setshare") {
			if (host != nullptr && sim.GetTeam(integer(2)) != nullptr) host->SetShareLevel(integer(2), float(num(3)), float(num(4)));
		} else if (kind == "team") {
			const int action = integer(2);
			if (action == 1) {
				// TEAMMSG_GIVEAWAY
				const int to = integer(3), from = integer(4);
				if (sim.GetTeam(to) == nullptr || sim.GetTeam(from) == nullptr) return;
				int inTeam = 0;
				for (const Player& p : players) inTeam += (!p.spectator && p.team == from);
				const bool own = (from == players[size_t(player)].team);
				if (own && inTeam != 1) { unsupported["leaving a team of several players"]++; return; }
				if (own ? true : inTeam == 0) sim.GiveEverythingTo(from, to);
				selected[size_t(player)].clear();
			} else if (action == 2) {
				if (host != nullptr) host->PlayerResigned(player);
				players[size_t(player)].spectator = true;
				selected[size_t(player)].clear();
			} else if (action == 3) {
				// (a player joins his own team when he connects)
				if (integer(3) != players[size_t(player)].team || players[size_t(player)].spectator) unsupported["joining another team"]++;
			}
		} else if (kind == "left") {
			if (host != nullptr) host->PlayerLeft(player, integer(2));
		} else if (kind == "action") {
			const std::string command = at(2).string, extra = at(3).string;
			if (command == "cheat") return;             // (what it allows is below)
			if (command == "godmode") { godMode = extra.empty() ? (godMode != 0 ? 0 : 3) : std::atoi(extra.c_str()); return; }
			if (command == "luarules") { if (host != nullptr) host->GotChatMsg(extra, player); return; }
			if (command == "skip" || command == "nospectatorchat" || command == "nospecdraw" || command == "nohelp") return;
			unsupported["/" + command]++;
		} else {
			unsupported[kind]++;
		}
		(void)gaiaTeam;
	}

	// one byte a character (demo.py writes U+0000 to U+00FF; Json keeps UTF-8)
	static void Latin1(const std::string& utf8, std::string& out) {
		out.clear();
		for (size_t i = 0; i < utf8.size(); ++i) {
			const uint8_t c = uint8_t(utf8[i]);
			if (c >= 0xC0 && i + 1 < utf8.size()) {
				out += char(uint8_t(((c & 0x1F) << 6) | (uint8_t(utf8[i + 1]) & 0x3F)));
				++i;
			} else {
				out += char(c);
			}
		}
	}

	void Before(Sim& sim, lua::LuaHost* host, int gaiaTeam) {
		if (before == nullptr) return;
		for (const Json& a : before->array) Apply(sim, host, a, gaiaTeam);
	}
	void Frame(Sim& sim, lua::LuaHost* host, int frame, int gaiaTeam) {
		const auto it = frames.find(frame);
		if (it == frames.end()) return;
		for (const Json& a : it->second->array) Apply(sim, host, a, gaiaTeam);
	}
	void Report() const {
		std::fprintf(stderr, "BARSIM_NET packets=%llu orders=%llu refused=%llu", static_cast<unsigned long long>(applied),
		             static_cast<unsigned long long>(orders), static_cast<unsigned long long>(refused));
		for (const auto& kv : unsupported) std::fprintf(stderr, " unsupported[%s]=%llu", kv.first.c_str(), static_cast<unsigned long long>(kv.second));
		std::fprintf(stderr, "\n");
	}
};

}  // namespace barsim
