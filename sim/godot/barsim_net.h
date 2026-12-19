// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// Lockstep matches (lockstep/session.h) for GDScript. No sockets and no clocks
// here either: bytes go in and come out, whoever carries them is
// godot/bridge/net/.
//
// BarLockstepSequencer   the host's: closes the frames. Knows no game.
// BarLockstepGame        everybody's: one lockstep peer whose simulation is a
//                        BarSimNative. Also applies the frames of a finished
//                        match again (a replay).
#pragma once

#include <array>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include "barsim/net_orders.h"
#include "barsim_native.h"
#include "lockstep/datagrams.h"
#include "lockstep/session.h"

namespace godot {

class BarLockstepSequencer : public RefCounted {
	GDCLASS(BarLockstepSequencer, RefCounted)

protected:
	static void _bind_methods();

public:
	void configure(int64_t match_id, int64_t input_delay, int64_t players, int64_t timeout_ticks);
	// Before configure(): frames close on tick() (lockstep::Sequencer::Config::clocked);
	// one whose input lags `max_lag_frames` holds the clock.
	void set_clocked(bool on, int64_t max_lag_frames);
	bool clocked() const;
	// Clocked: frames a player's input lags (0 for one up to date or out); the most of any.
	int64_t lag(int64_t player) const;
	int64_t most_lag() const;
	int64_t late_inputs() const;
	// Instead of start(): goes on with a match from its log; the players of
	// `present` are waited for. False when it is no log.
	bool resume(const PackedByteArray& log, const PackedInt32Array& present);
	// From the next frame closed on, everywhere.
	void set_input_delay(int64_t frames);
	void set_hash_every(int64_t frames);
	int64_t input_delay() const;
	int64_t hash_every() const;
	int64_t open_connection();
	void close_connection(int64_t connection);
	bool is_connected_peer(int64_t connection) const;
	// False when the connection was dropped for what it sent.
	bool receive(int64_t connection, const PackedByteArray& bytes);
	PackedByteArray take_outgoing(int64_t connection);
	void start();
	bool is_started() const;
	void tick();
	int64_t next_frame() const;
	bool player_active(int64_t player) const;
	// The players the next frame waits for, and for how many ticks it has.
	PackedInt32Array waiting_for() const;
	int64_t waited_ticks() const;
	// {} or {"frame", "player", "expected", "got"}
	Dictionary desync() const;
	PackedByteArray log() const;
	// How many frames `bytes` is the log of, from frame `first` on; -1 when it is none.
	static int64_t count_frames(const PackedByteArray& bytes, int64_t first);

private:
	std::unique_ptr<lockstep::Sequencer> sequencer_;
	bool clocked_ = false;
	int maxLagFrames_ = 300;
};

// The lockstep stream of one connection over an unreliable, unordered channel
// (lockstep::DatagramLink): what is not acknowledged goes again in every datagram.
class BarLockstepDatagrams : public RefCounted {
	GDCLASS(BarLockstepDatagrams, RefCounted)

protected:
	static void _bind_methods();

public:
	void write(const PackedByteArray& bytes);
	// [PackedByteArray] to send now
	Array datagrams(int64_t now_msec, int64_t resend_msec, int64_t budget, bool keep_alive);
	bool receive(const PackedByteArray& datagram);
	PackedByteArray take_stream();
	int64_t unacked_bytes() const;
	int64_t sent_again() const;
	int64_t duplicates() const;

private:
	lockstep::DatagramLink link_;
};

class BarLockstepGame : public RefCounted, public lockstep::Simulation, public barsim::PlayerActionHost {
	GDCLASS(BarLockstepGame, RefCounted)

protected:
	static void _bind_methods();

public:
	~BarLockstepGame() override;

	// The simulation (after its frame 0) and which team each player plays.
	// What the simulation and its binding were built from (sha256 of the sources).
	static String source_digest();
	bool setup(const Ref<BarSimNative>& sim, const PackedInt32Array& team_of_player);
	// Becomes a peer of a match: player 254 only watches.
	bool join(int64_t player, int64_t match_id);

	// What this player asks for. Encoded with every limit checked; goes out with
	// the next input. False when it cannot be sent.
	bool order_unit(int64_t unit_id, int64_t command_id, const PackedFloat32Array& params, int64_t options);
	bool give_units(const PackedInt32Array& unit_ids, int64_t to_team);
	bool share_resources(int64_t to_team, double metal, double energy);
	bool resign();
	// BAR's pregame (CX-PORT-3): a match whose players place their start (lua_start's
	// "start_pos_type" 2) begins in it. Its lockstep frames go by without a step of the
	// simulation; each player's start_position goes to everybody (NETMSG_STARTPOS) and
	// is asked of the gadgets where its frame's orders are applied
	// (BarSimNative::start_position). The frame after the one in which every player
	// still here has said he is ready (ready >= 1) is the match's frame 0. Set before join.
	void set_pregame(bool on);
	bool in_pregame() const { return pregame_; }
	bool start_position(int64_t ready, double x, double z);
	// The start positions every machine took: [{"frame" (lockstep), "player", "team", "ready", "x", "z", "taken"}]
	Array start_positions() const;
	// A message for LuaRules from this player (Spring.SendLuaRulesMsg): every machine's
	// gadgets hear it (RecvLuaMsg, with this player's number) where its frame's orders
	// are applied, as Recoil's NETMSG_LUAMSG. False over PlayerAction::MAX_MESSAGE.
	bool send_lua_message(const PackedByteArray& message);
	// A Lua AI this machine runs for the match (STAI, BarSimNative lua_start with
	// "local_ai_deliver" false): what it said, sent as this player's Lua messages
	// and those too long for one; and the Lua messages of players this copy's gadgets
	// heard; and the packets of native AIs (BARb) this machine runs, sent as its
	// player's AiPacket actions ({"sent", "too_long", "heard", "packets_sent"}, counted since setup).
	Dictionary ai_messages() const;
	// Recoil's /take: what allied teams without a player own, to this player's team
	bool take();
	// Whether anybody is at this player's interface (BAR's AFK rules; the client
	// says so as BAR's own interface does: here on input, away after 80 s without)
	bool report_presence(bool away);
	// The sequencer is another, or the connection to it a new one (Peer::Resume).
	void resume();
	// Frames that have arrived, simulated or not, and those from one on as a log.
	int64_t received_frames() const { return received_; }
	PackedByteArray frames_from(int64_t first) const;
	bool is_caught_up() const { return caught_up_; }
	bool catch_up_now();
	int64_t welcomed_at() const;
	// Whether the host's sequencer closes frames on its clock (Welcome::clocked).
	bool is_clocked() const { return peer_ && peer_->Clocked(); }
	int64_t hash_every() const { return hash_every_; }
	// What a frame costs here: {"step_usec", "hash_usec"}, smoothed, and "p90_usec":
	// what nine of ten of the last COSTS frames stayed under, hash included.
	Dictionary load() const;
	// (tests: a slower machine. Every step takes so much longer; no result changes)
	void set_step_delay(int64_t usec);
	bool submit_raw(const PackedByteArray& bytes);

	// Bytes from the sequencer, taken in the next pump().
	void receive(const PackedByteArray& bytes);
	// Between two steps only (does nothing during one): gives the peer what was
	// received and submitted. What is to be sent is in take_outgoing() after.
	void pump();
	PackedByteArray take_outgoing();
	void leave();

	// Frames that have arrived and are not simulated (as of the last pump or step).
	int64_t frames_waiting() const { return waiting_; }
	int64_t next_frame() const { return next_frame_; }
	int64_t advance(int64_t frames);
	// The same for one frame on the step thread (BarSimNative::begin_step).
	void begin_advance(int64_t frames, bool whole);
	bool is_advancing() const;
	void settle();

	bool is_welcomed() const { return welcomed_; }
	bool has_failed() const { return failed_; }
	int64_t input_delay() const { return input_delay_; }
	Dictionary desync() const;
	// The state after the last lockstep frame, and those of the frames before it
	// ([{"frame", "hash"}], at most HASHES).
	String last_hash() const;
	Array recent_hashes() const;
	// The state hash's twelve sections for the last hashes this copy made, the newest
	// first (at most SECTIONS, a line each as Sim::StateHashReport writes them): beside another machine's, which part came apart.
	// A row's frame is the simulation's frames stepped: one more than the lockstep frame it was hashed for.
	PackedStringArray hash_sections() const;
	PackedStringArray unit_report() const;     // Sim::UnitReport: each unit's digest and its parts', now
	// What the frames did besides orders: {"kind": "left", "player", "reason"},
	// {"kind": "joined", "player"} and
	// {"kind": "refused", "command", "params", "units"} (an order of this player's
	// that no unit took), each with the simulation's "frame".
	Array take_events();
	// The frames with something in them simulated since the last call, as
	// [simulation frame before it, bytes]: a replay gives apply_frame the bytes
	// on that frame and steps.
	Array take_journal();
	// Events and orders of one journalled frame, without a step.
	bool apply_frame(const PackedByteArray& bytes);

	// lockstep::Simulation
	void PlayerLeft(int player, lockstep::LeaveReason reason) override;
	void PlayerJoined(int player) override;
	void ApplyOrder(int player, const uint8_t* data, size_t size) override;
	void Step() override;
	uint64_t StateHash() const override;
	// barsim::PlayerActionHost
	void ActingPlayer(int player) override;
	void ShareResources(barsim::Sim& sim, int from_team, int to_team, float metal, float energy) override;
	void ShareLevel(barsim::Sim& sim, int team, float metal, float energy) override;
	void LuaMessage(int player, const std::string& message) override;
	void AiPacket(int player, const std::string& packet) override;
	void Resigned(int player) override;
	bool TeamHasPlayer(int team) const override;
	void Presence(int player, bool away) override;
	bool StartPosition(int player, int team, int ready, float x, float z) override;

	static constexpr int HASHES = 1800;
	static constexpr int SECTIONS = 64;    // (a copy may be 60 frames past a desync when it hears of it: native_net_real's desync)
	static constexpr int COSTS = 60;

private:
	struct Seat { int team = -1; bool here = true, resigned = false; };
	struct Event { bool left = false, joined = false; int player = 0, reason = 0, frame = 0, command = 0; std::vector<float> params; std::vector<int> units; };
	bool submit(const barsim::PlayerAction& action);
	void flush_order();
	void refresh();
	void give(int player, int team, const barsim::PlayerAction& action);
	int team_of(int player) const;

	Ref<BarSimNative> native_;
	std::vector<Seat> seats_;
	std::unique_ptr<lockstep::Peer> peer_;
	int player_ = lockstep::OBSERVER;

	// main thread
	lockstep::Bytes inbox_, outbox_;
	std::deque<lockstep::Bytes> submitted_;
	barsim::PlayerAction gathering_;       // orders alike to one unit after the other are one action
	bool gathered_ = false, leaving_ = false;
	int64_t waiting_ = 0, next_frame_ = 0, input_delay_ = 0, received_ = 0, hash_every_ = 1;
	bool caught_up_ = false;
	bool welcomed_ = false, failed_ = false, desynced_ = false;
	lockstep::Desync desync_;

	// the step's
	lockstep::Frame current_;
	std::vector<std::pair<int, lockstep::Bytes>> journal_;
	std::vector<Event> events_;
	std::deque<std::pair<int32_t, uint64_t>> hashes_;
	std::deque<barsim::HashSections> sections_;
	int32_t stepped_ = 0;
	double step_usec_ = 0.0, hash_usec_ = 0.0;
	std::array<float, COSTS> costs_{};     // of the last frames, in a ring
	int64_t step_delay_ = 0;
	bool replaying_ = false;
	std::vector<std::string> ai_said_;     // the local Lua AI's messages of the frames stepped, not yet submitted
	std::vector<std::string> ai_packets_;  // the native AIs' packets of the frames stepped, not yet submitted
	int64_t ai_packets_sent_ = 0;
	int64_t ai_sent_ = 0, ai_too_long_ = 0;   // (main thread)
	int64_t lua_heard_ = 0;                // (the step's)
	bool pregame_ = false;                 // (the step's; set before join)
	std::vector<bool> ready_;              // players who said they are ready in the pregame
	std::vector<Dictionary> starts_;       // start positions applied (the step's)
};

}  // namespace godot
