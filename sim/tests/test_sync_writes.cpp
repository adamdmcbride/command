// BAR native simulation: the hash chain of Recoil's CSyncChecker (sync_writes.h).
// The expected values were printed by a program compiled with Recoil's own
// System/SpringHash.h and HashSpec.h (2026.06.08), from the same inputs.
#include <cstdio>
#include <cstring>

#include "barsim/sync_writes.h"

using namespace barsim::sync_writes;

int main() {
	int failures = 0, checks = 0;
	auto check = [&](bool ok, const char* what) { ++checks; if (!ok) { ++failures; std::printf("FAIL %s\n", what); } };

	const unsigned char bytes[28] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28};
	const struct { uint32_t size, seeded, plain; } vectors[] = {
		{1, 0xf792134du, 0xeb86ceebu}, {2, 0x982898fdu, 0xddef5807u}, {3, 0x930aed29u, 0x32ae733bu}, {4, 0x6f9dabefu, 0x33ac4622u},
		{8, 0xaf1105d8u, 0x16232297u}, {17, 0xecea50f8u, 0xff494078u}, {28, 0x60f0e6abu, 0x302cc8ecu}};
	for (const auto& v : vectors) {
		check(LiteHash(bytes, v.size, CHECKSUM_START) == v.seeded, "LiteHash, seeded");
		check(LiteHash(bytes, v.size, 0) == v.plain, "LiteHash, seed 0");
	}

	// 10,000 writes of every kind, a NaN now and then
	const uint32_t expected[4] = {0x336d5164u, 0x137d3032u, 0x4bb6a74au, 0xcc979dc8u};
	uint32_t cs = CHECKSUM_START, x = 1;
	auto next = [&] { return x = x * 1664525u + 1013904223u; };
	for (int i = 0; i < 10000; ++i) {
		const uint32_t v = next();
		switch ((v >> 16) & 3) {
			case 0: { const int16_t s = int16_t(next() >> 8); cs = ChainBytes(cs, &s, 2); break; }
			case 1: { uint32_t bits = next(); if ((bits & 255) == 0) bits = 0x7fc00001; cs = ChainBytes(cs, &bits, 4); break; }
			case 2: cs = ChainValue(cs, next()); break;
			case 3: { const uint8_t b = (next() >> 9) & 1; cs = ChainBytes(cs, &b, 1); break; }
		}
		if (i % 2500 == 2499) check(cs == expected[i / 2500], "chain");
	}

	// an animation record and its padding
	AnimRecord a{0, 1, 7, 1.5f, -0.25f, 0.0f, 0, 1, {0, 0}};
	uint32_t c = LiteHash(&a, sizeof a, 0);
	a.done = 1;
	c = LiteHash(&a, sizeof a, c);
	check(c == 0x16c792e2u, "animation record");
	const uint32_t clean = LiteHash(&a, sizeof a, 0);
	a.padding[0] = 1;
	check(LiteHash(&a, sizeof a, 0) != clean, "padding counts");

	std::printf("%s checks=%d failures=%d\n", failures == 0 ? "BARSIM_SYNC_WRITES_TESTS_PASS" : "BARSIM_SYNC_WRITES_TESTS_FAIL", checks, failures);
	return failures == 0 ? 0 : 1;
}
