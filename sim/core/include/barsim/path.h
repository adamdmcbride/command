// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The ground blocking map: which squares structures and features occupy
// (Recoil's CGroundBlockingObjectMap, reduced to what blocks a move class).
// The pathfinder that reads it is the QTPFS port in qtpfs_nodes, qtpfs_search
// and qtpfs_manager; the class keeps its old name.
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "barsim/defs.h"
#include "barsim/fmath.h"
#include "barsim/map.h"

namespace barsim {

// ---- lane M (SIM-MOVE, R-0277): complex submersibles ----
// A move class with MoveDef::IsComplexSubmersible (a submarine, or a ground
// class that may go deeper than it is tall, whose waterline is not the
// unit's: BAR's amphibious bots and tanks and its commanders) tests the
// objects on the blocking map with heights: a virtual collider stands at the
// height of each square, and an object in water above or below it does not
// block (CMoveMath::IsNonBlocking with height checks). Recoil does this in
// QTPFS::NodeLayer::Update, MoveDef::DoRawSearch and CGroundMoveType::UpdatePos.

// The objects on the blocking map, cell by cell, as the sim knows them.
struct BlockingObjectQuery {
	// RangeIsBlockedHashedMt's blockMap: an object's block bits, from the
	// first square of the query that met it until the collider moves.
	// (A flat list: it holds the few objects near one collider, is looked up
	// for every object on every square tested, and is emptied whenever the
	// collider changes height; a hash map's clear walks all its buckets.)
	class Cache {
	public:
		const uint8_t* Find(int ref) const {
			for (const auto& e : entries_) if (e.first == ref) return &e.second;
			return nullptr;
		}
		uint8_t Add(int ref, uint8_t bits) { entries_.emplace_back(ref, bits); return bits; }
		void clear() { entries_.clear(); }
	private:
		std::vector<std::pair<int, uint8_t>> entries_;
	};
	virtual ~BlockingObjectQuery() = default;
	// CMoveMath::RangeIsBlockedHashedMt over the squares [xmin, xmax] x
	// [zmin, zmax] (every second one), for a virtual collider of `md` whose
	// feet are at `colliderY`; BLOCK_* bits
	virtual int RangeIsBlockedWithHeights(const MoveDef& md, int xmin, int xmax, int zmin, int zmax, float colliderY, Cache& cache) const = 0;
	// Per square of [x1, x2) x [z1, z2), row by row: OBJECT_SQUARE where a
	// query could find anything (an object listed on the square, or a
	// structure count; a query over none answers BLOCK_NONE and touches no
	// object nor the cache), and the square's block bits for a collider out
	// of the water: what a query's object loop and count test give there when
	// no in-water height separation applies. Returns whether an object listed
	// on one of the squares is in water: if none is, a query's answer does
	// not depend on the collider's height and is the OR of these bits over
	// its squares (every second one).
	static constexpr uint8_t OBJECT_SQUARE = 0x80;
	virtual bool ObjectSquares(const MoveDef& md, int x1, int z1, int x2, int z2, uint8_t* out) const = 0;
};

// MoveTypes::CheckCollisionQuery's height and MoveDefs::CollisionQueryStateTrack:
// MoveDef::UpdateCheckCollisionQuery moves it to a square.
struct SubmersibleCollider {
	float y = 0.0f;
	float lastPosY = std::numeric_limits<float>::infinity();
	int lastWaterCollisions = -2;
	BlockingObjectQuery::Cache cache;
	// MoveDef::UpdateCheckCollisionQuery; a refresh (Recoil: a new tempNum)
	// empties the cache
	void MoveTo(const MoveDef& md, const Map& map, int x, int z) {
		const float mapHeight = map.maxHeight[size_t(z) * size_t(map.mapx) + size_t(x)];
		y = std::max(mapHeight, -md.waterline);
		const bool waterCollisions = ((mapHeight + md.height) < 0.0f || mapHeight < -md.waterline);
		if (waterCollisions || int(waterCollisions) != lastWaterCollisions) {
			if (mapHeight != lastPosY) {
				cache.clear();
				lastPosY = mapHeight;
			}
			lastWaterCollisions = int(waterCollisions);
		}
	}
};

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

	// How many static objects cover each square (row by row, mapx wide).
	const uint16_t* BlockCounts() const { return blocked_.data(); }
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

	// BlockCount > 0 || FeatureBlocks for the squares [x1, x2) of a row, as `bit` or
	// 0 in `out`; whether any is. Off the map nothing blocks.
	bool StructureRow(const MoveDef& md, int x1, int x2, int z, uint8_t bit, uint8_t* out) const;

	// Counts edits of the map.
	uint32_t BlockRevision() const { return blockRevision_; }

	// lane M: the sim's objects, for complex submersibles (nullptr: none, and
	// they go by the counts like every other move class)
	void SetObjectQuery(const BlockingObjectQuery* query) { objectQuery_ = query; }
	const BlockingObjectQuery* ObjectQuery() const { return objectQuery_; }
	// whether `md` tests objects with heights here
	bool HeightChecks(const MoveDef& md) const { return objectQuery_ != nullptr && md.IsComplexSubmersible(); }
	// whether any structure, or a feature `md` cannot crush, covers a square of
	// the rectangle [x1, x2) x [z1, z2)
	template <typename Rect>
	bool AnyObject(const MoveDef& md, const Rect& r) const {
		const int x1 = std::max(r.x1, 0), x2 = std::min(r.x2, map_->mapx);
		const float strength = md.crushStrength;
		for (int z = std::max(r.z1, 0); z < std::min(r.z2, map_->mapy); ++z) {
			// (a row at a time, without a branch per square: vectorised)
			const size_t row = size_t(z) * size_t(map_->mapx);
			const uint16_t* const counts = blocked_.data() + row;
			const float* const crush = featureCrush_.data() + row;
			unsigned hit = 0;
			for (int x = x1; x < x2; ++x) hit |= unsigned(counts[x] != 0) | unsigned(crush[x] > strength);
			if (hit != 0) return true;
		}
		return false;
	}

private:
	const BlockingObjectQuery* objectQuery_ = nullptr;
	const Map* map_ = nullptr;
	const GameRules* rules_ = nullptr;
	std::vector<uint16_t> blocked_;           // per square, structure count
	std::vector<uint16_t> blockedUnderWater_; // of those, the ones wholly under water
	std::vector<float> featureCrush_;         // per square, see SetFeatureCrush
	uint32_t blockRevision_ = 0;
};

}  // namespace barsim
