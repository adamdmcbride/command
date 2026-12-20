#pragma once
#include <iterator>

namespace command::grass_tiles {
struct Tile {
	float share;
	int joints;
	bool extra = false;
};

// Extra batches are shorter prefixes of the same sorted mesh. Keep all
// existing LOD transitions, including the exact points where joints change.
inline constexpr Tile levels[] = {
	{ 1.f, 3 }, { .8f, 3, true }, { .6f, 3 }, { .46f, 3, true },
	{ .35f, 2 }, { .25f, 2, true }, { .18f, 2 }, { .12f, 2, true },
	{ .08f, 1 }, { .056f, 1, true }, { .04f, 1 }, { .028f, 1, true }
};
inline constexpr int count = std::size(levels);
inline constexpr int along = 46;

inline int select(float keep) {
	// One blade for make_tile's rounded-down count, one for arithmetic
	// differences between the CPU distance bound and the vertex shader.
	constexpr float guard = 2.f / (along * along);
	int i = 0;
	while (i + 1 < count && keep <= levels[i + 1].share - (levels[i + 1].extra ? guard : 0.f))
		++i;
	return i;
}
} // namespace command::grass_tiles
