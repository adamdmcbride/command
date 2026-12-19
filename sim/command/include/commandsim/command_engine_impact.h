// Command native simulation core (GPL v2 or later).
#pragma once

#include <bit>
#include <cstdint>

namespace commandsim {

// Millisecond offset for one staggered removal in SimPlanet::removeAllEntities.
inline int CommandEngineImpactDelay(uint32_t& state, float spreadSeconds) {
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	const float fraction = std::bit_cast<float>(0x3f800000u | (state & 0x7fffffu)) - 1.0f;
	return int(fraction * spreadSeconds * 1000.0f);
}

} // namespace commandsim
