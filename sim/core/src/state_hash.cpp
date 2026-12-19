// BAR native simulation core (GPL v2 or later).
#include "barsim/state_hash.h"

namespace barsim {

void StateSink::Begin() {
	const uint64_t lanes[4] = {P1 ^ STATE_HASH_VERSION, P2 + STATE_HASH_VERSION, P3 ^ P1, P2 ^ P3};
	std::memcpy(lane_, lanes, sizeof lane_);
	total_ = 0;
	n_ = 0;
}

void StateSink::FlushAll() {	uint64_t h = h_;
	for (size_t i = 0; i < n_; ++i) h = FnvWord(h, words_[i]);
	h_ = h;
	total_ += n_;
	n_ = 0;
}

void StateSink::Flush() {
	if (fnv_) { FlushAll(); return; }
	const size_t whole = n_ & ~size_t(7);	uint64_t a = lane_[0], b = lane_[1], c = lane_[2], d = lane_[3];
	for (const uint32_t* p = words_; p != words_ + whole; p += 8) {
		a = Rotl(a + (uint64_t(p[0]) | (uint64_t(p[1]) << 32)) * P2, 31) * P1;
		b = Rotl(b + (uint64_t(p[2]) | (uint64_t(p[3]) << 32)) * P2, 31) * P1;
		c = Rotl(c + (uint64_t(p[4]) | (uint64_t(p[5]) << 32)) * P2, 31) * P1;
		d = Rotl(d + (uint64_t(p[6]) | (uint64_t(p[7]) << 32)) * P2, 31) * P1;
	}
	lane_[0] = a; lane_[1] = b; lane_[2] = c; lane_[3] = d;
	total_ += whole;
	n_ -= whole;
	std::memmove(words_, words_ + whole, n_ * 4);
}

void StateSink::Bytes(const void* data, size_t count) {
	if (fnv_) {
		FlushAll();
		h_ = FnvBytes(h_, data, count);
		return;
	}
	const uint8_t* p = static_cast<const uint8_t*>(data);
	while (count >= 4) {
		size_t k = count / 4;
		if (k > SLACK) k = SLACK;
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
		std::memcpy(words_ + n_, p, k * 4);
#else
		for (size_t i = 0; i < k; ++i) words_[n_ + i] = uint32_t(p[4 * i]) | (uint32_t(p[4 * i + 1]) << 8) | (uint32_t(p[4 * i + 2]) << 16) | (uint32_t(p[4 * i + 3]) << 24);
#endif
		n_ += k; p += 4 * k; count -= 4 * k;
		if (n_ >= BLOCK) Flush();
	}
	if (count > 0) {
		uint32_t w = 0;
		for (size_t i = 0; i < count; ++i) w |= uint32_t(p[i]) << (8 * i);
		Put(w);
	}
}

void StateSink::MixShorts(const uint16_t* v, size_t count) {
	if (fnv_) {
		for (size_t i = 0; i < count; ++i) Mix(v[i]);
		return;
	}
	size_t i = 0;
	while (i + 2 <= count) {
		size_t k = (count - i) / 2;
		if (k > SLACK) k = SLACK;
		uint32_t* const out = words_ + n_;
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
		std::memcpy(out, v + i, k * 4);
#else
		for (size_t j = 0; j < k; ++j) out[j] = uint32_t(v[i + 2 * j]) | (uint32_t(v[i + 2 * j + 1]) << 16);
#endif
		n_ += k;
		i += 2 * k;
		if (n_ >= BLOCK) Flush();
	}
	if (i < count) Put(uint32_t(v[i]));
}

void StateSink::MixBytes(const uint8_t* v, size_t count) {
	if (!fnv_) { Bytes(v, count); return; }
	for (size_t i = 0; i < count; ++i) Mix(v[i]);
}

uint64_t StateSink::Finish() {
	if (fnv_) {
		FlushAll();
		return h_;
	}
	Flush();
	const uint64_t words = total_ + n_;
	if (n_ > 0) {
		while (n_ < 8) words_[n_++] = 0;
		Flush();
	}
	uint64_t h = (words ^ P3) * P1;
	for (const uint64_t lane : lane_) h = Rotl((h ^ lane) * P2, 29) * P1 + P3;
	h = (h ^ (h >> 33)) * P2;
	h = (h ^ (h >> 29)) * P3;
	return h ^ (h >> 32);
}

}  // namespace barsim
