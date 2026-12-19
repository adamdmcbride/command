// BAR native simulation: the LAN spectator's parts that need no server
// (lan_spectator.h, lan_wire.h, lan_feed.h). No socket is opened here.
#include <chrono>
#include <cstdlib>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>

#include "lan_feed.h"
#include "lan_spectator.h"
#include "lan_wire.h"

using namespace barsim::lan_spectator;

namespace {

int failures = 0, checks = 0;
void Check(bool ok, const char* what) {
	++checks;
	if (!ok) { ++failures; std::printf("FAIL %s\n", what); }
}

std::vector<uint8_t> Bytes(std::initializer_list<int> v) { std::vector<uint8_t> out; for (int x : v) out.push_back(uint8_t(x)); return out; }

// a zlib stream of `text` in stored blocks (what zlib writes at level 0), to check
// the inflater's stored path and the Adler-32
std::vector<uint8_t> StoredZlib(const std::string& text) {
	std::vector<uint8_t> out{0x78, 0x01};
	size_t at = 0;
	do {
		const size_t n = std::min<size_t>(text.size() - at, 65535);
		const bool last = at + n == text.size();
		out.push_back(last ? 1 : 0);
		out.push_back(uint8_t(n)); out.push_back(uint8_t(n >> 8));
		out.push_back(uint8_t(~n)); out.push_back(uint8_t(~n >> 8));
		out.insert(out.end(), text.begin() + long(at), text.begin() + long(at + n));
		at += n;
	} while (at < text.size());
	uint32_t a = 1, b = 0;
	for (const char c : text) { a = (a + uint8_t(c)) % 65521u; b = (b + a) % 65521u; }
	const uint32_t adler = (b << 16) | a;
	for (int i = 3; i >= 0; --i) out.push_back(uint8_t(adler >> (8 * i)));
	return out;
}

}  // namespace

int main(int argc, char** argv) {
	// A release player uses the stock player's ordinary SELECT and COMMAND
	// layouts. Reading each with the demo decoder also checks the echoed order.
	ConnectRequest player;
	player.name = "CommandPlayer";
	player.currentProtocol = true;
	player.platform = "Command Engine native player, Recoil protocol 2026.09.03";
	const auto connect = AttemptConnect(player);
	const std::string body(connect.begin(), connect.end());
	Check(body.find(PLAYER_VERSION) != std::string::npos && body.find(player.platform) != std::string::npos, "player identifies protocol and native engine");
	barsim::Json decoded;
	std::string reason;
	const auto selected = PlayerSelect(1, {17, 314});
	Check(selected == Bytes({12, 8, 0, 1, 17, 0, 58, 1}), "two-unit selection has stock bytes");
	Check(DecodeAction(selected.data(), selected.size(), decoded, reason) && decoded.array.size() == 3 &&
	      decoded.array[2].array.size() == 2 && decoded.array[2].array[1].number == 314, "server selection echo decodes");
	for (int id : {10, 16, 20, -47}) {
		const std::vector<float> params = id == 20 ? std::vector<float>{107} : std::vector<float>{128, 0, 144};
		const auto packet = PlayerCommand(1, id, 32, params);
		Check(DecodeAction(packet.data(), packet.size(), decoded, reason) && decoded.array.size() == 6 &&
		      decoded.array[1].number == 1 && decoded.array[2].number == id &&
		      decoded.array[3].number == 2147483647 && decoded.array[4].number == 32 &&
		      decoded.array[5].array.size() == params.size() && decoded.array[5].array.back().number == params.back(),
		      "normal player order echo has player, command, timeout, queue and target");
	}
	const auto stopped = PlayerCommand(1, 0, 0, {});
	Check(DecodeAction(stopped.data(), stopped.size(), decoded, reason) && decoded.array[5].array.empty(), "stop has no target");
	const auto queued = PlayerCommand(1, -111, 32, {});
	Check(queued == Bytes({11, 17, 0, 1, 145, 255, 255, 255, 255, 255, 255, 127, 32, 0, 0, 0, 0}),
	      "factory queue has a signed command and no target bytes");
	Check(DecodeAction(queued.data(), queued.size(), decoded, reason) && decoded.array.size() == 6 &&
	      decoded.array[0].string == "command" && decoded.array[1].number == 1 && decoded.array[2].number == -111 &&
	      decoded.array[3].number == 2147483647 && decoded.array[4].number == 32 &&
	      decoded.array[5].type == barsim::Json::Type::Array && decoded.array[5].array.empty(),
	      "factory queue preserves player, build ID, timeout, options and empty parameters");
	if (queued.size() == 17) {
		auto missing = queued;
		missing[13] = 1;
		Check(!DecodeAction(missing.data(), missing.size(), decoded, reason), "declared factory parameter is missing");
	}
	if (argc == 2 && std::string(argv[1]) == "--player-orders") {
		std::printf("%d player protocol checks, %d failed\n", checks, failures);
		return failures != 0;
	}
	// only numeric private addresses
	for (const char* yes : {"127.0.0.1", "10.1.2.3", "172.16.0.1", "172.31.255.255", "192.168.1.20", "169.254.3.4", "::1", "fd00::5", "FE80::1"})
		Check(IsPrivateLanAddress(yes), yes);
	for (const char* no : {"8.8.8.8", "172.32.0.1", "192.169.0.1", "1.2.3", "1.2.3.4.5", "256.1.1.1", "localhost", "example.org", "2001:db8::1", "::", "", "10.0.0.1 ", "0.0.0.0"})
		Check(!IsPrivateLanAddress(no), no);

	// NETMSG_ATTEMPTCONNECT as CBaseNetProtocol::SendAttemptConnect packs it
	ConnectRequest r;
	r.name = "w";
	r.password = "";
	r.platform = "p";
	const std::vector<uint8_t> p = AttemptConnect(r);
	const uint8_t expected[] = {65, 23, 0, 0xea, 0x07, 'w', 0, 0, '2', '0', '2', '6', '.', '0', '6', '.', '0', '8', 0, 'p', 0, 0, 0};
	Check(p.size() == sizeof expected && std::memcmp(p.data(), expected, p.size()) == 0, "attempt connect bytes");
	Check(MessageLength(p.data(), p.size()) == int(p.size()), "attempt connect length by the protocol table");
	r.name = std::string("a\0b", 3);
	Check(AttemptConnect(r).empty(), "a NUL in a text");

	// NETMSG_SYNCRESPONSE both ways
	const SyncResponse s{3, 14940, 0xfade1eafu};
	const std::vector<uint8_t> e = EncodeSyncResponse(s);
	SyncResponse back;
	Check(e.size() == 10 && ParseSyncResponse(e.data(), e.size(), back) && back.player == 3 && back.frame == 14940 && back.checksum == 0xfade1eafu, "sync response");
	Check(!ParseSyncResponse(e.data(), 9, back), "short sync response");

	// the spectator: answers before and after our own, then a difference
	Spectator w;
	w.Echoed({0, 60, 7});
	Check(w.FrameDone(60, 7) == Spectator::Status::Watching && w.AnswersCompared() == 1, "answer first");
	Check(w.FrameDone(120, 9) == Spectator::Status::Watching, "ours first");
	w.Echoed({1, 120, 9});
	w.Echoed({0, 121, 1});   // (not an echoed frame: ignored)
	Check(w.AnswersCompared() == 2 && w.State() == Spectator::Status::Watching, "late answer");
	w.FrameDone(180, 5);
	w.Echoed({0, 180, 6});
	Check(w.State() == Spectator::Status::Desynced && w.FirstDesyncFrame() == 180, "desync seen");
	w.Echoed({0, 240, 1});
	Check(w.FrameDone(240, 1) == Spectator::Status::Desynced && w.FirstDesyncFrame() == 180, "stays stopped");

	// ---- the UDP layer --------------------------------------------------------
	// CRC-32 (7-Zip's is the common one): "123456789" -> cbf43926
	{
		const char* t = "123456789";
		Check((Crc32Update(0xFFFFFFFFu, t, 9) ^ 0xFFFFFFFFu) == 0xCBF43926u, "crc32 check value");
	}
	// the client's first datagram: lastContinuous -1, nak 0, chunk 0 with ATTEMPTCONNECT
	{
		using Clock = WireConnection::Clock;
		WireConnection c;
		c.Send(p.size() ? AttemptConnect(ConnectRequest{"w", "", "p", false, 0}) : p);
		std::vector<std::vector<uint8_t>> out;
		const Clock::time_point t0 = Clock::now();
		c.Poll(t0, out, true);
		WirePacket q;
		Check(out.size() == 1 && ParseWirePacket(out[0].data(), out[0].size(), q) && q.lastContinuous == -1 && q.nakType == 0 &&
		      q.chunks.size() == 1 && q.chunks[0].number == 0 && WireChecksum(q) == q.checksum, "first datagram");
		// unacknowledged: sent again after 400 ms, not before
		out.clear();
		c.Poll(t0 + std::chrono::milliseconds(50), out);
		Check(out.empty(), "nothing due 50 ms later");
		c.Poll(t0 + std::chrono::milliseconds(450), out);
		Check(out.size() == 1 && ParseWirePacket(out[0].data(), out[0].size(), q) && q.chunks.size() == 1 && q.chunks[0].number == 0, "resent after 400 ms");
		// a damaged datagram is dropped
		std::vector<uint8_t> bad = out[0];
		bad[bad.size() - 1] ^= 1;
		WireConnection d;
		d.Received(bad.data(), bad.size(), t0);
		Check(d.Damaged() == 1 && d.TakeMessages().empty(), "damaged datagram dropped");
	}
	// two connections talking over a lossy, reordering line: every message
	// arrives once, whole and in order, also when cut over chunks
	{
		using Clock = WireConnection::Clock;
		WireConnection a, b;
		std::mt19937 rng(7);
		std::vector<std::vector<uint8_t>> sent;
		for (int i = 0; i < 400; ++i) {
			const int kind = int(rng() % 4);
			std::vector<uint8_t> m;
			if (kind == 0) m = Bytes({NETMSG_NEWFRAME});
			else if (kind == 1) m = Bytes({NETMSG_KEYFRAME, i & 255, 0, 0, 0});
			else {
				// LUAMSG of up to 600 bytes: crosses chunk boundaries
				const size_t n = 7 + rng() % 600;
				m.assign(n, uint8_t(i));
				m[0] = NETMSG_LUAMSG; m[1] = uint8_t(n); m[2] = uint8_t(n >> 8);
			}
			sent.push_back(m);
			a.Send(m);
		}
		std::vector<std::vector<uint8_t>> got;
		Clock::time_point t = Clock::now();
		std::vector<std::pair<int, std::vector<uint8_t>>> line;   // (deliver at step, datagram) both ways: + to b, - to a
		for (int step = 0; step < 4000 && got.size() < sent.size(); ++step) {
			t += std::chrono::milliseconds(10);
			std::vector<std::vector<uint8_t>> outA, outB;
			a.Poll(t, outA);
			b.Poll(t, outB);
			for (auto& d : outA) if (rng() % 10 != 0) line.push_back({step + 1 + int(rng() % 5), d});        // 10 % lost, delayed 1-5 steps
			for (auto& d : outB) if (rng() % 10 != 0) line.push_back({-(step + 1 + int(rng() % 5)), d});
			for (auto it = line.begin(); it != line.end();) {
				const int at = std::abs(it->first);
				if (at <= step) {
					if (it->first > 0) b.Received(it->second.data(), it->second.size(), t); else a.Received(it->second.data(), it->second.size(), t);
					it = line.erase(it);
				} else {
					++it;
				}
			}
			for (auto& m : b.TakeMessages()) got.push_back(std::move(m));
		}
		Check(got == sent, "lossy line: every message once, in order");
		Check(a.Resent() > 0 && b.Duplicates() > 0, "lossy line: resends and duplicates happened");
	}
	// message lengths: fixed, u8- and u16-prefixed, unknown ids, too short to tell
	Check(MessageLength(Bytes({2}).data(), 1) == 1, "NEWFRAME 1");
	Check(MessageLength(Bytes({1, 0}).data(), 2) == 5, "KEYFRAME 5 (whole or not)");
	Check(MessageLength(Bytes({6}).data(), 1) == 0, "PLAYERNAME: length not known yet");
	Check(MessageLength(Bytes({6, 1}).data(), 2) == -1, "PLAYERNAME: bad length");
	Check(MessageLength(Bytes({50, 9, 0}).data(), 3) == 9, "LUAMSG u16 length");
	Check(MessageLength(Bytes({41, 0}).data(), 2) == -2, "SD_CHKREQUEST is not in a release build");
	Check(MessageLength(Bytes({200}).data(), 1) == -2, "unknown id");

	// ---- the feed -------------------------------------------------------------
	{
		// inflate: stored blocks; and a fixed-Huffman stream made by zlib
		// ("hello hello hello\n" at level 9: 78 da cb 48 cd c9 c9 57 c8 40 90 5c 00 40 b5 06 87)
		std::string out;
		const std::string text(70000, 'x');
		const std::vector<uint8_t> z = StoredZlib(text);
		Check(Inflate(z.data(), z.size(), 1 << 20, out) && out == text, "inflate stored blocks");
		Check(!Inflate(z.data(), z.size(), 1000, out), "inflate refuses beyond its limit");
		std::vector<uint8_t> broken = z;
		broken.back() ^= 1;
		Check(!Inflate(broken.data(), broken.size(), 1 << 20, out), "inflate checks the Adler-32");
		const std::vector<uint8_t> hz = Bytes({0x78, 0xda, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x90, 0x5c, 0x00, 0x40, 0xb5, 0x06, 0x87});
		Check(Inflate(hz.data(), hz.size(), 1 << 20, out) && out == "hello hello hello\n", "inflate fixed Huffman with a back reference");
		// dynamic Huffman codes: 1,808 bytes of start-script words (Python's zlib, level 9)
		static const char dyn[] =
			"\x78\xda\x7d\x55\xb1\x6e\xc4\x20\x0c\xdd\xf9\x0a\x3e\xe1\x3a\x23\x86\x53\xa7\xce\xed\x56\x75\x40\xba\x48\x77\x52\x72\xa9"
			"\x92\x0c\xad\x10\xff\x5e\x62\x8c\x31\x06\xaa\x0c\x77\x31\xf6\xb3\x1f\x7e\x76\x94\x3e\x26\xb7\xe8\xa0\x3f\x97\xf5\xb6\x7e"
			"\x1f\x8f\xf5\xb9\x7f\xe9\x97\xcb\xe5\x12\x6d\xfb\x7d\xdd\x8e\xa7\x5b\xa6\xf8\xdf\xeb\xf7\x8f\xeb\x9b\x36\xda\xcd\xf3\x2f"
			"\xc4\x94\x53\x9b\x02\xae\xdb\xe2\x6e\x2e\x7a\x92\x0b\x84\xbc\x46\xb7\xe9\x47\xef\x8f\xdb\x54\x67\xb1\x0c\x02\x63\xf7\xc3"
			"\x6d\xc7\x32\x1d\x6e\x8e\x99\x20\x42\xe5\x23\x02\x0d\x1d\x67\x38\xc0\x44\x90\xb4\x20\x43\x69\xcc\x15\xbd\xc0\x9c\xce\xce"
			"\x34\x68\x55\xf1\xb1\xf9\x05\x7f\x3a\x84\xc9\x84\x95\x70\xfa\x99\x2e\x39\xa3\x01\xfc\x2b\xfe\x18\x60\x52\xc5\x3e\x3e\x35"
			"\x04\x11\x4d\x8c\x04\x5b\xaa\xa1\xc2\x6c\x89\xf2\x1e\x24\x1a\x4d\x23\x04\xbb\xf3\x12\x08\x5d\xc5\xb2\x84\x3a\x00\xa0\x93"
			"\x9a\x00\xe0\xcc\xca\x30\xac\xc1\xc2\x89\xbc\xdb\x9a\x52\x18\x21\x33\x7a\xe4\x6c\x9a\x16\x8f\x6e\x44\xf5\x5a\x68\x79\x5a"
			"\x92\x41\x96\xd8\x49\x95\x77\x57\x88\xcb\xd6\xb9\x4c\xfd\x8a\x13\x03\xd8\x00\x62\xb3\xa6\x03\xd3\xdf\x7f\x97\x58\xb4\x57"
			"\x58\x00\x04\x96\x23\xb2\xab\x4e\x7e\xa4\xd4\x36\x1c\x4e\x43\x9e\x33\x30\xf9\x8e\x1b\x9f\x17\xf0\xf4\x45\x9f\x21\xb7\x9a"
			"\x2c\xa5\xe0\x44\xd4\x34\xe2\x95\xb3\x13\x64\xd5\x8d\x8e\x7c\x47\xd5\xf5\x8a\x61\x2b\x07\xef\x79\x80\x28\x07\x4c\xe5\xbf"
			"\xb8\xde\xa4\x92\xf8\x6e\x18\x09\x6c\xbc\x26\x06\x0b\xca\xa6\x5c\xaa\xdd\x11\x06\xa7\x23\xc8\x45\x59\x66\xc4\x72\xd4\x66"
			"\xbf\xf2\xd2\x09\xdc\x08\x92\x7c\xef\xf6\x98\x00\x12\xe6\xc4\xe1\x32\x15\x5c\xbb\x0d\x8a\x9a\x5b\x49\x07\xd8\x21\x75\x83"
			"\xda\xed\x61\xe0\x1b\xd3\x7c\x58\x4a\x08\xa9\xad\x0a\xf3\x65\x64\xbb\xb3\x6d\x46\xf9\x7c\xbe\xce\x3a\xe5\x1f\xd6\xc6\x73"
			"\x2f";
		Check(Inflate(reinterpret_cast<const uint8_t*>(dyn), sizeof dyn - 1, 1 << 20, out) && out.size() == 1808 &&
		      (Crc32Update(0xFFFFFFFFu, out.data(), out.size()) ^ 0xFFFFFFFFu) == 727081995u, "inflate dynamic Huffman");
	}
	{
		// GAMEDATA, the setup, frames, actions by frame, echoes
		LiveFeed f;
		const std::string script = "[game]\n{\n\tmapname=x;\n}\n";
		std::vector<uint8_t> z = StoredZlib(script);
		std::vector<uint8_t> gd{NETMSG_GAMEDATA, 0, 0, uint8_t(z.size()), uint8_t(z.size() >> 8)};
		gd.insert(gd.end(), z.begin(), z.end());
		gd.insert(gd.end(), 128, 0xab);
		for (int v : {5, 0, 0, 0}) gd.push_back(uint8_t(v));
		gd[1] = uint8_t(gd.size()); gd[2] = uint8_t(gd.size() >> 8);
		Check(f.Add(gd, 0) && f.HasGameData(), "gamedata kept");
		std::string text;
		uint32_t seed = 0;
		Check(GameDataScript(f.GameData(), text, seed) && text == script && seed == 5, "gamedata's script and seed");
		f.Add(Bytes({NETMSG_SETPLAYERNUM, 1}), 0);
		f.Add(Bytes({NETMSG_RANDSEED, 42, 0, 0, 0}), 0);
		Check(f.PlayerNum() == 1 && f.HasSeed() && !f.Started(), "player number, seed");
		f.Add(Bytes({NETMSG_STARTPLAYING, 0xa0, 0x0f, 0, 0}), 0);
		Check(!f.Started(), "a countdown is not the start");
		std::vector<uint8_t> pos{NETMSG_STARTPOS, 255, 0, 1};
		for (float v : {10.0f, 0.0f, 20.0f}) { uint8_t b[4]; std::memcpy(b, &v, 4); pos.insert(pos.end(), b, b + 4); }
		f.Add(pos, 0);
		f.Add(Bytes({NETMSG_STARTPLAYING, 0, 0, 0, 0}), 0);
		Check(f.Started() && f.Before().array.size() == 4 && f.Before().array[2].array[0].string == "startpos", "before frame 0");
		f.Add(Bytes({NETMSG_KEYFRAME, 0, 0, 0, 0}), 0);
		f.Add(Bytes({NETMSG_LUAMSG, 12, 0, 0, 100, 0, 0, 'h', 'i', 0xe9, '!', 0}), 0);
		f.Add(Bytes({NETMSG_NEWFRAME}), 0);
		f.Add(Bytes({NETMSG_SYNCRESPONSE, 0, 60, 0, 0, 0, 1, 2, 3, 4}), 0);
		Check(f.FramesBegun() == 2 && f.FrameActions(0) == nullptr && f.FrameActions(1) != nullptr, "actions belong to the frame after them");
		const barsim::Json& lua = f.FrameActions(1)->array[0];
		// (é goes as two UTF-8 bytes, as demo.py's JSON has it; the runner turns it back)
		Check(lua.array.size() == 5 && lua.array[0].string == "luamsg" && lua.array[2].number == 100 && lua.array[4].string == std::string("hi\xc3\xa9!\0", 6),
		      "luamsg action");
		const auto echoes = f.TakeEchoes();
		Check(echoes.size() == 1 && echoes[0].frame == 60 && echoes[0].checksum == 0x04030201u, "echo kept");
		// the demo file: Recoil's header as CDemoReader checks it (magic, version 5,
		// header size 352, the statistics' record sizes 20 and 80), the script, the stream
		f.Add(Bytes({NETMSG_GAMEID, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}), 0);
		f.SetScript(script);
		const std::string demoPath = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/lan_feed_test_" + std::to_string(::getpid()) + ".sdf";
		f.OpenDemo(demoPath);
		f.CloseDemo();
		std::FILE* df = std::fopen(demoPath.c_str(), "rb");
		std::vector<uint8_t> header(352 + script.size());
		const bool read = df != nullptr && std::fread(header.data(), 1, header.size(), df) == header.size();
		if (df != nullptr) std::fclose(df);
		std::remove(demoPath.c_str());
		int32_t v[6];
		if (read) for (int i = 0; i < 6; ++i) std::memcpy(&v[i], header.data() + (i < 2 ? 16 + 4 * i : (i == 2 ? 304 : (i == 3 ? 328 : (i == 4 ? 340 : 344)))), 4);
		Check(read && std::memcmp(header.data(), "spring demofile", 16) == 0 && v[0] == 5 && v[1] == 352 && v[2] == int32_t(script.size()) && v[3] == 20 && v[4] == 80 &&
		      std::memcmp(header.data() + 24, "2026.06.08", 11) == 0 && header[280] == 1 && std::memcmp(header.data() + 352, script.data(), script.size()) == 0,
		      "demo header as Recoil reads it");
		f.Add(Bytes({NETMSG_KEYFRAME, 9, 0, 0, 0}), 0);
		Check(!f.Problem().empty(), "a keyframe out of place breaks the stream");
	}
	{
		// malformed actions are dropped as Recoil drops them; a non-number refused
		barsim::Json a;
		std::string why;
		std::vector<uint8_t> cmd{NETMSG_COMMAND, 0, 0, 0, 10, 0, 0, 0, 99, 0, 0, 0, 0, 1, 0, 0, 0};
		const float nan = std::nanf("");
		uint8_t b[4];
		std::memcpy(b, &nan, 4);
		cmd.insert(cmd.end(), b, b + 4);
		cmd[1] = uint8_t(cmd.size());
		Check(!DecodeAction(cmd.data(), cmd.size(), a, why) && why == "a number that is none", "NaN parameter refused");
		Check(!DecodeAction(cmd.data(), 10, a, why), "short command refused");
		Check(DecodeAction(Bytes({NETMSG_CPU_USAGE, 0, 0, 0, 0}).data(), 5, a, why) && a.IsNull(), "what the sim does not hear");
		Check(!DecodeAction(Bytes({200}).data(), 1, a, why), "unknown id refused");
		const auto aiCreated = Bytes({NETMSG_AI_CREATED, 7, 1, 3, 2, 'x', 0});
		Check(DecodeAction(aiCreated.data(), aiCreated.size(), a, why) && a.array.size() == 5 &&
		      a.array[0].string == "ai_created" && a.array[1].number == 1 && a.array[2].number == 3 &&
		      a.array[3].number == 2 && a.array[4].string == "x", "new AI ID, host, team and name");
		Check(!DecodeAction(aiCreated.data(), aiCreated.size() - 1, a, why), "short AI creation");
		const auto aiDead = Bytes({NETMSG_AI_STATE_CHANGED, 1, 3, 60});
		Check(DecodeAction(aiDead.data(), aiDead.size(), a, why) && a.array.size() == 4 &&
		      a.array[0].string == "ai_state" && a.array[1].number == 1 && a.array[2].number == 3 &&
		      a.array[3].number == 60, "AI state belongs to its ID");
		Check(!DecodeAction(aiDead.data(), 3, a, why), "short AI state");
		// fuzz: nothing read past the end, nothing thrown
		std::mt19937 rng(3);
		for (int i = 0; i < 200000; ++i) {
			std::vector<uint8_t> m(1 + rng() % 40);
			for (auto& x : m) x = uint8_t(rng());
			const uint8_t ids[] = {11, 12, 14, 15, 16, 26, 27, 36, 39, 50, 51, 53, 54, 70, 71, 76};
			m[0] = ids[rng() % sizeof ids];
			DecodeAction(m.data(), m.size(), a, why);
			WirePacket wp;
			ParseWirePacket(m.data(), m.size(), wp);
			MessageLength(m.data(), m.size());
		}
		Check(true, "decoder fuzz");
	}

	std::printf("%s checks=%d failures=%d\n", failures == 0 ? "LAN_SPECTATOR_TESTS_PASS" : "LAN_SPECTATOR_TESTS_FAIL", checks, failures);
	return failures == 0 ? 0 : 1;
}
