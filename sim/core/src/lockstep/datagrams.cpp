// A lockstep stream over lossy datagrams (lockstep/datagrams.h).
//
// A datagram: u8 magic, u8 version, u32 ack (every chunk before it has come), u16
// count, then `count` chunks of u32 seq, u16 size, the bytes. Little-endian.
#include "lockstep/datagrams.h"

#include <algorithm>

namespace lockstep {

namespace {

void Put16(Bytes& out, uint32_t v) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8)); }
void Put32(Bytes& out, uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i))); }
uint32_t Get16(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8); }
uint32_t Get32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

constexpr size_t kHeader = 8;
constexpr size_t kChunkHeader = 6;

}  // namespace

void DatagramLink::Write(const uint8_t* data, size_t size) {
	if (size > 0) pending_.insert(pending_.end(), data, data + size);
}

size_t DatagramLink::UnackedBytes() const {
	size_t bytes = pending_.size();
	for (const Chunk& c : unacked_) bytes += c.bytes.size();
	return bytes;
}

std::vector<Bytes> DatagramLink::Datagrams(int64_t nowMsec, int64_t resendMsec, size_t budget, bool keepAlive) {
	for (size_t at = 0; at < pending_.size(); at += kChunk) {
		Chunk c;
		c.seq = nextSeq_++;
		c.bytes.assign(pending_.begin() + std::ptrdiff_t(at), pending_.begin() + std::ptrdiff_t(std::min(pending_.size(), at + kChunk)));
		unacked_.push_back(std::move(c));
	}
	pending_.clear();
	size_t all = kHeader;
	for (const Chunk& c : unacked_) all += kChunkHeader + c.bytes.size();
	// (it all fits: everything unacknowledged in every datagram, the old again)
	const bool redundant = all <= kMaxDatagram;
	std::vector<Bytes> out;
	Bytes datagram;
	size_t count = 0, used = 0;
	const auto begin = [&] {
		datagram.clear();
		datagram.push_back(kMagic);
		datagram.push_back(kVersion);
		Put32(datagram, expect_);
		Put16(datagram, 0);
		count = 0;
	};
	const auto finish = [&] {
		datagram[6] = uint8_t(count);
		datagram[7] = uint8_t(count >> 8);
		used += datagram.size();
		out.push_back(std::move(datagram));
		++sentDatagrams_;
	};
	begin();
	for (Chunk& c : unacked_) {
		if (!redundant && c.sentAt >= 0 && nowMsec - c.sentAt < resendMsec) continue;
		const size_t size = kChunkHeader + c.bytes.size();
		if (datagram.size() + size > kMaxDatagram) {
			finish();
			if (used >= budget) break;
			begin();
		}
		Put32(datagram, c.seq);
		Put16(datagram, uint32_t(c.bytes.size()));
		datagram.insert(datagram.end(), c.bytes.begin(), c.bytes.end());
		if (c.sentAt >= 0) ++again_;
		c.sentAt = nowMsec;
		++count;
	}
	if (count > 0 || (out.empty() && (ackOwed_ || keepAlive))) finish();
	if (!out.empty()) ackOwed_ = false;
	return out;
}

bool DatagramLink::Receive(const uint8_t* data, size_t size) {
	if (data == nullptr || size < kHeader || size > kMaxDatagram || data[0] != kMagic || data[1] != kVersion) return false;
	const uint32_t ack = Get32(data + 2);
	const uint32_t count = Get16(data + 6);
	// (all of it is looked at before anything of it is taken)
	size_t at = kHeader;
	for (uint32_t i = 0; i < count; ++i) {
		if (size - at < kChunkHeader) return false;
		const size_t length = Get16(data + at + 4);
		if (length == 0 || length > kChunk || size - at - kChunkHeader < length) return false;
		at += kChunkHeader + length;
	}
	if (at != size) return false;
	// (an acknowledgement of what was never sent is no datagram of the other side's;
	// an old one that came late says nothing new)
	if (ack > nextSeq_) return false;
	while (!unacked_.empty() && unacked_.front().seq < ack) unacked_.pop_front();
	at = kHeader;
	for (uint32_t i = 0; i < count; ++i) {
		const uint32_t seq = Get32(data + at);
		const size_t length = Get16(data + at + 4);
		const uint8_t* bytes = data + at + kChunkHeader;
		at += kChunkHeader + length;
		ackOwed_ = true;
		if (seq < expect_ || early_.count(seq) > 0) {
			++duplicates_;
			continue;
		}
		if (seq - expect_ >= kWindow) continue;     // (further ahead than anybody sends)
		early_.emplace(seq, Bytes(bytes, bytes + length));
	}
	for (auto it = early_.find(expect_); it != early_.end(); it = early_.find(expect_)) {
		stream_.insert(stream_.end(), it->second.begin(), it->second.end());
		early_.erase(it);
		++expect_;
	}
	return true;
}

Bytes DatagramLink::TakeStream() {
	Bytes out;
	out.swap(stream_);
	return out;
}

}  // namespace lockstep
