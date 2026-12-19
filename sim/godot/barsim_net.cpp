// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include "barsim_net.h"
#include "barsim_skirmish_ai.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

#include <godot_cpp/core/class_db.hpp>

#include "barsim_source_digest.h"

namespace godot {

namespace {

constexpr size_t MAX_INBOX = size_t(64) << 20;
constexpr size_t MAX_SUBMITTED = 65536;

PackedByteArray to_packed(const lockstep::Bytes& bytes) {
	PackedByteArray out;
	out.resize(int64_t(bytes.size()));
	if (!bytes.empty()) std::memcpy(out.ptrw(), bytes.data(), bytes.size());
	return out;
}

String hash_text(uint64_t hash) {
	char buffer[17];
	std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(hash));
	return String(buffer);
}

Dictionary desync_row(const lockstep::Desync& d) {
	Dictionary row;
	row["frame"] = int64_t(d.frame);
	row["player"] = int64_t(d.player);
	row["expected"] = hash_text(d.expected);
	row["got"] = hash_text(d.got);
	return row;
}

}  // namespace

// ---- BarLockstepDatagrams -----------------------------------------------------

void BarLockstepDatagrams::_bind_methods() {
	ClassDB::bind_method(D_METHOD("write", "bytes"), &BarLockstepDatagrams::write);
	ClassDB::bind_method(D_METHOD("datagrams", "now_msec", "resend_msec", "budget", "keep_alive"), &BarLockstepDatagrams::datagrams);
	ClassDB::bind_method(D_METHOD("receive", "datagram"), &BarLockstepDatagrams::receive);
	ClassDB::bind_method(D_METHOD("take_stream"), &BarLockstepDatagrams::take_stream);
	ClassDB::bind_method(D_METHOD("unacked_bytes"), &BarLockstepDatagrams::unacked_bytes);
	ClassDB::bind_method(D_METHOD("sent_again"), &BarLockstepDatagrams::sent_again);
	ClassDB::bind_method(D_METHOD("duplicates"), &BarLockstepDatagrams::duplicates);
}

void BarLockstepDatagrams::write(const PackedByteArray& bytes) { link_.Write(bytes.ptr(), size_t(bytes.size())); }

Array BarLockstepDatagrams::datagrams(int64_t now_msec, int64_t resend_msec, int64_t budget, bool keep_alive) {
	Array out;
	for (const lockstep::Bytes& d : link_.Datagrams(now_msec, std::max<int64_t>(resend_msec, 1), size_t(std::clamp<int64_t>(budget, 1, int64_t(1) << 24)), keep_alive)) out.push_back(to_packed(d));
	return out;
}

bool BarLockstepDatagrams::receive(const PackedByteArray& datagram) { return link_.Receive(datagram.ptr(), size_t(datagram.size())); }
PackedByteArray BarLockstepDatagrams::take_stream() { return to_packed(link_.TakeStream()); }
int64_t BarLockstepDatagrams::unacked_bytes() const { return int64_t(link_.UnackedBytes()); }
int64_t BarLockstepDatagrams::sent_again() const { return int64_t(link_.ChunksSentAgain()); }
int64_t BarLockstepDatagrams::duplicates() const { return int64_t(link_.Duplicates()); }

// ---- BarLockstepSequencer -----------------------------------------------------

void BarLockstepSequencer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "match_id", "input_delay", "players", "timeout_ticks"), &BarLockstepSequencer::configure);
	ClassDB::bind_method(D_METHOD("resume", "log", "present"), &BarLockstepSequencer::resume);
	ClassDB::bind_method(D_METHOD("set_clocked", "on", "max_lag_frames"), &BarLockstepSequencer::set_clocked);
	ClassDB::bind_method(D_METHOD("clocked"), &BarLockstepSequencer::clocked);
	ClassDB::bind_method(D_METHOD("lag", "player"), &BarLockstepSequencer::lag);
	ClassDB::bind_method(D_METHOD("most_lag"), &BarLockstepSequencer::most_lag);
	ClassDB::bind_method(D_METHOD("late_inputs"), &BarLockstepSequencer::late_inputs);
	ClassDB::bind_method(D_METHOD("set_input_delay", "frames"), &BarLockstepSequencer::set_input_delay);
	ClassDB::bind_method(D_METHOD("set_hash_every", "frames"), &BarLockstepSequencer::set_hash_every);
	ClassDB::bind_method(D_METHOD("input_delay"), &BarLockstepSequencer::input_delay);
	ClassDB::bind_method(D_METHOD("hash_every"), &BarLockstepSequencer::hash_every);
	ClassDB::bind_static_method("BarLockstepSequencer", D_METHOD("count_frames", "bytes", "first"), &BarLockstepSequencer::count_frames);
	ClassDB::bind_method(D_METHOD("open_connection"), &BarLockstepSequencer::open_connection);
	ClassDB::bind_method(D_METHOD("close_connection", "connection"), &BarLockstepSequencer::close_connection);
	ClassDB::bind_method(D_METHOD("is_connected_peer", "connection"), &BarLockstepSequencer::is_connected_peer);
	ClassDB::bind_method(D_METHOD("receive", "connection", "bytes"), &BarLockstepSequencer::receive);
	ClassDB::bind_method(D_METHOD("take_outgoing", "connection"), &BarLockstepSequencer::take_outgoing);
	ClassDB::bind_method(D_METHOD("start"), &BarLockstepSequencer::start);
	ClassDB::bind_method(D_METHOD("is_started"), &BarLockstepSequencer::is_started);
	ClassDB::bind_method(D_METHOD("tick"), &BarLockstepSequencer::tick);
	ClassDB::bind_method(D_METHOD("next_frame"), &BarLockstepSequencer::next_frame);
	ClassDB::bind_method(D_METHOD("player_active", "player"), &BarLockstepSequencer::player_active);
	ClassDB::bind_method(D_METHOD("waiting_for"), &BarLockstepSequencer::waiting_for);
	ClassDB::bind_method(D_METHOD("waited_ticks"), &BarLockstepSequencer::waited_ticks);
	ClassDB::bind_method(D_METHOD("desync"), &BarLockstepSequencer::desync);
	ClassDB::bind_method(D_METHOD("log"), &BarLockstepSequencer::log);
}

void BarLockstepSequencer::configure(int64_t match_id, int64_t input_delay, int64_t players, int64_t timeout_ticks) {
	lockstep::Sequencer::Config config;
	config.matchId = uint64_t(match_id);
	config.inputDelay = uint8_t(std::clamp<int64_t>(input_delay, 1, 120));
	config.players = int(std::clamp<int64_t>(players, 1, 64));
	config.timeoutTicks = int(std::clamp<int64_t>(timeout_ticks, 1, 1 << 20));
	config.clocked = clocked_;
	config.maxLagFrames = maxLagFrames_;
	sequencer_ = std::make_unique<lockstep::Sequencer>(config);
}

bool BarLockstepSequencer::resume(const PackedByteArray& log, const PackedInt32Array& present) {
	if (!sequencer_) return false;
	std::vector<int> players;
	for (int64_t i = 0; i < present.size(); ++i) players.push_back(present[i]);
	return sequencer_->Resume(lockstep::Bytes(log.ptr(), log.ptr() + log.size()), players);
}

void BarLockstepSequencer::set_clocked(bool on, int64_t max_lag_frames) {
	clocked_ = on;
	maxLagFrames_ = int(std::clamp<int64_t>(max_lag_frames, 1, 1 << 20));
}
bool BarLockstepSequencer::clocked() const { return sequencer_ ? sequencer_->Clocked() : clocked_; }
int64_t BarLockstepSequencer::lag(int64_t player) const { return sequencer_ ? sequencer_->Lag(int(std::clamp<int64_t>(player, -1, 255))) : 0; }
int64_t BarLockstepSequencer::most_lag() const { return sequencer_ ? sequencer_->MostLag() : 0; }
int64_t BarLockstepSequencer::late_inputs() const { return sequencer_ ? sequencer_->LateInputs() : 0; }

void BarLockstepSequencer::set_input_delay(int64_t frames) { if (sequencer_) sequencer_->SetInputDelay(int(std::clamp<int64_t>(frames, 1, lockstep::MAX_INPUT_DELAY))); }
void BarLockstepSequencer::set_hash_every(int64_t frames) { if (sequencer_) sequencer_->SetHashEvery(int(std::clamp<int64_t>(frames, 1, lockstep::MAX_HASH_EVERY))); }
int64_t BarLockstepSequencer::input_delay() const { return sequencer_ ? sequencer_->InputDelay() : 0; }
int64_t BarLockstepSequencer::hash_every() const { return sequencer_ ? sequencer_->HashEvery() : 0; }

int64_t BarLockstepSequencer::count_frames(const PackedByteArray& bytes, int64_t first) {
	lockstep::StreamDecoder decoder;
	decoder.Push(bytes.ptr(), size_t(bytes.size()));
	lockstep::Message m;
	int64_t count = 0;
	size_t used = 0;
	for (;;) {
		const lockstep::StreamDecoder::Result r = decoder.Next(m);
		if (r == lockstep::StreamDecoder::Result::Malformed) return -1;
		if (r == lockstep::StreamDecoder::Result::NeedMore) break;
		if (m.type != lockstep::MsgType::Frame || int64_t(m.frame.frame) != first + count) return -1;
		size_t length = 0;
		for (int i = 0; i < 4; ++i) length |= size_t(bytes[int64_t(used) + i]) << (8 * i);
		used += 4 + length;
		++count;
	}
	return used == size_t(bytes.size()) ? count : -1;
}

int64_t BarLockstepSequencer::open_connection() { return sequencer_ ? sequencer_->Connect() : -1; }

void BarLockstepSequencer::close_connection(int64_t connection) {
	if (sequencer_) sequencer_->Disconnect(int(connection));
}

bool BarLockstepSequencer::is_connected_peer(int64_t connection) const { return sequencer_ && sequencer_->Connected(int(connection)); }

bool BarLockstepSequencer::receive(int64_t connection, const PackedByteArray& bytes) {
	return sequencer_ && sequencer_->Receive(int(connection), bytes.ptr(), size_t(bytes.size()));
}

PackedByteArray BarLockstepSequencer::take_outgoing(int64_t connection) {
	return sequencer_ ? to_packed(sequencer_->TakeOutgoing(int(connection))) : PackedByteArray();
}

void BarLockstepSequencer::start() { if (sequencer_) sequencer_->Start(); }
bool BarLockstepSequencer::is_started() const { return sequencer_ && sequencer_->Started(); }
void BarLockstepSequencer::tick() { if (sequencer_) sequencer_->Tick(); }
int64_t BarLockstepSequencer::next_frame() const { return sequencer_ ? sequencer_->NextFrame() : 0; }
bool BarLockstepSequencer::player_active(int64_t player) const { return sequencer_ && sequencer_->PlayerActive(int(player)); }

PackedInt32Array BarLockstepSequencer::waiting_for() const {
	PackedInt32Array out;
	if (sequencer_) for (const int player : sequencer_->WaitingFor()) out.push_back(player);
	return out;
}

int64_t BarLockstepSequencer::waited_ticks() const { return sequencer_ ? sequencer_->WaitedTicks() : 0; }

Dictionary BarLockstepSequencer::desync() const {
	return (sequencer_ && sequencer_->HasDesync()) ? desync_row(sequencer_->FirstDesync()) : Dictionary();
}

PackedByteArray BarLockstepSequencer::log() const { return sequencer_ ? to_packed(sequencer_->Log()) : PackedByteArray(); }

// ---- BarLockstepGame ------------------------------------------------------------

void BarLockstepGame::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "sim", "team_of_player"), &BarLockstepGame::setup);
	ClassDB::bind_method(D_METHOD("join", "player", "match_id"), &BarLockstepGame::join);
	ClassDB::bind_method(D_METHOD("order_unit", "unit_id", "command_id", "params", "options"), &BarLockstepGame::order_unit);
	ClassDB::bind_method(D_METHOD("give_units", "unit_ids", "to_team"), &BarLockstepGame::give_units);
	ClassDB::bind_method(D_METHOD("share_resources", "to_team", "metal", "energy"), &BarLockstepGame::share_resources);
	ClassDB::bind_method(D_METHOD("resign"), &BarLockstepGame::resign);
	ClassDB::bind_method(D_METHOD("send_lua_message", "message"), &BarLockstepGame::send_lua_message);
	ClassDB::bind_method(D_METHOD("set_pregame", "on"), &BarLockstepGame::set_pregame);
	ClassDB::bind_method(D_METHOD("in_pregame"), &BarLockstepGame::in_pregame);
	ClassDB::bind_method(D_METHOD("start_position", "ready", "x", "z"), &BarLockstepGame::start_position);
	ClassDB::bind_method(D_METHOD("start_positions"), &BarLockstepGame::start_positions);
	ClassDB::bind_method(D_METHOD("ai_messages"), &BarLockstepGame::ai_messages);
	ClassDB::bind_method(D_METHOD("take"), &BarLockstepGame::take);
	ClassDB::bind_method(D_METHOD("report_presence", "away"), &BarLockstepGame::report_presence);
	ClassDB::bind_method(D_METHOD("resume"), &BarLockstepGame::resume);
	ClassDB::bind_method(D_METHOD("received_frames"), &BarLockstepGame::received_frames);
	ClassDB::bind_method(D_METHOD("frames_from", "first"), &BarLockstepGame::frames_from);
	ClassDB::bind_method(D_METHOD("is_caught_up"), &BarLockstepGame::is_caught_up);
	ClassDB::bind_method(D_METHOD("catch_up_now"), &BarLockstepGame::catch_up_now);
	ClassDB::bind_method(D_METHOD("welcomed_at"), &BarLockstepGame::welcomed_at);
	ClassDB::bind_method(D_METHOD("is_clocked"), &BarLockstepGame::is_clocked);
	ClassDB::bind_method(D_METHOD("hash_every"), &BarLockstepGame::hash_every);
	ClassDB::bind_method(D_METHOD("load"), &BarLockstepGame::load);
	ClassDB::bind_method(D_METHOD("set_step_delay", "usec"), &BarLockstepGame::set_step_delay);
	ClassDB::bind_method(D_METHOD("submit_raw", "bytes"), &BarLockstepGame::submit_raw);
	ClassDB::bind_method(D_METHOD("receive", "bytes"), &BarLockstepGame::receive);
	ClassDB::bind_method(D_METHOD("pump"), &BarLockstepGame::pump);
	ClassDB::bind_method(D_METHOD("take_outgoing"), &BarLockstepGame::take_outgoing);
	ClassDB::bind_method(D_METHOD("leave"), &BarLockstepGame::leave);
	ClassDB::bind_method(D_METHOD("frames_waiting"), &BarLockstepGame::frames_waiting);
	ClassDB::bind_method(D_METHOD("next_frame"), &BarLockstepGame::next_frame);
	ClassDB::bind_method(D_METHOD("advance", "frames"), &BarLockstepGame::advance);
	ClassDB::bind_method(D_METHOD("begin_advance", "frames", "whole"), &BarLockstepGame::begin_advance, DEFVAL(1), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("is_advancing"), &BarLockstepGame::is_advancing);
	ClassDB::bind_method(D_METHOD("settle"), &BarLockstepGame::settle);
	ClassDB::bind_method(D_METHOD("is_welcomed"), &BarLockstepGame::is_welcomed);
	ClassDB::bind_method(D_METHOD("has_failed"), &BarLockstepGame::has_failed);
	ClassDB::bind_method(D_METHOD("input_delay"), &BarLockstepGame::input_delay);
	ClassDB::bind_method(D_METHOD("desync"), &BarLockstepGame::desync);
	ClassDB::bind_method(D_METHOD("last_hash"), &BarLockstepGame::last_hash);
	ClassDB::bind_method(D_METHOD("recent_hashes"), &BarLockstepGame::recent_hashes);
	ClassDB::bind_method(D_METHOD("hash_sections"), &BarLockstepGame::hash_sections);
	ClassDB::bind_method(D_METHOD("unit_report"), &BarLockstepGame::unit_report);
	ClassDB::bind_method(D_METHOD("take_events"), &BarLockstepGame::take_events);
	ClassDB::bind_method(D_METHOD("take_journal"), &BarLockstepGame::take_journal);
	ClassDB::bind_method(D_METHOD("apply_frame", "bytes"), &BarLockstepGame::apply_frame);
	ClassDB::bind_static_method("BarLockstepGame", D_METHOD("source_digest"), &BarLockstepGame::source_digest);
}

// (a step may still be under way on the simulation's thread with this in its hands)
BarLockstepGame::~BarLockstepGame() {
	if (native_.is_valid()) native_->ahead_.Settle();
}

String BarLockstepGame::source_digest() { return String(BARSIM_SOURCE_DIGEST); }

bool BarLockstepGame::setup(const Ref<BarSimNative>& sim, const PackedInt32Array& team_of_player) {
	if (sim.is_null() || !sim->sim_ || native_.is_valid() || team_of_player.size() > 64) return false;
	native_ = sim;
	for (int64_t i = 0; i < team_of_player.size(); ++i) {
		seats_.emplace_back();
		seats_.back().team = team_of_player[i];
	}
	return true;
}

bool BarLockstepGame::join(int64_t player, int64_t match_id) {
	if (native_.is_null() || peer_ || (player != lockstep::OBSERVER && (player < 0 || player >= int64_t(seats_.size())))) return false;
	player_ = int(player);
	peer_ = std::make_unique<lockstep::Peer>(*this, uint8_t(player), uint64_t(match_id));
	refresh();
	return true;
}

int BarLockstepGame::team_of(int player) const {
	if (player < 0 || size_t(player) >= seats_.size()) return -1;
	const Seat& seat = seats_[size_t(player)];
	return (seat.here && !seat.resigned) ? seat.team : -1;
}

// ---- what this player asks for ----

bool BarLockstepGame::submit(const barsim::PlayerAction& action) {
	lockstep::Bytes bytes;
	if (!peer_ || player_ == lockstep::OBSERVER || submitted_.size() >= MAX_SUBMITTED || !barsim::EncodeAction(action, bytes)) return false;
	submitted_.push_back(std::move(bytes));
	return true;
}

void BarLockstepGame::flush_order() {
	if (!gathered_) return;
	gathered_ = false;
	submit(gathering_);
}

bool BarLockstepGame::order_unit(int64_t unit_id, int64_t command_id, const PackedFloat32Array& params, int64_t options) {
	if (!peer_ || player_ == lockstep::OBSERVER || params.size() > barsim::Command::MAX_PARAMS || options < 0 || options > 255) return false;
	if (unit_id < 0 || unit_id > 31999 || command_id < INT32_MIN || command_id > INT32_MAX) return false;
	barsim::Command c;
	c.id = int(command_id);
	c.options = uint8_t(options);
	c.numParams = int(params.size());
	for (int i = 0; i < c.numParams; ++i) c.params[i] = params[i];
	lockstep::Bytes checked;
	if (!barsim::EncodeAction(barsim::PlayerAction::Order({int(unit_id)}, c), checked)) return false;
	if (gathered_) {
		const barsim::Command& g = gathering_.command;
		const bool alike = g.id == c.id && g.options == c.options && g.numParams == c.numParams
			&& std::memcmp(g.params, c.params, sizeof(float) * size_t(c.numParams)) == 0;
		if (alike && gathering_.units.size() < barsim::PlayerAction::MAX_UNITS) {
			gathering_.units.push_back(int(unit_id));
			return true;
		}
		flush_order();
	}
	gathering_ = barsim::PlayerAction::Order({int(unit_id)}, c);
	gathered_ = true;
	return true;
}

bool BarLockstepGame::give_units(const PackedInt32Array& unit_ids, int64_t to_team) {
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::GiveUnits;
	a.toTeam = int(to_team);
	for (int64_t i = 0; i < unit_ids.size(); ++i) a.units.push_back(unit_ids[i]);
	return submit(a);
}

bool BarLockstepGame::share_resources(int64_t to_team, double metal, double energy) {
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::ShareResources;
	a.toTeam = int(to_team);
	a.metal = float(metal);
	a.energy = float(energy);
	return submit(a);
}

bool BarLockstepGame::resign() {
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::Resign;
	return submit(a);
}

void BarLockstepGame::set_pregame(bool on) {
	if (peer_) return;
	pregame_ = on;
	ready_.assign(seats_.size(), false);
}

bool BarLockstepGame::start_position(int64_t ready, double x, double z) {
	if (!pregame_) return false;
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::StartPosition;
	a.ready = int(ready);
	a.metal = float(x);
	a.energy = float(z);
	return submit(a);
}

Array BarLockstepGame::start_positions() const {
	if (native_.is_valid()) native_->ahead_.Settle();
	Array rows;
	for (const Dictionary& row : starts_) rows.push_back(row);
	return rows;
}

// NETMSG_STARTPOS on every machine, in the frame's order: asked of the gadgets
// (BarSimNative::start_position); one who says he is ready is counted (Step ends the
// pregame once all are)
bool BarLockstepGame::StartPosition(int player, int team, int ready, float x, float z) {
	const bool taken = native_->start_position(player, team, ready, x, z);
	if (pregame_ && ready >= 1 && player >= 0 && size_t(player) < ready_.size()) ready_[size_t(player)] = true;
	Dictionary row;
	row["frame"] = int64_t(stepped_);
	row["player"] = player;
	row["team"] = team;
	row["ready"] = ready;
	row["x"] = x;
	row["z"] = z;
	row["taken"] = taken;
	if (starts_.size() < 4096) starts_.push_back(row);
	return taken;
}

bool BarLockstepGame::send_lua_message(const PackedByteArray& message) {
	if (size_t(message.size()) > barsim::PlayerAction::MAX_MESSAGE) return false;
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::LuaMessage;
	if (!message.is_empty()) a.message.assign(reinterpret_cast<const char*>(message.ptr()), size_t(message.size()));
	return submit(a);
}

Dictionary BarLockstepGame::ai_messages() const {
	Dictionary d;
	d["sent"] = ai_sent_;
	d["too_long"] = ai_too_long_;
	if (native_.is_valid()) native_->ahead_.Settle();
	d["heard"] = lua_heard_;
	d["packets_sent"] = ai_packets_sent_;
	return d;
}

bool BarLockstepGame::take() {
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::Take;
	return submit(a);
}

bool BarLockstepGame::report_presence(bool away) {
	flush_order();
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::Presence;
	a.away = away;
	return submit(a);
}

bool BarLockstepGame::submit_raw(const PackedByteArray& bytes) {
	flush_order();
	if (!peer_ || player_ == lockstep::OBSERVER || submitted_.size() >= MAX_SUBMITTED || bytes.size() > int64_t(lockstep::MAX_ORDER_BYTES)) return false;
	submitted_.emplace_back(bytes.ptr(), bytes.ptr() + bytes.size());
	return true;
}

// ---- carried bytes ----

bool BarLockstepGame::catch_up_now() {
	if (!peer_) return false;
	native_->ahead_.Settle();
	const bool now = peer_->CatchUpNow();
	refresh();
	return now;
}

int64_t BarLockstepGame::welcomed_at() const {
	if (!peer_) return 0;
	native_->ahead_.Settle();
	return peer_->WelcomedAt();
}

void BarLockstepGame::resume() {
	if (!peer_) return;
	native_->ahead_.Settle();
	// (what came from the old one first; the bytes for it are not for the new one)
	pump();
	outbox_.clear();
	inbox_.clear();
	peer_->Resume();
	refresh();
}

PackedByteArray BarLockstepGame::frames_from(int64_t first) const {
	if (!peer_) return PackedByteArray();
	native_->ahead_.Settle();
	return to_packed(peer_->FramesFrom(int32_t(std::clamp<int64_t>(first, 0, lockstep::MAX_FRAME))));
}

Dictionary BarLockstepGame::load() const {
	if (native_.is_valid()) native_->ahead_.Settle();
	Dictionary row;
	row["step_usec"] = step_usec_;
	row["hash_usec"] = hash_usec_;
	const int count = std::min(stepped_, int32_t(COSTS));
	std::array<float, COSTS> costs = costs_;
	std::sort(costs.begin(), costs.begin() + count);
	row["p90_usec"] = (count > 0) ? double(costs[size_t((count - 1) * 9 / 10)]) : 0.0;
	return row;
}

void BarLockstepGame::set_step_delay(int64_t usec) {
	if (native_.is_valid()) native_->ahead_.Settle();
	step_delay_ = std::clamp<int64_t>(usec, 0, 1000000);
}

void BarLockstepGame::receive(const PackedByteArray& bytes) {
	if (inbox_.size() + size_t(bytes.size()) > MAX_INBOX) { failed_ = true; return; }
	inbox_.insert(inbox_.end(), bytes.ptr(), bytes.ptr() + bytes.size());
}

void BarLockstepGame::pump() {
	if (!peer_ || native_->ahead_.Busy()) return;
	native_->ahead_.Settle();
	if (!inbox_.empty()) {
		lockstep::Bytes in;
		in.swap(inbox_);
		peer_->Receive(in);
	}
	flush_order();
	// what the Lua AI run here said in the frames stepped since (its host's orders):
	// over one action's limit it reaches nobody, so every machine stays the same
	for (const std::string& said : ai_said_) {
		barsim::PlayerAction a;
		a.kind = barsim::PlayerAction::Kind::LuaMessage;
		a.message = said;
		if (said.size() <= barsim::PlayerAction::MAX_MESSAGE && submit(a)) ++ai_sent_;
		else ++ai_too_long_;
	}
	ai_said_.clear();
	for (const std::string& packet : ai_packets_) {
		barsim::PlayerAction a;
		a.kind = barsim::PlayerAction::Kind::AiPacket;
		a.message = packet;
		if (submit(a)) ++ai_packets_sent_;
	}
	ai_packets_.clear();
	for (const lockstep::Bytes& order : submitted_) peer_->Submit(order);
	submitted_.clear();
	if (leaving_) peer_->Leave();
	refresh();
}

void BarLockstepGame::refresh() {
	const lockstep::Bytes out = peer_->TakeOutgoing();
	outbox_.insert(outbox_.end(), out.begin(), out.end());
	waiting_ = int64_t(peer_->FramesWaiting());
	next_frame_ = peer_->NextFrame();
	welcomed_ = peer_->Welcomed();
	input_delay_ = peer_->InputDelay();
	received_ = peer_->ReceivedFrames();
	hash_every_ = peer_->HashEvery();
	caught_up_ = peer_->CaughtUp();
	failed_ = failed_ || peer_->Failed();
	if (!desynced_ && peer_->HasDesync()) {
		desynced_ = true;
		desync_ = peer_->FirstDesync();
	}
}

PackedByteArray BarLockstepGame::take_outgoing() {
	lockstep::Bytes out;
	out.swap(outbox_);
	return to_packed(out);
}

void BarLockstepGame::leave() {
	leaving_ = true;
	if (!peer_) return;
	native_->ahead_.Settle();
	pump();
}

// ---- simulating ----

int64_t BarLockstepGame::advance(int64_t frames) {
	if (!peer_ || frames <= 0) return 0;
	native_->ahead_.Settle();
	const int done = peer_->Advance(int(std::min<int64_t>(frames, 1 << 20)));
	refresh();
	return done;
}

void BarLockstepGame::begin_advance(int64_t frames, bool whole) {
	if (!peer_) return;
	native_->ahead_.Settle();
	native_->keep_ground_view();
	native_->keep_seen();
	native_->ahead_frame_ = native_->sim_ ? native_->sim_->Frame() + int(std::min<int64_t>(frames, peer_->FramesWaiting())) : -1;
	native_->prepared_touches_ = native_->ahead_.Touches();
	native_->ahead_.Begin([this, frames, whole] {
		// (as many as have come, fewer where somebody asks for the simulation meanwhile)
		int64_t done = 0;
		while (done < frames && (whole || done == 0 || !native_->ahead_.Hurried()) && peer_->Advance(1) > 0) ++done;
		if (done > 1) native_->ahead_.CountSteps(uint64_t(done - 1));
		native_->prepare_published();
		native_->prepare_rigs();
	});
}

bool BarLockstepGame::is_advancing() const { return native_.is_valid() && native_->ahead_.Busy(); }

void BarLockstepGame::settle() {
	if (!peer_) return;
	native_->ahead_.Settle();
	refresh();
}

Dictionary BarLockstepGame::desync() const { return desynced_ ? desync_row(desync_) : Dictionary(); }

String BarLockstepGame::last_hash() const {
	if (native_.is_valid()) native_->ahead_.Settle();
	if (native_.is_valid() && native_->sim_ && stepped_ > 0 && (hashes_.empty() || hashes_.back().first != stepped_ - 1)) return hash_text(native_->sim_->StateHash());
	return hashes_.empty() ? String() : hash_text(hashes_.back().second);
}

Array BarLockstepGame::recent_hashes() const {
	if (native_.is_valid()) native_->ahead_.Settle();
	Array rows;
	for (const auto& entry : hashes_) {
		Dictionary row;
		row["frame"] = int64_t(entry.first);
		row["hash"] = hash_text(entry.second);
		rows.push_back(row);
	}
	return rows;
}

PackedStringArray BarLockstepGame::hash_sections() const {
	PackedStringArray lines;
	if (!native_.is_valid() || !native_->sim_) return lines;
	native_->ahead_.Settle();
	for (auto row = sections_.rbegin(); row != sections_.rend(); ++row) {
		char text[64];
		std::snprintf(text, sizeof text, "frame %d hash %016llx", row->frame, static_cast<unsigned long long>(row->hash));
		std::string line = text;
		for (size_t i = 0; i < barsim::HASH_SECTIONS; ++i) {
			std::snprintf(text, sizeof text, " %s %016llx", barsim::HASH_SECTION_NAMES[i], static_cast<unsigned long long>(row->digests[i]));
			line += text;
		}
		lines.push_back(String(line.c_str()));
	}
	return lines;
}

PackedStringArray BarLockstepGame::unit_report() const {
	PackedStringArray lines;
	if (!native_.is_valid() || !native_->sim_) return lines;
	native_->ahead_.Settle();
	const std::string report = native_->sim_->UnitReport();
	size_t at = 0;
	for (size_t end; (end = report.find('\n', at)) != std::string::npos; at = end + 1) lines.push_back(String(report.substr(at, end - at).c_str()));
	return lines;
}

Array BarLockstepGame::take_events() {
	if (native_.is_valid()) native_->ahead_.Settle();
	Array rows;
	for (const Event& e : events_) {
		Dictionary row;
		row["frame"] = e.frame;
		row["kind"] = e.left ? "left" : e.joined ? "joined" : "refused";
		if (e.joined) {
			row["player"] = e.player;
		} else if (e.left) {
			row["player"] = e.player;
			row["reason"] = e.reason;
		} else {
			PackedFloat32Array params;
			for (const float p : e.params) params.push_back(p);
			PackedInt32Array units;
			for (const int id : e.units) units.push_back(id);
			row["command"] = e.command;
			row["params"] = params;
			row["units"] = units;
		}
		rows.push_back(row);
	}
	events_.clear();
	return rows;
}

Array BarLockstepGame::take_journal() {
	if (native_.is_valid()) native_->ahead_.Settle();
	Array rows;
	for (const auto& entry : journal_) {
		Array row;
		row.push_back(entry.first);
		row.push_back(to_packed(entry.second));
		rows.push_back(row);
	}
	journal_.clear();
	return rows;
}

bool BarLockstepGame::apply_frame(const PackedByteArray& bytes) {
	if (native_.is_null() || peer_) return false;
	native_->ahead_.Settle();
	lockstep::StreamDecoder decoder;
	decoder.Push(bytes.ptr(), size_t(bytes.size()));
	lockstep::Message m;
	if (decoder.Next(m) != lockstep::StreamDecoder::Result::Message || m.type != lockstep::MsgType::Frame) return false;
	replaying_ = true;
	for (const lockstep::FrameEvent& e : m.frame.events) {
		if (e.type == lockstep::FrameEventType::PlayerLeft) PlayerLeft(e.player, lockstep::LeaveReason(e.reason));
		else if (e.type == lockstep::FrameEventType::PlayerJoined) PlayerJoined(e.player);
	}
	for (const lockstep::FrameOrder& o : m.frame.orders) ApplyOrder(o.player, o.payload.data(), o.payload.size());
	replaying_ = false;
	return true;
}

void BarLockstepGame::PlayerLeft(int player, lockstep::LeaveReason reason) {
	if (!replaying_) current_.events.push_back({lockstep::FrameEventType::PlayerLeft, uint8_t(player), uint8_t(reason)});
	if (player < 0 || size_t(player) >= seats_.size() || !seats_[size_t(player)].here) return;
	seats_[size_t(player)].here = false;
	Event e;
	e.left = true;
	e.player = player;
	e.reason = int(reason);
	e.frame = native_->sim_->Frame();
	events_.push_back(e);
	// a unit they drive is let go (Recoil's player who left kept steering it)
	native_->sim_->ReleaseDirectControlOf(player);
	// (PlayerRemoved knows 0 lost, 1 left, 2 kicked)
	if (native_->lua_host_ != nullptr) native_->lua_host_->PlayerLeft(player, std::min(int(reason), 2));
}

void BarLockstepGame::PlayerJoined(int player) {
	if (!replaying_) current_.events.push_back({lockstep::FrameEventType::PlayerJoined, uint8_t(player), 0});
	if (player < 0 || size_t(player) >= seats_.size() || seats_[size_t(player)].here) return;
	seats_[size_t(player)].here = true;        // (one who resigned stays it)
	Event e;
	e.joined = true;
	e.player = player;
	e.frame = native_->sim_->Frame();
	events_.push_back(e);
	if (native_->lua_host_ != nullptr) native_->lua_host_->PlayerReturned(player);
}

void BarLockstepGame::ApplyOrder(int player, const uint8_t* data, size_t size) {
	if (!replaying_) {
		lockstep::FrameOrder order;
		order.player = uint8_t(player);
		order.payload.assign(data, data + size);
		current_.orders.push_back(std::move(order));
	}
	barsim::PlayerAction a;
	if (!barsim::DecodeAction(data, size, a)) return;
	// a Lua message (NETMSG_LUAMSG) of a player of the match, heard by the gadgets as
	// Recoil hears one, whoever sent it: they check who may ask what. One who only
	// watches has no player the Lua knows, so his are nobody's.
	if ((a.kind == barsim::PlayerAction::Kind::LuaMessage || a.kind == barsim::PlayerAction::Kind::AiPacket) && (player < 0 || size_t(player) >= seats_.size())) return;
	barsim::Sim& sim = *native_->sim_;
	const int team = team_of(player);
	if (a.kind == barsim::PlayerAction::Kind::GiveUnits) {
		give(player, team, a);
		return;
	}
	if (a.kind == barsim::PlayerAction::Kind::ShareResources && (team < 0 || sim.AllyTeamOf(a.toTeam) != sim.AllyTeamOf(team))) return;
	const int taken = barsim::ApplyAction(sim, *this, player, team, a);
	if (taken == 0 && a.kind == barsim::PlayerAction::Kind::UnitOrders && player == player_ && !replaying_ && events_.size() < 4096) {
		Event e;
		e.frame = sim.Frame();
		e.command = a.command.id;
		e.params.assign(a.command.params, a.command.params + a.command.numParams);
		e.units = a.units;
		events_.push_back(e);
	}
}

// As the adapter's share_units does it in a match alone: to allies only, and with
// BAR's unit_cancel_orders_on_share (every unit stops; a factory is told, once per
// entry, to build one less) on the same frame.
void BarLockstepGame::give(int player, int team, const barsim::PlayerAction& a) {
	barsim::Sim& sim = *native_->sim_;
	if (team < 0 || a.toTeam == team || sim.GetTeam(a.toTeam) == nullptr || sim.AllyTeamOf(a.toTeam) != sim.AllyTeamOf(team)) return;
	for (const barsim::Sim::TeamDeath& death : sim.GetGameResult().teamDeaths) if (death.team == a.toTeam) return;
	ActingPlayer(player);
	for (const int id : a.units) {
		const barsim::Unit* u = sim.GetUnit(id);
		if (u == nullptr || u->team != team || u->isDead) continue;
		std::vector<int> entries;
		if (u->def->isFactory) for (const barsim::Command& c : u->queue) if (c.id < 0) entries.push_back(c.id);
		if (!sim.ChangeUnitTeam(id, a.toTeam, false) || native_->lua_host_ == nullptr) continue;
		sim.GiveOrder(id, barsim::Command::Stop());
		for (const int entry : entries) {
			barsim::Command c;
			c.id = entry;
			c.options = barsim::OPT_RIGHT;
			sim.GiveOrder(id, c);
		}
	}
}

void BarLockstepGame::Step() {
	current_.frame = stepped_;
	if (!current_.events.empty() || !current_.orders.empty()) {
		lockstep::Bytes bytes;
		lockstep::EncodeFrame(current_, bytes);
		journal_.emplace_back(native_->sim_->Frame(), std::move(bytes));
	}
	current_ = lockstep::Frame();
	using Clock = std::chrono::steady_clock;
	const Clock::time_point began = Clock::now();
	// the pregame: no step until every player still here (and not resigned) is ready
	bool pregame_frame = pregame_;
	if (pregame_) {
		bool all = true;
		for (size_t i = 0; i < seats_.size(); ++i) {
			if (seats_[i].here && !seats_[i].resigned && seats_[i].team >= 0 && !(i < ready_.size() && ready_[i])) all = false;
		}
		if (all) pregame_ = false;       // (this frame is the match's first)
		pregame_frame = pregame_;
	}
	if (!pregame_frame) native_->step(1);
	// a Lua AI this machine runs (STAI): what it said in the frame goes out as this
	// player's Lua messages (pump), heard everywhere on the frame they come back in
	if (native_->ai_controller_ && !native_->ai_deliver_) {
		for (auto& [frame, said] : native_->ai_messages_) ai_said_.push_back(std::move(said));
		native_->ai_messages_.clear();
	}
	// native AIs this machine runs (BARb): their packets go out as this player's
	if (native_->skirmish_ != nullptr && !native_->ai_packets_deliver_) {
		for (auto& [frame, packet] : native_->ai_packets_) ai_packets_.push_back(std::move(packet));
		native_->ai_packets_.clear();
	}
	if (step_delay_ > 0) std::this_thread::sleep_for(std::chrono::microseconds(step_delay_));
	const Clock::time_point stepped = Clock::now();
	const auto usec = [](Clock::duration d) { return double(std::chrono::duration_cast<std::chrono::microseconds>(d).count()); };
	step_usec_ += (usec(stepped - began) - step_usec_) * 0.05;
	// (who only watches keeps them too: what he saw can be compared)
	if (stepped_ % peer_->HashEvery() == 0) {
		hashes_.emplace_back(stepped_, native_->sim_->StateHash());
		if (hashes_.size() > size_t(HASHES)) hashes_.pop_front();
		// (the simulation keeps few of these: a copy that hears of a desync late is past them.
		// Frames before the match's first are one simulation frame, and one row)
		if (const std::vector<barsim::HashSections> rows = native_->sim_->StateHashHistory(); !rows.empty()) {
			if (!sections_.empty() && sections_.back().frame == rows.front().frame) sections_.pop_back();
			sections_.push_back(rows.front());
			if (sections_.size() > size_t(SECTIONS)) sections_.pop_front();
		}
		hash_usec_ += (usec(Clock::now() - stepped) - hash_usec_) * 0.05;
	}
	costs_[size_t(stepped_ % COSTS)] = float(usec(Clock::now() - began));
	++stepped_;
}

uint64_t BarLockstepGame::StateHash() const { return hashes_.empty() || hashes_.back().first != stepped_ - 1 ? native_->sim_->StateHash() : hashes_.back().second; }

void BarLockstepGame::ActingPlayer(int player) {
	if (native_->lua_host_ != nullptr) native_->lua_host_->SetActingPlayer(player);
}

void BarLockstepGame::ShareResources(barsim::Sim& sim, int from_team, int to_team, float metal, float energy) {
	if (native_->lua_host_ == nullptr) {
		barsim::PlayerActionHost::ShareResources(sim, from_team, to_team, metal, energy);
		return;
	}
	const barsim::Team* from = sim.GetTeam(from_team);
	if (from == nullptr) return;
	native_->lua_host_->ShareResources(from_team, to_team, std::min(std::max(0.0f, metal), from->res.metal), std::min(std::max(0.0f, energy), from->res.energy));
}

void BarLockstepGame::ShareLevel(barsim::Sim& sim, int team, float metal, float energy) {
	if (native_->lua_host_ == nullptr) barsim::PlayerActionHost::ShareLevel(sim, team, metal, energy);
	else native_->lua_host_->SetShareLevel(team, metal, energy);
}

// CGame::ClientReadNet's NETMSG_LUAMSG: heard at once, in the frame's order (as a
// demo's packets are), with the sender's number
void BarLockstepGame::LuaMessage(int player, const std::string& message) {
	if (native_->lua_host_ == nullptr) return;
	++lua_heard_;
	native_->lua_host_->RecvLuaMsg(message, player);
}

// A native AI's packet from the player whose machine runs it: applied where the
// frame's orders are, on every machine, only for a team that player leads
void BarLockstepGame::AiPacket(int player, const std::string& packet) {
	native_->apply_ai_packet(packet, player);
}

void BarLockstepGame::Presence(int player, bool away) {
	if (native_->lua_host_ != nullptr) native_->lua_host_->PlayerPresence(player, away);
}

bool BarLockstepGame::TeamHasPlayer(int team) const {
	for (const Seat& seat : seats_)
		if (seat.team == team && seat.here && !seat.resigned) return true;
	return false;
}

void BarLockstepGame::Resigned(int player) {
	if (player < 0 || size_t(player) >= seats_.size() || seats_[size_t(player)].resigned) return;
	seats_[size_t(player)].resigned = true;
	if (native_->lua_host_ != nullptr) native_->lua_host_->PlayerResigned(player);
}

}  // namespace godot
