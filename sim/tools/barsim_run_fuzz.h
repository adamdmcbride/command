// BAR native simulation: the runner's deliberately bad input (--fuzz-orders).
//
// Every frame, before the step, rubbish arrives as the payload of a lockstep
// order and goes the way a network match's does (BarLockstepGame::ApplyOrder in
// sim/godot/barsim_net.cpp): DecodeAction, then ApplyAction for one of the
// teams, with BAR's gadgets asked as in play. Half of it is bytes of valid
// actions with a few bytes changed, half whole orders with odd numbers (ids of
// units of either team and of none, NaN-free but extreme positions, command ids
// nobody gives). Lua messages and resigning are left out (the game drops the
// first, the second would end the test match). Then the wire decoder is fed the
// same bytes, framed and torn.
//
// What it must show: no crash, the same state hash for the same seed on any
// number of threads (scripts/run-native-fuzz-orders.sh compares them).
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "barsim/net_orders.h"
#include "barsim/sim.h"
#include "barsim_lua/host.h"
#include "lockstep/wire.h"

namespace barsim {

class FuzzOrders : public PlayerActionHost {
public:
	bool on = false;
	uint32_t seed = 1;
	int perFrame = 4;

	// "--fuzz-orders=SEED[,PER_FRAME]"
	bool Parse(const char* text) {
		on = true;
		unsigned s = 1;
		int n = 4;
		const int got = std::sscanf(text, "%u,%d", &s, &n);
		seed = (got >= 1) ? uint32_t(s) : 1u;
		perFrame = (got >= 2 && n > 0 && n <= 256) ? n : 4;
		state_ = seed * 2654435761u + 1u;
		return got >= 1;
	}

	void Frame(Sim& sim, lua::LuaHost* lua) {
		lua_ = lua;
		for (int k = 0; k < perFrame; ++k) {
			lockstep::Bytes bytes = Make(sim);
			Feed(bytes);
			PlayerAction a;
			if (!DecodeAction(bytes.data(), bytes.size(), a)) { ++refused_; continue; }
			++decoded_;
			if (a.kind == PlayerAction::Kind::LuaMessage || a.kind == PlayerAction::Kind::Resign || a.kind == PlayerAction::Kind::AiPacket) continue;
			const int team = int(Below(2));
			taken_ += uint64_t(ApplyAction(sim, *this, team, team, a));
		}
	}

	void Report() const {
		if (!on) return;
		std::fprintf(stderr, "BARSIM_FUZZ seed=%u per_frame=%d decoded=%llu refused=%llu taken=%llu wire_messages=%llu wire_malformed=%llu\n", seed, perFrame,
		             static_cast<unsigned long long>(decoded_), static_cast<unsigned long long>(refused_), static_cast<unsigned long long>(taken_),
		             static_cast<unsigned long long>(wireMessages_), static_cast<unsigned long long>(wireMalformed_));
	}

	// PlayerActionHost: as BarLockstepGame does with a Lua host
	void ActingPlayer(int player) override {
		if (lua_ != nullptr) lua_->SetActingPlayer(player);
	}
	void ShareResources(Sim& sim, int fromTeam, int toTeam, float metal, float energy) override {
		if (lua_ == nullptr) { PlayerActionHost::ShareResources(sim, fromTeam, toTeam, metal, energy); return; }
		const Team* from = sim.GetTeam(fromTeam);
		if (from == nullptr) return;
		lua_->ShareResources(fromTeam, toTeam, std::min(std::max(0.0f, metal), from->res.metal), std::min(std::max(0.0f, energy), from->res.energy));
	}
	void ShareLevel(Sim& sim, int team, float metal, float energy) override {
		if (lua_ == nullptr) PlayerActionHost::ShareLevel(sim, team, metal, energy);
		else lua_->SetShareLevel(team, metal, energy);
	}

private:
	uint32_t Next() {
		state_ ^= state_ << 13; state_ ^= state_ >> 17; state_ ^= state_ << 5;
		return state_;
	}
	uint32_t Below(uint32_t n) { return n == 0 ? 0 : Next() % n; }

	int SomeUnit(const Sim& sim) {
		const std::vector<int>& units = sim.ActiveUnits();
		const uint32_t how = Below(8);
		if (how == 0) return int(Below(32000));                 // anybody's number
		if (how == 1) return -int(Below(5)) - 1;                // nobody's
		if (units.empty()) return int(Below(64));
		return units[Below(uint32_t(units.size()))];
	}

	float OddNumber(const Sim& sim) {
		switch (Below(8)) {
			case 0: return 0.0f;
			case 1: return -float(Below(16777216));
			case 2: return float(Below(16777216));
			case 3: return float(SomeUnit(sim));
			case 4: return float(Below(1 << 13)) + 0.5f;       // a place on the map
			case 5: return -1.0f;
			case 6: return float(int32_t(Next()) % 70000);
			default: return float(Below(1024));
		}
	}

	lockstep::Bytes Make(Sim& sim) {
		lockstep::Bytes b;
		PlayerAction a;
		const uint32_t kind = Below(10);
		if (kind < 6) {
			static const int ids[] = {CMD_STOP, CMD_WAIT, CMD_MOVE, CMD_PATROL, CMD_FIGHT, CMD_ATTACK, CMD_AREA_ATTACK, CMD_GUARD, CMD_REPAIR, CMD_RECLAIM, CMD_MANUALFIRE,
			                          CMD_INSERT, CMD_REMOVE, CMD_SELFD, CMD_LOAD_UNITS, CMD_UNLOAD_UNITS, CMD_STOCKPILE, CMD_CAPTURE, CMD_RESURRECT, CMD_FIRE_STATE,
			                          CMD_MOVE_STATE, CMD_REPEAT, CMD_ONOFF, CMD_RESTORE,
			                          6, 7, 8, 9, 37,          // Recoil's TIMEWAIT, DEATHWAIT, SQUADWAIT, GATHERWAIT, CLOAK
			                          -1, -3, -50, -400, -9999, 34923, 37382, 1 << 24, -(1 << 24), 0};
			Command c;
			c.id = ids[Below(sizeof ids / sizeof ids[0])];
			c.options = uint8_t(Next()) & uint8_t(~OPT_INTERNAL);
			const uint32_t n = Below(Command::MAX_PARAMS + 1);
			for (uint32_t p = 0; p < n; ++p) c.PushParam(OddNumber(sim));
			std::vector<int> units;
			const uint32_t count = Below(6);
			for (uint32_t u = 0; u < count; ++u) units.push_back(SomeUnit(sim));
			a = PlayerAction::Order(units, c);
		} else if (kind == 6) {
			a.kind = PlayerAction::Kind::ShareResources; a.toTeam = int(Below(4)) - 1; a.metal = OddNumber(sim); a.energy = OddNumber(sim);
		} else if (kind == 7) {
			a.kind = PlayerAction::Kind::GiveUnits; a.toTeam = int(Below(4)) - 1;
			for (uint32_t u = 0, n = Below(4); u < n; ++u) a.units.push_back(SomeUnit(sim));
		} else if (kind == 8) {
			a.kind = PlayerAction::Kind::ShareLevel; a.metal = OddNumber(sim) / 1000.0f; a.energy = OddNumber(sim) / 1000.0f;
		} else {
			b.resize(Below(48));                                  // bytes from nowhere
			for (uint8_t& x : b) x = uint8_t(Next());
			if (!b.empty()) b[0] = uint8_t(Below(8));
			return b;
		}
		if (!EncodeAction(a, b)) return b;
		// a few bytes changed, taken away or put in
		for (uint32_t c = 0, changes = Below(3); c < changes && !b.empty(); ++c) {
			const uint32_t how = Below(4), at = Below(uint32_t(b.size()));
			if (how == 0) b[at] = uint8_t(Next());
			else if (how == 1) b[at] ^= uint8_t(1u << Below(8));
			else if (how == 2) b.erase(b.begin() + at);
			else b.insert(b.begin() + at, uint8_t(Next()));
		}
		return b;
	}

	// the same bytes as the wire would carry them, framed as an order (Input) or
	// not at all, pushed in pieces; the decoder must end, never read past
	void Feed(const lockstep::Bytes& payload) {
		lockstep::Message m;
		m.type = lockstep::MsgType::Input;
		m.input.player = uint8_t(Below(4));
		m.input.frame = int32_t(Below(100000));
		m.input.orders.push_back(payload);
		lockstep::Bytes stream;
		if (Below(2) == 0 || !lockstep::Encode(m, stream)) stream = payload;
		if (!stream.empty() && Below(3) == 0) stream[Below(uint32_t(stream.size()))] ^= uint8_t(1u + Below(255));
		lockstep::StreamDecoder d;
		size_t at = 0;
		while (at < stream.size()) {
			const size_t n = std::min<size_t>(1 + Below(16), stream.size() - at);
			d.Push(stream.data() + at, n);
			at += n;
			for (;;) {
				lockstep::Message out;
				const lockstep::StreamDecoder::Result r = d.Next(out);
				if (r == lockstep::StreamDecoder::Result::Message) { ++wireMessages_; continue; }
				if (r == lockstep::StreamDecoder::Result::Malformed) ++wireMalformed_;
				break;
			}
			if (d.Failed()) break;
		}
	}

	lua::LuaHost* lua_ = nullptr;
	uint32_t state_ = 1;
	uint64_t decoded_ = 0, refused_ = 0, taken_ = 0, wireMessages_ = 0, wireMalformed_ = 0;
};

}  // namespace barsim
