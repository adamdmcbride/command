// Lockstep (included by test_core.cpp): the wire format and what malformed input
// does to it, the orders this simulation is given over it, and matches of
// several simulations that only meet through byte streams.

namespace ls = lockstep;

struct LsRandom {
	uint32_t state;
	uint32_t Next() { state = state * 1664525u + 1013904223u; return state >> 8; }
	uint32_t Below(uint32_t n) { return Next() % n; }
};

std::vector<ls::Message> LsSamples() {
	std::vector<ls::Message> all;
	ls::Message m;
	m.type = ls::MsgType::Hello;
	m.hello.matchId = 0x1122334455667788ull; m.hello.player = 3; m.hello.haveFrames = 17; m.hello.name = "somebody";
	all.push_back(m);
	m = ls::Message();
	m.type = ls::MsgType::Welcome;
	m.welcome.matchId = 9; m.welcome.player = 1; m.welcome.inputDelay = 6; m.welcome.nextFrame = 100; m.welcome.inputFrom = 106; m.welcome.active = true; m.welcome.hashEvery = 3;
	all.push_back(m);
	m = ls::Message();
	m.type = ls::MsgType::Input;
	m.input.player = 2; m.input.frame = 4711; m.input.orders = {{1, 2, 3}, {}, ls::Bytes(300, 0xab)};
	all.push_back(m);
	m = ls::Message();
	m.type = ls::MsgType::Frame;
	m.frame.frame = 12; m.frame.events = {{ls::FrameEventType::PlayerLeft, 1, 2}, {ls::FrameEventType::PlayerJoined, 0, 0}, {ls::FrameEventType::InputDelay, 0, 7}, {ls::FrameEventType::HashEvery, 0, 30}};
	m.frame.orders = {{0, {9}}, {1, {}}, {1, ls::Bytes(200, 7)}};
	all.push_back(m);
	m = ls::Message();
	m.type = ls::MsgType::Hash;
	m.hash.player = 1; m.hash.frame = 33; m.hash.hash = 0xffeeddccbbaa9988ull;
	all.push_back(m);
	m = ls::Message();
	m.type = ls::MsgType::Desync;
	m.desync.frame = 5; m.desync.player = 1; m.desync.expected = 1; m.desync.got = 2;
	all.push_back(m);
	m = ls::Message();
	m.type = ls::MsgType::Leave;
	m.leave.player = 7; m.leave.reason = 1;
	all.push_back(m);
	return all;
}

void TestLockstepWire() {
	// ---- the bytes, written out by hand from the format's description ----
	{
		ls::Message m;
		m.type = ls::MsgType::Hash;
		m.hash.player = 2; m.hash.frame = 0x01020304; m.hash.hash = 0x1112131415161718ull;
		ls::Bytes b;
		CHECK(ls::Encode(m, b));
		const ls::Bytes expected = {14, 0, 0, 0, 5, 2, 4, 3, 2, 1, 0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11};
		CHECK(b == expected);
		ls::ByteWriter w;
		w.Varint(0); w.Varint(127); w.Varint(128); w.Varint(0xffffffffu);
		CHECK(w.out == (ls::Bytes{0, 127, 0x80, 1, 0xff, 0xff, 0xff, 0xff, 0x0f}));
		const auto varint = [](const ls::Bytes& bytes, uint32_t& v) { ls::ByteReader r(bytes.data(), bytes.size()); v = r.Varint(); return r.Done(); };
		uint32_t v = 0;
		CHECK(varint({0x80, 1}, v) && v == 128);
		CHECK(varint({0xff, 0xff, 0xff, 0xff, 0x0f}, v) && v == 0xffffffffu);
		CHECK(!varint({0xff, 0xff, 0xff, 0xff, 0x1f}, v));          // over 32 bits
		CHECK(!varint({0xff, 0xff, 0xff, 0xff, 0xff, 0x01}, v));    // a sixth byte
		CHECK(!varint({0x80, 0x00}, v));                            // 0 the long way
		CHECK(!varint({0x80}, v) && !varint({}, v));
	}

	// ---- every message, whole and in pieces of every size ----
	const std::vector<ls::Message> samples = LsSamples();
	ls::Bytes stream;
	std::vector<ls::Bytes> bodies;
	for (const ls::Message& m : samples) {
		ls::Bytes one;
		CHECK(ls::Encode(m, one));
		bodies.emplace_back(one.begin() + 4, one.end());
		stream.insert(stream.end(), one.begin(), one.end());
	}
	for (size_t piece = 1; piece <= 64; ++piece) {
		ls::StreamDecoder d;
		ls::Message m;
		ls::Bytes again;
		size_t got = 0;
		for (size_t at = 0; at < stream.size(); at += piece) {
			d.Push(stream.data() + at, std::min(piece, stream.size() - at));
			while (d.Next(m) == ls::StreamDecoder::Result::Message) { ++got; CHECK(ls::Encode(m, again)); }
		}
		CHECK(got == samples.size() && !d.Failed() && again == stream);
	}

	// ---- a body cut short or with a byte too many is never a message ----
	for (const ls::Bytes& body : bodies) {
		ls::Message m;
		CHECK(ls::DecodeBody(body.data(), body.size(), m));
		for (size_t n = 0; n < body.size(); ++n) CHECK(!ls::DecodeBody(body.data(), n, m));
		ls::Bytes longer = body;
		longer.push_back(0);
		CHECK(!ls::DecodeBody(longer.data(), longer.size(), m));
	}

	// ---- lengths nobody has the bytes for; types there are not; limits ----
	{
		const auto result = [](const ls::Bytes& b) { ls::StreamDecoder d; d.Push(b); ls::Message m; return d.Next(m); };
		CHECK(result({0, 0, 0, 0, 1}) == ls::StreamDecoder::Result::Malformed);
		CHECK(result({0xff, 0xff, 0xff, 0xff}) == ls::StreamDecoder::Result::Malformed);
		CHECK(result({1, 0, 0x10, 0}) == ls::StreamDecoder::Result::Malformed);      // MAX_MESSAGE_BYTES + 1
		CHECK(result({0, 0, 0x10, 0}) == ls::StreamDecoder::Result::NeedMore);
		CHECK(result({1, 0, 0, 0, 0}) == ls::StreamDecoder::Result::Malformed);      // type 0
		CHECK(result({1, 0, 0, 0, 99}) == ls::StreamDecoder::Result::Malformed);
		ls::Message m;
		// 4,096 orders in six bytes: refused before anything is allocated for them
		CHECK(!ls::DecodeBody(ls::Bytes{3, 0, 0, 0, 0, 0, 0x80, 0x20}.data(), 8, m));
		// a negative frame, a player there cannot be, an event there is not
		CHECK(!ls::DecodeBody(ls::Bytes{3, 0, 0, 0, 0, 0x80, 0}.data(), 7, m));
		CHECK(!ls::DecodeBody(ls::Bytes{3, 255, 0, 0, 0, 0, 0}.data(), 7, m));
		CHECK(!ls::DecodeBody(ls::Bytes{4, 0, 0, 0, 0, 1, 9, 0, 0, 0}.data(), 10, m));
		CHECK(ls::DecodeBody(ls::Bytes{4, 0, 0, 0, 0, 1, 1, 0, 0, 0}.data(), 10, m));
		// a delay or an interval out of range, or somebody's
		for (const uint8_t type : {uint8_t(3), uint8_t(4)}) {
			CHECK(ls::DecodeBody(ls::Bytes{4, 0, 0, 0, 0, 1, type, 0, 120, 0}.data(), 10, m));
			CHECK(!ls::DecodeBody(ls::Bytes{4, 0, 0, 0, 0, 1, type, 0, 0, 0}.data(), 10, m));
			CHECK(!ls::DecodeBody(ls::Bytes{4, 0, 0, 0, 0, 1, type, 0, 121, 0}.data(), 10, m));
			CHECK(!ls::DecodeBody(ls::Bytes{4, 0, 0, 0, 0, 1, type, 1, 5, 0}.data(), 10, m));
		}
		// the encoder keeps to the same limits
		ls::Message big;
		big.type = ls::MsgType::Input;
		big.input.orders = {ls::Bytes(ls::MAX_ORDER_BYTES + 1, 0)};
		ls::Bytes out;
		CHECK(!ls::Encode(big, out) && out.empty());
		big.input.orders.assign(ls::MAX_ORDERS_PER_INPUT + 1, ls::Bytes());
		CHECK(!ls::Encode(big, out) && out.empty());
		big.input.orders.assign(17, ls::Bytes(ls::MAX_ORDER_BYTES, 0));
		CHECK(!ls::Encode(big, out) && out.empty());             // over MAX_MESSAGE_BYTES together
	}

	// ---- fuzz: whatever is accepted encodes to the bytes it came from ----
	{
		LsRandom rnd{4242u};
		int accepted = 0, refused = 0, notCanonical = 0;
		for (int i = 0; i < 200000; ++i) {
			ls::Bytes body;
			if (i % 3 == 0) {
				body.resize(rnd.Below(60));
				for (uint8_t& b : body) b = uint8_t(rnd.Next());
				if (!body.empty()) body[0] = uint8_t(rnd.Below(9));
			} else {
				body = bodies[rnd.Below(uint32_t(bodies.size()))];
				const uint32_t changes = 1 + rnd.Below(4);
				for (uint32_t c = 0; c < changes && !body.empty(); ++c) {
					const uint32_t how = rnd.Below(4), at = rnd.Below(uint32_t(body.size()));
					if (how == 0) body[at] = uint8_t(rnd.Next());
					else if (how == 1) body[at] ^= uint8_t(1u << rnd.Below(8));
					else if (how == 2) body.erase(body.begin() + at);
					else body.insert(body.begin() + at, uint8_t(rnd.Next()));
				}
			}
			ls::Message m;
			if (!ls::DecodeBody(body.data(), body.size(), m)) { ++refused; continue; }
			++accepted;
			ls::Bytes again;
			if (!ls::Encode(m, again) || ls::Bytes(again.begin() + 4, again.end()) != body) ++notCanonical;
		}
		CHECK(accepted > 5000 && refused > 50000);
		CHECK(notCanonical == 0);
		// streams of rubbish: an end is reached, the first bad message ends it
		for (int i = 0; i < 2000; ++i) {
			ls::StreamDecoder d;
			ls::Message m;
			ls::Bytes rubbish = stream;
			rubbish[rnd.Below(uint32_t(rubbish.size()))] ^= uint8_t(1u + rnd.Below(255));
			size_t at = 0;
			int messages = 0;
			bool failed = false;
			while (at < rubbish.size()) {
				const size_t n = std::min<size_t>(1 + rnd.Below(40), rubbish.size() - at);
				d.Push(rubbish.data() + at, n);
				at += n;
				for (;;) {
					const ls::StreamDecoder::Result r = d.Next(m);
					if (r == ls::StreamDecoder::Result::Message) { ++messages; CHECK(!failed); continue; }
					failed = failed || (r == ls::StreamDecoder::Result::Malformed);
					break;
				}
			}
			CHECK(messages <= int(samples.size()) && failed == d.Failed());
		}
	}
}

void TestLockstepActions() {
	// ---- what a player can ask for, there and back ----
	std::vector<PlayerAction> actions;
	actions.push_back(PlayerAction::Order({1, 2, 31999}, Command::Move(100.5f, 10.0f, 200.25f, OPT_SHIFT)));
	actions.push_back(PlayerAction::Order({}, Command::Stop()));
	actions.push_back(PlayerAction::Order({5}, Command::InsertAt(1, Command::Build(3, 160.0f, 10.0f, 160.0f, 2))));
	PlayerAction a;
	a.kind = PlayerAction::Kind::ShareResources; a.toTeam = 1; a.metal = 12.5f; a.energy = 100.0f;
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::GiveUnits; a.toTeam = 1; a.units = {3, 4};
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::ShareLevel; a.metal = 0.25f; a.energy = 1.0f;
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::LuaMessage; a.message = std::string("a\0b", 3);
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::Resign;
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::AiPacket; a.message = "[\"aicommand\", 0, 1, 25947, 45, 2.14748365e+09, 0, [2]]";
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::StartPosition; a.ready = 1; a.metal = 1234.5f; a.energy = 4321.25f;
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::Take;      // (Recoil's /take)
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::Presence; a.away = true;   // (BAR's cmd_idle_players)
	actions.push_back(a);
	a = PlayerAction(); a.kind = PlayerAction::Kind::Presence;
	actions.push_back(a);
	std::vector<ls::Bytes> bytes;
	for (const PlayerAction& act : actions) {
		ls::Bytes b, again;
		PlayerAction back;
		CHECK(EncodeAction(act, b) && DecodeAction(b.data(), b.size(), back) && EncodeAction(back, again) && again == b);
		for (size_t n = 0; n < b.size(); ++n) CHECK(!DecodeAction(b.data(), n, back));
		ls::Bytes longer = b;
		longer.push_back(0);
		CHECK(!DecodeAction(longer.data(), longer.size(), back));
		bytes.push_back(b);
	}
	{
		PlayerAction back;
		CHECK(DecodeAction(bytes[0].data(), bytes[0].size(), back) && back.units == (std::vector<int>{1, 2, 31999}));
		CHECK(back.command.id == CMD_MOVE && back.command.options == OPT_SHIFT && back.command.numParams == 3 && back.command.params[2] == 200.25f);
	}
	{
		PlayerAction back;
		const ls::Bytes& away = bytes[bytes.size() - 2];
		CHECK(DecodeAction(away.data(), away.size(), back) && back.kind == PlayerAction::Kind::Presence && back.away);
		CHECK(DecodeAction(bytes.back().data(), bytes.back().size(), back) && !back.away);
		const uint8_t other[] = {uint8_t(PlayerAction::Kind::Presence), 2};
		CHECK(!DecodeAction(other, sizeof other, back));          // only 0 or 1
	}
	// ---- what nobody may ask for ----
	{
		const auto refused = [](Command c) { ls::Bytes b; return !EncodeAction(PlayerAction::Order({1}, c), b) && b.empty(); };
		Command c = Command::Move(1.0f, 1.0f, 1.0f);
		CHECK(!refused(c));
		for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), 1e30f, -20000000.0f}) {
			c.params[1] = bad;
			CHECK(refused(c));
		}
		c = Command::Move(1.0f, 1.0f, 1.0f, OPT_INTERNAL);
		CHECK(refused(c));
		// wrapped in an INSERT either
		CHECK(refused(Command::InsertAt(0, Command::Move(1.0f, 1.0f, 1.0f, OPT_INTERNAL))));
		c = Command(); c.id = CMD_INSERT;
		CHECK(refused(c));
		for (const float p : {0.5f, 1e7f}) { c.PushParam(p); }
		c.PushParam(0.0f);
		CHECK(refused(c));
		// the same from bytes: the NaN's bits in place of the move's x
		ls::Bytes b = bytes[0];
		PlayerAction back;
		const size_t x = 1 + 1 + 3 * 2 + 4 + 1 + 1;
		b[x] = 0; b[x + 1] = 0; b[x + 2] = 0xc0; b[x + 3] = 0x7f;
		CHECK(!DecodeAction(b.data(), b.size(), back));
		// 32,000 is a feature's number, not a unit's
		b = bytes[0];
		b[2] = 0x00; b[3] = 0x7d;
		CHECK(!DecodeAction(b.data(), b.size(), back));
	}

	// ---- rights: only the team's own units; nobody's team orders nothing ----
	{
		Sim sim;
		InitWeaponSim(sim);
		const int mine = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0), theirs = sim.CreateUnit(2, 1, 600.0f, 300.0f, 0);
		PlayerActionHost host;
		const PlayerAction both = PlayerAction::Order({mine, theirs, 777}, Command::Move(400.0f, 10.0f, 400.0f));
		CHECK(ApplyAction(sim, host, 0, 0, both) == 1 && sim.GetUnit(mine)->queue.size() == 1 && sim.GetUnit(theirs)->queue.empty());
		CHECK(ApplyAction(sim, host, 1, -1, both) == 0 && ApplyAction(sim, host, 1, 99, both) == 0);
		PlayerAction give;
		give.kind = PlayerAction::Kind::GiveUnits; give.toTeam = 1; give.units = {mine, theirs};
		CHECK(ApplyAction(sim, host, 1, 1, give) == 0);       // to oneself: no
		CHECK(ApplyAction(sim, host, 0, 0, give) == 1 && sim.GetUnit(mine)->team == 1 && sim.GetUnit(theirs)->team == 1);
		PlayerAction share;
		share.kind = PlayerAction::Kind::ShareResources; share.toTeam = 1; share.energy = 1e7f; share.metal = -5.0f;
		const float had = sim.GetTeam(0)->res.energy, there = sim.GetTeam(1)->res.energy;
		CHECK(had > 0.0f && ApplyAction(sim, host, 0, 0, share) == 1);
		CHECK(sim.GetTeam(0)->res.energy >= 0.0f && sim.GetTeam(0)->res.energy < had && sim.GetTeam(1)->res.energy >= there);
		share.toTeam = 250;
		CHECK(ApplyAction(sim, host, 0, 0, share) == 0);
	}

	// ---- a start position (CX-PORT-3): the sender's own team, one he plays; ready 0..4, finite ----
	{
		struct Starts : PlayerActionHost {
			std::vector<std::array<float, 5>> got;
			bool StartPosition(int player, int team, int ready, float x, float z) override {
				got.push_back({float(player), float(team), float(ready), x, z});
				return true;
			}
		} host;
		Sim sim;
		InitWeaponSim(sim);
		PlayerAction start;
		start.kind = PlayerAction::Kind::StartPosition; start.ready = 4; start.metal = 300.0f; start.energy = 700.0f;
		CHECK(ApplyAction(sim, host, 1, 1, start) == 1 && host.got.size() == 1 && host.got[0] == (std::array<float, 5>{1.0f, 1.0f, 4.0f, 300.0f, 700.0f}));
		CHECK(ApplyAction(sim, host, 2, -1, start) == 0 && ApplyAction(sim, host, 2, 99, start) == 0 && host.got.size() == 1);   // nobody's team
		ls::Bytes b;
		start.ready = 5;
		CHECK(!EncodeAction(start, b) && b.empty());
		start.ready = 0; start.metal = std::numeric_limits<float>::quiet_NaN();
		CHECK(!EncodeAction(start, b) && b.empty());
		start.metal = 1.0f;
		CHECK(EncodeAction(start, b));
		b[1] = 9;                                    // a ready state past BAR's
		PlayerAction back;
		CHECK(!DecodeAction(b.data(), b.size(), back));
	}

	// ---- fuzz: two simulations given the same rubbish stay the same, and alive ----
	{
		Sim one, two;
		int ids[2][8];
		for (Sim* s : {&one, &two}) {
			InitDgunSim(*s);
			const int which = (s == &two);
			for (int i = 0; i < 8; ++i) ids[which][i] = s->CreateUnit((i % 3 == 0) ? 1 : 4, i % 2, 300.0f + float(i) * 60.0f, 300.0f, 0);
		}
		bool sameIds = true;
		for (int i = 0; i < 8; ++i) sameIds = sameIds && ids[0][i] == ids[1][i];
		CHECK(sameIds);
		LsRandom rnd{777u};
		PlayerActionHost host;
		int taken = 0, decoded = 0;
		bool same = true;
		for (int f = 0; f < 600; ++f) {
			for (int k = 0; k < 8; ++k) {
				ls::Bytes b;
				if (rnd.Below(4) == 0) {
					b = bytes[rnd.Below(uint32_t(bytes.size()))];
					b[rnd.Below(uint32_t(b.size()))] = uint8_t(rnd.Next());
				} else {
					// a whole order with whatever numbers
					static const int kinds[] = {CMD_STOP, CMD_WAIT, CMD_MOVE, CMD_PATROL, CMD_FIGHT, CMD_ATTACK, CMD_AREA_ATTACK, CMD_GUARD, CMD_REPAIR, CMD_RECLAIM, CMD_MANUALFIRE,
						CMD_INSERT, CMD_REMOVE, CMD_SELFD, CMD_LOAD_UNITS, CMD_UNLOAD_UNITS, CMD_STOCKPILE, CMD_CAPTURE, CMD_RESURRECT, -3, -999999, 2147483647, -2147483647};
					Command c;
					c.id = kinds[rnd.Below(sizeof kinds / sizeof kinds[0])];
					c.options = uint8_t(rnd.Next()) & uint8_t(~OPT_INTERNAL);
					const uint32_t n = rnd.Below(Command::MAX_PARAMS + 1);
					for (uint32_t p = 0; p < n; ++p) {
						const uint32_t how = rnd.Below(6);
						c.PushParam(how == 0 ? float(rnd.Below(8)) : how == 1 ? float(ids[0][rnd.Below(8)]) : how == 2 ? -float(rnd.Below(16777216)) : how == 3 ? float(rnd.Below(16777216)) : float(rnd.Below(1024)));
					}
					if (!EncodeAction(PlayerAction::Order({ids[0][rnd.Below(8)], ids[0][rnd.Below(8)]}, c), b)) continue;
				}
				PlayerAction act;
				if (!DecodeAction(b.data(), b.size(), act)) continue;
				++decoded;
				const int team = int(rnd.Below(2));
				const int t1 = ApplyAction(one, host, team, team, act), t2 = ApplyAction(two, host, team, team, act);
				same = same && t1 == t2;
				taken += t1;
			}
			one.Step();
			two.Step();
			same = same && one.StateHash() == two.StateHash();
		}
		CHECK(same);
		CHECK(decoded > 2000 && taken > 200);
	}
}

// A match of this simulation for the sessions: two bots a side that fight, what
// is applied kept for the test to look at.
struct LsMatch : ls::Simulation, PlayerActionHost {
	Sim sim;
	std::vector<int> units;             // two of team 0, two of team 1
	std::vector<std::string> log;
	std::vector<bool> here{true, true, true};
	int steps = 0, badOrders = 0;
	int tamperAt = -1;                  // before this step the simulation is given something the others are not
	LsMatch() {
		InitWeaponSim(sim);
		for (int i = 0; i < 4; ++i) units.push_back(sim.CreateUnit(2, i / 2, 200.0f + 100.0f * float(i), (i < 2) ? 200.0f : 800.0f, 0));
	}
	void PlayerLeft(int player, ls::LeaveReason reason) override {
		log.push_back("left " + std::to_string(player) + " " + std::to_string(int(reason)) + " @" + std::to_string(steps));
		if (size_t(player) < here.size()) here[size_t(player)] = false;
	}
	void PlayerJoined(int player) override {
		log.push_back("joined " + std::to_string(player) + " @" + std::to_string(steps));
		if (size_t(player) < here.size()) here[size_t(player)] = true;
	}
	void ApplyOrder(int player, const uint8_t* data, size_t size) override {
		PlayerAction a;
		if (!DecodeAction(data, size, a)) { ++badOrders; return; }
		const int taken = ApplyAction(sim, *this, player, player, a);
		log.push_back("order " + std::to_string(player) + " took " + std::to_string(taken) + " @" + std::to_string(steps));
	}
	void Step() override {
		if (steps == tamperAt) {
			// A long match can end with no survivors. Still change real simulation
			// state on the requested step so the hash comparison has work to do.
			const auto alive = std::find_if(units.begin(), units.end(), [&](int id) {
				const auto* unit = sim.GetUnit(id);
				return unit != nullptr && !unit->isDead;
			});
			if (alive != units.end()) sim.AddUnitDamage(*alive, 1.0f);
			else sim.CreateUnit(2, 0, 200.0f, 200.0f, 0);
		}
		sim.Step();
		++steps;
	}
	uint64_t StateHash() const override { return sim.StateHash(); }
};

// Carries bytes between peers and a sequencer in pieces of random sizes, some
// rounds late.
struct LsNet {
	ls::Sequencer seq;
	struct End {
		std::unique_ptr<LsMatch> match;
		std::unique_ptr<ls::Peer> peer;
		int connection = -1;
		ls::Bytes up, down;             // on the way
		bool cut = false;               // nothing gets through any more
		int upLag = 0;                  // what it sends arrives so many rounds later, whole
		int most = 2;                   // frames it simulates in a round at most (a slow machine: fewer)
		std::deque<ls::Bytes> late;
	};
	std::vector<End> ends;
	LsRandom rnd{99u};
	uint64_t matchId;
	LsNet(const ls::Sequencer::Config& c) : seq(c), matchId(c.matchId) {}
	int Add(uint8_t player, std::unique_ptr<LsMatch> match = nullptr, int32_t haveFrames = 0) {
		End e;
		e.match = match ? std::move(match) : std::make_unique<LsMatch>();
		e.peer = std::make_unique<ls::Peer>(*e.match, player, matchId, haveFrames);
		e.connection = seq.Connect();
		ends.push_back(std::move(e));
		return int(ends.size()) - 1;
	}
	void Round(bool tick = true) {
		for (End& e : ends) {
			const ls::Bytes out = e.peer->TakeOutgoing();
			e.up.insert(e.up.end(), out.begin(), out.end());
			const ls::Bytes in = seq.TakeOutgoing(e.connection);
			e.down.insert(e.down.end(), in.begin(), in.end());
			if (e.cut) continue;
			const auto carry = [this](ls::Bytes& from, const auto& to) {
				if (from.empty()) return;
				const size_t n = (rnd.Below(5) == 0) ? 0 : (rnd.Below(3) == 0 ? 1 + rnd.Below(uint32_t(from.size())) : from.size());
				if (n > 0) to(from.data(), n);
				from.erase(from.begin(), from.begin() + std::ptrdiff_t(n));
			};
			if (e.upLag > 0) {
				e.late.push_back(std::move(e.up));
				e.up.clear();
				if (int(e.late.size()) > e.upLag) {
					seq.Receive(e.connection, e.late.front());
					e.late.pop_front();
				}
			} else {
				carry(e.up, [&](const uint8_t* d, size_t n) { seq.Receive(e.connection, d, n); });
			}
			carry(e.down, [&](const uint8_t* d, size_t n) { e.peer->Receive(d, n); });
			e.peer->Advance(std::min(int(rnd.Below(3)), e.most));
		}
		if (tick) seq.Tick();
	}
	void RunTo(int frames, int maxRounds = 20000) {
		for (int i = 0; i < maxRounds; ++i) {
			bool all = true;
			for (const End& e : ends) all = all && (e.cut || e.peer->NextFrame() >= frames || e.peer->Failed());
			if (all) return;
			Round();
		}
	}
	ls::Bytes Order(const LsMatch& m, int unit, float x, float z) const {
		ls::Bytes b;
		EncodeAction(PlayerAction::Order({m.units[size_t(unit)]}, Command::Move(x, 10.0f, z)), b);
		return b;
	}
};

// Takes the ends of `from` to a new sequencer: what was on the way is gone.
std::unique_ptr<LsNet> LsMoved(LsNet& from, const ls::Sequencer::Config& config, const std::vector<int>& survivors, const ls::Bytes& log) {
	auto to = std::make_unique<LsNet>(config);
	CHECK(to->seq.Resume(log, survivors));
	for (const int i : survivors) {
		LsNet::End e = std::move(from.ends[size_t(i)]);
		e.up.clear();
		e.down.clear();
		e.cut = false;
		e.peer->TakeOutgoing();
		e.peer->Resume();
		e.connection = to->seq.Connect();
		to->ends.push_back(std::move(e));
	}
	return to;
}

// Every peer to the same frame, nothing given any more; the frames they are at.
void LsSettle(LsNet& net) {
	int32_t end = 0;
	for (const auto& e : net.ends) if (!e.cut) end = std::max(end, e.peer->NextFrame());
	end += 30;
	for (int i = 0; i < 4000; ++i) {
		bool all = true;
		for (auto& e : net.ends) {
			if (e.cut) continue;
			net.seq.Receive(e.connection, e.up); e.up.clear();
			const ls::Bytes out = e.peer->TakeOutgoing();
			net.seq.Receive(e.connection, out);
			e.peer->Receive(e.down); e.down.clear();
			e.peer->Receive(net.seq.TakeOutgoing(e.connection));
			if (e.peer->NextFrame() < end) e.peer->Advance(1);
			all = all && e.peer->NextFrame() == end;
		}
		if (all) return;
		// clocked: the clock at the pace of the slowest (as the game's pace control),
		// once everybody has simulated what was closed and said so
		if (net.seq.Clocked() && net.seq.NextFrame() < end) {
			bool level = true;
			for (const auto& e : net.ends) level = level && (e.cut || (e.peer->NextFrame() == net.seq.NextFrame() && e.up.empty() && e.down.empty()));
			if (level) net.seq.Tick();
		}
	}
	CHECK(false);
}

// The input delay and how often hashes are compared, changed while it goes on.
void TestLockstepChanges(const ls::Sequencer::Config& config) {
	LsNet net(config);
	net.Add(0);
	net.Add(1);
	net.RunTo(40);
	LsRandom rnd{515u};
	std::vector<int> delays, hashes;
	int given = 0;
	for (int round = 0; round < 24; ++round) {
		const int delay = 1 + int(rnd.Below(20)), every = 1 + int(rnd.Below(6));
		net.seq.SetInputDelay(delay);
		net.seq.SetHashEvery(every);
		if (round % 5 == 4) { net.seq.SetInputDelay(delay + 1); net.seq.SetInputDelay(delay); }      // (the last one counts)
		for (int i = 0; i < 2; ++i) {
			// Sequence the draws explicitly. Function argument order differs across compilers.
			const float x = 200.0f + float(rnd.Below(600));
			const float z = 200.0f + float(rnd.Below(600));
			CHECK(net.ends[size_t(i)].peer->Submit(net.Order(*net.ends[size_t(i)].match, i * 2, x, z)));
			++given;
		}
		net.RunTo(60 + 30 * round);
		CHECK(net.seq.InputDelay() == delay && net.seq.HashEvery() == every);
	}
	LsSettle(net);
	const LsMatch &a = *net.ends[0].match, &b = *net.ends[1].match;
	CHECK(!net.seq.HasDesync() && a.sim.StateHash() == b.sim.StateHash() && a.log == b.log);
	CHECK(net.ends[0].peer->InputDelay() == net.seq.InputDelay() && net.ends[1].peer->HashEvery() == net.seq.HashEvery());
	// every order once, whatever the delay was
	CHECK(int(std::count_if(a.log.begin(), a.log.end(), [](const std::string& l) { return l.rfind("order", 0) == 0; })) == given);
	LsMatch replay;
	CHECK(ls::ReplayLog(replay, net.seq.Log()) == net.seq.NextFrame() && replay.log == a.log);
	// the delay is what an order waits: given with nothing on its way, then so many frames
	for (const int delay : {12, 2}) {
		net.seq.SetInputDelay(delay);
		for (int i = 0; i < 3; ++i) LsSettle(net);
		const int32_t at = net.ends[0].peer->NextFrame();
		net.ends[0].peer->Submit(net.Order(a, 1, 333.0f, 333.0f));
		LsSettle(net);
		// (whether the unit is still alive to take it)
		CHECK(a.log.back().rfind("order 0 took ", 0) == 0 && a.log.back().substr(14) == " @" + std::to_string(at + delay));
	}
	// hashes every 6th frame: what differs is found on the next such frame
	net.seq.SetHashEvery(6);
	LsSettle(net);
	const int tamper = (net.ends[1].peer->NextFrame() / 6) * 6 + 8;
	net.ends[1].match->tamperAt = tamper;
	LsSettle(net);
	CHECK(net.seq.HasDesync() && net.seq.FirstDesync().frame == (tamper + 5) / 6 * 6);
	// Exercise the same check explicitly after both armies are gone.
	LsNet empty(config);
	empty.Add(0);
	empty.Add(1);
	for (auto& end : empty.ends) {
		for (int id : end.match->units) CHECK(end.match->sim.DestroyUnit(id));
	}
	empty.seq.SetHashEvery(6);
	empty.ends[1].match->tamperAt = 8;
	LsSettle(empty);
	CHECK(empty.seq.HasDesync() && empty.seq.FirstDesync().frame == 12);
	// one who never says what state he has is not waited for for ever
	LsNet quiet(config);
	quiet.Add(0);
	quiet.Add(1);
	quiet.ends[1].peer->SetHashEvery(1 << 30);
	quiet.ends[0].match->tamperAt = 5;
	quiet.RunTo(50);
	CHECK(!quiet.seq.HasDesync());
}

// The sequencer is gone; another one goes on with the match.
void TestLockstepMigration(const ls::Sequencer::Config& base) {
	for (uint32_t seed = 1; seed <= 24; ++seed) {
		LsRandom rnd{seed * 7919u};
		ls::Sequencer::Config config = base;
		config.players = 2 + int(rnd.Below(5));
		config.inputDelay = uint8_t(1 + rnd.Below(10));
		config.timeoutTicks = 400;
		config.hashEvery = 1 + int(rnd.Below(3));
		auto net = std::make_unique<LsNet>(config);
		net->rnd.state = seed;
		for (int i = 0; i < config.players; ++i) net->Add(uint8_t(i));
		std::vector<int> numbers;
		for (int i = 0; i < config.players; ++i) numbers.push_back(i);
		std::map<int, int> submitted;           // what the players still there asked for, by player
		int at = 20 + int(rnd.Below(40));
		// (again and again, until one is left)
		while (net->ends.size() > 1) {
			for (int step = 0; step < 6; ++step) {
				for (size_t i = 0; i < net->ends.size(); ++i) {
					LsNet::End& e = net->ends[i];
					if (e.peer->Submit(net->Order(*e.match, int(rnd.Below(4)), 200.0f + float(rnd.Below(600)), 200.0f + float(rnd.Below(600))))) ++submitted[numbers[i]];
				}
				at += 1 + int(rnd.Below(6));
				net->RunTo(at);
				if (rnd.Below(4) == 0) net->seq.SetInputDelay(1 + int(rnd.Below(12)));
			}
			for (int i = int(rnd.Below(8)); i > 0; --i) net->Round(false);
			// the host (and the peer it plays) is gone in the middle of it all
			std::vector<int> rest, players;
			for (size_t i = 1; i < net->ends.size(); ++i) { rest.push_back(int(i)); players.push_back(numbers[i]); }
			int32_t most = -1, fewest = 1 << 30;
			ls::Bytes log;
			for (const int i : rest) {
				const ls::Peer& p = *net->ends[size_t(i)].peer;
				fewest = std::min(fewest, p.ReceivedFrames());
				if (p.ReceivedFrames() <= most) continue;
				most = p.ReceivedFrames();
				log = p.FramesFrom(0);
			}
			// what one has more than another is no more than may be on its way
			CHECK(most - fewest <= 14);
			for (const int i : rest) {
				// what they have is the same match
				const ls::Bytes own = net->ends[size_t(i)].peer->FramesFrom(0);
				CHECK(own.size() <= log.size() && std::equal(own.begin(), own.end(), log.begin()));
				const ls::Bytes tail = net->ends[size_t(i)].peer->FramesFrom(net->ends[size_t(i)].peer->ReceivedFrames() - 1);
				CHECK(tail.size() <= own.size() && std::equal(tail.rbegin(), tail.rend(), own.rbegin()));
			}
			auto next = std::make_unique<LsNet>(config);
			next->rnd.state = seed + 1;
			CHECK(next->seq.Resume(log, players));
			CHECK(next->seq.NextFrame() == most && next->seq.Started());
			for (const int i : rest) {
				LsNet::End e = std::move(net->ends[size_t(i)]);
				e.up.clear();
				e.down.clear();
				e.peer->Resume();
				e.connection = next->seq.Connect();
				next->ends.push_back(std::move(e));
			}
			submitted.erase(numbers.front());
			numbers = players;
			net = std::move(next);
			at = most + 20;
			net->RunTo(at);
			for (const auto& e : net->ends) CHECK(!e.peer->Failed() && e.peer->NextFrame() >= at);
		}
		LsSettle(*net);
		const LsMatch& last = *net->ends[0].match;
		CHECK(!net->seq.HasDesync());
		LsMatch replay;
		CHECK(ls::ReplayLog(replay, net->seq.Log()) == net->seq.NextFrame());
		if (net->seq.NextFrame() == net->ends[0].peer->NextFrame()) CHECK(replay.sim.StateHash() == last.sim.StateHash());
		CHECK(last.log.size() <= replay.log.size() && std::equal(last.log.begin(), last.log.end(), replay.log.begin()));
		// no order of one who stayed is lost and none comes twice, none of the
		// frames either (ReplayLog); who went is gone once
		for (const auto& entry : submitted) {
			const std::string who = "order " + std::to_string(entry.first) + " ";
			CHECK(int(std::count_if(replay.log.begin(), replay.log.end(), [&](const std::string& l) { return l.rfind(who, 0) == 0; })) == entry.second);
		}
		for (int i = 0; i + 1 < config.players; ++i) {
			const std::string who = "left " + std::to_string(i) + " 0";
			CHECK(std::count_if(replay.log.begin(), replay.log.end(), [&](const std::string& l) { return l.rfind(who, 0) == 0; }) == 1);
		}
	}

	// ---- what is no log; one who has more or less than it; one who does not come ----
	{
		ls::Sequencer::Config config = base;
		config.players = 3;
		config.timeoutTicks = 40;
		LsNet net(config);
		for (uint8_t i = 0; i < 3; ++i) net.Add(i);
		net.RunTo(60);
		const ls::Bytes log = net.ends[1].peer->FramesFrom(0);
		const auto refused = [&](const ls::Bytes& bytes) { ls::Sequencer s(config); return !s.Resume(bytes, {1, 2}) && !s.Started() && s.NextFrame() == 0; };
		ls::Bytes bad(log.begin(), log.end() - 1);
		CHECK(refused(bad));
		bad = log;
		bad.insert(bad.end(), log.begin(), log.end());
		CHECK(refused(bad));
		bad = net.ends[1].peer->FramesFrom(1);
		CHECK(refused(bad));
		bad = log;
		bad[4] = 1;
		CHECK(refused(bad));
		ls::Sequencer begun(config);
		begun.Start();
		CHECK(!begun.Resume(log, {1, 2}));
		LsRandom rnd{8u};
		for (int i = 0; i < 2000; ++i) {
			bad = log;
			for (uint32_t k = rnd.Below(3); k < 3; ++k) bad[rnd.Below(uint32_t(bad.size()))] = uint8_t(rnd.Next());
			ls::Sequencer s(config);
			if (s.Resume(bad, {1, 2})) CHECK(s.NextFrame() >= 0 && s.NextFrame() <= 4096 && s.Log() == bad);
		}
		// player 2 was to come and never does: he is out after the timeout, the match goes on
		const std::unique_ptr<LsNet> next = LsMoved(net, config, {1}, log);
		CHECK(next->ends.size() == 1 && !next->seq.PlayerActive(2));
		ls::Sequencer waits(config);
		CHECK(waits.Resume(log, {1, 2}) && waits.PlayerActive(2));
		// (clocked: once he lags maxLagFrames, then the timeout)
		for (int i = 0; i < 50 + (config.clocked ? config.maxLagFrames + 1 : 0); ++i) waits.Tick();
		CHECK(!waits.PlayerActive(2));
		// one who says he has frames that were never closed here
		LsMatch m;
		ls::Peer liar(m, 1, config.matchId, 5000);
		ls::Sequencer s(config);
		CHECK(s.Resume(log, {1, 2}));
		CHECK(!s.Receive(s.Connect(), liar.TakeOutgoing()));
	}
}

// Lost and back again and again, with the simulation kept or a new one, while
// the others go on; hashes agree all the time.
void TestLockstepReturns(const ls::Sequencer::Config& base) {
	for (uint32_t seed = 1; seed <= 12; ++seed) {
		ls::Sequencer::Config config = base;
		config.players = 3;
		config.hashEvery = 1 + int(seed % 2);
		LsNet net(config);
		net.rnd.state = seed * 31u;
		for (uint8_t i = 0; i < 3; ++i) net.Add(i);
		LsRandom rnd{seed};
		int at = 30;
		for (int round = 0; round < 8; ++round) {
			net.RunTo(at);
			LsNet::End& e = net.ends[1 + size_t(round) % 2];
			const uint8_t player = uint8_t(1 + round % 2);
			e.peer->Submit(net.Order(*e.match, int(rnd.Below(4)), 200.0f + float(rnd.Below(600)), 500.0f));
			for (int i = int(rnd.Below(12)); i > 0; --i) net.Round(false);
			net.seq.Disconnect(e.connection);
			CHECK(!net.seq.PlayerActive(player));
			e.up.clear();
			e.down.clear();
			e.cut = true;
			const int32_t gone = net.seq.NextFrame() + int32_t(rnd.Below(60));
			net.seq.SetInputDelay(1 + int(rnd.Below(10)));
			for (int i = 0; i < 4000 && net.seq.NextFrame() < gone; ++i) net.Round();
			if (rnd.Below(2) == 0) {
				// a new process: from the start
				e.match = std::make_unique<LsMatch>();
				e.peer = std::make_unique<ls::Peer>(*e.match, player, config.matchId);
			} else {
				e.peer->TakeOutgoing();
				e.peer->Resume();
			}
			e.connection = net.seq.Connect();
			e.cut = false;
			e.up.clear();
			e.down.clear();
			// (a guest who falls out of his return once more never was back)
			if (rnd.Below(4) == 0) {
				for (int i = int(rnd.Below(30)); i > 0; --i) net.Round();
				net.seq.Disconnect(e.connection);
				e.up.clear();
				e.down.clear();
				e.peer->TakeOutgoing();
				e.peer->Resume();
				e.connection = net.seq.Connect();
			}
			// (he is faster than they are, or he never would)
			for (int i = 0; i < 8000 && !(net.seq.PlayerActive(player) && e.peer->CaughtUp()); ++i) { net.Round(); e.peer->Advance(4); }
			CHECK(net.seq.PlayerActive(player) && e.peer->CaughtUp());
			at = net.seq.NextFrame() + 30;
		}
		net.RunTo(at);
		LsSettle(net);
		CHECK(!net.seq.HasDesync());
		for (const auto& e : net.ends) CHECK(!e.peer->Failed() && e.match->log == net.ends[0].match->log && e.match->sim.StateHash() == net.ends[0].match->sim.StateHash());
		int in = 1;
		for (const std::string& line : net.ends[0].match->log) {
			// he leaves and joins by turns
			if (line.rfind("left 1", 0) == 0) { CHECK(in == 1); in = 0; }
			if (line.rfind("joined 1", 0) == 0) { CHECK(in == 0); in = 1; }
		}
		CHECK(in == 1);
		LsMatch replay;
		CHECK(ls::ReplayLog(replay, net.ends[2].peer->FramesFrom(0)) == net.ends[2].peer->ReceivedFrames());
		// and what differs after all that is still found, on its frame
		const int tamper = (net.ends[2].peer->NextFrame() + 4) & ~1;
		net.ends[2].match->tamperAt = tamper;
		LsSettle(net);
		CHECK(net.seq.HasDesync() && net.seq.FirstDesync().frame == tamper && net.seq.FirstDesync().player == 2);
	}
}

// A player who comes back over a long way: every input he sends ahead of his
// frame (twice the delay, until a frame says that he is in) arrives after the
// sequencer has closed that frame. He is let in all the same, from the next frame
// it can still wait for, and does not follow the match for good as one whose
// orders count for nothing.
void TestLockstepLateReturn(const ls::Sequencer::Config& base) {
	for (uint32_t seed = 1; seed <= 6; ++seed) {
		ls::Sequencer::Config config = base;
		config.players = 2;
		LsNet net(config);
		net.rnd.state = seed * 17u;
		net.Add(0);
		net.Add(1);
		net.RunTo(40);
		LsNet::End& e = net.ends[1];
		net.seq.Disconnect(e.connection);
		e.cut = true;
		e.up.clear();
		e.down.clear();
		for (int i = 0; i < 4000 && net.seq.NextFrame() < 80; ++i) net.Round();
		CHECK(!net.seq.PlayerActive(1));
		// a new process, over a line on which what he sends takes a while
		e.match = std::make_unique<LsMatch>();
		e.peer = std::make_unique<ls::Peer>(*e.match, 1, config.matchId);
		e.connection = net.seq.Connect();
		e.cut = false;
		e.up.clear();
		e.down.clear();
		e.upLag = 5 * int(config.inputDelay) + int(seed);
		bool joined = false;
		for (int i = 0; i < 20000 && !joined; ++i) {
			net.Round();
			e.peer->Advance(4);
			for (const std::string& line : net.ends[0].match->log) joined = joined || line.rfind("joined 1", 0) == 0;
		}
		CHECK(joined && net.seq.PlayerActive(1) && e.peer->CaughtUp());
		// and what he orders now counts
		CHECK(e.peer->Submit(net.Order(*e.match, 3, 300.0f, 600.0f)));
		const int32_t until = net.seq.NextFrame() + 60;
		for (int i = 0; i < 40000 && (net.ends[0].peer->NextFrame() < until || e.peer->NextFrame() < until); ++i) { net.Round(); e.peer->Advance(4); }
		e.upLag = 0;
		for (ls::Bytes& bytes : e.late) net.seq.Receive(e.connection, bytes);
		e.late.clear();
		LsSettle(net);
		const std::vector<std::string>& seen = net.ends[0].match->log;
		CHECK(std::find_if(seen.begin(), seen.end(), [](const std::string& l) { return l.find("order 1 took 1 @") == 0; }) != seen.end());
		CHECK(!net.seq.HasDesync() && !e.peer->Failed() && !net.ends[0].peer->Failed());
		CHECK(e.match->sim.StateHash() == net.ends[0].match->sim.StateHash());
		LsMatch fresh;
		CHECK(ls::ReplayLog(fresh, net.seq.Log()) == net.seq.NextFrame());
	}
}

// A player who comes back on a machine that simulates more slowly than the match
// runs: he gets past what there was when he was welcomed, but what has come since
// never runs dry, so by the old rule (in once nothing waits) he would never be in.
// CatchUpNow (what the game calls after a while) lets him in; the match then waits
// for him, and everybody has the same frames.
void TestLockstepSlowReturn(const ls::Sequencer::Config& base) {
	for (uint32_t seed = 1; seed <= 6; ++seed) {
		ls::Sequencer::Config config = base;
		config.players = 2;
		config.timeoutTicks = 4000;     // (what he has to make up is waited for: the game waits 30 s)
		LsNet net(config);
		net.rnd.state = seed * 29u;
		net.Add(0);
		net.Add(1);
		net.RunTo(40);
		LsNet::End& e = net.ends[1];
		net.seq.Disconnect(e.connection);
		e.cut = true;
		for (int i = 0; i < 4000 && net.seq.NextFrame() < 300; ++i) net.Round();
		e.match = std::make_unique<LsMatch>();
		e.peer = std::make_unique<ls::Peer>(*e.match, 1, config.matchId);
		e.connection = net.seq.Connect();
		e.cut = false;
		e.up.clear();
		e.down.clear();
		e.most = 1;                     // half as fast as the others
		CHECK(!e.peer->CatchUpNow());   // (not welcomed yet)
		for (int i = 0; i < 6000 && e.peer->NextFrame() < 320; ++i) net.Round();
		CHECK(e.peer->Welcomed() && e.peer->NextFrame() >= 320 && e.peer->FramesWaiting() > 0);
		// by the old rule: never
		bool in = false;
		for (int i = 0; i < 600 && !in; ++i) {
			net.Round();
			in = e.peer->CaughtUp();
		}
		CHECK(!in && !net.seq.PlayerActive(1) && e.peer->FramesWaiting() > 50);
		CHECK(e.peer->CatchUpNow() && e.peer->CaughtUp() && !e.peer->CatchUpNow());
		bool joined = false;
		for (int i = 0; i < 40000 && !joined; ++i) {
			net.Round();
			for (const std::string& line : net.ends[0].match->log) joined = joined || line.rfind("joined 1", 0) == 0;
		}
		CHECK(joined && net.seq.PlayerActive(1));
		CHECK(e.peer->Submit(net.Order(*e.match, 3, 300.0f, 600.0f)));
		// the match goes at his pace now: nobody runs away from him
		const int32_t until = net.seq.NextFrame() + 60;
		for (int i = 0; i < 40000 && (net.ends[0].peer->NextFrame() < until || e.peer->NextFrame() < until); ++i) net.Round();
		CHECK(net.seq.NextFrame() - e.peer->NextFrame() < 4 * int32_t(config.inputDelay) + 8);
		e.most = 2;
		LsSettle(net);
		const std::vector<std::string>& seen = net.ends[0].match->log;
		CHECK(std::find_if(seen.begin(), seen.end(), [](const std::string& l) { return l.find("order 1 took 1 @") == 0; }) != seen.end());
		CHECK(!net.seq.HasDesync() && !e.peer->Failed() && e.match->log == seen && e.match->sim.StateHash() == net.ends[0].match->sim.StateHash());
		LsMatch fresh;
		CHECK(ls::ReplayLog(fresh, net.seq.Log()) == net.seq.NextFrame());
	}
}

// ---- datagrams: the lockstep stream over a lossy line ----

// A line of datagrams (a millisecond clock): loses, delays, jitters (so reorders)
// and doubles them.
struct LsLossyLine {
	LsRandom rnd{1u};
	uint32_t lossPerMille = 0, twicePerMille = 0;
	int latency = 0, jitter = 0;
	struct Flying { int64_t at; uint64_t order; ls::Bytes bytes; };
	std::vector<Flying> flying;
	uint64_t sent = 0, lost = 0, order = 0;
	void Send(int64_t now, const ls::Bytes& b) {
		++sent;
		if (rnd.Below(1000) < lossPerMille) { ++lost; return; }
		const int copies = rnd.Below(1000) < twicePerMille ? 2 : 1;
		for (int c = 0; c < copies; ++c) flying.push_back({now + latency + (jitter > 0 ? int(rnd.Below(uint32_t(2 * jitter + 1))) - jitter : 0), order++, b});
	}
	std::vector<ls::Bytes> Arrived(int64_t now) {
		std::vector<Flying> due;
		for (size_t i = 0; i < flying.size();) {
			if (flying[i].at <= now) { due.push_back(std::move(flying[i])); flying[i] = std::move(flying.back()); flying.pop_back(); }
			else ++i;
		}
		std::sort(due.begin(), due.end(), [](const Flying& a, const Flying& b) { return a.at != b.at ? a.at < b.at : a.order < b.order; });
		std::vector<ls::Bytes> out;
		for (Flying& f : due) out.push_back(std::move(f.bytes));
		return out;
	}
};

// What a reliable, ordered channel (TCP, SCTP) makes of the same line: a lost
// packet comes after a retransmission timeout (200 ms, doubling), and everything
// sent after it waits for it.
struct LsOrderedLine {
	LsLossyLine line;
	int64_t lastAt = 0;
	std::deque<std::pair<int64_t, ls::Bytes>> flying;
	void Send(int64_t now, const ls::Bytes& b) {
		int64_t at = now + line.latency + (line.jitter > 0 ? int(line.rnd.Below(uint32_t(2 * line.jitter + 1))) - line.jitter : 0);
		for (int64_t timeout = 200; line.rnd.Below(1000) < line.lossPerMille; timeout *= 2) { at += timeout; ++line.lost; }
		++line.sent;
		lastAt = std::max(lastAt, at);
		flying.push_back({lastAt, b});
	}
	ls::Bytes Arrived(int64_t now) {
		ls::Bytes out;
		while (!flying.empty() && flying.front().first <= now) { out.insert(out.end(), flying.front().second.begin(), flying.front().second.end()); flying.pop_front(); }
		return out;
	}
};

// The stream through two links over two lossy lines: all of it, in order, once.
void TestLockstepDatagramLink() {
	for (const uint32_t loss : {0u, 100u, 300u}) {
		ls::DatagramLink a, b;
		LsLossyLine ab, ba;
		ab.rnd.state = 7 + loss; ba.rnd.state = 9 + loss;
		for (LsLossyLine* l : {&ab, &ba}) { l->lossPerMille = loss; l->twicePerMille = 30; l->latency = 20; l->jitter = 15; }
		LsRandom rnd{loss + 3};
		ls::Bytes sent, got, sentBack, gotBack;
		for (int64_t now = 0; now < 20000; ++now) {
			if (now % 33 == 0) {
				if (now < 15000) {
					// small, as inputs are; now and then a burst (a returner's catch-up)
					ls::Bytes piece(1 + rnd.Below(now % 3300 == 0 ? 60000 : 80));
					for (uint8_t& c : piece) c = uint8_t(rnd.Next());
					sent.insert(sent.end(), piece.begin(), piece.end());
					a.Write(piece);
					ls::Bytes back(1 + rnd.Below(40), uint8_t(now));
					sentBack.insert(sentBack.end(), back.begin(), back.end());
					b.Write(back);
				}
				for (const ls::Bytes& d : a.Datagrams(now, 60)) ab.Send(now, d);
				for (const ls::Bytes& d : b.Datagrams(now, 60)) ba.Send(now, d);
			}
			for (const ls::Bytes& d : ab.Arrived(now)) CHECK(b.Receive(d));
			for (const ls::Bytes& d : ba.Arrived(now)) CHECK(a.Receive(d));
			const ls::Bytes x = b.TakeStream(), y = a.TakeStream();
			got.insert(got.end(), x.begin(), x.end());
			gotBack.insert(gotBack.end(), y.begin(), y.end());
		}
		CHECK(got == sent && gotBack == sentBack && a.UnackedChunks() == 0 && b.UnackedChunks() == 0);
		if (loss > 0) CHECK(ab.lost > 0 && (a.ChunksSentAgain() > 0) && b.Duplicates() > 0);
	}
	// rubbish is refused and changes nothing; the link goes on
	{
		ls::DatagramLink a, b;
		a.Write(ls::Bytes{1, 2, 3});
		const std::vector<ls::Bytes> good = a.Datagrams(0, 50);
		CHECK(good.size() == 1);
		LsRandom rnd{5u};
		for (int i = 0; i < 20000; ++i) {
			ls::Bytes bad = good[0];
			if (i % 3 == 0) { bad.resize(rnd.Below(1300)); for (uint8_t& c : bad) c = uint8_t(rnd.Next()); }
			else bad[rnd.Below(uint32_t(bad.size()))] ^= uint8_t(1 + rnd.Below(255));
			if (i % 3 == 1) bad.resize(rnd.Below(uint32_t(bad.size()) + 1));
			b.Receive(bad);
			(void)b.TakeStream();
		}
		ls::DatagramLink c;
		CHECK(c.Receive(good[0]) && c.TakeStream() == (ls::Bytes{1, 2, 3}));
		ls::Bytes ackTooFar = good[0];
		ackTooFar[2] = 9;                 // acknowledges chunks never sent
		CHECK(!a.Receive(ackTooFar) && a.UnackedChunks() == 1);
		ls::Bytes empty{ls::DatagramLink::kMagic, ls::DatagramLink::kVersion, 1, 0, 0, 0, 0, 0};
		CHECK(a.Receive(empty) && a.UnackedChunks() == 0);
		CHECK(a.Datagrams(10, 50).empty() && a.Datagrams(10, 50, 1024, true).size() == 1);
	}
}

// A match of three over lossy lines (10 % lost, 25 +- 10 ms, some doubled): over
// datagram links, no frame comes much later than the line's delay; over a
// reliable, ordered channel the same line holds frames up by its retransmission
// timeouts. The match is the same either way, frame for frame.
struct LsLineResult { int32_t frames = 0; int64_t worstGap = 0; uint64_t hash = 0; std::vector<std::string> log; bool failed = false; };

LsLineResult LsMatchOverLines(bool datagrams, uint32_t seed) {
	ls::Sequencer::Config config;
	config.matchId = 0x5eedull;
	config.players = 3;
	config.inputDelay = 4;
	config.timeoutTicks = 1 << 20;
	ls::Sequencer seq(config);
	struct End {
		std::unique_ptr<LsMatch> match;
		std::unique_ptr<ls::Peer> peer;
		int connection = -1;
		ls::DatagramLink up, down;          // peer side, host side
		LsLossyLine upLine, downLine;
		LsOrderedLine upOrdered, downOrdered;
		int64_t lastFrameAt = 0;
		bool ordered = false;
	};
	std::vector<std::unique_ptr<End>> ends;
	for (uint8_t i = 0; i < 3; ++i) {
		auto e = std::make_unique<End>();
		e->match = std::make_unique<LsMatch>();
		e->peer = std::make_unique<ls::Peer>(*e->match, i, config.matchId);
		e->connection = seq.Connect();
		for (LsLossyLine* l : {&e->upLine, &e->downLine, &e->upOrdered.line, &e->downOrdered.line}) {
			l->rnd.state = seed * 31u + i * 7u + uint32_t(l == &e->downLine || l == &e->downOrdered.line);
			l->lossPerMille = 100; l->twicePerMille = 20; l->latency = 25; l->jitter = 10;
		}
		ends.push_back(std::move(e));
	}
	LsLineResult result;
	const int32_t frames = 600;
	for (int64_t now = 0; now < 120000; ++now) {
		for (auto& e : ends) {
			// what has come
			if (datagrams) {
				for (const ls::Bytes& d : e->upLine.Arrived(now)) e->down.Receive(d);
				for (const ls::Bytes& d : e->downLine.Arrived(now)) e->up.Receive(d);
				seq.Receive(e->connection, e->down.TakeStream());
				e->peer->Receive(e->up.TakeStream());
			} else {
				seq.Receive(e->connection, e->upOrdered.Arrived(now));
				e->peer->Receive(e->downOrdered.Arrived(now));
			}
		}
		if (now % 33 != 0) continue;
		seq.Tick();
		bool all = true;
		for (auto& e : ends) {
			const int32_t before = e->peer->NextFrame();
			e->peer->Advance(std::min(2, frames - before));
			if (e->peer->NextFrame() > before) {
				if (before > 30) result.worstGap = std::max(result.worstGap, now - e->lastFrameAt);
				e->lastFrameAt = now;
			}
			// (one order each, given at the same frame in both runs)
			if (!e->ordered && e->peer->NextFrame() >= 100) {
				const int me = int(&e - &ends[0]);
				ls::Bytes order;
				EncodeAction(PlayerAction::Order({e->match->units[size_t(me)]}, Command::Move(400.0f, 10.0f, 500.0f)), order);
				e->ordered = e->peer->Submit(order);
			}
			const ls::Bytes up = e->peer->TakeOutgoing(), down = seq.TakeOutgoing(e->connection);
			if (datagrams) {
				e->up.Write(up);
				e->down.Write(down);
				for (const ls::Bytes& d : e->up.Datagrams(now, 80)) e->upLine.Send(now, d);
				for (const ls::Bytes& d : e->down.Datagrams(now, 80)) e->downLine.Send(now, d);
			} else {
				if (!up.empty()) e->upOrdered.Send(now, up);
				if (!down.empty()) e->downOrdered.Send(now, down);
			}
			all = all && e->peer->NextFrame() >= frames;
			result.failed = result.failed || e->peer->Failed();
		}
		if (all) break;
	}
	result.frames = ends[0]->peer->NextFrame();
	for (auto& e : ends) CHECK(e->peer->NextFrame() == frames && e->match->log == ends[0]->match->log && e->match->sim.StateHash() == ends[0]->match->sim.StateHash());
	CHECK(!seq.HasDesync());
	result.hash = ends[0]->match->sim.StateHash();
	result.log = ends[0]->match->log;
	return result;
}

void TestLockstepOverLossyLines() {
	for (uint32_t seed = 1; seed <= 4; ++seed) {
		const LsLineResult d = LsMatchOverLines(true, seed);
		const LsLineResult r = LsMatchOverLines(false, seed);
		std::printf("lossy line seed %u: datagrams worst gap %lld ms (%d frames), reliable ordered %lld ms (%d frames)\n", seed, (long long)d.worstGap, d.frames, (long long)r.worstGap, r.frames);
		CHECK(d.frames >= 600 && r.frames >= 600 && !d.failed && !r.failed);
		// (25 +- 10 ms each way, a tick of 33 ms: what one lost datagram costs is a tick)
		CHECK(d.worstGap <= 200);
		CHECK(r.worstGap >= 250 && r.worstGap > d.worstGap * 2);
		CHECK(d.hash == r.hash && d.log == r.log);
	}
}

// Clocked (Config::clocked): frames close on the clock. A slow machine and a long
// line hold nobody up; what they send late is in a later frame, once; one who
// sends nothing holds the clock only after maxLagFrames, and is lost after the
// timeout. Wait-for-all, the same slow machine: the match goes at his pace.
void TestLockstepClocked(const ls::Sequencer::Config& base) {
	for (uint32_t seed = 1; seed <= 6; ++seed) {
		int32_t framesBy[2] = {0, 0};
		for (const bool clocked : {false, true}) {
			ls::Sequencer::Config config = base;
			config.players = 3;
			config.clocked = clocked;
			config.maxLagFrames = 1000;
			config.timeoutTicks = 100000;
			LsNet net(config);
			net.rnd.state = seed * 101u;
			for (uint8_t i = 0; i < 3; ++i) net.Add(i);
			net.RunTo(30);
			net.ends[1].most = 1;                          // a slow machine
			net.ends[2].upLag = 3 * int(config.inputDelay); // a long line
			std::map<int, int> submitted;
			for (int round = 0; round < 600; ++round) {
				if (round % 40 == 0) {
					for (int i = 0; i < 3; ++i) {
						if (net.ends[size_t(i)].peer->Submit(net.Order(*net.ends[size_t(i)].match, i, 100.0f + float(round), 200.0f))) ++submitted[i];
					}
				}
				net.Round();
			}
			framesBy[clocked ? 1 : 0] = net.seq.NextFrame();
			if (clocked) {
				// the clock went on: one frame a round
				// (the others' lag is the random line's; the slow one's grows)
				CHECK(net.seq.NextFrame() >= 600 && net.seq.Lag(1) > 150 && net.seq.Lag(0) < 60 && net.seq.MostLag() == net.seq.Lag(1));
				CHECK(net.seq.LateInputs() > 0 && net.seq.WaitingFor().empty());
			}
			net.ends[1].most = 2;
			net.ends[2].upLag = 0;
			for (ls::Bytes& bytes : net.ends[2].late) net.seq.Receive(net.ends[2].connection, bytes);
			net.ends[2].late.clear();
			LsSettle(net);
			CHECK(!net.seq.HasDesync());
			LsMatch replay;
			CHECK(ls::ReplayLog(replay, net.seq.Log()) == net.seq.NextFrame());
			for (const auto& e : net.ends) CHECK(!e.peer->Failed() && e.match->log == net.ends[0].match->log && e.match->sim.StateHash() == net.ends[0].match->sim.StateHash());
			// every order once, none lost
			for (const auto& entry : submitted) {
				const std::string who = "order " + std::to_string(entry.first) + " ";
				CHECK(int(std::count_if(replay.log.begin(), replay.log.end(), [&](const std::string& l) { return l.rfind(who, 0) == 0; })) == entry.second);
			}
		}
		// wait-for-all went at the slow one's pace; clocked did not
		CHECK(framesBy[1] > framesBy[0] + 100);
	}
	// one who sends nothing: the clock goes on until he lags maxLagFrames, then
	// holds and names him, and he is lost after the timeout
	{
		ls::Sequencer::Config config = base;
		config.players = 2;
		config.clocked = true;
		config.maxLagFrames = 40;
		config.timeoutTicks = 30;
		LsNet net(config);
		net.Add(0);
		net.Add(1);
		net.RunTo(20);
		net.ends[1].cut = true;
		const int32_t cutAt = net.seq.NextFrame();
		for (int i = 0; i < 40; ++i) net.Round();
		CHECK(net.seq.NextFrame() >= cutAt + 35 && net.seq.PlayerActive(1));
		for (int i = 0; i < 20; ++i) net.Round();
		CHECK(net.seq.WaitingFor() == std::vector<int>{1} && net.seq.Lag(1) > 40);
		const int32_t held = net.seq.NextFrame();
		for (int i = 0; i < 40; ++i) net.Round();
		CHECK(!net.seq.PlayerActive(1) && net.seq.NextFrame() > held && net.seq.WaitingFor().empty());
		CHECK(std::find_if(net.ends[0].match->log.begin(), net.ends[0].match->log.end(), [](const std::string& l) { return l.rfind("left 1 0", 0) == 0; }) != net.ends[0].match->log.end());
		// and comes back: never waited for, in from the frame his input is in time for
		LsNet::End& e = net.ends[1];
		e.match = std::make_unique<LsMatch>();
		e.peer = std::make_unique<ls::Peer>(*e.match, 1, config.matchId);
		e.connection = net.seq.Connect();
		e.cut = false;
		e.up.clear();
		e.down.clear();
		bool joined = false;
		for (int i = 0; i < 4000 && !joined; ++i) {
			net.Round();
			e.peer->Advance(4);
			for (const std::string& line : net.ends[0].match->log) joined = joined || line.rfind("joined 1", 0) == 0;
		}
		CHECK(joined && net.seq.PlayerActive(1));
		CHECK(e.peer->Submit(net.Order(*e.match, 3, 300.0f, 600.0f)));
		LsSettle(net);
		CHECK(std::find_if(net.ends[0].match->log.begin(), net.ends[0].match->log.end(), [](const std::string& l) { return l.find("order 1 took 1 @") == 0; }) != net.ends[0].match->log.end());
		CHECK(!net.seq.HasDesync() && e.match->log == net.ends[0].match->log);
	}
	// a returner on a machine slower than the clock: let in before he has what there
	// was when he was welcomed (the clock would never wait for him to get there); then
	// the clock holds for him past maxLagFrames while he gets on, and he plays
	for (uint32_t seed = 1; seed <= 4; ++seed) {
		ls::Sequencer::Config config = base;
		config.players = 2;
		config.clocked = true;
		config.maxLagFrames = 60;
		config.timeoutTicks = 200;
		LsNet net(config);
		net.rnd.state = seed * 53u;
		net.Add(0);
		net.Add(1);
		net.RunTo(40);
		LsNet::End& e = net.ends[1];
		net.seq.Disconnect(e.connection);
		e.cut = true;
		for (int i = 0; i < 4000 && net.seq.NextFrame() < 400; ++i) net.Round();
		e.match = std::make_unique<LsMatch>();
		e.peer = std::make_unique<ls::Peer>(*e.match, 1, config.matchId);
		e.connection = net.seq.Connect();
		e.cut = false;
		e.up.clear();
		e.down.clear();
		e.most = 1;
		for (int i = 0; i < 400 && !e.peer->Welcomed(); ++i) net.Round();
		CHECK(e.peer->Welcomed() && e.peer->Clocked() && e.peer->NextFrame() < e.peer->WelcomedAt());
		CHECK(e.peer->CatchUpNow() && e.peer->CaughtUp());
		bool joined = false;
		for (int i = 0; i < 40000 && !joined; ++i) {
			net.Round();
			for (const std::string& line : net.ends[0].match->log) joined = joined || line.rfind("joined 1", 0) == 0;
		}
		CHECK(joined && net.seq.PlayerActive(1));
		CHECK(e.peer->Submit(net.Order(*e.match, 3, 300.0f, 600.0f)));
		e.most = 2;
		LsSettle(net);
		const std::vector<std::string>& seen = net.ends[0].match->log;
		CHECK(std::find_if(seen.begin(), seen.end(), [](const std::string& l) { return l.find("order 1 took 1 @") == 0; }) != seen.end());
		CHECK(!net.seq.HasDesync() && !e.peer->Failed() && e.match->log == seen && e.match->sim.StateHash() == net.ends[0].match->sim.StateHash());
	}
	// rubbish: inputs out of order on one connection, too far ahead
	{
		ls::Sequencer::Config config = base;
		config.players = 1;
		config.clocked = true;
		ls::Sequencer s(config);
		const int c = s.Connect();
		ls::Message hello;
		hello.type = ls::MsgType::Hello;
		hello.hello.matchId = config.matchId;
		hello.hello.player = 0;
		ls::Bytes b;
		CHECK(ls::Encode(hello, b) && s.Receive(c, b) && s.Started());
		const auto input = [&](int32_t frame) {
			ls::Message m;
			m.type = ls::MsgType::Input;
			m.input.player = 0;
			m.input.frame = frame;
			m.input.orders = {ls::Bytes{1, 2, 3}};
			ls::Bytes bytes;
			ls::Encode(m, bytes);
			return s.Receive(c, bytes);
		};
		for (int i = 0; i < 10; ++i) s.Tick();
		CHECK(input(3) && s.LateInputs() == 1 && input(12));
		CHECK(!input(12) && !s.Connected(c));
		ls::Sequencer t(config);
		const int d = t.Connect();
		CHECK(t.Receive(d, b));
		ls::Message far;
		far.type = ls::MsgType::Input;
		far.input.player = 0;
		far.input.frame = 4000;
		ls::Bytes bytes;
		ls::Encode(far, bytes);
		CHECK(!t.Receive(d, bytes));
	}
}

void TestLockstepSessions() {
	// a command id whose negative is no number is refused at both ends
	for (const int id : {int(0x80000000u), 0x7fffffff, -(1 << 25)}) {
		PlayerAction a = PlayerAction::Order({1}, Command::Stop());
		a.command.id = id;
		ls::Bytes b;
		CHECK(!EncodeAction(a, b) && b.empty());
		a.command.id = CMD_STOP;
		CHECK(EncodeAction(a, b));
		// (kind, count, u16 unit, then the id)
		PlayerAction out;
		CHECK(DecodeAction(b.data(), b.size(), out));
		for (int i = 0; i < 4; ++i) b[size_t(4 + i)] = uint8_t(uint32_t(id) >> (8 * i));
		CHECK(!DecodeAction(b.data(), b.size(), out));
	}

	ls::Sequencer::Config config;
	config.matchId = 0xabcdefull;
	config.inputDelay = 5;

	// ---- one who does not send any more is named, and for how long ----
	{
		LsNet net(config);
		net.Add(0);
		net.Add(1);
		CHECK(net.seq.WaitingFor().empty() && net.seq.WaitedTicks() == 0);        // (not begun: nobody's input is missing)
		net.RunTo(40);
		net.ends[1].cut = true;
		for (int i = 0; i < 60; ++i) net.Round();
		CHECK(net.seq.WaitingFor() == std::vector<int>{1} && net.seq.WaitedTicks() > 20);
		net.ends[1].cut = false;
		for (int i = 0; i < 20; ++i) net.Round();
		CHECK(net.seq.WaitedTicks() < 10 && !net.seq.HasDesync());
	}

	// ---- two peers: the same match, orders on their frame, hashes that agree ----
	ls::Bytes log;
	uint64_t endHash = 0;
	{
		LsNet net(config);
		net.Add(0);
		CHECK(!net.seq.Started());
		net.Add(1);
		net.RunTo(40);
		CHECK(net.seq.Started() && net.ends[0].peer->Welcomed() && net.ends[0].peer->InputDelay() == 5);
		const int32_t given = net.ends[0].peer->NextFrame();
		CHECK(net.ends[0].peer->Submit(net.Order(*net.ends[0].match, 0, 500.0f, 600.0f)));
		// a unit that is not his, and bytes that are no order: the same nothing everywhere
		CHECK(net.ends[1].peer->Submit(net.Order(*net.ends[1].match, 0, 10.0f, 10.0f)));
		CHECK(net.ends[1].peer->Submit({0xff, 1, 2, 3}));
		net.RunTo(200);
		for (int i = 0; i < 6; ++i) {
			net.ends[size_t(i % 2)].peer->Submit(net.Order(*net.ends[size_t(i % 2)].match, (i % 2) * 2 + i / 4, 300.0f + 50.0f * float(i), 500.0f));
			net.RunTo(220 + 40 * i);
		}
		net.RunTo(700);
		// (both are simulated to the same frame for the comparison)
		const int32_t end = std::max(net.ends[0].peer->NextFrame(), net.ends[1].peer->NextFrame());
		for (int i = 0; i < 400 && (net.ends[0].peer->NextFrame() != net.ends[1].peer->NextFrame() || net.ends[0].peer->NextFrame() < end); ++i) {
			for (auto& e : net.ends) {
				net.seq.Receive(e.connection, e.up); e.up.clear();
				e.peer->Receive(e.down); e.down.clear();
				if (e.peer->NextFrame() < end) e.peer->Advance(1);
			}
			net.Round();
			if (net.ends[0].peer->NextFrame() == net.ends[1].peer->NextFrame()) break;
		}
		const LsMatch &a = *net.ends[0].match, &b = *net.ends[1].match;
		const size_t common = std::min(a.log.size(), b.log.size());
		CHECK(common >= 8);
		CHECK(std::equal(a.log.begin(), a.log.begin() + std::ptrdiff_t(common), b.log.begin()));
		CHECK(a.badOrders == 1 && b.badOrders == 1);
		// given while frame `given` was the next to simulate: in frame given + delay, on both
		CHECK(a.log[0] == "order 0 took 1 @" + std::to_string(given + 5));
		CHECK(std::find_if(a.log.begin(), a.log.end(), [](const std::string& l) { return l.find("order 1 took 0") == 0; }) != a.log.end());
		CHECK(!net.seq.HasDesync() && !net.ends[0].peer->HasDesync() && !net.ends[0].peer->Failed() && !net.ends[1].peer->Failed());
		// the log of either, and the sequencer's, replay to the same state
		log = net.ends[0].peer->Log();
		endHash = a.sim.StateHash();
		LsMatch replay;
		CHECK(ls::ReplayLog(replay, log) == net.ends[0].peer->NextFrame() && replay.sim.StateHash() == endHash && replay.log == a.log);
		CHECK(net.seq.Log().size() >= log.size() && std::equal(log.begin(), log.end(), net.seq.Log().begin()));
		// a plain simulation given the same at the same time is the same match
		LsMatch same;
		for (int f = 0; f < net.ends[0].peer->NextFrame(); ++f) same.Step();
		CHECK(same.sim.StateHash() != endHash);       // (the orders mattered)
	}
	// ---- a log that is not one ----
	{
		LsMatch m;
		const uint64_t before = m.sim.StateHash();
		ls::Bytes cut(log.begin(), log.end() - 1);
		CHECK(ls::ReplayLog(m, cut) == -1);
		CHECK(ls::ReplayLog(m, log, 1) == -1);
		ls::Bytes twice = log;
		twice.insert(twice.end(), log.begin(), log.end());
		CHECK(ls::ReplayLog(m, twice) == -1);
		ls::Bytes broken = log;
		broken[4] = 5;
		CHECK(ls::ReplayLog(m, broken) == -1);
		CHECK(m.sim.StateHash() == before && m.steps == 0);
		CHECK(ls::ReplayLog(m, {}) == 0);
	}

	// ---- a state that differs is reported on the frame it first does ----
	for (const int tamper : {0, 1, 137}) {
		LsNet net(config);
		net.Add(0);
		net.Add(1);
		net.ends[1].match->tamperAt = tamper;
		net.RunTo(tamper + 60);
		CHECK(net.seq.HasDesync() && net.seq.FirstDesync().frame == tamper && net.seq.FirstDesync().player == 1);
		CHECK(net.seq.FirstDesync().expected != net.seq.FirstDesync().got);
		for (const auto& e : net.ends) CHECK(e.peer->HasDesync() && e.peer->FirstDesync().frame == tamper && e.peer->FirstDesync().player == 1);
		CHECK(net.seq.PlayerActive(1));            // reported, not thrown out
	}
	// of three the one the other two disagree with, whichever number he has; and out he goes
	for (const int liar : {0, 1, 2}) {
		ls::Sequencer::Config three = config;
		three.players = 3;
		three.kickDesynced = true;
		LsNet net(three);
		for (uint8_t i = 0; i < 3; ++i) net.Add(i);
		net.ends[size_t(liar)].match->tamperAt = 50;
		net.RunTo(60);
		for (int i = 0; i < 300; ++i) net.Round();
		CHECK(net.seq.FirstDesync().frame == 50 && net.seq.FirstDesync().player == liar && !net.seq.PlayerActive(liar));
		const int other = (liar + 1) % 3, third = (liar + 2) % 3;
		CHECK(net.seq.PlayerActive(other) && net.seq.PlayerActive(third));
		CHECK(net.ends[size_t(other)].peer->NextFrame() > 100 && net.ends[size_t(other)].match->log == std::vector<std::string>(1, net.ends[size_t(other)].match->log[0]));
		CHECK(net.ends[size_t(other)].match->log[0].find("left " + std::to_string(liar) + " 3 @") == 0);
	}

	// ---- leaving, being cut off, being too slow, talking rubbish ----
	for (const int how : {0, 1, 2, 3}) {
		ls::Sequencer::Config quick = config;
		quick.players = 3;
		quick.timeoutTicks = 40;
		LsNet net(quick);
		for (uint8_t i = 0; i < 3; ++i) net.Add(i);
		net.RunTo(60);
		auto& e = net.ends[1];
		if (how == 0) e.peer->Leave();
		if (how == 1) { net.seq.Disconnect(e.connection); e.cut = true; }
		if (how == 2) e.cut = true;
		if (how == 3) { const ls::Bytes rubbish(40, 0xee); net.seq.Receive(e.connection, rubbish); e.cut = true; }
		for (int i = 0; i < 2000 && (net.ends[0].peer->NextFrame() < 200 || net.ends[2].peer->NextFrame() < 200); ++i) net.Round();
		CHECK(!net.seq.PlayerActive(1) && net.seq.PlayerActive(0) && net.seq.PlayerActive(2));
		CHECK(net.ends[0].peer->NextFrame() >= 200 && net.ends[0].match->log.size() == 1 && net.ends[0].match->log == net.ends[2].match->log);
		const char* reason[] = {"1", "0", "0", "2"};
		CHECK(net.ends[0].match->log[0].find(std::string("left 1 ") + reason[how] + " @") == 0);
		CHECK(!net.seq.HasDesync());
		// what the others were simulated to agrees
		LsMatch r0, r2;
		CHECK(ls::ReplayLog(r0, net.ends[0].peer->Log()) > 0 && r0.sim.StateHash() == net.ends[0].match->sim.StateHash());
		CHECK(ls::ReplayLog(r2, net.ends[2].peer->Log()) > 0 && r2.sim.StateHash() == net.ends[2].match->sim.StateHash());
		// nobody left: the match stands still and says so
		if (how == 0) {
			net.ends[0].peer->Leave();
			net.ends[2].peer->Leave();
			for (int i = 0; i < 60; ++i) net.Round();
			const int32_t at = net.seq.NextFrame();
			for (int i = 0; i < 60; ++i) net.Round();
			CHECK(net.seq.NextFrame() == at);
		}
	}

	// ---- joining by the log: an observer, and a player who comes back ----
	{
		ls::Sequencer::Config quick = config;
		quick.timeoutTicks = 40;
		LsNet net(quick);
		net.Add(0);
		net.Add(1);
		net.RunTo(30);
		net.ends[0].peer->Submit(net.Order(*net.ends[0].match, 1, 700.0f, 300.0f));
		net.RunTo(100);
		const int watcher = net.Add(ls::OBSERVER);
		CHECK(!net.ends[size_t(watcher)].peer->Submit({1}));
		net.RunTo(160);
		CHECK(!net.ends[size_t(watcher)].peer->Failed() && net.ends[size_t(watcher)].match->log == net.ends[0].match->log);
		// player 1 is lost; his simulation is kept (after some frames) and comes back
		net.ends[1].cut = true;
		net.seq.Disconnect(net.ends[1].connection);
		const int32_t had = net.ends[1].peer->NextFrame();
		for (int i = 0; i < 2000 && net.ends[0].peer->NextFrame() < 400; ++i) net.Round();
		CHECK(!net.seq.PlayerActive(1));
		const int back = net.Add(1, std::move(net.ends[1].match), had);
		net.ends[1].match = std::make_unique<LsMatch>();       // (the old end is out of use)
		for (int i = 0; i < 4000 && !net.seq.PlayerActive(1); ++i) net.Round();
		CHECK(net.seq.PlayerActive(1));
		CHECK(net.ends[size_t(back)].peer->Submit(net.Order(*net.ends[size_t(back)].match, 3, 200.0f, 600.0f)));
		const int32_t until = net.ends[0].peer->NextFrame() + 100;
		for (int i = 0; i < 4000 && (net.ends[0].peer->NextFrame() < until || net.ends[size_t(back)].peer->NextFrame() < until || net.ends[size_t(watcher)].peer->NextFrame() < until); ++i) net.Round();
		const std::vector<std::string>& seen = net.ends[0].match->log;
		CHECK(std::find_if(seen.begin(), seen.end(), [](const std::string& l) { return l.find("joined 1 @") == 0; }) != seen.end());
		CHECK(std::find_if(seen.begin(), seen.end(), [](const std::string& l) { return l.find("order 1 took 1 @") == 0; }) != seen.end());
		CHECK(net.ends[size_t(back)].match->log == seen && net.ends[size_t(watcher)].match->log == seen);
		CHECK(!net.seq.HasDesync());
		LsMatch fresh;
		CHECK(ls::ReplayLog(fresh, net.seq.Log()) == net.seq.NextFrame() && !net.ends[size_t(back)].peer->Failed());
	}

	TestLockstepChanges(config);
	TestLockstepMigration(config);
	TestLockstepReturns(config);
	TestLockstepLateReturn(config);
	TestLockstepSlowReturn(config);
	TestLockstepDatagramLink();
	TestLockstepOverLossyLines();
	// the same with frames closed on the clock
	ls::Sequencer::Config clocked = config;
	clocked.clocked = true;
	TestLockstepChanges(clocked);
	TestLockstepMigration(clocked);
	TestLockstepReturns(clocked);
	TestLockstepLateReturn(clocked);
	TestLockstepClocked(config);

	// ---- who is turned away ----
	{
		ls::Sequencer seq(config);
		const auto hello = [&](uint8_t player, uint64_t match, int32_t frames) {
			LsMatch m;
			ls::Peer p(m, player, match, frames);
			const int c = seq.Connect();
			return seq.Receive(c, p.TakeOutgoing());
		};
		CHECK(!hello(0, 1, 0));                      // another match
		CHECK(!hello(2, config.matchId, 0));         // no such player
		CHECK(!hello(0, config.matchId, 5));         // frames there have not been
		CHECK(hello(0, config.matchId, 0) && !hello(0, config.matchId, 0));     // taken
		// before Hello nothing else; another player's input; input nobody can have yet; the same twice
		const auto send = [&](const std::vector<ls::Message>& ms) {
			ls::Sequencer s(config);
			LsMatch m0, m1;
			ls::Peer p0(m0, 0, config.matchId), p1(m1, 1, config.matchId);
			const int c0 = s.Connect(), c1 = s.Connect();
			CHECK(s.Receive(c0, p0.TakeOutgoing()) && s.Receive(c1, p1.TakeOutgoing()) && s.Started() && s.NextFrame() == 5);
			ls::Bytes b;
			for (const ls::Message& m : ms) CHECK(ls::Encode(m, b));
			return s.Receive(c0, b);
		};
		ls::Message in;
		in.type = ls::MsgType::Input;
		in.input.player = 0;
		in.input.frame = 5;
		CHECK(send({in}));
		CHECK(!send({in, in}));
		in.input.player = 1;
		CHECK(!send({in}));
		in.input.player = 0;
		in.input.frame = 5000;
		CHECK(!send({in}));
		for (const ls::MsgType t : {ls::MsgType::Frame, ls::MsgType::Desync, ls::MsgType::Welcome, ls::MsgType::Hello}) {
			ls::Message m;
			m.type = t;
			CHECK(!send({m}));
		}
		ls::Sequencer s(config);
		const int c = s.Connect();
		ls::Bytes b;
		in.input.frame = 5;
		CHECK(ls::Encode(in, b) && !s.Receive(c, b) && !s.Connected(c));
	}
	// ---- fuzz: peers and a sequencer fed rubbish neither crash nor hang, and the rest play on ----
	{
		LsRandom rnd{31337u};
		const std::vector<ls::Message> samples = LsSamples();
		for (int i = 0; i < 400; ++i) {
			ls::Sequencer s(config);
			LsMatch* none = nullptr;
			(void)none;
			const int c = s.Connect();
			ls::Bytes b;
			for (int k = 0; k < 6; ++k) {
				ls::Bytes one;
				ls::Message m = samples[rnd.Below(uint32_t(samples.size()))];
				if (rnd.Below(2) == 0) { m.type = ls::MsgType::Hello; m.hello.matchId = config.matchId; m.hello.player = uint8_t(rnd.Below(3)); m.hello.haveFrames = 0; }
				if (!ls::Encode(m, one)) continue;
				if (rnd.Below(3) == 0) one[rnd.Below(uint32_t(one.size()))] = uint8_t(rnd.Next());
				b.insert(b.end(), one.begin(), one.end());
			}
			s.Receive(c, b);
			s.Start();
			for (int t = 0; t < 400; ++t) s.Tick();
			CHECK(s.NextFrame() <= int32_t(config.inputDelay));
		}
		LsMatch m;
		for (int i = 0; i < 400; ++i) {
			ls::Peer p(m, 0, config.matchId);
			ls::Bytes b;
			for (int k = 0; k < 4; ++k) { ls::Bytes one; ls::Encode(samples[rnd.Below(uint32_t(samples.size()))], one); one[rnd.Below(uint32_t(one.size()))] ^= uint8_t(rnd.Next()); b.insert(b.end(), one.begin(), one.end()); }
			p.Receive(b);
			p.Advance(10);
		}
	}
}

void TestLockstep() {
	TestLockstepWire();
	TestLockstepActions();
	TestLockstepSessions();
}
