// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A pair of resource amounts (Recoil's SResourcePack) and a combined
// use-and-add request (SResourceOrder). The arithmetic is component by
// component in Recoil's order, metal first; resource totals are sums of these
// floats, so the order is part of the result.
#pragma once

#include <cstddef>

namespace commandsim {

struct SResourcePack {
	static constexpr int MAX_RESOURCES = 2;

	float metal = 0.0f;
	float energy = 0.0f;

	constexpr SResourcePack() = default;
	constexpr SResourcePack(float value) : metal(value), energy(value) {}
	constexpr SResourcePack(float m, float e) : metal(m), energy(e) {}

	float& operator[](size_t i) { return i == 0 ? metal : energy; }
	const float& operator[](size_t i) const { return i == 0 ? metal : energy; }

	bool empty() const { return metal == 0.0f && energy == 0.0f; }

	SResourcePack& cap_at(const SResourcePack& cap) {
		metal = (cap.metal < metal) ? cap.metal : metal;       // std::min(res, cap)
		energy = (cap.energy < energy) ? cap.energy : energy;
		return *this;
	}

	bool operator<=(const SResourcePack& o) const { return !(metal > o.metal) && !(energy > o.energy); }
	bool operator>=(const SResourcePack& o) const { return !(metal < o.metal) && !(energy < o.energy); }

	SResourcePack operator+(const SResourcePack& o) const { return {metal + o.metal, energy + o.energy}; }
	SResourcePack& operator+=(const SResourcePack& o) { metal += o.metal; energy += o.energy; return *this; }
	SResourcePack& operator-=(const SResourcePack& o) { metal -= o.metal; energy -= o.energy; return *this; }
	SResourcePack& operator*=(const SResourcePack& o) { metal *= o.metal; energy *= o.energy; return *this; }
	SResourcePack& operator*=(float scale) { metal *= scale; energy *= scale; return *this; }
};

inline SResourcePack operator*(SResourcePack pack, float scale) { return pack *= scale; }
inline SResourcePack operator*(SResourcePack lhs, const SResourcePack& rhs) { return lhs *= rhs; }

struct SResourceOrder {
	SResourcePack use;
	SResourcePack add;

	bool quantum = false;              // all or nothing: never scale the order down to what is available
	bool overflow = false;             // allow adding beyond storage (only matters with quantum)
	bool separate = false;             // scale metal and energy independently
	bool useIncomeMultiplier = true;
};

}  // namespace commandsim
