// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The ground blocking map: which squares structures and features occupy
// (Recoil's CGroundBlockingObjectMap, reduced to what blocks a move class).
// The pathfinder that reads it is the QTPFS port in qtpfs_nodes, qtpfs_search
// and qtpfs_manager; the class keeps its old name.
#pragma once

#include <cstdint>
#include <vector>

#include "commandsim/defs.h"
#include "commandsim/fmath.h"
#include "commandsim/map.h"

namespace commandsim {

class PathFinder {
public:
	void Init(const Map* map, const GameRules* rules);

	// Marks or clears the squares a static object occupies. `sx, sz` is the
	// top-left square of its footprint.
	// `underWater`: the whole object is (a submarine is stopped by nothing
	// else, what floats only by the others; CMoveMath::IsNonBlocking).
	void BlockSquares(int sx, int sz, int xsize, int zsize, int delta, bool underWater = false);
	void BlockSquare(int x, int z, int delta, bool underWater = false) { BlockSquares(x, z, 1, 1, delta, underWater); }

	// True when a unit of this move class may stand with its center on the
	// square: terrain passable there and no structure under its footprint.
	bool SquareOpen(const MoveDef& md, int sx, int sz) const;
	bool StructureFree(const MoveDef& md, int sx, int sz) const;
	bool SquareStructureFree(const MoveDef& md, int sx, int sz) const;

	// Features on the blocking map. A square holds the highest crush
	// resistance among the features covering it (NO_FEATURE when there is
	// none); a move class is blocked there when it cannot crush that.
	static constexpr float NO_FEATURE = -1.0f;
	void SetFeatureCrush(int sx, int sz, float crushResistance);
	float FeatureCrush(int sx, int sz) const {
		return map_->SquareInMap(sx, sz) ? featureCrush_[size_t(sx) + size_t(sz) * size_t(map_->mapx)] : NO_FEATURE;
	}
	bool FeatureBlocks(const MoveDef& md, int sx, int sz) const { return FeatureCrush(sx, sz) > md.crushStrength; }

	// How many static objects cover a square (0 off the map).
	int BlockCount(int sx, int sz) const {
		return map_->SquareInMap(sx, sz) ? int(blocked_[size_t(sx) + size_t(sz) * size_t(map_->mapx)]) : 0;
	}

	// How many of them block this move class (CMoveMath::IsNonBlocking
	// without heights).
	int BlockCount(const MoveDef& md, int sx, int sz) const {
		if (!map_->SquareInMap(sx, sz)) return 0;
		const size_t i = size_t(sx) + size_t(sz) * size_t(map_->mapx);
		if (md.isSubmarine) return int(blockedUnderWater_[i]);
		if (md.followGround) return int(blocked_[i]);
		return int(blocked_[i]) - int(blockedUnderWater_[i]);
	}

	// Counts edits of the map.
	uint32_t BlockRevision() const { return blockRevision_; }

private:
	const Map* map_ = nullptr;
	const GameRules* rules_ = nullptr;
	std::vector<uint16_t> blocked_;           // per square, structure count
	std::vector<uint16_t> blockedUnderWater_; // of those, the ones wholly under water
	std::vector<float> featureCrush_;         // per square, see SetFeatureCrush
	uint32_t blockRevision_ = 0;
};

}  // namespace commandsim
