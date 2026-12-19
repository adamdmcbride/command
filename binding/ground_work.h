#pragma once
#include <cstdint>

namespace adaptive {
// Counts cover the root view's submitted meshes before clipping. A change
// only counts as applied once every participating ground has rebuilt its batch.
struct GroundDetail {
	int grass = 0;
	bool coarse_water = false;

	bool operator==(const GroundDetail &) const = default;
};

struct GroundWork {
	GroundDetail applied;
	int64_t grass_vertices = 0;
	int64_t wave_vertices = 0;
	bool culled_grass = false;
	bool mixed = false;

	bool has_grass() const { return grass_vertices || culled_grass; }
	bool matches(GroundDetail detail) const { return !mixed && applied == detail; }

	void include(const GroundWork &other) {
		mixed |= other.mixed;
		if (other.has_grass()) {
			mixed |= has_grass() && applied.grass != other.applied.grass;
			applied.grass = other.applied.grass;
			culled_grass |= other.culled_grass;
		}
		if (other.wave_vertices) {
			mixed |= wave_vertices && applied.coarse_water != other.applied.coarse_water;
			applied.coarse_water = other.applied.coarse_water;
		}
		grass_vertices += other.grass_vertices;
		wave_vertices += other.wave_vertices;
	}
};
} // namespace adaptive
