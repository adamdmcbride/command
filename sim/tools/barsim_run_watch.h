// BAR native simulation: barsim_run --watch-recoil (cross-play step XP-3). The
// runner watches a live match of a stock Recoil 2026.06.08 dedicated server on a
// private network as a spectator: the server's messages are the runner's "net"
// block, frame by frame as they come (sim/net_crossplay/lan_feed.h), and after
// each frame it answers with its own sync checksum and compares it with the
// answers the server passes on. Built with BARSIM_CROSSPLAY_LAN; the checksum
// needs BARSIM_SYNC_WRITES too (without it nothing is answered and the watch says
// it is unchecked). Rules: sim/net_crossplay/README.md.
//
//   barsim_run --watch-recoil=HOST:PORT[,NAME[,PASSWORD]] --watch-demo=FILE
//              [--watch-frames=N] [--watch-log=FILE] --recoil-exact --lua=all - TRACE.jsonl
//
// "-" in place of the scenario: once the server has sent the start script, the
// game id and the seed, the received stream is in FILE (a Recoil demo that is
// still being written) and the runner prints "BARSIM_WATCH_DEMO FILE" and reads
// the path of the scenario made from it (sim/oracle/demo.py scenario) from a line
// on its standard input (sim/net_crossplay/lan_watch.py does both).
#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <set>
#include <string>

#include "barsim/sim.h"
#include "barsim/sync_writes.h"
#include "barsim_run_net.h"
#include "lan_client.h"
#include "lan_feed.h"

namespace barsim {

// The runner as a library (BARSIM_RUN_LIBRARY: the Godot binding, godot/
// BarRecoilWatch): who watches the watch. Every call comes on the runner's
// thread. The Sim (and its Lua host) may be read by others only while the
// runner waits in Gate.
struct RecoilWatchHooks {
	virtual ~RecoilWatchHooks() = default;
	// instead of standard input: the scenario made from the demo the runner writes
	virtual bool ScenarioFor(const std::string& demoPath, std::string& scenarioPath) = 0;
	// the match is set up and nothing of it has been simulated
	virtual void Ready(Sim& sim, lua::LuaHost* host) = 0;
	// between frames: waits while the reader holds the Sim; `begin`: a frame is
	// about to begin (counts against what the reader allowed). False: stop watching.
	virtual bool Gate(bool begin) = 0;
	// after frame `f`, with what the watch knows
	virtual void Frame(int f, int answered, int compared, int desyncFrame, int serverFrame, int serverDesyncFrame) = 0;
	// a unit event the runner took from the Sim (it takes them all: its gadget
	// stand-ins act on them), for the reader's drawing
	virtual void UnitEvent(const Sim::UnitEvent& ev) { (void)ev; }
	// the runner is about to end; the Sim is still there until this returns
	virtual void Ended(const std::string& why) = 0;
	// the reader wants the watch to end (asked while it connects)
	virtual bool Stopping() { return false; }
	virtual void PlayerSeat(int, int, int) {}
	virtual void StopReason(const std::string&) {}
	virtual std::vector<std::vector<uint8_t>> TakePlayerMessages() { return {}; }
};
inline RecoilWatchHooks*& WatchHooks() {
	static RecoilWatchHooks* hooks = nullptr;
	return hooks;
}

struct RecoilWatch {
	bool on = false;
	bool player = false;
	lan_spectator::LanClient::Options options;
	std::string demoPath, logPath;
	int frames = 0;                      // 0: until the server ends the match
	lan_spectator::LanClient client;
	lan_spectator::LiveFeed feed;
	std::FILE* log = nullptr;
	std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
	std::set<int> keyframes;
	std::multimap<int, lan_spectator::SyncResponse> pendingEchoes;
	std::map<int, uint32_t> ours;        // our answers, kept a while for late echoes
	int compared = 0, comparedOwn = 0, answered = 0, desyncFrame = -1, serverDesyncFrame = -1, lastFrame = -1;
	std::string stopReason, serverDesyncText;
	uint32_t desyncOurs = 0, desyncTheirs = 0;
	int desyncPlayer = -1;

	bool Parse(const char* arg) {
		on = true;
		std::string s = arg, host, rest;
		// HOST:PORT (IPv4) or [HOST]:PORT (IPv6), then ",NAME[,PASSWORD]"
		const size_t comma = s.find(',');
		if (comma != std::string::npos) { rest = s.substr(comma + 1); s = s.substr(0, comma); }
		size_t colon = s.rfind(':');
		if (!s.empty() && s[0] == '[') { const size_t close = s.find(']'); if (close == std::string::npos) return false; host = s.substr(1, close - 1); colon = close + 1; }
		else { if (colon == std::string::npos) return false; host = s.substr(0, colon); }
		if (colon >= s.size() || s[colon] != ':') return false;
		const int port = std::atoi(s.c_str() + colon + 1);
		if (port <= 0 || port > 65535) return false;
		options.host = host;
		options.port = uint16_t(port);
		options.request.name = "CommandEngineWatch";
		if (!rest.empty()) {
			const size_t c2 = rest.find(',');
			options.request.name = rest.substr(0, c2);
			if (c2 != std::string::npos) options.request.password = rest.substr(c2 + 1);
		}
		return !host.empty() && !options.request.name.empty();
	}

	double Seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); }

	// takes what has come; false when the stream is broken or the server refused us
	bool Pump(int waitMs, std::string& error) {
		for (const auto& m : client.Take(waitMs)) {
			if (!feed.Add(m, Seconds())) { error = "stream: " + feed.Problem(); return false; }
			if (m[0] == lan_spectator::NETMSG_KEYFRAME && m.size() == 5) keyframes.insert(feed.FramesBegun() - 1);
			if (m[0] == 35 && m.size() > 4) ServerMessage(std::string(reinterpret_cast<const char*>(m.data() + 4), strnlen(reinterpret_cast<const char*>(m.data() + 4), m.size() - 4)));
		}
		if (!feed.Refused().empty()) { error = "the server: " + feed.Refused(); return false; }
		if (client.Lost()) { error = "connection lost: " + client.LostReason(); return false; }
		return true;
	}

	// CGameServer::CheckSync compares every client's answer of every frame; what
	// it says of us (spectators get it as a private message as well)
	void ServerMessage(const std::string& text) {
		if (log != nullptr) std::fprintf(log, "# server: %s\n", text.c_str());
		const std::string head = "Sync error for ";
		if (text.compare(0, head.size(), head) != 0) return;
		int frame = -1;
		const size_t at = text.find(" in frame ");
		if (at != std::string::npos) frame = std::atoi(text.c_str() + at + 10);
		const std::string who = text.substr(head.size(), (at == std::string::npos ? text.size() : at) - head.size());
		if (who.find(options.request.name) != std::string::npos && serverDesyncFrame < 0) {
			serverDesyncFrame = frame;
			serverDesyncText = text;
		}
	}

	// connects and waits for what the scenario is made from; then the scenario's
	// path from standard input
	bool Connect(std::string& scenarioPath, std::string& error) {
		if (demoPath.empty()) { error = "--watch-recoil needs --watch-demo=FILE"; return false; }
		if (!logPath.empty() && (log = std::fopen(logPath.c_str(), "w")) == nullptr) { error = "cannot write " + logPath; return false; }
		if (player) {
#ifndef BARSIM_SYNC_WRITES
			error = "playing requires independently computed Recoil sync checksums";
			return false;
#endif
			options.request.currentProtocol = true;
			options.request.platform = "Command Engine native player, Recoil protocol 2026.09.03";
			feed.SetProtocolVersion(lan_spectator::PLAYER_VERSION);
		}
		if (!client.Start(options, error)) return false;
		std::fprintf(stderr, "barsim_run: watching %s:%u from %s as %s\n", options.host.c_str(), unsigned(options.port), client.LocalAddress().c_str(), options.request.name.c_str());
		feed.OpenDemo(demoPath);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
		while (!(feed.HasGameData() && feed.PlayerNum() >= 0 && feed.HasSeed() && feed.HasGameId())) {
			if (!Pump(100, error)) return false;
			if (WatchHooks() != nullptr && WatchHooks()->Stopping()) { error = "stopped by the viewer"; return false; }
			if (std::chrono::steady_clock::now() > deadline) { error = "the server sent no start script within 60 s"; return false; }
		}
		std::string script;
		uint32_t seed = 0;
		if (!lan_spectator::GameDataScript(feed.GameData(), script, seed)) { error = "the start script does not unpack"; return false; }
		feed.SetScript(script);
		feed.OpenDemo(demoPath);
		if (!feed.DemoReady()) { error = "cannot write " + demoPath; return false; }
		std::printf("BARSIM_WATCH_DEMO %s player=%d\n", demoPath.c_str(), feed.PlayerNum());
		std::fflush(stdout);
		// (the connection keeps itself alive on its thread meanwhile)
		if (WatchHooks() != nullptr) {
			if (!WatchHooks()->ScenarioFor(demoPath, scenarioPath) || scenarioPath.empty()) { error = "no scenario"; return false; }
		} else if (!std::getline(std::cin, scenarioPath) || scenarioPath.empty()) {
			error = "no scenario on standard input";
			return false;
		}
		return Pump(0, error);
	}

	// The authoritative player number is SETPLAYERNUM. Team and spectator status
	// come from the session's scenario, read from that same server's GAMEDATA.
	bool SetPlayerSeat(const Json& scenario, std::string& error) {
		if (!player) return true;
		const int number = feed.PlayerNum();
		const Json& lua = scenario["lua"];
		for (const Json& seat : lua["players"].array) {
			if (seat.Int("id", -1) != number || seat.Str("name", "") != options.request.name) continue;
			if (seat.Bool("spectator", true)) break;
			const int team = seat.Int("team", -1);
			for (const Json& row : lua["teamSetup"].array) {
				if (team < 0 || row.Int("team", -1) != team || row.Int("allyTeam", -1) < 0) continue;
				if (WatchHooks() != nullptr) WatchHooks()->PlayerSeat(number, team, row.Int("allyTeam", -1));
				return true;
			}
		}
		error = "the stock start script has not assigned this name and player number a playing team";
		return false;
	}

	// the match is loaded: the server may start it (PLAYERNAME makes us "in game")
	void Loaded() {
		const std::string& name = options.request.name;
		std::vector<uint8_t> m{6, 0, uint8_t(feed.PlayerNum())};
		m.insert(m.end(), name.begin(), name.end());
		m.push_back(0);
		m[1] = uint8_t(m.size());
		client.Send(m);
	}

	// everything before frame 0 (start positions included)
	bool WaitStarted(NetReplay& net, std::string& error) {
		while (!feed.Started()) {
			// A stock host may spend minutes in its countdown or waiting for
			// another player to load. Yield the Sim to the Godot main thread.
			if (WatchHooks() != nullptr && !WatchHooks()->Gate(false)) { error = "stopped"; return false; }
			if (!Pump(WatchHooks() != nullptr ? 5 : 100, error)) return false;
		}
		net.before = &feed.Before();
		return true;
	}

	// the actions of frame f; false when the match has ended or broke
	bool WaitFrame(int f, NetReplay& net, std::string& error) {
		if (player && WatchHooks() != nullptr)
			for (const auto& message : WatchHooks()->TakePlayerMessages()) client.Send(message);
		while (feed.FramesBegun() <= f) {
			if (WatchHooks() != nullptr && !WatchHooks()->Gate(false)) { error = "stopped by the viewer"; return false; }
			// (with a reader: short waits, it may want the Sim back soon)
			if (!Pump(WatchHooks() != nullptr ? 5 : 50, error)) return false;
			if (feed.GameOver() && feed.FramesBegun() <= f) {
				// (the server goes on sending frames after the end for a while)
				if (!Pump(2000, error) || feed.FramesBegun() <= f) { error = "game over"; return false; }
			}
		}
		feed.Forget(f - 1);
		net.frames.clear();
		if (const Json* a = feed.FrameActions(f)) net.frames[f] = a;
		return true;
	}

	// after frame f is simulated: our answer, and the answers the server passed on
	bool FrameDone(int f, Sim& sim, std::string& error) {
		(void)sim;
		lastFrame = f;
		if (keyframes.erase(f) != 0) {
			// NETMSG_KEYFRAME back: the server's measure of our lag
			client.Send({lan_spectator::NETMSG_KEYFRAME, uint8_t(f), uint8_t(f >> 8), uint8_t(f >> 16), uint8_t(f >> 24)});
		}
#ifdef BARSIM_SYNC_WRITES
		if (sync_writes::AnswerFrame() != f) { error = "no answer computed for frame " + std::to_string(f); return false; }
		const uint32_t answer = sync_writes::Answer();
		// (computed by the exact profile from our own state: rule 3)
		client.Send(lan_spectator::EncodeSyncResponse({uint8_t(feed.PlayerNum()), f, answer}));
		++answered;
		ours[f] = answer;
		if (log != nullptr) std::fprintf(log, "%d %08x\n", f, answer);
#endif
		std::string pumpError;
		if (!Pump(0, pumpError)) { /* (said at the next WaitFrame) */ }
		for (const auto& echo : feed.TakeEchoes())
			pendingEchoes.emplace(echo.frame, echo);
		// A faster stock peer can report a later frame before the native client
		// simulates it. Compare only when our independent answer exists.
		auto ready = pendingEchoes.begin();
		while (ready != pendingEchoes.end() && ready->first <= f) {
			const auto e = ready->second;
			ready = pendingEchoes.erase(ready);
			const auto it = ours.find(e.frame);
			if (it == ours.end()) continue;
			if (e.player == feed.PlayerNum()) { ++comparedOwn; continue; }
			++compared;
			if (log != nullptr) std::fprintf(log, "# echo %d player %d %08x %s\n", e.frame, int(e.player), e.checksum, e.checksum == it->second ? "equal" : "DIFFERS");
			if (e.checksum != it->second && desyncFrame < 0) {
				desyncFrame = e.frame;
				desyncOurs = it->second;
				desyncTheirs = e.checksum;
				desyncPlayer = e.player;
			}
		}
		while (!ours.empty() && ours.begin()->first < f - 600) ours.erase(ours.begin());
		// rule 5: the first difference stops the watch and is said
		if (desyncFrame >= 0) {
			char buf[160];
			std::snprintf(buf, sizeof buf, "desync at frame %d: our checksum %08x, player %d's %08x", desyncFrame, desyncOurs, desyncPlayer, desyncTheirs);
			error = buf;
			return false;
		}
		if (serverDesyncFrame >= 0) { error = "the server reports: " + serverDesyncText; return false; }
		return true;
	}

	void Finish(const std::string& why) {
		stopReason = why;
		if (WatchHooks() != nullptr) WatchHooks()->StopReason(why);
		// (a last look at what the server said of the final frames)
		std::string ignored;
		if (!client.Lost()) Pump(300, ignored);
		const lan_spectator::LanClient::Stats st = client.GetStats();
		std::fprintf(stderr,
		             "BARSIM_WATCH frames=%d answered=%d echoes_compared=%d own_echoes=%d desync_frame=%d server_desync_frame=%d "
		             "messages=%llu dropped=%zu datagrams_in=%llu datagrams_out=%llu resent=%llu damaged=%llu bad_messages=%llu stop=\"%s\"\n",
		             lastFrame + 1, answered, compared, comparedOwn, desyncFrame, serverDesyncFrame, static_cast<unsigned long long>(feed.messages),
		             feed.dropped.size(), static_cast<unsigned long long>(st.datagramsIn), static_cast<unsigned long long>(st.datagramsOut),
		             static_cast<unsigned long long>(st.resent), static_cast<unsigned long long>(st.damaged), static_cast<unsigned long long>(st.badMessages), why.c_str());
		for (const auto& kv : feed.dropped) std::fprintf(stderr, "BARSIM_WATCH_DROPPED %s x%llu\n", kv.first.c_str(), static_cast<unsigned long long>(kv.second));
		if (log != nullptr) { std::fprintf(log, "# stop: %s\n", why.c_str()); std::fclose(log); log = nullptr; }
		client.Stop("Command Engine spectator: " + why);
		feed.CloseDemo();
	}
};

}  // namespace barsim
