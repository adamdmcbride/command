// Command native simulation core (GPL v2 or later).
//
// FNV-1a, byte for byte the same digest as the plain loop, faster on what state
// mostly is: small whole numbers and zeros. A zero byte only multiplies, so a run of
// them is one multiplication by a power of the prime.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace commandsim {

constexpr uint64_t FNV_OFFSET = 1469598103934665603ull;      // (as the state hash has always begun)
constexpr uint64_t FNV_PRIME = 1099511628211ull;
constexpr uint64_t FNV_PRIME2 = FNV_PRIME * FNV_PRIME;
constexpr uint64_t FNV_PRIME3 = FNV_PRIME2 * FNV_PRIME;
constexpr uint64_t FNV_PRIME4 = FNV_PRIME2 * FNV_PRIME2;
constexpr uint64_t FNV_PRIME8 = FNV_PRIME4 * FNV_PRIME4;

inline uint64_t FnvWord(uint64_t h, uint32_t v) {            // its four bytes, the lowest first
	if (v < 256u) return (h ^ v) * FNV_PRIME4;
	h = (h ^ (v & 0xffu)) * FNV_PRIME;
	h = (h ^ ((v >> 8) & 0xffu)) * FNV_PRIME;
	h = (h ^ ((v >> 16) & 0xffu)) * FNV_PRIME;
	return (h ^ (v >> 24)) * FNV_PRIME;
}

inline uint64_t FnvBytes(uint64_t h, const void* data, size_t n) {
	const uint8_t* p = static_cast<const uint8_t*>(data);
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	while (n >= 8) {
		uint64_t w;
		std::memcpy(&w, p, 8);
		h = (w == 0) ? h * FNV_PRIME8 : FnvWord(FnvWord(h, uint32_t(w)), uint32_t(w >> 32));
		p += 8;
		n -= 8;
	}
	if (n >= 4) {
		uint32_t w;
		std::memcpy(&w, p, 4);
		h = FnvWord(h, w);
		p += 4;
		n -= 4;
	}
#endif
	for (; n > 0; --n, ++p) h = (h ^ *p) * FNV_PRIME;
	return h;
}

}  // namespace commandsim
