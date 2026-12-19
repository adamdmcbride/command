// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "commandsim/path.h"

#include <algorithm>

namespace commandsim {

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

}  // namespace commandsim
