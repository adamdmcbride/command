// BAR native simulation core (GPL v2 or later).
//
// What the state hash is made with. Whatever is synced is said to a StateSink, in
// 32-bit words and always in the same order; the sink makes a number of it.
//
// Version 2 (STATE_HASH_VERSION, what everything uses): the words go into four
// 64-bit lanes in turn, two words a lane (the first is the low half, whatever the
// machine's byte order), acc = rotl(acc + w * P2, 31) * P1, as XXH64 does. For a given
// rest, every step is one to one in the lane and in the word, and so is the end: a
// state that differs in words of one lane only (one changed number, say) always has
// another hash. Others meet by chance, one in 2^64. Integers only: no float
// arithmetic, nothing a compiler or a processor may do differently.
// sim/tests/state_hash_reference.py is the same once more, from this text.
//
// Version 1 is what there was before: FNV-1a over the words' bytes, lowest first, and
// FNV-1a of some parts (economy, sight, smooth mesh) as their digests. It is kept to
// compare old traces and to check version 2 against: both are given the very same
// words (Sim::StateHash has one walk over the state).
//
// It finds machines that have come apart. It keeps nobody from cheating: it is not
// cryptographic (who wants two states with one hash can make them), a client may say
// any number it likes, and one that only looks (through the fog, say) changes no state.
// What it does give: a client whose own state differs cannot hide it by accident, and
// an altered match needs a majority that says the altered hash.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/fnv.h"

namespace barsim {

constexpr uint32_t STATE_HASH_FNV = 1;
constexpr uint32_t STATE_HASH_VERSION = 2;

// Version 2 digests these parts each by itself; the hash is made of their digests, in
// this order. Two machines that came apart see which parts did (Sim::StateHashReport).
enum class HashSection { Units, Terrain, Random, Features, Paths, Economy, Scripts, Combat, Projectiles, Sight, Smooth, Lua, Count };
constexpr const char* HASH_SECTION_NAMES[] = {"units", "terrain", "random", "features", "paths", "economy", "scripts", "combat", "projectiles", "sight", "smooth", "lua"};
constexpr size_t HASH_SECTIONS = size_t(HashSection::Count);
static_assert(sizeof HASH_SECTION_NAMES / sizeof *HASH_SECTION_NAMES == HASH_SECTIONS);
struct HashSections {
	int frame = -1;                // -1: none yet
	uint64_t hash = 0;
	uint64_t digests[HASH_SECTIONS] = {};
};

class StateSink {
public:
	// `fresh`: digests kept from earlier hashes are not believed but made again (and
	// counted in Faults when they were wrong).
	explicit StateSink(uint32_t version = STATE_HASH_VERSION, bool fresh = true) : fnv_(version == STATE_HASH_FNV), fresh_(fresh) {}
	StateSink(const StateSink&) = delete;
	StateSink& operator=(const StateSink&) = delete;

	bool Old() const { return fnv_; }
	bool Fresh() const { return fresh_; }
	int Faults() const { return faults_; }
	void Fault(int n = 1) { faults_ += n; }

	// Any numbers: what is 32 bits or less is one word (signed ones extended),
	// 64 bits are two, the low half first; a float is its bits with every NaN the
	// same (HashBits); a Vec3 its three.
	template<typename... T> void Put(const T&... v) {
		static_assert((size_t(0) + ... + Words<T>()) <= SLACK);
		uint32_t* p = words_ + n_;
		(Write(p, v), ...);
		n_ = size_t(p - words_);
		if (n_ >= BLOCK) Flush();
	}
	void U32(uint32_t v) { Put(v); }
	void I32(int32_t v) { Put(v); }
	void U64(uint64_t v) { Put(v); }
	void F32(float v) { Put(v); }
	void V3(const Vec3& v) { Put(v); }

	// Words that are there already (HashBits has seen their floats).
	void Array(const uint32_t* v, size_t count) { Ids(v, count); }
	// The same of 32-bit values that only are not called that.
	template<typename T> void Ids(const T* v, size_t count) {
		static_assert(sizeof(T) == 4 && (std::is_integral_v<T> || std::is_enum_v<T>));
		while (count > 0) {
			const size_t k = count < BLOCK ? count : size_t(BLOCK);
			std::memcpy(words_ + n_, v, k * 4);
			n_ += k; v += k; count -= k;
			if (n_ >= BLOCK) Flush();
		}
	}
	void Floats(const float* v, size_t count) {
		while (count > 0) {
			const size_t k = count < SLACK ? count : size_t(SLACK);
			Canonical(words_ + n_, v, k);
			n_ += k; v += k; count -= k;
			if (n_ >= BLOCK) Flush();
		}
	}
	// Seven floats and a flag: a stripe of its own.
	void Pose(const float* seven, bool flag) {
		uint32_t* const p = words_ + n_;
		Canonical(p, seven, 7);
		p[7] = uint32_t(flag);
		n_ += 8;
		if (n_ >= BLOCK) Flush();
	}
	// Bytes: version 1 takes them one by one, version 2 four to a word, the first
	// lowest, the last word filled up with zeros (so a length that can vary is said
	// as well: Text does).
	void Bytes(const void* data, size_t count);
	void Byte(uint8_t v) { if (fnv_) Bytes(&v, 1); else Put(v); }
	void Text(const std::string& v) { Put(uint32_t(v.size())); if (!v.empty()) Bytes(v.data(), v.size()); }
	// Values in version 1's own digests of parts, where each went in whole, as 64 bits.
	template<typename... T> void Mix(const T&... v) {
		if (!fnv_) { Put(v...); return; }
		static_assert((... && (sizeof(T) <= 4 && std::is_integral_v<T> && (std::is_unsigned_v<T>))));
		FlushAll();
		((h_ = (h_ ^ v) * FNV_PRIME), ...);
	}
	void MixShorts(const uint16_t* v, size_t count);
	void MixBytes(const uint8_t* v, size_t count);
	// Things without an order, one sink each: version 2 adds their numbers up.
	void Add(StateSink& one) { sum_ += one.Finish(); ++added_; }
	void AddPair(int32_t a, int32_t b) {
		uint64_t h = (((uint64_t(uint32_t(a)) << 32) | uint32_t(b)) ^ P3) * P1;
		h = (h ^ (h >> 33)) * P2;
		h = (h ^ (h >> 29)) * P3;
		sum_ += h ^ (h >> 32);
		++added_;
	}
	void Added() {
		Put(added_, sum_);
		sum_ = added_ = 0;
	}
	// Where a list begins that version 1 has no length of.
	void Count(size_t n) { if (!fnv_) Put(uint32_t(n)); }
	// A part version 1 says as its FNV digest; in version 2 it is said as it is.
	template<typename F> void Part(F&& say) {
		if (!fnv_) { say(*this); return; }
		StateSink part(STATE_HASH_FNV, fresh_);
		say(part);
		U64(part.Finish());
	}

	uint64_t Finish();
	// The digest of what was said since the last cut, and a new start (version 2; reports only).
	uint64_t Cut() { const uint64_t d = Finish(); Begin(); return d; }
	// What was said since the last section ended is this one. Version 1 has none.
	void End(HashSection section, HashSections& out) {
		if (fnv_) return;
		out.digests[size_t(section)] = Finish();
		Begin();
	}


	static void Canonical(uint32_t* out, const float* in, size_t count) {
		for (size_t i = 0; i < count; ++i) {
			uint32_t b;
			std::memcpy(&b, in + i, 4);
			out[i] = ((b & 0x7fffffffu) > 0x7f800000u) ? 0x7fc00000u : b;
		}
	}

private:
	static constexpr size_t BLOCK = 512, SLACK = 128;      // words (a stripe is eight)
	static constexpr uint64_t P1 = 0x9e3779b185ebca87ull, P2 = 0xc2b2ae3d27d4eb4full, P3 = 0x165667b19e3779f9ull;
	static uint64_t Rotl(uint64_t v, int n) { return (v << n) | (v >> (64 - n)); }

	template<typename T> static constexpr size_t Words() {
		if constexpr (std::is_same_v<T, Vec3>) return 3;
		else return sizeof(T) > 4 ? 2 : 1;
	}
	template<typename T> static void Write(uint32_t*& p, const T& v) {
		if constexpr (std::is_same_v<T, Vec3>) {
			p[0] = HashBits(v.x); p[1] = HashBits(v.y); p[2] = HashBits(v.z);
			p += 3;
		} else if constexpr (std::is_same_v<T, float>) {
			*p++ = HashBits(v);
		} else {
			static_assert(std::is_integral_v<T>, "a state hash is told integers, floats and Vec3s");
			if constexpr (sizeof(T) > 4) {
				p[0] = uint32_t(uint64_t(v)); p[1] = uint32_t(uint64_t(v) >> 32);
				p += 2;
			} else {
				*p++ = uint32_t(v);
			}
		}
	}

	void Begin();              // as made
	void Flush();              // the full stripes
	void FlushAll();           // version 1: everything

	uint64_t lane_[4] = {P1 ^ STATE_HASH_VERSION, P2 + STATE_HASH_VERSION, P3 ^ P1, P2 ^ P3};
	uint64_t h_ = FNV_OFFSET;
	uint64_t total_ = 0;       // words
	uint64_t sum_ = 0, added_ = 0;
	size_t n_ = 0;
	bool fnv_, fresh_;
	int faults_ = 0;
	uint32_t words_[BLOCK * 2 + SLACK];
};

}  // namespace barsim
