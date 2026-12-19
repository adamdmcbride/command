// Lockstep sessions over the wire format (lockstep/wire.h): a Sequencer closes
// the frames of a match, Peers simulate them. Game-neutral; no sockets, no
// clocks, no threads: whoever carries the bytes calls Receive and takes what is
// to be sent.
//
//   peer                          sequencer                        peers
//   Submit(order)
//   Input(frame f + delay) -----> waits for every player's
//                                 input of the next frame
//                                 Frame(f + delay) --------------> simulate it
//   Hash(frame)  <--------------- compares, Desync --------------> told
//
// An order given while frame f is the last one simulated happens in frame
// f + delay + 1 on every peer. The sequencer alone decides what a frame holds,
// so a player who leaves or is lost is gone from the same frame everywhere, and
// the closed frames one after the other are the match: whoever applies them in
// order from the same start has its state (that is how a peer joins late or
// comes back).
//
// Every peer keeps that log. When the sequencer is gone, whichever peer the game
// agrees on gives the longest log among them to a new Sequencer (Resume), and the
// peers say Hello to that one (Peer::Resume): the match goes on with the next
// frame, and what a peer sent for frames nobody closed is sent again.
//
// The input delay and how often hashes are compared may change during a match
// (SetInputDelay, SetHashEvery): by an event in a frame, so on the same frame
// everywhere.
//
// Two ways of closing frames (Config::clocked; the wire and the peers are the same
// for both):
// - wait for all (the default): a frame closes when every active player's input
//   for it has come; one slow or lagging player holds everybody up, until the
//   timeout loses him.
// - clocked (as Recoil's server and Factorio): a frame closes on each Tick, with
//   whatever has come. Input that comes after its frame closed goes into the next
//   frame that is still open (late, never lost, never waited for); a returner is
//   in from the frame his first input is in time for. Only a player whose input
//   lags more than Config::maxLagFrames behind holds the clock, as long as his input
//   gets on (one that does not for the timeout is lost): the game slows the clock
//   for slow machines (Lag) before that.
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <vector>

#include "lockstep/wire.h"

namespace lockstep {

constexpr uint8_t OBSERVER = 254;     // Hello::player of a peer that only watches

// The game, as a lockstep peer drives it. Every call must do the same thing on
// every machine for the same arguments.
class Simulation {
public:
	virtual ~Simulation() = default;
	virtual void PlayerLeft(int player, LeaveReason reason) { (void)player; (void)reason; }
	virtual void PlayerJoined(int player) { (void)player; }
	// One order. The bytes are whatever that player's peer sent: check them.
	virtual void ApplyOrder(int player, const uint8_t* data, size_t size) = 0;
	virtual void Step() = 0;
	virtual uint64_t StateHash() const = 0;
};

// Applies one closed frame: the players' events, orders, one step.
void ApplyFrame(Simulation& sim, const Frame& frame);

// A match's log (Sequencer::Log, Peer::Log) into a simulation that is at its
// start. Answers the number of frames applied, -1 when the log is malformed or
// does not begin at `firstFrame` and go on frame by frame.
int ReplayLog(Simulation& sim, const Bytes& log, int32_t firstFrame = 0);

class Peer {
public:
	// `haveFrames`: the simulation already is after that many frames.
	Peer(Simulation& sim, uint8_t player, uint64_t matchId, int32_t haveFrames = 0);

	// An order of this peer's player, for the next input that goes out. False
	// when it can never be sent (too long, an observer).
	bool Submit(const Bytes& order);
	void Leave(LeaveReason reason = LeaveReason::Left);

	// Bytes from the sequencer. False when the stream is broken (Failed).
	bool Receive(const uint8_t* data, size_t size);
	bool Receive(const Bytes& b) { return Receive(b.data(), b.size()); }
	// Simulates up to `maxFrames` of the frames that have arrived, and answers
	// how many. Their hashes and this player's inputs go out.
	int Advance(int maxFrames = 1 << 30);
	// What to send to the sequencer.
	Bytes TakeOutgoing();

	// The sequencer is another, or the connection to it a new one: forgets what was
	// on its way and says Hello again, with the frames there are. One who is still
	// in the match (Welcome::active) sends again what has not been closed; one who
	// was out of it catches up and joins.
	void Resume();

	// Hash, and report, only every n-th frame (1: every one). A hash costs about as
	// much as a step; the sequencer's Config::hashEvery says what it compares (and
	// tells the peers: this is only for one that is to send fewer). A desync is
	// then known up to n - 1 frames later, on the first such frame.
	void SetHashEvery(int frames) { ownHashEvery_ = frames < 1 ? 1 : frames; }
	// Whether the hash after a frame will be asked for.
	bool HashWanted(int32_t frame) const { return player_ != OBSERVER && !left_ && frame % hashEvery_ == 0 && frame % ownHashEvery_ == 0; }

	int32_t NextFrame() const { return nextFrame_; }          // the next frame to simulate
	size_t FramesWaiting() const { return frames_.size(); }
	bool Failed() const { return failed_; }
	bool Welcomed() const { return welcomed_; }
	int InputDelay() const { return delay_; }
	int HashEvery() const { return hashEvery_; }
	// Sends inputs: in the match, not catching up.
	bool CaughtUp() const { return caughtUp_; }
	// One who comes back and has simulated what there was when he was welcomed, but
	// whose machine never empties what has come since (it simulates more slowly than
	// the match runs): in from now on, so that the match waits for him as for anybody
	// in it. False when he is not that far or not coming back. Clocked: also before
	// he is that far (the clock does not wait for one who is out, so he may never
	// get there; once in, his lag slows the clock and, past maxLagFrames, holds it
	// while he gets on).
	bool CatchUpNow();
	bool Clocked() const { return clocked_; }
	// The frame the match was at when this one was welcomed (0 before).
	int32_t WelcomedAt() const { return welcomed_ ? welcome_.nextFrame : 0; }
	int32_t ReceivedFrames() const { return nextFrame_ + int32_t(frames_.size()); }
	// The frames from `first` on, simulated here or waiting (as in a log).
	Bytes FramesFrom(int32_t first) const;
	bool HasDesync() const { return desynced_; }
	const Desync& FirstDesync() const { return desync_; }
	const Bytes& Log() const { return log_; }                 // the frames simulated here

private:
	void SendInput(int32_t frame);
	bool HandleWelcome(const Welcome& welcome);
	void Closed(const Frame& frame);
	void SendAgain();
	void Send(const Message& m) { Encode(m, outgoing_); }

	Simulation& sim_;
	uint8_t player_;
	uint64_t matchId_;
	int32_t nextFrame_;
	bool welcomed_ = false, failed_ = false, desynced_ = false, left_ = false;
	bool caughtUp_ = false, joined_ = false;                  // (sends inputs; a frame has said that he is in the match)
	int hashEvery_ = 1, ownHashEvery_ = 1;
	int delay_ = 0;
	int32_t firstFrame_ = 0;                                  // where log_ begins
	int32_t nextInput_ = -1;                                  // the first frame this peer has sent no input for
	bool clocked_ = false;                                    // (the sequencer's: Welcome::clocked)
	int32_t sendAgainAt_ = -1;                                // clocked: what is unclosed goes again once frames to here have come
	std::map<int32_t, std::vector<Bytes>> sent_;              // what was sent for frames that have not come back closed
	Welcome welcome_;
	Desync desync_;
	StreamDecoder decoder_;
	std::deque<Frame> frames_;
	std::deque<Bytes> orders_;
	Bytes outgoing_, log_;
};

class Sequencer {
public:
	struct Config {
		uint64_t matchId = 0;
		uint8_t inputDelay = 4;            // frames (at least 1)
		int players = 2;                   // numbers 0 to players - 1
		int timeoutTicks = 300;            // Ticks the match waits for one player's input before he is lost
		bool kickDesynced = false;         // a player whose state differs leaves the match (reason Desynced)
		int hashEvery = 1;                 // the frames whose hashes are compared: every so many
		bool keepLog = true;               // for peers that join later
		bool clocked = false;              // a frame on each Tick (see above), else when all inputs are there
		int maxLagFrames = 300;            // clocked: one this far behind holds the clock
	};
	explicit Sequencer(const Config& config);

	// Connections: whoever carries the bytes opens one per peer.
	int Connect();
	void Disconnect(int connection);       // lost: its player leaves (LostConnection)
	bool Receive(int connection, const uint8_t* data, size_t size);
	bool Receive(int connection, const Bytes& b) { return Receive(connection, b.data(), b.size()); }
	Bytes TakeOutgoing(int connection);
	bool Connected(int connection) const;

	// Instead of Start: goes on with a match somebody else sequenced, from its log
	// (all of its frames). The players in `present` are waited for (they say Hello),
	// the others that were in it have left. False, and nothing done, when the bytes
	// are no log or this one has begun.
	bool Resume(const Bytes& log, const std::vector<int>& present, LeaveReason reason = LeaveReason::LostConnection);

	// From the next frame closed on, everywhere.
	void SetInputDelay(int frames);
	void SetHashEvery(int frames);
	int InputDelay() const { return config_.inputDelay; }
	int HashEvery() const { return config_.hashEvery; }

	// The match begins when every player has said Hello, or when this is called
	// (players who have not are lost in frame 0).
	void Start();
	bool Started() const { return started_; }
	// Wall-clock time passed (once a frame, say): counts towards the timeout.
	// Clocked: closes the next frame (unless somebody lags more than maxLagFrames).
	void Tick();
	bool Clocked() const { return config_.clocked; }
	// Clocked: how many frames a player's input lags behind the frames closed (his
	// newest input against the frame it would be in time for); 0 for one who is up
	// to date or not in the match.
	int Lag(int player) const;
	// The most of any active player's.
	int MostLag() const;
	// Orders that came after their frame and went into a later one, since the start.
	int64_t LateInputs() const { return lateInputs_; }

	int32_t NextFrame() const { return nextFrame_; }          // the first frame not closed
	bool PlayerActive(int player) const;
	// The players whose input the next frame waits for, and how many Ticks it has.
	std::vector<int> WaitingFor() const;
	int WaitedTicks() const { return waited_; }
	const Bytes& Log() const { return log_; }
	bool HasDesync() const { return desynced_; }
	const Desync& FirstDesync() const { return desync_; }

private:
	struct Connection {
		bool open = true, hello = false;
		uint8_t player = OBSERVER;
		StreamDecoder decoder;
		Bytes outgoing;
	};
	struct Player {
		int connection = -1;
		bool active = false;               // his input is waited for
		bool joining = false;              // (and the frame `inputFrom` says that he is back)
		int32_t inputFrom = 0;             // from this frame on
		std::map<int32_t, std::vector<Bytes>> inputs;
		std::map<int32_t, uint64_t> hashes;
		int32_t lastInput = 0;             // clocked: the frame of the newest input on this connection
		bool anyInput = false;             // (since Hello)
		int32_t newest = -1;               // clocked: the newest frame any input of his named
		int32_t newestAtTick = -1;         // (at the last Tick: one who holds the clock and gets on is not timed out)
	};
	bool Handle(int connection, const Message& m);
	bool HandleHello(int connection, const Hello& hello);
	bool HandleInput(int connection, const Input& input);
	void HandleHash(int connection, const Hash& hash);
	void Drop(int connection);             // protocol error: kicked
	void RemovePlayer(int player, LeaveReason reason);
	void CloseFrames();
	void CloseFrame();
	bool HandleClockedInput(Player& p, const Input& input);
	void CheckHashes();
	void Broadcast(const Bytes& framed);
	void Send(Connection& c, const Message& m) { Encode(m, c.outgoing); }
	void SendWelcome(Connection& c, int32_t haveFrames);
	bool WaitsFor(const Player& p) const;
	void SetPending(FrameEventType type, int value);

	Config config_;
	std::vector<std::unique_ptr<Connection>> connections_;
	std::vector<Player> players_;
	std::vector<FrameEvent> pending_;      // for the next frame closed
	bool started_ = false, desynced_ = false;
	Desync desync_;
	int32_t nextFrame_ = 0;
	int32_t nextHashFrame_ = 0;
	int32_t closedWithout_ = 0;            // frames before this one need nobody's input
	int maxDelay_ = 1;                     // the longest there has been: what may be on its way
	std::map<int32_t, std::vector<uint8_t>> hashPlayers_;     // who was in a frame closed and not compared yet
	int waited_ = 0;
	int64_t lateInputs_ = 0;
	Bytes log_;
	std::vector<size_t> logOffsets_;       // where each frame begins
};

}  // namespace lockstep
