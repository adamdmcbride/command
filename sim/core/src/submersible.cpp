// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Complex submersibles (MoveDef::IsComplexSubmersible, see barsim/path.h):
// the objects on the blocking map tested with heights, for QTPFS's
// NodeLayer::Update, MoveDef::DoRawSearch and CGroundMoveType::UpdatePos.
// CMoveMath::RangeIsBlockedHashedMt, ObjectBlockType and IsNonBlocking
// (Sim/MoveTypes/MoveMath/MoveMath.cpp) for a virtual collider
// (MoveTypes::CheckCollisionQuery) at a square's height. Lane M of R-0277.
//
// The cells (blockingCells_) hold structures and features in the order they
// went on the map, as CGroundBlockingObjectMap's do. Mobile units are not in
// them: a push-resistant one standing still (BlockSelf) is taken from the
// counts and blocks without a height test, and the others are never
// BLOCK_STRUCTURE (NodeLayer::Update and the tests here use no other bit).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// CMoveMath::ObjectBlockType, with IsNonBlocking's height checks: in water
// at clearly different depths, neither blocks the other
uint8_t Sim::ObjectQuerySource::ObjectBlockType(const MoveDef& md, int ref, bool colliderInWater, float colliderY) const {
	const Sim& s = *sim;
	const Map& map = s.map_;
	const float colliderHeight = md.height;
	auto separated = [&](bool collideeInWater, float collideeY, float collideeHeight) {
		if (!(colliderInWater && collideeInWater)) return false;
		if ((colliderY + colliderHeight) < collideeY) return true;
		if ((collideeY + collideeHeight) < colliderY) return true;
		return false;
	};
	if (ref < RECOIL_MAX_UNITS) {
		const Unit* u = s.GetUnit(ref);
		if (u == nullptr || !u->solidObjects || !u->blocksAsStructure) return uint8_t(qtpfs::BLOCK_NONE);
		const Vec3& p = u->pos;
		if (p.x < 0.0f || p.x > map.MaxX() || p.z < 0.0f || p.z > map.MaxZ()) return uint8_t(qtpfs::BLOCK_NONE);
		const float h = (u->moveDef != nullptr) ? u->moveDef->height : Fabs(u->def->height);
		if (separated(u->inWater, p.y, h)) return uint8_t(qtpfs::BLOCK_NONE);
		// (an immobile unit: CrushResistant, and no structure is crushable)
		return uint8_t(qtpfs::BLOCK_STRUCTURE);
	}
	const Feature* f = s.GetFeature(ref - RECOIL_MAX_UNITS);
	if (f == nullptr || !f->collidable || !f->blocking) return uint8_t(qtpfs::BLOCK_NONE);
	const Vec3& p = f->pos;
	if (p.x < 0.0f || p.x > map.MaxX() || p.z < 0.0f || p.z > map.MaxZ()) return uint8_t(qtpfs::BLOCK_NONE);
	if (separated(f->inWater, p.y, Fabs(f->height))) return uint8_t(qtpfs::BLOCK_NONE);
	return uint8_t(s.FeatureCrushResistant(md, *f) ? qtpfs::BLOCK_STRUCTURE : qtpfs::BLOCK_NONE);
}

int Sim::ObjectQuerySource::RangeIsBlockedWithHeights(const MoveDef& md, int xmin, int xmax, int zmin, int zmax, float colliderY,
                                                      BlockingObjectQuery::Cache& cache) const {
	const Sim& s = *sim;
	const Map& map = s.map_;
	// the virtual collider is in water below the surface (UpdateCheckCollisionQuery)
	const bool colliderInWater = (colliderY < 0.0f);

	int ret = qtpfs::BLOCK_NONE;

	// footprints are point-symmetric around <xSquare, zSquare>
	for (int z = zmin; z <= zmax; z += 2/*FOOTPRINT_ZSTEP*/) {
		for (int x = xmin; x <= xmax; x += 2/*FOOTPRINT_XSTEP*/) {
			if (!map.SquareInMap(x, z)) continue;
			const int square = z * map.mapx + x;
			int immobile = 0;
			const auto cell = s.blockingCellUsed_[size_t(square)] != 0 ? s.blockingCells_.find(square) : s.blockingCells_.end();
			if (cell != s.blockingCells_.end()) {
				for (const int ref : cell->second) {
					if (ref < RECOIL_MAX_UNITS) ++immobile;
					const uint8_t* known = cache.Find(ref);
					ret |= (known != nullptr) ? *known : cache.Add(ref, ObjectBlockType(md, ref, colliderInWater, colliderY));
					if ((ret & qtpfs::BLOCK_STRUCTURE) != 0) return ret;
				}
			}
			// a push-resistant mobile unit standing still on the square
			if (s.path_.BlockCount(x, z) > immobile) return ret | qtpfs::BLOCK_STRUCTURE;
		}
	}

	return ret;
}

bool Sim::ObjectQuerySource::ObjectSquares(const MoveDef& md, int x1, int z1, int x2, int z2, uint8_t* out) const {
	const Sim& s = *sim;
	const Map& map = s.map_;
	bool anyInWater = false;
	const int width = x2 - x1;
	std::fill(out, out + size_t(std::max(width, 0)) * size_t(std::max(z2 - z1, 0)), uint8_t(0));
	// (only the squares on the map; the others stay 0)
	const int cx1 = std::max(x1, 0), cx2 = std::min(x2, map.mapx);
	if (cx1 >= cx2) return false;
	const uint16_t* counts = s.path_.BlockCounts();
	// (a structure covers many squares in a row: the last one's bits again)
	int lastRef = -1;
	uint8_t lastBits = 0;
	for (int z = std::max(z1, 0); z < std::min(z2, map.mapy); ++z) {
		const size_t rowStart = size_t(z) * size_t(map.mapx);
		uint8_t* row = out + size_t(z - z1) * size_t(width);
		// (branch-free, so that the compiler vectorises it)
		const uint16_t* const rowCounts = counts + rowStart;
		for (int x = cx1; x < cx2; ++x) row[x - x1] = uint8_t(uint8_t(rowCounts[x] != 0) * uint8_t(OBJECT_SQUARE | qtpfs::BLOCK_STRUCTURE));
		// the row's cells, in square order (one search, and none for a row
		// without any)
		const uint8_t* used = s.blockingCellUsed_.data() + rowStart;
		unsigned anyUsed = 0;
		for (int x = cx1; x < cx2; ++x) anyUsed |= used[x];
		if (anyUsed == 0) continue;
		const int rowEnd = int(rowStart) + cx2;
		for (auto cell = s.blockingCells_.lower_bound(int(rowStart) + cx1); cell != s.blockingCells_.end() && cell->first < rowEnd; ++cell) {
			const int x = cell->first - int(rowStart);
			uint8_t bits = 0;
			int immobile = 0;
			for (const int ref : cell->second) {
				if (ref < RECOIL_MAX_UNITS) ++immobile;
				if (ref != lastRef) {
					if (ref < RECOIL_MAX_UNITS) {
						const Unit* u = s.GetUnit(ref);
						anyInWater = anyInWater || (u != nullptr && u->inWater);
					} else {
						const Feature* f = s.GetFeature(ref - RECOIL_MAX_UNITS);
						anyInWater = anyInWater || (f != nullptr && f->inWater);
					}
					lastRef = ref;
					lastBits = ObjectBlockType(md, ref, false, 0.0f);
				}
				bits |= lastBits;
			}
			if (int(counts[rowStart + size_t(x)]) > immobile) bits |= uint8_t(qtpfs::BLOCK_STRUCTURE);
			row[x - x1] = uint8_t(OBJECT_SQUARE | bits);
		}
	}
	return anyInWater;
}

}  // namespace barsim
