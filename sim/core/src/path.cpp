// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "barsim/path.h"

#include <algorithm>

namespace barsim {

void PathFinder::Init(const Map* map, const GameRules* rules) {
	map_ = map;
	rules_ = rules;
	const size_t squares = size_t(map->mapx) * size_t(map->mapy);
	blocked_.assign(squares, 0);
	blockedUnderWater_.assign(squares, 0);
	featureCrush_.assign(squares, NO_FEATURE);
	blockRevision_ = 0;
}

void PathFinder::BlockSquares(int sx, int sz, int xsize, int zsize, int delta, bool underWater) {
	for (int z = sz; z < sz + zsize; ++z) {
		for (int x = sx; x < sx + xsize; ++x) {
			if (!map_->SquareInMap(x, z)) continue;
			uint16_t& count = blocked_[size_t(x) + size_t(z) * map_->mapx];
			count = uint16_t(std::max(0, int(count) + delta));
			if (!underWater) continue;
			uint16_t& under = blockedUnderWater_[size_t(x) + size_t(z) * map_->mapx];
			under = uint16_t(std::max(0, int(under) + delta));
		}
	}
	++blockRevision_;
}

void PathFinder::SetFeatureCrush(int sx, int sz, float crushResistance) {
	if (!map_->SquareInMap(sx, sz)) return;
	float& cell = featureCrush_[size_t(sx) + size_t(sz) * map_->mapx];
	if (cell == crushResistance) return;
	cell = crushResistance;
	++blockRevision_;
}

bool PathFinder::StructureFree(const MoveDef& md, int sx, int sz) const {
	for (int z = sz - md.zsizeh; z <= sz + md.zsizeh; ++z) {
		for (int x = sx - md.xsizeh; x <= sx + md.xsizeh; ++x) {
			if (!map_->SquareInMap(x, z)) continue;
			const size_t i = size_t(x) + size_t(z) * map_->mapx;
			if (BlockCount(md, x, z) != 0) return false;
			if (featureCrush_[i] > md.crushStrength) return false;
		}
	}
	return true;
}

bool PathFinder::StructureRow(const MoveDef& md, int x1, int x2, int z, uint8_t bit, uint8_t* out) const {
	if (z < 0 || z >= map_->mapy) {
		std::fill(out, out + std::max(x2 - x1, 0), uint8_t(0));
		return false;
	}
	for (; x1 < x2 && x1 < 0; ++x1) *out++ = 0;
	const int end = std::min(x2, map_->mapx);
	const size_t row = size_t(z) * size_t(map_->mapx);
	const uint16_t* const all = blocked_.data() + row;
	const uint16_t* const under = blockedUnderWater_.data() + row;
	const float* const crush = featureCrush_.data() + row;
	const float strength = md.crushStrength;
	// (plain loops over the row, one per class, that the compiler vectorises;
	// whether any square is hit is a separate OR over what was written)
	const int n = std::max(end - x1, 0);
	const uint16_t* const a = all + x1;
	const uint16_t* const u = under + x1;
	const float* const c = crush + x1;
	if (md.isSubmarine) {
		for (int i = 0; i < n; ++i) out[i] = uint8_t(uint8_t((u[i] != 0) | (c[i] > strength)) * bit);
	} else if (md.followGround) {
		for (int i = 0; i < n; ++i) out[i] = uint8_t(uint8_t((a[i] != 0) | (c[i] > strength)) * bit);
	} else {
		for (int i = 0; i < n; ++i) out[i] = uint8_t(uint8_t((a[i] > u[i]) | (c[i] > strength)) * bit);
	}
	uint8_t any = 0;
	for (int i = 0; i < n; ++i) any |= out[i];
	out += n;
	x1 += n;
	for (; x1 < x2; ++x1) *out++ = 0;
	return any != 0;
}

// CMoveMath::SquareIsBlocked(moveDef, square) & BLOCK_STRUCTURE: one square, not
// the footprint; off the map counts as blocked (BLOCK_IMPASSABLE)
bool PathFinder::SquareStructureFree(const MoveDef& md, int sx, int sz) const {
	if (!map_->SquareInMap(sx, sz)) return false;
	if (BlockCount(md, sx, sz) != 0) return false;
	return featureCrush_[size_t(sx) + size_t(sz) * map_->mapx] <= md.crushStrength;
}

bool PathFinder::SquareOpen(const MoveDef& md, int sx, int sz) const {
	if (!map_->SquareInMap(sx, sz)) return false;
	// MoveDef::TestMoveSquareRange with centerOnly off: terrain and structures
	// are both tested under the whole footprint (a square off the map has a
	// speed modifier of 0). A tank's goal beside a slope it cannot climb is
	// therefore "not open", and CGroundMoveType::StartMoving widens the goal
	// by the footprint radius.
	for (int z = sz - md.zsizeh; z <= sz + md.zsizeh; ++z) {
		for (int x = sx - md.xsizeh; x <= sx + md.xsizeh; ++x) {
			if (SquareSpeedMod(md, *map_, *rules_, x, z) <= 0.0f) return false;
		}
	}
	return StructureFree(md, sx, sz);
}

}  // namespace barsim
