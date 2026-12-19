// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The simulation's one stream of synced random numbers: Recoil's gsRNG
// (CGlobalRNG<PCG32, synced> of System/GlobalRNG.h), with the same generator,
// the same seeding and the same way of turning its output into bounded
// integers, floats and vectors. Everything in a match that Recoil draws from
// gsRNG draws from this, in Recoil's order: unit creation (the order logic's
// side to strafe on, the position error), every weapon's slow update, shots,
// nano pieces, COB scripts' RAND, the wind, factory rally points, synced Lua's
// math.random (a host standing in for a gadget uses the Lua* forms).
//
// A position is the number of generator steps since the last seeding. Recoil
// seeds gsRNG with the match seed, draws from it while the game's definition
// files and the id pools load, and seeds it again with the same seed when the
// match starts (NETMSG_RANDSEED); positions count from that second seeding.
#pragma once

#include <cstdint>

#include "commandsim/build.h"
#include "commandsim/fmath.h"

namespace commandsim {

struct SyncedRNG {
	// GlobalSynced.cpp: gsRNG.SetSeed(18655, true) until a match sets its own
	static constexpr uint64_t DEFAULT_SEED = 18655;

	void SetSeed(uint64_t newSeed) { gen.seed(newSeed); seed = newSeed; steps = 0; }
	// Moves `n` generator steps on without using them.
	void Skip(uint64_t n) { for (uint64_t i = 0; i < n; ++i) Next(); }

	// one generator step (CGlobalRNG::operator()())
	uint32_t Next() { ++steps; return gen.next(); }
	// [0, N): PCG32::bnext, which draws again while the result would be biased
	uint32_t NextInt(uint32_t N = 0xffffffffu);
	// [0, 1) in steps of 2^-24
	float NextFloat() { return float(NextInt(1u << 24)) / float(1u << 24); }
	// a point in the unit ball (three draws per try); y scaled by `y`
	Vec3 NextVector(float y = 1.0f);
	Vec3 NextVector2D() { return NextVector(0.0f); }

	// CSyncedLuaHandle::SyncedRandom: math.random(), math.random(u) in [1, u],
	// math.random(lower, upper)
	float LuaRandom() { return NextFloat(); }
	int LuaRandom(int u) { return 1 + int(NextInt(uint32_t(u))); }
	int LuaRandom(int lower, int upper);

	PCG32 gen;
	uint64_t seed = DEFAULT_SEED;
	uint64_t steps = 0;
};

// The wind a match begins with: what EnvResourceHandler::LoadWind draws while
// the match loads, after `skip` draws of the game's definition files and the
// shuffling of the unit and feature id pools (SetUnitIdPool's seed and skip).
Vec3 WindStartFromSeed(uint64_t seed, uint32_t skip, float minStrength, float maxStrength);

}  // namespace commandsim
