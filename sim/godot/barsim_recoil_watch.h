// BAR native simulation, Godot binding for a stock Recoil private LAN match.
// Supports spectator and player sessions (sim/net_crossplay/README.md).
// Follows Recoil's rules (GPL v2 or later).
//
// `BarRecoilWatch` runs the command-line runner's own watch (sim/tools/barsim_run.cpp
// with --watch-recoil or --play-recoil, built here as BarsimRunMain) on a thread of
// its own: the same set-up of the match, the same frames, the same checksum. A
// BarSimNative is given the runner's simulation to draw (attach): it reads it only
// while the runner waits between frames (advance). Player orders travel to the
// stock server and return through the same broadcast path as other players.
//
// The checksum the server is answered with needs a library built with
// BARSIM_SYNC_WRITES; in one without, the watch is drawn but not checked
// (state()["checked"] is false) and nothing is answered. Player sessions
// require the checked build.
#pragma once

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include "barsim/sim.h"
#include "barsim_native.h"
#include "barsim_run_watch.h"

namespace godot {

class BarRecoilWatch : public RefCounted {
	GDCLASS(BarRecoilWatch, RefCounted)

protected:
	static void _bind_methods();

public:
	~BarRecoilWatch() override;

	// host, port, name, password, work_dir and optional frame limit. Spectator
	// is the default. A player also passes role="player" and protocol="2026.09.03".
	// Only numeric loopback or private addresses are accepted.
	bool start(const Dictionary& config);
	// {"state": "connecting" | "need_scenario" | "loading" | "ready" | "watching"
	// | "ended", "demo_path", "frame", "answered", "compared", "desync_frame",
	// "stop", "checked", "role", "player_id", "team_id", "ally_team_id"}
	Dictionary state() const;
	bool submit_order(const PackedInt32Array& selection, int64_t command_id, const PackedFloat32Array& params, int64_t options);
	void PlayerSeat(int player, int team, int ally);
	void StopReason(const std::string& why);
	std::vector<std::vector<uint8_t>> TakePlayerMessages();
	// the scenario made from demo_path (sim/oracle/demo.py scenario)
	void provide_scenario(const String& path);
	// the runner's simulation to draw (state "ready" or later)
	bool attach(const Ref<BarSimNative>& sim);
	void detach();
	// lets the runner simulate up to `frames` frames that have come, for at most
	// `budget_usec`; returns how many it did. The Sim is not touched once this returns.
	int64_t advance(int64_t frames, int64_t budget_usec);
	// ends the watch (QUIT to the server) and waits for the runner
	void stop();
	String last_error() const;

	// the runner's hooks (barsim::RecoilWatchHooks; called on the runner's thread)
	bool ScenarioFor(const std::string& demoPath, std::string& scenarioPath);
	void Ready(barsim::Sim& sim, barsim::lua::LuaHost* host);
	bool Gate(bool begin);
	void Frame(int f, int answered, int compared, int desyncFrame, int serverFrame, int serverDesyncFrame);
	void UnitEvent(const barsim::Sim::UnitEvent& ev);
	void Ended(const std::string& why);
	bool Stopping();

	// for BarSimNative: the unit events the runner took, since the last call
	std::vector<barsim::Sim::UnitEvent> TakeUnitEvents();

private:
	void run(std::vector<std::string> args);
	// (GDCLASS takes one base: the hooks are a member that passes the calls on)
	struct Hooks : barsim::RecoilWatchHooks {
		BarRecoilWatch* owner = nullptr;
		bool ScenarioFor(const std::string& d, std::string& s) override { return owner->ScenarioFor(d, s); }
		void Ready(barsim::Sim& sim, barsim::lua::LuaHost* host) override { owner->Ready(sim, host); }
		bool Gate(bool begin) override { return owner->Gate(begin); }
		void Frame(int f, int a, int c, int d, int serverFrame, int serverDesync) override { owner->Frame(f, a, c, d, serverFrame, serverDesync); }
		void UnitEvent(const barsim::Sim::UnitEvent& ev) override { owner->UnitEvent(ev); }
		void Ended(const std::string& why) override { owner->Ended(why); }
		bool Stopping() override { return owner->Stopping(); }
		void PlayerSeat(int p, int t, int a) override { owner->PlayerSeat(p, t, a); }
		void StopReason(const std::string& why) override { owner->StopReason(why); }
		std::vector<std::vector<uint8_t>> TakePlayerMessages() override { return owner->TakePlayerMessages(); }
	} hooks_;

	mutable std::mutex mutex_;
	std::condition_variable changed_;
	std::thread thread_;
	std::string state_ = "idle", error_, demo_path_, scenario_path_, stop_;
	bool scenario_given_ = false, parked_ = false, pause_ = true, quit_ = false, attached_ = false, ended_ = false, starved_ = false;
	int64_t allowed_ = 0, begun_ = 0;
	int server_frame_ = -1, server_desync_frame_ = -1;
	int frame_ = -1, answered_ = 0, compared_ = 0, desync_frame_ = -1;
	bool playing_ = false;
	int player_id_ = -1, team_id_ = -1, ally_team_id_ = -1;
	std::vector<std::vector<uint8_t>> pending_orders_;
	barsim::Sim* sim_ = nullptr;
	barsim::lua::LuaHost* host_ = nullptr;
	Ref<BarSimNative> drawn_;
	std::vector<barsim::Sim::UnitEvent> unit_events_;
};

}  // namespace godot
