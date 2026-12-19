// BAR native simulation, Godot binding: watching a live Recoil match
// (barsim_recoil_watch.h). Follows Recoil's rules (GPL v2 or later).
#include "barsim_recoil_watch.h"

#include <atomic>
#include <chrono>
#include <algorithm>
#include <cmath>
#include <limits>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/char_string.hpp>

#include "barsim_native.h"
#include "lan_spectator.h"

int BarsimRunMain(int argc, char** argv);   // sim/tools/barsim_run.cpp, built as a library

namespace godot {
namespace {

std::string Utf8(const String& s) {
	const CharString c = s.utf8();
	return std::string(c.get_data(), size_t(c.length()));
}

// one watch at a time in a process (the runner's sink of sync writes is one)
std::atomic<BarRecoilWatch*> g_owner{nullptr};

}  // namespace

void BarRecoilWatch::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start", "config"), &BarRecoilWatch::start);
	ClassDB::bind_method(D_METHOD("state"), &BarRecoilWatch::state);
	ClassDB::bind_method(D_METHOD("submit_order", "selection", "command_id", "params", "options"), &BarRecoilWatch::submit_order, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("provide_scenario", "path"), &BarRecoilWatch::provide_scenario);
	ClassDB::bind_method(D_METHOD("attach", "sim"), &BarRecoilWatch::attach);
	ClassDB::bind_method(D_METHOD("detach"), &BarRecoilWatch::detach);
	ClassDB::bind_method(D_METHOD("advance", "frames", "budget_usec"), &BarRecoilWatch::advance);
	ClassDB::bind_method(D_METHOD("stop"), &BarRecoilWatch::stop);
	ClassDB::bind_method(D_METHOD("last_error"), &BarRecoilWatch::last_error);
}

BarRecoilWatch::~BarRecoilWatch() { stop(); }

bool BarRecoilWatch::start(const Dictionary& config) {
	std::lock_guard<std::mutex> lock(mutex_);
	if (thread_.joinable()) { error_ = "already started"; return false; }
	const std::string host = Utf8(String(config.get("host", "")));
	const int64_t port = int64_t(config.get("port", int64_t(barsim::lan_spectator::DEFAULT_PORT)));
	// (rule 1, said here at once; the connection checks it again before it sends)
	if (!barsim::lan_spectator::IsPrivateLanAddress(host)) { error_ = "refused: " + host + " is not a numeric loopback or private address"; return false; }
	if (port <= 0 || port > 65535) { error_ = "bad port"; return false; }
	const std::string name = Utf8(String(config.get("name", "CommandEngineWatch")));
	const std::string password = Utf8(String(config.get("password", "")));
	const std::string dir = Utf8(String(config.get("work_dir", "")));
	if (name.empty() || name.find(',') != std::string::npos || password.find(',') != std::string::npos || dir.empty()) { error_ = "bad name, password or work_dir"; return false; }
	const String role = config.get("role", "spectator");
	if (role != "spectator" && role != "player") { error_ = "unknown match role"; return false; }
	const bool player = role == "player";
	if (player && String(config.get("protocol", "")) != barsim::lan_spectator::PLAYER_VERSION) {
		error_ = "playing requires the supported Recoil 2026.09.03 protocol";
		return false;
	}
#ifndef BARSIM_SYNC_WRITES
	if (player) { error_ = "playing requires a native library with independent Recoil sync checksums"; return false; }
#endif
	BarRecoilWatch* none = nullptr;
	if (!g_owner.compare_exchange_strong(none, this)) { error_ = "another watch is running in this process"; return false; }
	hooks_.owner = this;
	barsim::WatchHooks() = &hooks_;
	const std::string target = (host.find(':') != std::string::npos ? "[" + host + "]" : host) + ":" + std::to_string(port);
	playing_ = player;
	player_id_ = team_id_ = ally_team_id_ = -1;
	frame_ = desync_frame_ = server_frame_ = server_desync_frame_ = -1;
	answered_ = compared_ = 0;
	pending_orders_.clear();
	scenario_given_ = false;
	scenario_path_.clear();
	stop_.clear();
	std::vector<std::string> args = {"barsim_run", (playing_ ? "--play-recoil=" : "--watch-recoil=") + target + "," + name + (password.empty() ? "" : "," + password),
	                                  "--watch-demo=" + dir + "/live.sdf", "--watch-log=" + dir + "/answers.txt"};
	if (int64_t(config.get("frames", int64_t(0))) > 0) args.push_back("--watch-frames=" + std::to_string(int64_t(config["frames"])));
	args.push_back("-");
	args.push_back(dir + "/trace.jsonl");
	demo_path_ = dir + "/live.sdf";
	state_ = "connecting";
	error_.clear();
	quit_ = false;
	ended_ = false;
	pause_ = true;
	allowed_ = 0;
	thread_ = std::thread([this, args] { run(args); });
	return true;
}

void BarRecoilWatch::run(std::vector<std::string> args) {
	std::vector<char*> argv;
	for (std::string& a : args) argv.push_back(a.data());
	argv.push_back(nullptr);
	const int code = BarsimRunMain(int(args.size()), argv.data());
	std::lock_guard<std::mutex> lock(mutex_);
	if (state_ != "ended") {
		// (it ended before the match was set up: refused, unreachable, no scenario)
		state_ = "ended";
		if (stop_.empty()) stop_ = "the runner ended (" + std::to_string(code) + ")";
	}
	ended_ = true;
	changed_.notify_all();
}

Dictionary BarRecoilWatch::state() const {
	std::lock_guard<std::mutex> lock(mutex_);
	Dictionary d;
	d["state"] = String(state_.c_str());
	d["role"] = playing_ ? "player" : "spectator";
	d["player_id"] = player_id_;
	d["team_id"] = team_id_;
	d["ally_team_id"] = ally_team_id_;
	d["demo_path"] = String(demo_path_.c_str());
	d["frame"] = frame_;
	d["answered"] = answered_;
	d["compared"] = compared_;
	d["desync_frame"] = desync_frame_;
	d["server_frame"] = server_frame_;
	d["server_desync_frame"] = server_desync_frame_;
	d["stop"] = String::utf8(stop_.c_str());
	d["error"] = String::utf8(error_.c_str());
#ifdef BARSIM_SYNC_WRITES
	d["checked"] = true;
#else
	d["checked"] = false;
#endif
	return d;
}

void BarRecoilWatch::StopReason(const std::string& why) {
	std::lock_guard<std::mutex> lock(mutex_);
	stop_ = why;
}

void BarRecoilWatch::PlayerSeat(int player, int team, int ally) {
	std::lock_guard<std::mutex> lock(mutex_);
	player_id_ = player;
	team_id_ = team;
	ally_team_id_ = ally;
}

std::vector<std::vector<uint8_t>> BarRecoilWatch::TakePlayerMessages() {
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<std::vector<uint8_t>> out;
	out.swap(pending_orders_);
	return out;
}

bool BarRecoilWatch::submit_order(const PackedInt32Array& selection, int64_t commandId,
                                  const PackedFloat32Array& params, int64_t options) {
	std::lock_guard<std::mutex> lock(mutex_);
	const auto refuse = [this](const char* reason) { error_ = reason; return false; };
	if (!playing_ || !parked_ || !sim_ || quit_ || ended_ || state_ == "ended" || team_id_ < 0 || player_id_ < 0)
		return refuse("no active stock player seat");
	if (frame_ < 0 || server_frame_ > frame_ + 2) return refuse("waiting for the current server frame");
	const auto* team = sim_->GetTeam(team_id_);
	if (!team || team->isDead || sim_->AllyTeamOf(team_id_) != ally_team_id_)
		return refuse("the local team cannot issue orders");
	if (selection.is_empty() || selection.size() > 32000 || pending_orders_.size() >= 256)
		return refuse("empty selection or full order queue");
	// Stop, Move, Fight, Attack and ordinary build orders. Only the local
	// player's queued/unqueued controls are encoded here.
	if (options != 0 && options != 32) return refuse("unsupported order modifiers");
	if (commandId <= std::numeric_limits<int32_t>::min() || commandId > std::numeric_limits<int32_t>::max())
		return refuse("unsupported command");
	const int id = int(commandId);
	const int64_t n = params.size();
	const bool build = id < 0;
	const bool targetUnit = id == 20 && n == 1;
	if (!(id == 0 && n == 0) && !((id == 10 || id == 16 || id == 20) && n == 3) &&
	    !targetUnit && !(build && (n == 0 || n == 3 || n == 4)))
		return refuse("unsupported player order or parameters");
	std::vector<float> args;
	for (int64_t i = 0; i < n; ++i) {
		if (!std::isfinite(params[i])) return refuse("invalid order position");
		args.push_back(params[i]);
	}
	if (n >= 3 && (args[0] < 0 || args[2] < 0 || args[0] > sim_->GetMap().mapx * 8 || args[2] > sim_->GetMap().mapy * 8))
		return refuse("position is outside the map");
	if (build && (!sim_->Defs().Find(-id) || (n == 4 && (args[3] < 0 || args[3] > 3 || std::floor(args[3]) != args[3]))))
		return refuse("unknown build order or facing");
	if (targetUnit) {
		if (args[0] < 0 || args[0] > 32767 || std::floor(args[0]) != args[0]) return refuse("invalid attack target");
		const auto* target = sim_->GetUnit(int(args[0]));
		if (!target || target->isDead || sim_->AllyTeamsAllied(ally_team_id_, target->allyTeam) || !sim_->UnitVisibleTo(ally_team_id_, *target))
			return refuse("attack requires a visible enemy");
	}
	std::vector<int> units; units.reserve(size_t(selection.size()));
	for (int64_t i = 0; i < selection.size(); ++i) {
		const auto* unit = sim_->GetUnit(selection[i]);
		if (!unit || unit->isDead || unit->team != team_id_) return refuse("selection must belong to the local player");
		if (build && (!unit->def || std::find(unit->def->buildOptions.begin(), unit->def->buildOptions.end(), -id) == unit->def->buildOptions.end()))
			return refuse("the selected unit cannot build that definition");
		if (build && n == 0 && !unit->def->isFactory)
			return refuse("a build order without a position requires a factory");
		units.push_back(selection[i]);
	}
	auto select = barsim::lan_spectator::PlayerSelect(uint8_t(player_id_), units);
	auto cmd = barsim::lan_spectator::PlayerCommand(uint8_t(player_id_), id, uint8_t(options), args);
	if (select.empty() || cmd.empty()) return refuse("order cannot be represented by the stock protocol");
	pending_orders_.push_back(std::move(select));
	pending_orders_.push_back(std::move(cmd));
	error_.clear();
	return true;
}

void BarRecoilWatch::provide_scenario(const String& path) {
	std::lock_guard<std::mutex> lock(mutex_);
	scenario_path_ = Utf8(path);
	scenario_given_ = true;
	changed_.notify_all();
}

bool BarRecoilWatch::ScenarioFor(const std::string& demoPath, std::string& scenarioPath) {
	std::unique_lock<std::mutex> lock(mutex_);
	demo_path_ = demoPath;
	state_ = "need_scenario";
	changed_.wait(lock, [this] { return scenario_given_ || quit_; });
	if (quit_) return false;
	scenarioPath = scenario_path_;
	state_ = "loading";
	return !scenarioPath.empty();
}

void BarRecoilWatch::Ready(barsim::Sim& sim, barsim::lua::LuaHost* host) {
	std::lock_guard<std::mutex> lock(mutex_);
	sim_ = &sim;
	host_ = host;
	state_ = "ready";
}

bool BarRecoilWatch::Gate(bool begin) {
	std::unique_lock<std::mutex> lock(mutex_);
	if (state_ == "ready") state_ = "watching";
	// (waiting for the server with a frame allowed: the reader need not wait)
	starved_ = !begin;
	if (starved_) changed_.notify_all();
	// (while the reader holds the Sim, or has allowed no frame)
	while (!quit_ && (pause_ || (begin && allowed_ <= 0))) {
		parked_ = true;
		changed_.notify_all();
		changed_.wait(lock);
	}
	parked_ = false;
	if (quit_) return false;
	if (begin) { --allowed_; ++begun_; }
	return true;
}

void BarRecoilWatch::Frame(int f, int answered, int compared, int desyncFrame, int serverFrame, int serverDesyncFrame) {
	std::lock_guard<std::mutex> lock(mutex_);
	frame_ = f;
	answered_ = answered;
	compared_ = compared;
	desync_frame_ = desyncFrame;
	server_frame_ = serverFrame;
	server_desync_frame_ = serverDesyncFrame;
}

void BarRecoilWatch::UnitEvent(const barsim::Sim::UnitEvent& ev) {
	std::lock_guard<std::mutex> lock(mutex_);
	if (attached_) unit_events_.push_back(ev);
	if (unit_events_.size() > 100000) unit_events_.erase(unit_events_.begin(), unit_events_.begin() + 50000);
}

std::vector<barsim::Sim::UnitEvent> BarRecoilWatch::TakeUnitEvents() {
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<barsim::Sim::UnitEvent> out;
	out.swap(unit_events_);
	return out;
}

void BarRecoilWatch::Ended(const std::string& why) {
	std::unique_lock<std::mutex> lock(mutex_);
	state_ = "ended";
	stop_ = why;
	// the Sim goes when this returns: whoever draws it lets go first
	parked_ = true;
	changed_.notify_all();
	changed_.wait(lock, [this] { return !attached_ || quit_; });
	sim_ = nullptr;
	host_ = nullptr;
}

bool BarRecoilWatch::Stopping() {
	std::lock_guard<std::mutex> lock(mutex_);
	return quit_;
}

bool BarRecoilWatch::attach(const Ref<BarSimNative>& sim) {
	if (sim.is_null()) return false;
	{
		std::unique_lock<std::mutex> lock(mutex_);
		if (sim_ == nullptr || state_ == "ended" || attached_) { error_ = "nothing to draw yet"; return false; }
		// (the runner waits at its gate: nothing has been allowed)
		changed_.wait(lock, [this] { return parked_ || quit_; });
		if (quit_) return false;
		attached_ = true;
	}
	if (!sim->watch_adopt(sim_, this)) {
		std::lock_guard<std::mutex> lock(mutex_);
		attached_ = false;
		error_ = "the simulation would not take the watch";
		return false;
	}
	drawn_ = sim;
	return true;
}

void BarRecoilWatch::detach() {
	if (drawn_.is_valid()) {
		drawn_->watch_release();
		drawn_.unref();
	}
	std::lock_guard<std::mutex> lock(mutex_);
	attached_ = false;
	changed_.notify_all();
}

int64_t BarRecoilWatch::advance(int64_t frames, int64_t budget_usec) {
	std::unique_lock<std::mutex> lock(mutex_);
	if (sim_ == nullptr || ended_ || state_ == "ended") return 0;
	const int64_t before = begun_;
	allowed_ = frames;
	pause_ = false;
	changed_.notify_all();
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(budget_usec);
	// until the frames are done and the runner waits again, or the time is up
	starved_ = false;
	while (!(allowed_ <= 0 && parked_) && !starved_ && state_ != "ended") {
		if (changed_.wait_until(lock, deadline) == std::cv_status::timeout) break;
	}
	// then hold it: it stops at its next gate (between frames, or while it waits
	// for the server)
	pause_ = true;
	allowed_ = 0;
	changed_.notify_all();
	changed_.wait(lock, [this] { return parked_ || state_ == "ended" || ended_; });
	const int64_t done = begun_ - before;
	const bool held = parked_ && sim_ != nullptr;
	lock.unlock();
	// what the frames made (units, combat), taken by the view while the runner
	// waits: before anything is published of them
	if (held && drawn_.is_valid()) {
		drawn_->drain_events();
		drawn_->collect_combat_events();
	}
	return done;
}

void BarRecoilWatch::stop() {
	detach();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		quit_ = true;
		changed_.notify_all();
	}
	if (thread_.joinable()) thread_.join();
	if (g_owner.load() == this) {
		barsim::WatchHooks() = nullptr;
		g_owner = nullptr;
	}
}

String BarRecoilWatch::last_error() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return String::utf8(error_.c_str());
}

}  // namespace godot
