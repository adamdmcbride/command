// BAR native simulation: a watching spectator's reading of the server's messages
// (lan_feed.h). GPL v2 or later.
#include "lan_feed.h"

#include <cmath>
#include <cstring>
#include <ctime>
#include <utility>

namespace barsim::lan_spectator {
namespace {

struct Reader {
	const uint8_t* d;
	size_t n, pos;
	bool ok = true;
	bool Need(size_t k) { if (!ok || n - pos < k || pos > n) { ok = false; return false; } return true; }
	uint32_t U(int bytes) {
		if (!Need(size_t(bytes))) return 0;
		uint32_t v = 0;
		for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | d[pos + size_t(i)];
		pos += size_t(bytes);
		return v;
	}
	int B() { return int(U(1)); }
	int H() { return int(U(2)); }
	int h() { return int(int16_t(U(2))); }
	int64_t I() { return int64_t(U(4)); }
	int i() { return int32_t(U(4)); }
	float F() { const uint32_t b = U(4); float f; std::memcpy(&f, &b, 4); return f; }
	size_t Left() const { return ok ? n - pos : 0; }
};

Json Num(double v) { Json j; j.type = Json::Type::Number; j.number = v; return j; }
Json Bool(bool v) { Json j; j.type = Json::Type::Bool; j.boolean = v; return j; }
Json Arr() { Json j; j.type = Json::Type::Array; return j; }
// a byte string as demo.py's latin-1 text reaches the runner: each byte one
// character, kept in the Json as UTF-8 (barsim_run_net.h Latin1 undoes it)
Json Latin1Text(const uint8_t* p, size_t n) {
	Json j;
	j.type = Json::Type::String;
	for (size_t i = 0; i < n; ++i) {
		const uint8_t c = p[i];
		if (c < 0x80) {
			j.string += char(c);
		} else {
			j.string += char(0xC0 | (c >> 6));
			j.string += char(0x80 | (c & 0x3F));
		}
	}
	return j;
}
Json Str(const char* s) { Json j; j.type = Json::Type::String; j.string = s; return j; }

bool Floats(Reader& r, int64_t count, Json& out, std::string& why) {
	out = Arr();
	if (count < 0 || uint64_t(count) * 4 > r.Left()) { why = "packet too short"; return false; }
	for (int64_t k = 0; k < count; ++k) {
		const float f = r.F();
		if (!std::isfinite(f)) { why = "a number that is none"; return false; }
		out.array.push_back(Num(double(f)));
	}
	return true;
}
bool Shorts(Reader& r, int64_t count, Json& out, std::string& why) {
	out = Arr();
	if (count < 0 || uint64_t(count) * 2 > r.Left()) { why = "packet too short"; return false; }
	for (int64_t k = 0; k < count; ++k) out.array.push_back(Num(r.h()));
	return true;
}
bool Text(Reader& r, Json& out, std::string& why) {
	if (!r.ok) { why = "packet too short"; return false; }
	const void* end = std::memchr(r.d + r.pos, 0, r.n - r.pos);
	if (end == nullptr) { why = "text without an end"; return false; }
	const size_t len = size_t(static_cast<const uint8_t*>(end) - (r.d + r.pos));
	out = Latin1Text(r.d + r.pos, len);
	r.pos += len + 1;
	return true;
}

}  // namespace

bool DecodeAction(const uint8_t* d, size_t size, Json& a, std::string& why) {
	a = Json();
	why.clear();
	if (size == 0) { why = "empty"; return false; }
	Reader r{d, size, 1};
	const auto list = [&a](std::initializer_list<Json> items) { a = Arr(); for (const Json& j : items) a.array.push_back(j); };
	const auto shortPacket = [&]() { why = "packet too short"; a = Json(); return false; };
	switch (d[0]) {
	case NETMSG_COMMAND: {
		r.H();
		const int player = r.B(), cmd = r.i(), timeout = r.i(), opts = r.B();
		const int64_t n = r.I();
		if (!r.ok) return shortPacket();
		Json params;
		if (!Floats(r, n, params, why)) return false;
		list({Str("command"), Num(player), Num(cmd), Num(timeout), Num(opts), params});
		return true;
	}
	case NETMSG_SELECT: {
		const int sz = r.H(), player = r.B();
		if (!r.ok) return shortPacket();
		if (sz < 4) { why = "bad selection"; return false; }
		Json ids;
		if (!Shorts(r, (sz - 4) / 2, ids, why)) return false;
		list({Str("select"), Num(player), ids});
		return true;
	}
	case NETMSG_AICOMMAND:
	case NETMSG_AICOMMAND_TRACKED: {
		r.h();
		const int player = r.B();
		r.B();
		const int team = r.B(), unit = r.h(), cmd = r.i(), timeout = r.i(), opts = r.B();
		const int64_t n = r.I();
		if (d[0] == NETMSG_AICOMMAND_TRACKED) r.i();
		if (!r.ok) return shortPacket();
		Json params;
		if (!Floats(r, n, params, why)) return false;
		list({Str("aicommand"), Num(player), Num(team), Num(unit), Num(cmd), Num(timeout), Num(opts), params});
		return true;
	}
	case NETMSG_AICOMMANDS: {
		r.H();
		const int player = r.B(), instance = r.B(), pairwise = r.B();
		const uint32_t sameCmd = r.U(4);
		const int sameOpt = r.B(), sameN = r.H();
		const int unitCount = r.h();
		if (!r.ok) return shortPacket();
		Json units;
		if (!Shorts(r, unitCount, units, why)) return false;
		const int commandCount = r.h();
		if (!r.ok) return shortPacket();
		Json commands = Arr();
		for (int k = 0; k < commandCount; ++k) {
			const int cmd = (sameCmd != 0) ? int32_t(sameCmd) : r.i();
			const int opt = (sameOpt != 0xFF) ? sameOpt : r.B();
			const int n = (sameN != 0xFFFF) ? sameN : r.H();
			if (!r.ok) return shortPacket();
			Json params;
			if (!Floats(r, n, params, why)) return false;
			Json c = Arr();
			c.array = {Num(cmd), Num(opt), params};
			commands.array.push_back(c);
		}
		if (instance != 255) { why = "AICOMMANDS from an AI"; return false; }
		list({Str("aicommands"), Num(player), Bool(pairwise != 0), units, commands});
		return true;
	}
	case NETMSG_AI_CREATED: {
		if (size_t(r.B()) != size) { why = "bad AI_CREATED size"; return false; }
		const int player = r.B(), id = r.B(), team = r.B();
		Json name;
		if (!Text(r, name, why)) return false;
		list({Str("ai_created"), Num(player), Num(id), Num(team), name});
		return true;
	}
	case NETMSG_AI_STATE_CHANGED: {
		if (size != 4) { why = "bad AI_STATE_CHANGED size"; return false; }
		list({Str("ai_state"), Num(r.B()), Num(r.B()), Num(r.B())});
		return true;
	}
	case NETMSG_AISHARE: {
		r.h();
		const int player = r.B();
		r.B();
		const int src = r.B(), dst = r.B();
		const float metal = r.F(), energy = r.F();
		if (!r.ok) return shortPacket();
		if (!std::isfinite(metal) || !std::isfinite(energy)) { why = "a number that is none"; return false; }
		list({Str("aishare"), Num(player), Num(src), Num(dst), Num(metal), Num(energy)});
		return true;
	}
	case NETMSG_SHARE: {
		const int player = r.B(), team = r.B(), units = r.B();
		const float metal = r.F(), energy = r.F();
		if (!r.ok) return shortPacket();
		if (!std::isfinite(metal) || !std::isfinite(energy)) { why = "a number that is none"; return false; }
		list({Str("share"), Num(player), Num(team), Bool(units != 0), Num(metal), Num(energy)});
		return true;
	}
	case NETMSG_SETSHARE: {
		const int player = r.B(), team = r.B();
		const float metal = r.F(), energy = r.F();
		if (!r.ok) return shortPacket();
		if (!std::isfinite(metal) || !std::isfinite(energy)) { why = "a number that is none"; return false; }
		list({Str("setshare"), Num(player), Num(team), Num(metal), Num(energy)});
		return true;
	}
	case NETMSG_LUAMSG: {
		const int sz = r.H();
		if (!r.ok) return shortPacket();
		if (size_t(sz) != size) { why = "bad LUAMSG size"; return false; }
		const int player = r.B(), script = r.H(), mode = r.B();
		if (!r.ok) return shortPacket();
		list({Str("luamsg"), Num(player), Num(script), Num(mode), Latin1Text(d + r.pos, size - r.pos)});
		return true;
	}
	case NETMSG_TEAM: {
		const int player = r.B(), action = r.B(), p1 = r.B(), p2 = r.B();
		if (!r.ok) return shortPacket();
		list({Str("team"), Num(player), Num(action), Num(p1), Num(p2)});
		return true;
	}
	case NETMSG_PLAYERLEFT: {
		const int player = r.B(), why2 = r.B();
		if (!r.ok) return shortPacket();
		list({Str("left"), Num(player), Num(why2)});
		return true;
	}
	case NETMSG_CCOMMAND: {
		r.H();
		const int player = r.i();
		if (!r.ok) return shortPacket();
		Json command, extra;
		if (!Text(r, command, why) || !Text(r, extra, why)) return false;
		list({Str("action"), Num(player), command, extra});
		return true;
	}
	case NETMSG_STARTPOS: {
		const int player = r.B(), team = r.B(), ready = r.B();
		const float x = r.F(), y = r.F(), z = r.F();
		if (!r.ok) return shortPacket();
		if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) { why = "a number that is none"; return false; }
		list({Str("startpos"), Num(player), Num(team), Num(ready), Num(x), Num(y), Num(z)});
		return true;
	}
	case NETMSG_RANDSEED: {
		const int64_t seed = r.I();
		if (!r.ok) return shortPacket();
		list({Str("randseed"), Num(double(seed))});
		return true;
	}
	case NETMSG_STARTPLAYING: {
		const int64_t countdown = r.I();
		if (!r.ok) return shortPacket();
		list({Str("startplaying"), Num(double(countdown))});
		return true;
	}
	case NETMSG_ALLIANCE: {
		const int player = r.B(), ally = r.B(), state = r.B();
		if (!r.ok) return shortPacket();
		list({Str("alliance"), Num(player), Num(ally), Num(state)});
		return true;
	}
	case NETMSG_DIRECT_CONTROL:
	case NETMSG_DC_UPDATE: {
		const int player = r.B();
		if (!r.ok) return shortPacket();
		list({Str(d[0] == NETMSG_DIRECT_CONTROL ? "direct_control" : "dc_update"), Num(player)});
		return true;
	}
	default:
		// what the simulation does not hear of (demo.py IGNORED); an id demo.py
		// does not know at all is refused there and dropped here
		switch (d[0]) {
		case 3: case 5: case 6: case 7: case 9: case 10: case 13: case 19: case 20: case 21: case 29: case 30: case 31: case 32:
		case 33: case 35: case 38: case 46: case 49: case 52: case 60: case 61: case 65: case 66: case 72:
		case 75: case 77: case 78:
			return true;
		default:
			why = "unknown packet " + std::to_string(int(d[0]));
			return false;
		}
	}
}

bool LiveFeed::Add(const std::vector<uint8_t>& m, double seconds) {
	if (!problem_.empty() || m.empty()) return false;
	++messages;
	if (demo_ != nullptr) {
		const float t = float(seconds);
		const uint32_t len = uint32_t(m.size());
		std::fwrite(&t, 4, 1, demo_);
		std::fwrite(&len, 4, 1, demo_);
		std::fwrite(m.data(), 1, m.size(), demo_);
		std::fflush(demo_);
	} else {
		pending_.emplace_back(seconds, m);
	}
	const uint8_t id = m[0];
	if (id == NETMSG_GAMEDATA && gameData_.empty()) {
		gameData_ = m;
	} else if (id == NETMSG_SETPLAYERNUM && m.size() == 2) {
		playerNum_ = m[1];
	} else if (id == NETMSG_GAMEID && m.size() == 17) {
		std::memcpy(gameId_, m.data() + 1, 16);
		hasGameId_ = true;
	} else if (id == NETMSG_RANDSEED) {
		hasSeed_ = true;
	} else if (id == NETMSG_GAMEOVER) {
		gameOver_ = true;
	} else if (id == NETMSG_QUIT || id == NETMSG_REJECT_CONNECT) {
		const size_t at = (id == NETMSG_QUIT) ? 3 : 3;
		refused_ = (m.size() > at) ? std::string(reinterpret_cast<const char*>(m.data() + at), strnlen(reinterpret_cast<const char*>(m.data() + at), m.size() - at)) : "(no reason)";
	} else if (id == NETMSG_SYNCRESPONSE) {
		SyncResponse s;
		if (ParseSyncResponse(m.data(), m.size(), s)) echoes_.push_back(s);
	}
	if (id == NETMSG_GAMEDATA) return true;
	// demo.py by_frame: the frames begun, and the actions of each
	if (id == NETMSG_KEYFRAME || id == NETMSG_NEWFRAME) {
		if (id == NETMSG_KEYFRAME && m.size() == 5) {
			const int at = int32_t(uint32_t(m[1]) | uint32_t(m[2]) << 8 | uint32_t(m[3]) << 16 | uint32_t(m[4]) << 24);
			if (at != framesBegun_) { problem_ = "keyframe " + std::to_string(at) + " where frame " + std::to_string(framesBegun_) + " was due"; return false; }
		}
		++framesBegun_;
		return true;
	}
	Json action;
	std::string why;
	if (!DecodeAction(m.data(), m.size(), action, why)) {
		++dropped[std::to_string(int(id)) + ": " + why];
		return true;
	}
	if (action.IsNull()) return true;
	if (framesBegun_ == 0 && !started_) {
		if (before_.type != Json::Type::Array) before_ = Arr();
		before_.array.push_back(action);
		if (action.array[0].string == "startplaying" && action.array[1].number == 0) started_ = true;
	} else {
		Json& f = frames_[framesBegun_];
		if (f.type != Json::Type::Array) f = Arr();
		f.array.push_back(std::move(action));
	}
	return true;
}

const Json* LiveFeed::FrameActions(int f) const {
	const auto it = frames_.find(f);
	return (it == frames_.end()) ? nullptr : &it->second;
}

void LiveFeed::Forget(int belowFrame) {
	while (!frames_.empty() && frames_.begin()->first < belowFrame) frames_.erase(frames_.begin());
}

std::vector<SyncResponse> LiveFeed::TakeEchoes() {
	std::vector<SyncResponse> out;
	out.swap(echoes_);
	return out;
}

bool LiveFeed::OpenDemo(const std::string& path) {
	demoPath_ = path;
	if (!script_.empty() && hasGameId_) WriteDemo();
	return true;
}

// demofile.h DemoFileHeader (version 5) and the setup script; the stream size
// stays 0: "not finished", read to the end of the file
void LiveFeed::WriteDemo() {
	if (demo_ != nullptr || demoPath_.empty()) return;
	demo_ = std::fopen(demoPath_.c_str(), "wb");
	if (demo_ == nullptr) { problem_ = "cannot write " + demoPath_; return; }
	uint8_t header[352] = {0};
	std::memcpy(header, "spring demofile", 16);
	const int32_t version = 5, headerSize = 352, scriptSize = int32_t(script_.size());
	std::memcpy(header + 16, &version, 4);
	std::memcpy(header + 20, &headerSize, 4);
	std::memcpy(header + 24, version_.data(), std::min<size_t>(version_.size(), 255));
	std::memcpy(header + 280, gameId_, 16);
	const uint64_t now = uint64_t(std::time(nullptr));
	std::memcpy(header + 296, &now, 8);
	std::memcpy(header + 304, &scriptSize, 4);
	// (Recoil's CheckDemoHeader wants the statistics' record sizes: PlayerStatistics
	// 20 bytes, TeamStatistics 80, and BAR's period of 15 s; no statistics follow)
	const int32_t playerStat = 20, teamStat = 80, period = 15;
	std::memcpy(header + 328, &playerStat, 4);
	std::memcpy(header + 340, &teamStat, 4);
	std::memcpy(header + 344, &period, 4);
	std::fwrite(header, 1, sizeof header, demo_);
	std::fwrite(script_.data(), 1, script_.size(), demo_);
	for (const auto& [t, m] : pending_) {
		const float tf = float(t);
		const uint32_t len = uint32_t(m.size());
		std::fwrite(&tf, 4, 1, demo_);
		std::fwrite(&len, 4, 1, demo_);
		std::fwrite(m.data(), 1, m.size(), demo_);
	}
	pending_.clear();
	std::fflush(demo_);
}

void LiveFeed::CloseDemo() {
	if (demo_ == nullptr && !demoPath_.empty() && !script_.empty()) WriteDemo();
	if (demo_ != nullptr) std::fclose(demo_);
	demo_ = nullptr;
}

// ---- inflate (RFC 1951), after Mark Adler's "puff" ---------------------------

namespace {

struct Inflater {
	const uint8_t* in;
	size_t inLen, inPos = 0;
	uint32_t bitBuf = 0;
	int bitCnt = 0;
	std::string& out;
	size_t limit;
	bool bad = false;

	int Bits(int need) {
		uint32_t val = bitBuf;
		while (bitCnt < need) {
			if (inPos >= inLen) { bad = true; return 0; }
			val |= uint32_t(in[inPos++]) << bitCnt;
			bitCnt += 8;
		}
		bitBuf = val >> need;
		bitCnt -= need;
		return int(val & ((1u << need) - 1));
	}
	struct Huffman { std::vector<short> count, symbol; };
	int Decode(const Huffman& h) {
		int code = 0, first = 0, index = 0;
		for (int len = 1; len <= 15; ++len) {
			code |= Bits(1);
			if (bad) return -1;
			const int count = h.count[size_t(len)];
			if (code - count < first) return h.symbol[size_t(index + (code - first))];
			index += count;
			first += count;
			first <<= 1;
			code <<= 1;
		}
		bad = true;
		return -1;
	}
	static int Construct(Huffman& h, const short* length, int n) {
		h.count.assign(16, 0);
		h.symbol.assign(size_t(n), 0);
		for (int s = 0; s < n; ++s) h.count[size_t(length[s])]++;
		if (h.count[0] == n) return 0;
		int left = 1;
		for (int len = 1; len <= 15; ++len) { left <<= 1; left -= h.count[size_t(len)]; if (left < 0) return left; }
		short offs[16];
		offs[1] = 0;
		for (int len = 1; len < 15; ++len) offs[len + 1] = short(offs[len] + h.count[size_t(len)]);
		for (int s = 0; s < n; ++s) if (length[s] != 0) h.symbol[size_t(offs[length[s]]++)] = short(s);
		return left;
	}
	bool Codes(const Huffman& lencode, const Huffman& distcode) {
		static const short lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
		static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
		static const short dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
		static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
		while (true) {
			int symbol = Decode(lencode);
			if (bad || symbol < 0) return false;
			if (symbol < 256) {
				if (out.size() >= limit) return false;
				out += char(symbol);
			} else if (symbol == 256) {
				return true;
			} else {
				symbol -= 257;
				if (symbol >= 29) return false;
				const int len = lbase[symbol] + Bits(lext[symbol]);
				const int ds = Decode(distcode);
				if (bad || ds < 0 || ds >= 30) return false;
				const size_t dist = size_t(dbase[ds] + Bits(dext[ds]));
				if (bad || dist > out.size() || out.size() + size_t(len) > limit) return false;
				for (int k = 0; k < len; ++k) out += out[out.size() - dist];
			}
		}
	}
	bool Run() {
		int last;
		do {
			last = Bits(1);
			const int type = Bits(2);
			if (bad) return false;
			if (type == 0) {
				bitBuf = 0;
				bitCnt = 0;
				if (inPos + 4 > inLen) return false;
				const unsigned len = in[inPos] | (unsigned(in[inPos + 1]) << 8);
				const unsigned nlen = in[inPos + 2] | (unsigned(in[inPos + 3]) << 8);
				inPos += 4;
				if (len != (~nlen & 0xffffu) || inPos + len > inLen || out.size() + len > limit) return false;
				out.append(reinterpret_cast<const char*>(in + inPos), len);
				inPos += len;
			} else if (type == 1) {
				static const std::pair<Huffman, Huffman> fixed = [] {
					std::pair<Huffman, Huffman> h;
					short lengths[288];
					int s = 0;
					for (; s < 144; ++s) lengths[s] = 8;
					for (; s < 256; ++s) lengths[s] = 9;
					for (; s < 280; ++s) lengths[s] = 7;
					for (; s < 288; ++s) lengths[s] = 8;
					Construct(h.first, lengths, 288);
					for (s = 0; s < 30; ++s) lengths[s] = 5;
					Construct(h.second, lengths, 30);
					return h;
				}();
				const Huffman& lencode = fixed.first;
				const Huffman& distcode = fixed.second;
				if (!Codes(lencode, distcode)) return false;
			} else if (type == 2) {
				static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
				const int nlen = Bits(5) + 257, ndist = Bits(5) + 1, ncode = Bits(4) + 4;
				if (bad || nlen > 286 || ndist > 30) return false;
				short lengths[320] = {0};
				for (int k = 0; k < ncode; ++k) lengths[order[k]] = short(Bits(3));
				Huffman lencode, distcode;
				if (Construct(lencode, lengths, 19) != 0) return false;
				int index = 0;
				while (index < nlen + ndist) {
					int symbol = Decode(lencode);
					if (bad || symbol < 0) return false;
					if (symbol < 16) {
						lengths[index++] = short(symbol);
					} else {
						int len = 0;
						if (symbol == 16) { if (index == 0) return false; len = lengths[index - 1]; symbol = 3 + Bits(2); }
						else if (symbol == 17) symbol = 3 + Bits(3);
						else symbol = 11 + Bits(7);
						if (index + symbol > nlen + ndist) return false;
						while (symbol--) lengths[index++] = short(len);
					}
				}
				if (lengths[256] == 0) return false;
				const int e1 = Construct(lencode, lengths, nlen);
				if (e1 < 0 || (e1 > 0 && nlen - lencode.count[0] != 1)) return false;
				const int e2 = Construct(distcode, lengths + nlen, ndist);
				if (e2 < 0 || (e2 > 0 && ndist - distcode.count[0] != 1)) return false;
				if (!Codes(lencode, distcode)) return false;
			} else {
				return false;
			}
		} while (!last);
		return !bad;
	}
};

}  // namespace

bool Inflate(const uint8_t* data, size_t size, size_t limit, std::string& out) {
	out.clear();
	// zlib's wrapper: CMF, FLG (deflate, window <= 32K, no preset dictionary), then
	// the deflate stream and an Adler-32 (checked)
	if (size < 6 || (data[0] & 0x0f) != 8 || (data[0] >> 4) > 7 || ((data[0] << 8) | data[1]) % 31 != 0 || (data[1] & 0x20) != 0) return false;
	Inflater f{data + 2, size - 2, 0, 0, 0, out, limit};
	if (!f.Run()) return false;
	const size_t at = 2 + f.inPos;
	if (at + 4 > size) return false;
	uint32_t a = 1, b = 0;
	for (const char c : out) { a = (a + uint8_t(c)) % 65521u; b = (b + a) % 65521u; }
	const uint32_t want = (uint32_t(data[at]) << 24) | (uint32_t(data[at + 1]) << 16) | (uint32_t(data[at + 2]) << 8) | data[at + 3];
	return want == ((b << 16) | a);
}

bool GameDataScript(const std::vector<uint8_t>& g, std::string& script, uint32_t& seed) {
	// GameData::Pack: id, u16 size, u16 compressed size, compressed, 64 + 64 bytes, u32 seed
	if (g.size() < 5 + 128 + 4 || g[0] != NETMSG_GAMEDATA) return false;
	const size_t size = size_t(g[1]) | (size_t(g[2]) << 8);
	const size_t compressed = size_t(g[3]) | (size_t(g[4]) << 8);
	if (size != g.size() || 5 + compressed + 128 + 4 != g.size()) return false;
	if (!Inflate(g.data() + 5, compressed, 4u << 20, script)) return false;
	const uint8_t* s = g.data() + g.size() - 4;
	seed = uint32_t(s[0]) | uint32_t(s[1]) << 8 | uint32_t(s[2]) << 16 | uint32_t(s[3]) << 24;
	return true;
}

}  // namespace barsim::lan_spectator
