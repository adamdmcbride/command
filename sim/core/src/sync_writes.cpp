// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
// The hash is XXH3 (Yann Collet, BSD 2-clause), the short lengths only.
#include "barsim/sync_writes.h"

#include <cstring>
#ifdef BARSIM_SYNC_WRITES
#include <cstdio>
#include <cstdlib>
#endif

namespace barsim::sync_writes {
namespace {

// XXH3's default secret, its first 32 bytes
constexpr unsigned char SECRET[32] = {
	0xb8, 0xfe, 0x6c, 0x39, 0x23, 0xa4, 0x4b, 0xbe, 0x7c, 0x01, 0x81, 0x2c, 0xf7, 0x21, 0xad, 0x1c,
	0xde, 0xd4, 0x6d, 0xe9, 0x83, 0x90, 0x97, 0xdb, 0x72, 0x40, 0xa4, 0xa4, 0xb7, 0xb3, 0x67, 0x1f};

// (little-endian whatever the machine is, as XXH3 reads)
uint32_t Read32(const unsigned char* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t Read64(const unsigned char* p) { return uint64_t(Read32(p)) | uint64_t(Read32(p + 4)) << 32; }
uint64_t Rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }

uint64_t MulFold(uint64_t a, uint64_t b) {
	const uint64_t al = uint32_t(a), ah = a >> 32, bl = uint32_t(b), bh = b >> 32;
	const uint64_t ll = al * bl, hl = ah * bl, lh = al * bh, hh = ah * bh;
	const uint64_t cross = (ll >> 32) + uint32_t(hl) + lh;
	const uint64_t upper = (hl >> 32) + (cross >> 32) + hh;
	return ((cross << 32) | uint32_t(ll)) ^ upper;
}

uint64_t Mix16(const unsigned char* p, const unsigned char* secret, uint64_t seed) {
	return MulFold(Read64(p) ^ (Read64(secret) + seed), Read64(p + 8) ^ (Read64(secret + 8) - seed));
}

}  // namespace

uint32_t LiteHash(const void* data, uint32_t size, uint32_t seed32) {
	const unsigned char* p = static_cast<const unsigned char*>(data);
	uint64_t seed = seed32;
	if (size <= 3) {
		const uint32_t combined = (uint32_t(p[0]) << 16) | (uint32_t(p[size >> 1]) << 24) | uint32_t(p[size - 1]) | (size << 8);
		uint64_t h = uint64_t(combined) ^ (uint64_t(Read32(SECRET) ^ Read32(SECRET + 4)) + seed);
		h ^= h >> 33;
		h *= 0xC2B2AE3D27D4EB4Full;
		h ^= h >> 29;
		h *= 0x165667B19E3779F9ull;
		return uint32_t(h ^ (h >> 32));
	}
	if (size <= 8) {
		const uint32_t s = seed32;
		seed ^= uint64_t((s << 24) | ((s & 0xff00u) << 8) | ((s >> 8) & 0xff00u) | (s >> 24)) << 32;
		const uint64_t bitflip = (Read64(SECRET + 8) ^ Read64(SECRET + 16)) - seed;
		uint64_t h = (uint64_t(Read32(p + size - 4)) + (uint64_t(Read32(p)) << 32)) ^ bitflip;
		h ^= Rotl(h, 49) ^ Rotl(h, 24);
		h *= 0x9FB21C651E98DF25ull;
		h ^= (h >> 35) + size;
		h *= 0x9FB21C651E98DF25ull;
		return uint32_t(h ^ (h >> 28));
	}
	uint64_t h = uint64_t(size) * 0x9E3779B185EBCA87ull;
	h += Mix16(p, SECRET, seed);
	h += Mix16(p + size - 16, SECRET + 16, seed);
	h ^= h >> 37;
	h *= 0x165667919E3779F9ull;
	return uint32_t(h ^ (h >> 32));
}

uint32_t ChainValue(uint32_t checksum, uint32_t value) {
	// spring::hash_combine(const T&, S): the value's own hash, not the value
	return checksum ^ (LiteHash(&value, 4, 0) + 0x9e3779b9u + (checksum << 6) + (checksum >> 2));
}

#ifdef BARSIM_SYNC_WRITES
namespace {
std::FILE* file = nullptr;
uint32_t checksum = CHECKSUM_START;
int frame = -1;
int muted = 0;
uint32_t answer = CHECKSUM_START;
int answerFrame = -1;

void Put(uint32_t kind, uint32_t value, int object, int site) {
	if (file == nullptr) return;
	const Record r{kind, value, checksum, uint32_t(frame), uint32_t(object), uint32_t(site), {0, 0}};
	std::fwrite(&r, sizeof r, 1, file);
}
}  // namespace

bool Open(const char* path) {
	checksum = CHECKSUM_START;
	frame = -1;
	file = std::fopen(path, "wb");
	if (file == nullptr) return false;
	std::setvbuf(file, nullptr, _IOFBF, 1 << 22);
	static bool once = false;
	if (!once) std::atexit(Close);
	once = true;
	Put(KIND_NEW_FRAME, 0, 0, 0);
	return true;
}

void Reset() {
	checksum = CHECKSUM_START;
	frame = -1;
	answer = CHECKSUM_START;
	answerFrame = -1;
}

void Close() {
	if (file != nullptr) std::fclose(file);
	file = nullptr;
}

uint32_t Checksum() { return checksum; }
uint32_t Answer() { return answer; }
int AnswerFrame() { return answerFrame; }
Mute::Mute() { ++muted; }
Mute::~Mute() { --muted; }

void Float(float v, int object, int site) {
	if (muted > 0) return;
	uint32_t bits;
	std::memcpy(&bits, &v, 4);
	checksum = ChainBytes(checksum, &v, 4);
	Put(4, bits, object, site);
}

void Short(int16_t v, int object, int site) {
	if (muted > 0) return;
	checksum = ChainBytes(checksum, &v, 2);
	Put(2, uint16_t(v), object, site);
}

void Value(uint32_t v, int object, int site) {
	if (muted > 0) return;
	checksum = ChainValue(checksum, v);
	Put(KIND_VALUE, v, object, site);
}

void SolidObject(int object, int site) {
	Short(0, object, site);
	Short(0, object, site);
	F3(Vec3(0.0f, 0.0f, 1.0f), object, site);
	F3(Vec3(-1.0f, -0.0f, -0.0f), object, site);
	F3(Vec3(0.0f, 1.0f, 0.0f), object, site);
	for (int i = 0; i < 4; ++i) F3(Vec3(0.0f, 0.0f, 0.0f), object, site);
}

void SimFrame(int f) {
	frame = f;
	Put(KIND_SIM_FRAME, 0, 0, 0);
}

void FrameDone(int f) {
	answer = checksum;
	answerFrame = f;
	if (f % CHECKSUM_RESET_FRAMES != 0) return;
	checksum = CHECKSUM_START;
	Put(KIND_NEW_FRAME, 0, 0, 0);
}
#endif

}  // namespace barsim::sync_writes
