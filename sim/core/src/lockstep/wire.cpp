// Lockstep wire format (lockstep/wire.h): encoding and bounds-checked decoding.
#include "lockstep/wire.h"

#include <cstring>

namespace lockstep {

// ---- bytes ------------------------------------------------------------------

void ByteWriter::U16(uint16_t v) { U8(uint8_t(v)); U8(uint8_t(v >> 8)); }
void ByteWriter::U32(uint32_t v) { for (int i = 0; i < 4; ++i) U8(uint8_t(v >> (8 * i))); }
void ByteWriter::U64(uint64_t v) { for (int i = 0; i < 8; ++i) U8(uint8_t(v >> (8 * i))); }
void ByteWriter::Varint(uint32_t v) {
	while (v >= 0x80) { U8(uint8_t(v) | 0x80); v >>= 7; }
	U8(uint8_t(v));
}
void ByteWriter::F32(float v) {
	uint32_t bits;
	std::memcpy(&bits, &v, sizeof bits);
	U32(bits);
}
void ByteWriter::Raw(const uint8_t* data, size_t n) {
	if (n > 0) out.insert(out.end(), data, data + n);
}

bool ByteReader::Take(size_t n) {
	if (!ok_ || size_ - at_ < n) { ok_ = false; return false; }
	return true;
}
uint8_t ByteReader::U8() { return Take(1) ? data_[at_++] : uint8_t(0); }
uint16_t ByteReader::U16() {
	if (!Take(2)) return 0;
	const uint16_t v = uint16_t(data_[at_] | (data_[at_ + 1] << 8));
	at_ += 2;
	return v;
}
uint32_t ByteReader::U32() {
	if (!Take(4)) return 0;
	uint32_t v = 0;
	for (int i = 0; i < 4; ++i) v |= uint32_t(data_[at_ + size_t(i)]) << (8 * i);
	at_ += 4;
	return v;
}
uint64_t ByteReader::U64() {
	const uint64_t lo = U32();
	const uint64_t hi = U32();
	return ok_ ? (lo | (hi << 32)) : 0;
}
uint32_t ByteReader::Varint() {
	uint32_t v = 0;
	for (int i = 0; i < 5; ++i) {
		const uint8_t b = U8();
		if (!ok_) return 0;
		// the fifth byte holds the top four bits; the shortest form only
		if (i == 4 && b > 0x0f) { ok_ = false; return 0; }
		if (i > 0 && b == 0) { ok_ = false; return 0; }
		v |= uint32_t(b & 0x7f) << (7 * i);
		if ((b & 0x80) == 0) return v;
	}
	ok_ = false;
	return 0;
}
float ByteReader::F32() {
	const uint32_t bits = U32();
	float v;
	std::memcpy(&v, &bits, sizeof v);
	return v;
}
uint32_t ByteReader::Count(size_t max, size_t minBytesEach) {
	const uint32_t n = Varint();
	if (!ok_ || n > max || (minBytesEach > 0 && n > (size_ - at_) / minBytesEach)) { ok_ = false; return 0; }
	return n;
}
bool ByteReader::Blob(Bytes& out, size_t maxBytes) {
	out.clear();
	const uint32_t n = Count(maxBytes, 1);
	if (!ok_) return false;
	out.assign(data_ + at_, data_ + at_ + n);
	at_ += n;
	return true;
}
bool ByteReader::Text(std::string& out, size_t maxBytes) {
	out.clear();
	const uint32_t n = Count(maxBytes, 1);
	if (!ok_) return false;
	out.assign(reinterpret_cast<const char*>(data_) + at_, n);
	at_ += n;
	return true;
}

// ---- messages ---------------------------------------------------------------

namespace {

bool FrameOk(int32_t f) { return f >= 0 && f <= MAX_FRAME; }
bool PlayerOk(uint8_t p) { return p < MAX_PLAYERS; }
bool EventOk(const FrameEvent& e) {
	switch (e.type) {
		case FrameEventType::PlayerLeft:
		case FrameEventType::PlayerJoined: return PlayerOk(e.player);
		case FrameEventType::InputDelay: return e.player == 0 && e.reason >= 1 && e.reason <= MAX_INPUT_DELAY;
		case FrameEventType::HashEvery: return e.player == 0 && e.reason >= 1 && e.reason <= MAX_HASH_EVERY;
	}
	return false;
}
bool WelcomeOk(const Welcome& h) {
	return FrameOk(h.nextFrame) && FrameOk(h.inputFrom) && PlayerOk(h.player) && h.hashEvery >= 1 && h.hashEvery <= MAX_HASH_EVERY && h.inputDelay <= MAX_INPUT_DELAY;
}

bool Write(const Message& m, ByteWriter& w) {
	w.U8(uint8_t(m.type));
	switch (m.type) {
		case MsgType::Hello: {
			const Hello& h = m.hello;
			if (h.name.size() > MAX_TEXT_BYTES || !FrameOk(h.haveFrames) || !PlayerOk(h.player)) return false;
			w.U32(PROTOCOL_MAGIC); w.U16(h.version); w.U64(h.matchId); w.U8(h.player); w.I32(h.haveFrames); w.Text(h.name);
			return true;
		}
		case MsgType::Welcome: {
			const Welcome& h = m.welcome;
			if (!WelcomeOk(h)) return false;
			w.U64(h.matchId); w.U8(h.player); w.U8(h.inputDelay); w.I32(h.nextFrame); w.I32(h.inputFrom); w.U8(uint8_t((h.active ? 1 : 0) | (h.clocked ? 2 : 0))); w.U8(h.hashEvery);
			return true;
		}
		case MsgType::Input: {
			const Input& in = m.input;
			if (!FrameOk(in.frame) || !PlayerOk(in.player) || in.orders.size() > MAX_ORDERS_PER_INPUT) return false;
			w.U8(in.player); w.I32(in.frame); w.Varint(uint32_t(in.orders.size()));
			for (const Bytes& o : in.orders) {
				if (o.size() > MAX_ORDER_BYTES) return false;
				w.Blob(o);
			}
			return true;
		}
		case MsgType::Frame: {
			const Frame& f = m.frame;
			if (!FrameOk(f.frame) || f.events.size() > MAX_EVENTS_PER_FRAME || f.orders.size() > MAX_ORDERS_PER_INPUT * MAX_PLAYERS) return false;
			w.I32(f.frame);
			w.Varint(uint32_t(f.events.size()));
			for (const FrameEvent& e : f.events) {
				if (!EventOk(e)) return false;
				w.U8(uint8_t(e.type)); w.U8(e.player); w.U8(e.reason);
			}
			w.Varint(uint32_t(f.orders.size()));
			for (const FrameOrder& o : f.orders) {
				if (!PlayerOk(o.player) || o.payload.size() > MAX_ORDER_BYTES) return false;
				w.U8(o.player); w.Blob(o.payload);
			}
			return true;
		}
		case MsgType::Hash:
			if (!FrameOk(m.hash.frame) || !PlayerOk(m.hash.player)) return false;
			w.U8(m.hash.player); w.I32(m.hash.frame); w.U64(m.hash.hash);
			return true;
		case MsgType::Desync:
			if (!FrameOk(m.desync.frame) || !PlayerOk(m.desync.player)) return false;
			w.I32(m.desync.frame); w.U8(m.desync.player); w.U64(m.desync.expected); w.U64(m.desync.got);
			return true;
		case MsgType::Leave:
			if (!PlayerOk(m.leave.player)) return false;
			w.U8(m.leave.player); w.U8(m.leave.reason);
			return true;
	}
	return false;
}

}  // namespace

bool Encode(const Message& m, Bytes& stream) {
	ByteWriter w;
	if (!Write(m, w) || w.out.size() > MAX_MESSAGE_BYTES) return false;
	ByteWriter head;
	head.U32(uint32_t(w.out.size()));
	stream.insert(stream.end(), head.out.begin(), head.out.end());
	stream.insert(stream.end(), w.out.begin(), w.out.end());
	return true;
}

bool EncodeFrame(const Frame& f, Bytes& stream) {
	Message m;
	m.type = MsgType::Frame;
	m.frame = f;
	return Encode(m, stream);
}

bool DecodeBody(const uint8_t* data, size_t size, Message& out) {
	out = Message();
	if (size == 0 || size > MAX_MESSAGE_BYTES) return false;
	ByteReader r(data, size);
	const uint8_t type = r.U8();
	switch (MsgType(type)) {
		case MsgType::Hello: {
			out.type = MsgType::Hello;
			Hello& h = out.hello;
			if (r.U32() != PROTOCOL_MAGIC) return false;
			h.version = r.U16(); h.matchId = r.U64(); h.player = r.U8(); h.haveFrames = r.I32();
			r.Text(h.name, MAX_TEXT_BYTES);
			return r.Done() && FrameOk(h.haveFrames) && PlayerOk(h.player);
		}
		case MsgType::Welcome: {
			out.type = MsgType::Welcome;
			Welcome& h = out.welcome;
			h.matchId = r.U64(); h.player = r.U8(); h.inputDelay = r.U8(); h.nextFrame = r.I32(); h.inputFrom = r.I32();
			const uint8_t active = r.U8();
			h.active = (active & 1) != 0; h.clocked = (active & 2) != 0; h.hashEvery = r.U8();
			return r.Done() && active <= 3 && WelcomeOk(h);
		}
		case MsgType::Input: {
			out.type = MsgType::Input;
			Input& in = out.input;
			in.player = r.U8(); in.frame = r.I32();
			const uint32_t n = r.Count(MAX_ORDERS_PER_INPUT, 1);
			in.orders.resize(n);
			for (Bytes& o : in.orders) if (!r.Blob(o, MAX_ORDER_BYTES)) return false;
			return r.Done() && FrameOk(in.frame) && PlayerOk(in.player);
		}
		case MsgType::Frame: {
			out.type = MsgType::Frame;
			Frame& f = out.frame;
			f.frame = r.I32();
			const uint32_t events = r.Count(MAX_EVENTS_PER_FRAME, 3);
			f.events.resize(events);
			for (FrameEvent& e : f.events) {
				e.type = FrameEventType(r.U8());
				e.player = r.U8(); e.reason = r.U8();
				if (!EventOk(e)) return false;
			}
			const uint32_t orders = r.Count(MAX_ORDERS_PER_INPUT * MAX_PLAYERS, 2);
			f.orders.resize(orders);
			for (FrameOrder& o : f.orders) {
				o.player = r.U8();
				if (!PlayerOk(o.player) || !r.Blob(o.payload, MAX_ORDER_BYTES)) return false;
			}
			return r.Done() && FrameOk(f.frame);
		}
		case MsgType::Hash: {
			out.type = MsgType::Hash;
			out.hash.player = r.U8(); out.hash.frame = r.I32(); out.hash.hash = r.U64();
			return r.Done() && FrameOk(out.hash.frame) && PlayerOk(out.hash.player);
		}
		case MsgType::Desync: {
			out.type = MsgType::Desync;
			out.desync.frame = r.I32(); out.desync.player = r.U8(); out.desync.expected = r.U64(); out.desync.got = r.U64();
			return r.Done() && FrameOk(out.desync.frame) && PlayerOk(out.desync.player);
		}
		case MsgType::Leave: {
			out.type = MsgType::Leave;
			out.leave.player = r.U8(); out.leave.reason = r.U8();
			return r.Done() && PlayerOk(out.leave.player);
		}
	}
	return false;
}

// ---- the stream ---------------------------------------------------------------

void StreamDecoder::Push(const uint8_t* data, size_t size) {
	if (failed_ || size == 0) return;
	if (at_ > 0 && at_ == buffer_.size()) { buffer_.clear(); at_ = 0; }
	if (at_ > (1u << 16)) { buffer_.erase(buffer_.begin(), buffer_.begin() + std::ptrdiff_t(at_)); at_ = 0; }
	buffer_.insert(buffer_.end(), data, data + size);
}

StreamDecoder::Result StreamDecoder::Next(Message& out) {
	if (failed_) return Result::Malformed;
	const size_t have = buffer_.size() - at_;
	if (have < 4) return Result::NeedMore;
	uint32_t length = 0;
	for (int i = 0; i < 4; ++i) length |= uint32_t(buffer_[at_ + size_t(i)]) << (8 * i);
	if (length == 0 || length > MAX_MESSAGE_BYTES) { failed_ = true; return Result::Malformed; }
	if (have - 4 < length) return Result::NeedMore;
	if (!DecodeBody(buffer_.data() + at_ + 4, length, out)) { failed_ = true; return Result::Malformed; }
	at_ += 4 + size_t(length);
	return Result::Message;
}

}  // namespace lockstep
