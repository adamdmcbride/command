// BAR native simulation: Recoil's UDP layer, client side (lan_wire.h). GPL v2 or later.
#include "lan_wire.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace barsim::lan_spectator {
namespace {

std::array<uint32_t, 256> MakeCrcTable() {
	std::array<uint32_t, 256> t{};
	for (uint32_t i = 0; i < 256; ++i) {
		uint32_t r = i;
		for (int j = 0; j < 8; ++j) r = (r >> 1) ^ (0xEDB88320u & (0u - (r & 1u)));
		t[i] = r;
	}
	return t;
}
const std::array<uint32_t, 256> kCrc = MakeCrcTable();

void Put32(std::vector<uint8_t>& out, uint32_t v) {
	for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
}
uint32_t Get32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

// BaseNetProtocol.cpp's AddType: > 0 a fixed length, -1 a u8 length after the id,
// -2 a u16 length after the id, 0 not registered (the SYNCDEBUG ids are not, in a
// release build)
std::array<int8_t, 256> kLengthKind{};
std::array<uint8_t, 256> kFixed{};
bool MakeLengths() {
	const auto fixed = [](int id, int n) { kLengthKind[size_t(id)] = 1; kFixed[size_t(id)] = uint8_t(n); };
	const auto u8 = [](int id) { kLengthKind[size_t(id)] = -1; };
	const auto u16 = [](int id) { kLengthKind[size_t(id)] = -2; };
	fixed(1, 5); fixed(2, 1); u16(3); fixed(4, 5); fixed(5, 2); u8(6); u8(7); fixed(8, 5); fixed(9, 17); fixed(10, 6);
	u16(11); u16(12); fixed(13, 3); u16(14); u16(76); u16(15); u16(16); fixed(19, 6); fixed(20, 5); fixed(21, 5);
	fixed(22, 2); fixed(23, 7); u16(65); u16(66); fixed(26, 12); fixed(27, 11);
	fixed(29, 2 + 20);           // PLAYERSTAT: PlayerStatistics, five ints
	u8(30); u8(32); fixed(33, 10); u16(35); fixed(36, 16); fixed(38, 10); fixed(39, 3); u16(49); u16(50); fixed(51, 5);
	u16(52); fixed(53, 4); u16(54);
	fixed(60, 2 + 80);           // TEAMSTAT: TeamStatistics (packed: an int, 12 floats, 7 ints)
	u16(61); fixed(72, 4); u16(75); u8(70); fixed(71, 4); fixed(77, 5); fixed(78, 7); fixed(46, 5);
	return true;
}
const bool kLengthsMade = MakeLengths();

}  // namespace

uint32_t Crc32Update(uint32_t crc, const void* data, size_t size) {
	const uint8_t* p = static_cast<const uint8_t*>(data);
	for (size_t i = 0; i < size; ++i) crc = kCrc[(crc ^ p[i]) & 0xffu] ^ (crc >> 8);
	return crc;
}

bool ParseWirePacket(const uint8_t* d, size_t size, WirePacket& out) {
	out = WirePacket{};
	if (d == nullptr || size < WIRE_HEADER) return false;
	out.lastContinuous = int32_t(Get32(d));
	out.nakType = int8_t(d[4]);
	out.checksum = d[5];
	size_t at = WIRE_HEADER;
	if (out.nakType > 0) {
		for (int i = 0; i < out.nakType && at < size; ++i) out.naks.push_back(d[at++]);
	}
	while (size - at > WIRE_CHUNK_HEADER) {
		WireChunk c;
		c.number = int32_t(Get32(d + at));
		const size_t n = d[at + 4];
		at += WIRE_CHUNK_HEADER;
		if (size - at < n) break;   // defective, ignore (and what follows)
		c.data.assign(d + at, d + at + n);
		at += n;
		out.chunks.push_back(std::move(c));
	}
	return true;
}

uint8_t WireChecksum(const WirePacket& p) {
	uint32_t crc = 0xFFFFFFFFu;
	const auto up32 = [&crc](uint32_t v) {
		const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
		crc = Crc32Update(crc, b, 4);
	};
	up32(uint32_t(p.lastContinuous));
	up32(uint32_t(int32_t(p.nakType)));       // (unsigned int)nakType: sign-extended
	if (!p.naks.empty()) crc = Crc32Update(crc, p.naks.data(), p.naks.size());
	for (const WireChunk& c : p.chunks) {
		up32(uint32_t(c.number));
		up32(uint32_t(uint8_t(c.data.size())));
		if (!c.data.empty()) crc = Crc32Update(crc, c.data.data(), c.data.size());
	}
	return uint8_t((crc ^ 0xFFFFFFFFu) & 0xffu);
}

std::vector<uint8_t> SerializeWirePacket(const WirePacket& p) {
	std::vector<uint8_t> out;
	Put32(out, uint32_t(p.lastContinuous));
	out.push_back(uint8_t(p.nakType));
	out.push_back(p.checksum);
	out.insert(out.end(), p.naks.begin(), p.naks.end());
	for (const WireChunk& c : p.chunks) {
		Put32(out, uint32_t(c.number));
		out.push_back(uint8_t(c.data.size()));
		out.insert(out.end(), c.data.begin(), c.data.end());
	}
	return out;
}

int MessageLength(const uint8_t* buf, size_t size) {
	(void)kLengthsMade;
	if (size == 0) return 0;
	const uint8_t id = buf[0];
	switch (kLengthKind[id]) {
	case 1: return kFixed[id];
	case -1:
		if (size < 2) return 0;
		return (buf[1] >= 2) ? buf[1] : -1;
	case -2: {
		if (size < 3) return 0;
		const int n = int(buf[1]) | (int(buf[2]) << 8);
		return (n >= 3) ? n : -1;
	}
	default: return -2;
	}
}

void WireConnection::Received(const uint8_t* data, size_t size, Clock::time_point now) {
	WirePacket p;
	if (!ParseWirePacket(data, size, p)) return;
	if (WireChecksum(p) != p.checksum) { ++damaged_; return; }
	lastReceived_ = now;
	received_ = true;

	// acknowledged: what the peer has in order
	while (!unacked_.empty() && unacked_.front().chunk.number <= p.lastContinuous) unacked_.pop_front();
	// what the peer misses, to be sent again at the next Poll
	const int32_t next = p.lastContinuous + 1;
	const auto resend = [&](int32_t number) {
		for (Out& o : unacked_) if (o.chunk.number == number) { if (!o.due) { o.due = true; ++resent_; } return; }
	};
	if (p.nakType < 0) {
		for (int i = 0; i < -int(p.nakType); ++i) resend(next + i);
	} else if (p.nakType > 0) {
		for (const uint8_t off : p.naks) resend(next + off);
	}

	for (WireChunk& c : p.chunks) {
		if (c.number <= lastInOrder_ || waiting_.count(c.number) != 0) { ++duplicates_; continue; }
		// (a chunk far ahead is not kept: the peer resends; this bounds what we hold)
		if (c.number - lastInOrder_ > 65536) continue;
		ackDue_ = true;
		waiting_.emplace(c.number, std::move(c.data));
	}
	for (auto it = waiting_.find(lastInOrder_ + 1); it != waiting_.end(); it = waiting_.find(lastInOrder_ + 1)) {
		Deliver(it->second);
		waiting_.erase(it);
		++lastInOrder_;
	}
}

// the in-order bytes: whole messages out, the rest kept for the next chunk
void WireConnection::Deliver(const std::vector<uint8_t>& data) {
	fragment_.insert(fragment_.end(), data.begin(), data.end());
	size_t pos = 0;
	while (pos < fragment_.size()) {
		const size_t left = fragment_.size() - pos;
		const int n = MessageLength(fragment_.data() + pos, left);
		if (n > 0 && size_t(n) <= left) {
			messages_.emplace_back(fragment_.begin() + long(pos), fragment_.begin() + long(pos) + n);
			pos += size_t(n);
		} else if (n >= 0) {
			break;              // partial message: wait for the next chunk
		} else {
			++badMessages_;     // as Recoil: skip a byte and look again
			++pos;
		}
	}
	fragment_.erase(fragment_.begin(), fragment_.begin() + long(pos));
	// (a message is at most 65535 bytes; anything longer is not one)
	if (fragment_.size() > 70000) { ++badMessages_; fragment_.clear(); }
}

std::vector<std::vector<uint8_t>> WireConnection::TakeMessages() {
	std::vector<std::vector<uint8_t>> out;
	out.swap(messages_);
	return out;
}

void WireConnection::Send(const std::vector<uint8_t>& message) {
	if (!message.empty()) outgoing_.push_back(message);
}

// UDPConnection::SendIfNecessary's request for missing chunks
void WireConnection::Nak(Clock::time_point now, WirePacket& p) {
	std::vector<int32_t> dropped;
	int32_t number = lastInOrder_ + 1;
	for (const auto& [n, data] : waiting_) {
		while (number < n && n - (lastInOrder_ + 1) <= 255) dropped.push_back(number++);
		number = n + 1;
	}
	while (!dropped.empty() && dropped.back() - (lastInOrder_ + 1) > 255) dropped.pop_back();
	unsigned continuous = 0;
	for (size_t i = 0; i < dropped.size() && dropped[i] == lastInOrder_ + 1 + int32_t(i); ++i) ++continuous;
	if (continuous < 8 && now - lastNak_ > std::chrono::milliseconds(200) && !dropped.empty()) {
		const size_t n = std::min<size_t>(dropped.size(), 127);
		p.nakType = int8_t(n);
		for (size_t i = 0; i < n; ++i) p.naks.push_back(uint8_t(dropped[i] - (lastInOrder_ + 1)));
		lastNak_ = now;
	} else {
		p.nakType = int8_t(-int(std::min(127u, continuous)));
	}
}

void WireConnection::Poll(Clock::time_point now, std::vector<std::vector<uint8_t>>& out, bool force) {
	// new chunks: the outgoing messages one after the other, cut at 254 bytes
	std::vector<uint8_t> stream;
	while (!outgoing_.empty()) {
		stream.insert(stream.end(), outgoing_.front().begin(), outgoing_.front().end());
		outgoing_.pop_front();
	}
	for (size_t at = 0; at < stream.size(); at += WIRE_CHUNK_MAX) {
		Out o;
		o.chunk.number = nextChunk_++;
		o.chunk.data.assign(stream.begin() + long(at), stream.begin() + long(std::min(stream.size(), at + WIRE_CHUNK_MAX)));
		unacked_.push_back(std::move(o));
	}
	// what was not acknowledged within 400 ms goes again
	for (Out& o : unacked_) {
		if (!o.due && now - o.sent > std::chrono::milliseconds(400)) { o.due = true; ++resent_; }
	}
	bool anyDue = false;
	for (const Out& o : unacked_) anyDue = anyDue || o.due;
	const bool keepAlive = now - lastSent_ > std::chrono::milliseconds(100);
	if (!anyDue && !ackDue_ && !keepAlive && !force && waiting_.empty()) return;

	size_t i = 0;
	do {
		WirePacket p;
		p.lastContinuous = lastInOrder_;
		Nak(now, p);
		size_t size = WIRE_HEADER + p.naks.size();
		for (; i < unacked_.size(); ++i) {
			Out& o = unacked_[i];
			if (!o.due) continue;
			if (size + WIRE_CHUNK_HEADER + o.chunk.data.size() > WIRE_MTU) break;
			size += WIRE_CHUNK_HEADER + o.chunk.data.size();
			p.chunks.push_back(o.chunk);
			o.due = false;
			o.sent = now;
		}
		p.checksum = WireChecksum(p);
		out.push_back(SerializeWirePacket(p));
	} while (i < unacked_.size());
	lastSent_ = now;
	ackDue_ = false;
}

}  // namespace barsim::lan_spectator
