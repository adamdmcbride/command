// Lockstep sessions (lockstep/session.h).
#include "lockstep/session.h"

#include <algorithm>

namespace lockstep {

// Frames whose hashes may be waited for.
constexpr size_t MAX_UNCOMPARED = 3600;

void ApplyFrame(Simulation& sim, const Frame& frame) {
	for (const FrameEvent& e : frame.events) {
		if (e.type == FrameEventType::PlayerLeft) sim.PlayerLeft(e.player, LeaveReason(e.reason));
		else if (e.type == FrameEventType::PlayerJoined) sim.PlayerJoined(e.player);
	}
	for (const FrameOrder& o : frame.orders) sim.ApplyOrder(o.player, o.payload.data(), o.payload.size());
	sim.Step();
}

int ReplayLog(Simulation& sim, const Bytes& log, int32_t firstFrame) {
	// (nothing is applied unless all of it is in order)
	std::vector<Frame> frames;
	StreamDecoder decoder;
	decoder.Push(log);
	Message m;
	for (;;) {
		const StreamDecoder::Result r = decoder.Next(m);
		if (r == StreamDecoder::Result::Malformed) return -1;
		if (r == StreamDecoder::Result::NeedMore) break;
		if (m.type != MsgType::Frame || m.frame.frame != firstFrame + int32_t(frames.size())) return -1;
		frames.push_back(std::move(m.frame));
	}
	size_t encoded = 0;
	for (const Frame& f : frames) {
		Bytes b;
		EncodeFrame(f, b);
		encoded += b.size();
	}
	if (encoded != log.size()) return -1;    // cut short
	for (const Frame& f : frames) ApplyFrame(sim, f);
	return int(frames.size());
}

// ---- Peer ---------------------------------------------------------------------

Peer::Peer(Simulation& sim, uint8_t player, uint64_t matchId, int32_t haveFrames)
	: sim_(sim), player_(player), matchId_(matchId), nextFrame_(haveFrames), firstFrame_(haveFrames) {
	Resume();
}

void Peer::Resume() {
	if (failed_ || left_) return;
	decoder_ = StreamDecoder();
	outgoing_.clear();
	welcomed_ = false;
	sendAgainAt_ = -1;
	Message m;
	m.type = MsgType::Hello;
	m.hello.matchId = matchId_;
	m.hello.player = player_;
	m.hello.haveFrames = ReceivedFrames();
	Send(m);
}

Bytes Peer::FramesFrom(int32_t first) const {
	Bytes out;
	size_t at = 0;
	for (int32_t f = firstFrame_; f < nextFrame_; ++f) {
		// (its own log: every length is right)
		size_t length = 0;
		for (int i = 0; i < 4; ++i) length |= size_t(log_[at + size_t(i)]) << (8 * i);
		if (f >= first) out.insert(out.end(), log_.begin() + std::ptrdiff_t(at), log_.begin() + std::ptrdiff_t(at + 4 + length));
		at += 4 + length;
	}
	for (const Frame& f : frames_) if (f.frame >= first) EncodeFrame(f, out);
	return out;
}

bool Peer::Submit(const Bytes& order) {
	if (player_ == OBSERVER || left_ || order.size() > MAX_ORDER_BYTES) return false;
	orders_.push_back(order);
	return true;
}

void Peer::Leave(LeaveReason reason) {
	if (left_) return;
	left_ = true;
	Message m;
	m.type = MsgType::Leave;
	m.leave.player = player_;
	m.leave.reason = uint8_t(reason);
	Send(m);
}

bool Peer::Receive(const uint8_t* data, size_t size) {
	if (failed_) return false;
	decoder_.Push(data, size);
	Message m;
	for (;;) {
		const StreamDecoder::Result r = decoder_.Next(m);
		if (r == StreamDecoder::Result::NeedMore) return true;
		if (r == StreamDecoder::Result::Malformed) { failed_ = true; return false; }
		switch (m.type) {
			case MsgType::Welcome:
				if (!HandleWelcome(m.welcome)) { failed_ = true; return false; }
				break;
			case MsgType::Frame:
				if (!welcomed_ || m.frame.frame != ReceivedFrames()) { failed_ = true; return false; }
				Closed(m.frame);
				frames_.push_back(std::move(m.frame));
				if (sendAgainAt_ >= 0 && ReceivedFrames() >= sendAgainAt_) SendAgain();
				break;
			case MsgType::Desync:
				// (the first that is reported)
				if (!desynced_) { desynced_ = true; desync_ = m.desync; }
				break;
			default:
				failed_ = true;
				return false;
		}
	}
}

bool Peer::HandleWelcome(const Welcome& welcome) {
	if (welcomed_ || welcome.matchId != matchId_ || welcome.player != player_ || welcome.inputDelay < 1) return false;
	// (who has more than there is was not let in)
	if (welcome.nextFrame < ReceivedFrames()) return false;
	welcomed_ = true;
	welcome_ = welcome;
	delay_ = welcome.inputDelay;
	hashEvery_ = welcome.hashEvery;
	if (player_ == OBSERVER) return true;
	if (!welcome.active) {
		// what he sent before he was out of it is gone
		caughtUp_ = joined_ = false;
		nextInput_ = -1;
		sent_.clear();
		clocked_ = welcome.clocked;
		sendAgainAt_ = -1;
		return true;
	}
	caughtUp_ = joined_ = true;
	clocked_ = welcome.clocked;
	nextInput_ = std::max(nextInput_, welcome.inputFrom);
	if (clocked_) {
		// what was sent and is in no frame yet: again, once the frames this sequencer
		// had have come (one of them may hold it); nothing goes before that
		sendAgainAt_ = welcome.nextFrame;
		if (ReceivedFrames() >= sendAgainAt_) SendAgain();
		return true;
	}
	sent_.erase(sent_.begin(), sent_.lower_bound(welcome.inputFrom));
	SendAgain();
	return true;
}

void Peer::SendAgain() {
	sendAgainAt_ = -1;
	for (const auto& entry : sent_) {
		Message m;
		m.type = MsgType::Input;
		m.input.player = player_;
		m.input.frame = entry.first;
		m.input.orders = entry.second;
		Send(m);
	}
}

// What of this peer's input a closed frame holds is forgotten. Waiting for all:
// everything sent for it and before (what was not taken never will be).
// Clocked: late input is in a later frame, the inputs whole and in the order
// they were sent, so the frame's orders of this player are those of the first
// unclosed inputs; the rest is still on its way.
void Peer::Closed(const Frame& frame) {
	if (!clocked_) {
		sent_.erase(sent_.begin(), sent_.upper_bound(frame.frame));
		return;
	}
	size_t mine = 0;
	for (const FrameOrder& o : frame.orders) mine += o.player == player_ ? 1 : 0;
	for (auto it = sent_.begin(); it != sent_.end() && it->first <= frame.frame;) {
		if (it->second.size() <= mine) {
			mine -= it->second.size();
			it = sent_.erase(it);
		} else if (it->second.empty() || mine == 0) {
			break;
		} else {
			it->second.erase(it->second.begin(), it->second.begin() + std::ptrdiff_t(mine));
			mine = 0;
			break;
		}
	}
}

bool Peer::CatchUpNow() {
	if (failed_ || left_ || player_ == OBSERVER || !welcomed_ || caughtUp_ || (nextFrame_ < welcome_.nextFrame && !clocked_)) return false;
	caughtUp_ = true;
	// as when the last frame waiting was simulated (Advance): inputs from here on
	nextInput_ = nextFrame_ - 1 + delay_;
	return true;
}

void Peer::SendInput(int32_t frame) {
	Message m;
	m.type = MsgType::Input;
	m.input.player = player_;
	m.input.frame = frame;
	// as many as fit; the rest goes with the next frame's
	size_t bytes = 0;
	while (!orders_.empty() && m.input.orders.size() < MAX_ORDERS_PER_INPUT && bytes + orders_.front().size() + 8 <= MAX_ORDER_BYTES + 8) {
		bytes += orders_.front().size() + 8;
		m.input.orders.push_back(std::move(orders_.front()));
		orders_.pop_front();
	}
	// (until the new sequencer has answered: it is sent with the rest then)
	if (welcomed_ && sendAgainAt_ < 0) Send(m);
	sent_[frame] = std::move(m.input.orders);
}

int Peer::Advance(int maxFrames) {
	int done = 0;
	while (done < maxFrames && !frames_.empty() && !failed_) {
		const Frame frame = std::move(frames_.front());
		frames_.pop_front();
		for (const FrameEvent& e : frame.events) {
			if (e.type == FrameEventType::InputDelay) delay_ = e.reason;
			else if (e.type == FrameEventType::HashEvery) hashEvery_ = e.reason;
			else if (e.type == FrameEventType::PlayerJoined && e.player == player_) joined_ = true;
		}
		ApplyFrame(sim_, frame);
		EncodeFrame(frame, log_);
		++nextFrame_;
		++done;
		if (player_ == OBSERVER || left_) continue;

		if (HashWanted(frame.frame)) {
			Message m;
			m.type = MsgType::Hash;
			m.hash.player = player_;
			m.hash.frame = frame.frame;
			m.hash.hash = sim_.StateHash();
			Send(m);
		}
		// (a peer that joined late: inputs once it has caught up)
		if (!caughtUp_ && nextFrame_ >= welcome_.nextFrame && frames_.empty()) {
			caughtUp_ = true;
			nextInput_ = frame.frame + delay_;
		}
		// As many as a longer delay needs at once, none while a shorter one takes hold.
		// Who comes back sends twice as far ahead until a frame says that he is in:
		// the others close frames without him as fast as they are, and what comes
		// after its frame was closed is not taken.
		while (caughtUp_ && nextInput_ <= frame.frame + delay_ * (joined_ ? 1 : 2)) SendInput(nextInput_++);
	}
	return done;
}

Bytes Peer::TakeOutgoing() {
	Bytes out;
	out.swap(outgoing_);
	return out;
}

// ---- Sequencer ------------------------------------------------------------------

Sequencer::Sequencer(const Config& config) : config_(config) {
	config_.inputDelay = std::clamp<uint8_t>(config_.inputDelay, 1, uint8_t(MAX_INPUT_DELAY));
	config_.hashEvery = std::clamp(config_.hashEvery, 1, MAX_HASH_EVERY);
	maxDelay_ = config_.inputDelay;
	closedWithout_ = config_.inputDelay;
	config_.players = std::clamp(config_.players, 0, int(OBSERVER));
	players_.resize(size_t(config_.players));
}

int Sequencer::Connect() {
	connections_.push_back(std::make_unique<Connection>());
	return int(connections_.size()) - 1;
}

bool Sequencer::Connected(int connection) const {
	return connection >= 0 && size_t(connection) < connections_.size() && connections_[size_t(connection)]->open;
}

void Sequencer::Disconnect(int connection) {
	if (!Connected(connection)) return;
	Connection& c = *connections_[size_t(connection)];
	c.open = false;
	if (c.hello && c.player < players_.size() && players_[c.player].connection == connection) {
		RemovePlayer(c.player, LeaveReason::LostConnection);
		players_[c.player].connection = -1;
	}
	CloseFrames();
}

void Sequencer::Drop(int connection) {
	Connection& c = *connections_[size_t(connection)];
	c.open = false;
	if (c.hello && c.player < players_.size() && players_[c.player].connection == connection) {
		RemovePlayer(c.player, LeaveReason::Kicked);
		players_[c.player].connection = -1;
	}
	CloseFrames();
}

Bytes Sequencer::TakeOutgoing(int connection) {
	Bytes out;
	if (connection >= 0 && size_t(connection) < connections_.size()) out.swap(connections_[size_t(connection)]->outgoing);
	return out;
}

bool Sequencer::PlayerActive(int player) const {
	return player >= 0 && size_t(player) < players_.size() && players_[size_t(player)].active;
}

std::vector<int> Sequencer::WaitingFor() const {
	std::vector<int> out;
	if (!started_) return out;
	for (size_t i = 0; i < players_.size(); ++i) if (WaitsFor(players_[i])) out.push_back(int(i));
	return out;
}

bool Sequencer::Receive(int connection, const uint8_t* data, size_t size) {
	if (!Connected(connection)) return false;
	Connection& c = *connections_[size_t(connection)];
	c.decoder.Push(data, size);
	Message m;
	while (c.open) {
		const StreamDecoder::Result r = c.decoder.Next(m);
		if (r == StreamDecoder::Result::NeedMore) break;
		if (r == StreamDecoder::Result::Malformed || !Handle(connection, m)) { Drop(connection); return false; }
	}
	CloseFrames();
	return c.open;
}

bool Sequencer::Handle(int connection, const Message& m) {
	Connection& c = *connections_[size_t(connection)];
	if (m.type == MsgType::Hello) return !c.hello && HandleHello(connection, m.hello);
	if (!c.hello) return false;
	switch (m.type) {
		case MsgType::Input: return HandleInput(connection, m.input);
		case MsgType::Hash: HandleHash(connection, m.hash); return m.hash.player == c.player;
		case MsgType::Leave:
			if (m.leave.player != c.player || m.leave.reason > uint8_t(LeaveReason::Left)) return false;
			if (c.player < players_.size()) {
				RemovePlayer(c.player, LeaveReason(m.leave.reason));
				players_[c.player].connection = -1;
			}
			c.open = false;
			return true;
		default: return false;     // not a peer's to send
	}
}

void Sequencer::SendWelcome(Connection& c, int32_t haveFrames) {
	Message m;
	m.type = MsgType::Welcome;
	m.welcome.matchId = config_.matchId;
	m.welcome.player = c.player;
	m.welcome.inputDelay = config_.inputDelay;
	m.welcome.nextFrame = nextFrame_;
	m.welcome.inputFrom = (c.player < players_.size()) ? players_[c.player].inputFrom : 0;
	m.welcome.active = c.player < players_.size() && players_[c.player].active;
	m.welcome.clocked = config_.clocked;
	m.welcome.hashEvery = uint8_t(config_.hashEvery);
	Send(c, m);
	// the match so far
	for (size_t f = size_t(haveFrames); f < logOffsets_.size(); ++f) {
		const size_t from = logOffsets_[f], to = (f + 1 < logOffsets_.size()) ? logOffsets_[f + 1] : log_.size();
		c.outgoing.insert(c.outgoing.end(), log_.begin() + std::ptrdiff_t(from), log_.begin() + std::ptrdiff_t(to));
	}
}

bool Sequencer::HandleHello(int connection, const Hello& hello) {
	Connection& c = *connections_[size_t(connection)];
	if (hello.version != PROTOCOL_VERSION || hello.matchId != config_.matchId) return false;
	if (hello.haveFrames > nextFrame_) return false;
	// (who comes late needs the frames there have been)
	if (hello.haveFrames < nextFrame_ && !config_.keepLog) return false;
	if (hello.player != OBSERVER) {
		if (hello.player >= players_.size()) return false;
		Player& p = players_[hello.player];
		if (p.connection >= 0) return false;          // taken
		p.connection = connection;
		p.inputs.clear();
		p.anyInput = false;
		if (!started_) {
			p.active = true;
			p.inputFrom = config_.inputDelay;
			p.newest = p.inputFrom - 1;
		}
	}
	c.hello = true;
	c.player = hello.player;
	// (before the match everyone is welcomed at its start)
	if (started_) SendWelcome(c, hello.haveFrames);
	if (!started_ && std::all_of(players_.begin(), players_.end(), [](const Player& p) { return p.connection >= 0; })) Start();
	return true;
}

void Sequencer::Start() {
	if (started_) return;
	started_ = true;
	for (auto& c : connections_) if (c->open && c->hello) SendWelcome(*c, 0);
	for (size_t i = 0; i < players_.size(); ++i) {
		if (!players_[i].active) pending_.push_back({FrameEventType::PlayerLeft, uint8_t(i), uint8_t(LeaveReason::LostConnection)});
	}
	CloseFrames();
}

bool Sequencer::Resume(const Bytes& log, const std::vector<int>& present, LeaveReason reason) {
	if (started_ || !connections_.empty()) return false;
	std::vector<bool> active(players_.size(), true);
	std::vector<size_t> offsets;
	int delay = config_.inputDelay, hashEvery = config_.hashEvery, longest = delay;
	StreamDecoder decoder;
	decoder.Push(log);
	Message m;
	size_t at = 0;
	for (;;) {
		const StreamDecoder::Result r = decoder.Next(m);
		if (r == StreamDecoder::Result::Malformed) return false;
		if (r == StreamDecoder::Result::NeedMore) break;
		if (m.type != MsgType::Frame || m.frame.frame != int32_t(offsets.size())) return false;
		offsets.push_back(at);
		// (checked: what was decoded encodes to the same bytes)
		size_t length = 0;
		for (int i = 0; i < 4; ++i) length |= size_t(log[at + size_t(i)]) << (8 * i);
		at += 4 + length;
		for (const FrameEvent& e : m.frame.events) {
			switch (e.type) {
				case FrameEventType::PlayerLeft: if (e.player < active.size()) active[e.player] = false; break;
				case FrameEventType::PlayerJoined: if (e.player < active.size()) active[e.player] = true; break;
				case FrameEventType::InputDelay: delay = e.reason; longest = std::max(longest, delay); break;
				case FrameEventType::HashEvery: hashEvery = e.reason; break;
			}
		}
	}
	if (at != log.size()) return false;        // cut short
	started_ = true;
	nextFrame_ = nextHashFrame_ = int32_t(offsets.size());
	if (config_.keepLog) {
		log_ = log;
		logOffsets_ = std::move(offsets);
	}
	config_.inputDelay = uint8_t(delay);
	config_.hashEvery = hashEvery;
	maxDelay_ = longest;
	for (size_t i = 0; i < players_.size(); ++i) {
		Player& p = players_[i];
		if (!active[i]) continue;
		p.active = std::find(present.begin(), present.end(), int(i)) != present.end();
		p.inputFrom = std::max(nextFrame_, closedWithout_);
		p.newest = p.inputFrom - 1;
		if (!p.active) pending_.push_back({FrameEventType::PlayerLeft, uint8_t(i), uint8_t(reason)});
	}
	return true;
}

void Sequencer::SetPending(FrameEventType type, int value) {
	pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [type](const FrameEvent& e) { return e.type == type; }), pending_.end());
	const int now = (type == FrameEventType::InputDelay) ? int(config_.inputDelay) : config_.hashEvery;
	if (value != now) pending_.push_back({type, 0, uint8_t(value)});
}

void Sequencer::SetInputDelay(int frames) {
	SetPending(FrameEventType::InputDelay, std::clamp(frames, 1, MAX_INPUT_DELAY));
}

void Sequencer::SetHashEvery(int frames) {
	SetPending(FrameEventType::HashEvery, std::clamp(frames, 1, MAX_HASH_EVERY));
}

bool Sequencer::HandleInput(int connection, const Input& input) {
	Connection& c = *connections_[size_t(connection)];
	if (c.player >= players_.size() || input.player != c.player || !started_) return false;
	Player& p = players_[c.player];
	// what all players may send for one frame has to fit in one Frame message
	size_t bytes = 0;
	for (const Bytes& o : input.orders) bytes += o.size() + 8;
	if (bytes > (MAX_MESSAGE_BYTES - 4096) / std::max<size_t>(players_.size(), 1)) return false;
	if (config_.clocked) return HandleClockedInput(p, input);
	if (!p.active) {
		// back (he replayed the log): in the match from the first frame his
		// input is in time for. One whose input comes after its frame (his way
		// here is longer than what he sends ahead) is in from the next frame, which
		// waits for him once as for anybody who is late: else no input of his would
		// ever be in time, and he would follow the match for good, out of it
		if (input.frame > nextFrame_ + int32_t(maxDelay_) * 2) return false;
		p.active = p.joining = true;
		p.inputFrom = std::max(input.frame, nextFrame_);
	}
	if (input.frame < p.inputFrom || input.frame < nextFrame_) return true;
	// nobody can be further ahead than the frames he has been sent allow
	if (input.frame >= nextFrame_ + int32_t(maxDelay_) * 2 + 2) return false;
	return p.inputs.emplace(input.frame, input.orders).second;      // (a second one for the same frame: no)
}

// Clocked: nothing is waited for. Input in time goes into its frame; late input
// into the first frame still open (after what is there), never dropped.
bool Sequencer::HandleClockedInput(Player& p, const Input& input) {
	// (one connection's inputs come in order; nobody is further ahead than the
	// frames he has been sent allow)
	if (p.anyInput && input.frame <= p.lastInput) return false;
	if (input.frame >= nextFrame_ + int32_t(maxDelay_) * 2 + 2) return false;
	p.anyInput = true;
	p.lastInput = input.frame;
	p.newest = std::max(p.newest, input.frame);
	if (!p.active) {
		// back (he replayed the log): in from the first frame still open
		p.active = p.joining = true;
		p.inputFrom = std::max(input.frame, nextFrame_);
	}
	if (input.orders.empty()) return true;
	int32_t frame = std::max({input.frame, nextFrame_, p.inputFrom});
	if (frame > input.frame) ++lateInputs_;
	// what one player has in one frame fits in one Frame message: else the next
	const size_t most = (MAX_MESSAGE_BYTES - 4096) / std::max<size_t>(players_.size(), 1);
	size_t adding = 0;
	for (const Bytes& o : input.orders) adding += o.size() + 8;
	for (;; ++frame) {
		size_t there = 0;
		const auto it = p.inputs.find(frame);
		if (it != p.inputs.end()) for (const Bytes& o : it->second) there += o.size() + 8;
		if (there + adding <= most) break;
	}
	std::vector<Bytes>& into = p.inputs[frame];
	into.insert(into.end(), input.orders.begin(), input.orders.end());
	return true;
}

int Sequencer::Lag(int player) const {
	if (!config_.clocked || player < 0 || size_t(player) >= players_.size() || !players_[size_t(player)].active || !started_) return 0;
	// (up to date: his newest input is for the frame `inputDelay - 1` after the last closed)
	return std::max(0, nextFrame_ + int(config_.inputDelay) - 1 - players_[size_t(player)].newest);
}

int Sequencer::MostLag() const {
	int most = 0;
	for (size_t i = 0; i < players_.size(); ++i) most = std::max(most, Lag(int(i)));
	return most;
}

void Sequencer::HandleHash(int connection, const Hash& hash) {
	Connection& c = *connections_[size_t(connection)];
	if (c.player >= players_.size() || hash.player != c.player) return;
	if (hash.frame < nextHashFrame_ || hash.frame >= nextFrame_ || hashPlayers_.count(hash.frame) == 0) return;
	players_[c.player].hashes.emplace(hash.frame, hash.hash);
	CheckHashes();
}

void Sequencer::RemovePlayer(int player, LeaveReason reason) {
	Player& p = players_[size_t(player)];
	if (!p.active) return;
	// (he may be back before the others' hashes are: what he has not said is not waited for then either)
	for (auto& entry : hashPlayers_) {
		std::vector<uint8_t>& in = entry.second;
		if (p.hashes.count(entry.first) == 0) in.erase(std::remove(in.begin(), in.end(), uint8_t(player)), in.end());
	}
	const bool hadJoined = !p.joining;         // (one whose return no frame has said yet never was back)
	p.active = p.joining = false;
	p.inputs.clear();
	waited_ = 0;
	if (started_ && hadJoined) pending_.push_back({FrameEventType::PlayerLeft, uint8_t(player), uint8_t(reason)});
	CheckHashes();
}

bool Sequencer::WaitsFor(const Player& p) const {
	if (config_.clocked) return p.active && Lag(int(&p - players_.data())) > config_.maxLagFrames;
	return p.active && nextFrame_ >= p.inputFrom && p.inputs.count(nextFrame_) == 0;
}

void Sequencer::CloseFrames() {
	// (clocked: on Tick only)
	if (!started_ || config_.clocked) return;
	// (with nobody left the match stands still)
	while (std::any_of(players_.begin(), players_.end(), [](const Player& p) { return p.active; }) && nextFrame_ < MAX_FRAME) {
		if (std::any_of(players_.begin(), players_.end(), [this](const Player& p) { return WaitsFor(p); })) return;
		// (frames nobody's input is needed for: no more of them than the delay)
		CloseFrame();
	}
}

void Sequencer::CloseFrame() {
	{
		Frame f;
		f.frame = nextFrame_;
		f.events.swap(pending_);
		for (const FrameEvent& e : f.events) {
			if (e.type == FrameEventType::InputDelay) {
				config_.inputDelay = e.reason;
				maxDelay_ = std::max(maxDelay_, int(e.reason));
			} else if (e.type == FrameEventType::HashEvery) config_.hashEvery = e.reason;
		}
		for (size_t i = 0; i < players_.size(); ++i) {
			Player& p = players_[i];
			if (p.active && p.joining && p.inputFrom == nextFrame_) {
				p.joining = false;
				f.events.push_back({FrameEventType::PlayerJoined, uint8_t(i), 0});
			}
			const auto it = p.inputs.find(nextFrame_);
			if (it == p.inputs.end()) continue;
			for (Bytes& o : it->second) f.orders.push_back({uint8_t(i), std::move(o)});
			p.inputs.erase(it);
		}
		Bytes framed;
		EncodeFrame(f, framed);
		if (config_.keepLog) {
			logOffsets_.push_back(log_.size());
			log_.insert(log_.end(), framed.begin(), framed.end());
		}
		if (nextFrame_ % config_.hashEvery == 0) {
			std::vector<uint8_t>& in = hashPlayers_[nextFrame_];
			for (size_t i = 0; i < players_.size(); ++i) if (players_[i].active) in.push_back(uint8_t(i));
		}
		++nextFrame_;
		waited_ = 0;
		Broadcast(framed);
	}
}

void Sequencer::Broadcast(const Bytes& framed) {
	for (auto& c : connections_) {
		if (c->open && c->hello) c->outgoing.insert(c->outgoing.end(), framed.begin(), framed.end());
	}
}

void Sequencer::Tick() {
	if (!started_) return;
	const bool anyone = std::any_of(players_.begin(), players_.end(), [](const Player& p) { return p.active; });
	if (!std::any_of(players_.begin(), players_.end(), [this](const Player& p) { return WaitsFor(p); })) {
		waited_ = 0;
		// clocked: a frame now (with nobody left the match stands still)
		if (config_.clocked && anyone && nextFrame_ < MAX_FRAME) CloseFrame();
		return;
	}
	// (clocked: one who holds the clock and whose input gets on is no lost one)
	bool gettingOn = false;
	if (config_.clocked) {
		for (Player& p : players_) {
			if (WaitsFor(p) && p.newest > p.newestAtTick) gettingOn = true;
			p.newestAtTick = p.newest;
		}
	}
	if (gettingOn) { waited_ = 0; return; }
	if (++waited_ < config_.timeoutTicks) return;
	for (size_t i = 0; i < players_.size(); ++i) {
		if (!WaitsFor(players_[i])) continue;
		const int connection = players_[i].connection;
		RemovePlayer(int(i), LeaveReason::LostConnection);
		if (connection >= 0) connections_[size_t(connection)]->open = false;
		players_[i].connection = -1;
	}
	CloseFrames();
}

// Frame by frame, each once everybody still in the match has reported it.
void Sequencer::CheckHashes() {
	while (!hashPlayers_.empty()) {
		const auto first = hashPlayers_.begin();
		const int32_t frame = first->first;
		std::map<uint64_t, int> votes;
		std::vector<uint8_t> reported;
		for (const uint8_t i : first->second) {
			const Player& p = players_[i];
			const auto it = p.hashes.find(frame);
			if (it == p.hashes.end()) {
				if (!p.active) continue;       // gone before he said
				if (hashPlayers_.size() > MAX_UNCOMPARED) continue;      // (one who never says is not waited for for ever)
				return;
			}
			++votes[it->second];
			reported.push_back(i);
		}
		if (votes.size() > 1) {
			// the state most have; the lowest player's among equals
			uint64_t expected = players_[reported[0]].hashes[frame];
			for (const uint8_t i : reported) {
				const uint64_t h = players_[i].hashes[frame];
				if (votes[h] > votes[expected]) expected = h;
			}
			std::vector<uint8_t> out;
			for (const uint8_t i : reported) {
				const uint64_t h = players_[i].hashes[frame];
				if (h == expected) continue;
				Message m;
				m.type = MsgType::Desync;
				m.desync.frame = frame;
				m.desync.player = i;
				m.desync.expected = expected;
				m.desync.got = h;
				if (!desynced_) desync_ = m.desync;
				// (once: every frame after it differs too)
				if (!desynced_ || config_.kickDesynced) {
					Bytes framed;
					Encode(m, framed);
					Broadcast(framed);
				}
				desynced_ = true;
				out.push_back(i);
			}
			hashPlayers_.erase(first);
			nextHashFrame_ = frame + 1;
			for (Player& p : players_) p.hashes.erase(p.hashes.begin(), p.hashes.upper_bound(frame));
			if (config_.kickDesynced) {
				for (const uint8_t i : out) {
					const int connection = players_[i].connection;
					RemovePlayer(int(i), LeaveReason::Desynced);
					if (connection >= 0) connections_[size_t(connection)]->open = false;
					players_[i].connection = -1;
				}
			}
			continue;
		}
		hashPlayers_.erase(first);
		nextHashFrame_ = frame + 1;
		for (Player& p : players_) p.hashes.erase(p.hashes.begin(), p.hashes.upper_bound(frame));
	}
}

}  // namespace lockstep
