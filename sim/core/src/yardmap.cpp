// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What stands where on the blocking map: Recoil's CGroundBlockingObjectMap
// (AddGroundBlockingObject, RemoveGroundBlockingObject, GroundBlocked, Open /
// CloseBlockingYard), CSolidObject::GetGroundBlockingMaskAtPos and
// GetMapPosStatic, UnitDef::CreateYardMap and YardmapStatusEffectsMap.
//
// A structure with a yardmap blocks only the squares its yardmap says, turned
// by its build facing. The pathfinder reads the per-square structure count in
// PathFinder; which object is on a square (build placement asks) is kept here
// per square, in the order the objects were put there. Mobile units are not
// stored: Recoil refreshes theirs before every build test, so they count as
// standing on the squares under their footprint at that moment.
#include "barsim/sim.h"

#include <algorithm>
#include <cctype>

namespace barsim {

// UnitDef::CreateYardMap
std::vector<uint8_t> CreateYardMap(const std::string& yardMapStr, int xsize, int zsize) {
	std::vector<uint8_t> yardmap;
	// if a unit is immobile but does *not* have a yardmap
	// defined, assume it is not supposed to be a building
	if (yardMapStr.empty() || xsize <= 0 || zsize <= 0) return yardmap;

	const bool highResMap = (std::tolower(static_cast<unsigned char>(yardMapStr[0])) == 'h');

	// determine number of characters to parse from str
	const unsigned int hxSize = unsigned(xsize) >> (1 - int(highResMap));
	const unsigned int hzSize = unsigned(zsize) >> (1 - int(highResMap));
	const unsigned int ymSize = hxSize * hzSize;

	// if high-res yardmap, start reading at second character
	unsigned int ymReadIdx = highResMap ? 1 : 0;
	unsigned int ymCopyIdx = 0;

	if (ymSize > 256u * 256u) return yardmap;

	std::vector<uint8_t> defYardMap(std::max(ymSize, 1u), YARDMAP_BLOCKED);
	yardmap.resize(size_t(xsize) * size_t(zsize));

	// read the yardmap from the LuaDef string
	while (ymReadIdx < yardMapStr.size()) {
		const char c = char(std::tolower(static_cast<unsigned char>(yardMapStr[ymReadIdx++])));

		if (std::isspace(static_cast<unsigned char>(c))) continue;
		// continue rather than break s.t. the excess-count can be shown
		if ((ymCopyIdx++) >= ymSize) continue;

		switch (c) {
			case 'g': { defYardMap[ymCopyIdx - 1] = YARDMAP_GEO;          } break;
			case 'j': { defYardMap[ymCopyIdx - 1] = YARDMAP_GEOSTACKABLE; } break;
			case 'y': { defYardMap[ymCopyIdx - 1] = YARDMAP_OPEN;         } break;
			case 's': { defYardMap[ymCopyIdx - 1] = YARDMAP_STACKABLE;    } break;
			case 'c': { defYardMap[ymCopyIdx - 1] = YARDMAP_YARD;         } break;
			case 'i': { defYardMap[ymCopyIdx - 1] = YARDMAP_YARDINV;      } break;
			case 'b': { defYardMap[ymCopyIdx - 1] = YARDMAP_BUILDONLY;    } break;
			case 'u': { defYardMap[ymCopyIdx - 1] = YARDMAP_UNBUILDABLE;  } break;
			case 'e': { defYardMap[ymCopyIdx - 1] = YARDMAP_EXITONLY;     } break;
			case 'w':
			case 'x':
			case 'f':
			case 'o': { defYardMap[ymCopyIdx - 1] = YARDMAP_BLOCKED;      } break;
			default : {                                                   } break;
		}
	}

	// write the final yardmap at blocking-map resolution
	// (in case of a high-res map this becomes a 1:1 copy,
	// otherwise the given yardmap will be upsampled 2:1)
	for (unsigned int bmz = 0; bmz < unsigned(zsize); bmz++) {
		for (unsigned int bmx = 0; bmx < unsigned(xsize); bmx++) {
			const unsigned int ymx = bmx >> (1 - int(highResMap));
			const unsigned int ymz = bmz >> (1 - int(highResMap));

			yardmap[bmx + bmz * unsigned(xsize)] = (ymSize > 0) ? defYardMap[ymx + ymz * hxSize] : uint8_t(YARDMAP_BLOCKED);
		}
	}
	return yardmap;
}

namespace {

// CBuilding::PreInit: only buildings (and factories, which are buildings)
// carry their definition's yardmap as a block map
const std::vector<uint8_t>* GetBlockMap(const Unit& u) {
	if (u.moveDef != nullptr) return nullptr;
	if (!(u.def->isBuilding || u.def->isFactory)) return nullptr;
	if (u.def->yardmapCells.empty()) return nullptr;
	return &u.def->yardmapCells;
}

}  // namespace

// CSolidObject::GetMapPosStatic: the position is truncated, not rounded
void Sim::GetMapPosStatic(const Vec3& position, int xsize, int zsize, int& mx, int& mz) const {
	mx = (ToInt(position.x) / SQUARE_SIZE) - (xsize / 2);
	mz = (ToInt(position.z) / SQUARE_SIZE) - (zsize / 2);
	mx = std::clamp(mx, 0, std::max(0, map_.mapx - xsize));
	mz = std::clamp(mz, 0, std::max(0, map_.mapy - zsize));
}

// CSolidObject::GetGroundBlockingMaskAtPos, for the square (sqx, sqz)
uint8_t Sim::GetGroundBlockingMaskAtPos(const Unit& u, int sqx, int sqz) const {
	const std::vector<uint8_t>* blockMap = GetBlockMap(u);
	if (blockMap == nullptr) return YARDMAP_OPEN;

	const int footprintX = u.def->xsize, footprintZ = u.def->zsize;
	const int hFootprintX = footprintX >> 1, hFootprintZ = footprintZ >> 1;
	const int hSizeX = u.xsize >> 1, hSizeZ = u.zsize >> 1;

	const int diffX = sqx - (u.blockSx + hSizeX);
	const int diffZ = sqz - (u.blockSz + hSizeZ);

	static constexpr int rotationDirs[5][2] = {{0, 1}, {1, 0}, {0, -1}, {-1, 0}, {0, 1}};
	const int* front = rotationDirs[u.buildFacing];
	const int* right = rotationDirs[u.buildFacing + 1];

	// corrections needed because the rotation is off centre.
	static constexpr int rotationCorrections[4][2] = {{0, 0}, {-1, 0}, {-1, -1}, {0, -1}};
	const int* adjust = rotationCorrections[u.buildFacing];

	// Translate from map-space to yardmap-space
	// negative result overflows to super high number
	const uint32_t by = uint32_t((front[0] * diffX) + (front[1] * diffZ) + hFootprintZ + adjust[1]);
	const uint32_t bx = uint32_t((right[0] * diffX) + (right[1] * diffZ) + hFootprintX + adjust[0]);

	if ((bx >= uint32_t(footprintX)) || (by >= uint32_t(footprintZ))) return YARDMAP_OPEN;

	// read from blockmap
	return (*blockMap)[bx + by * uint32_t(footprintX)];
}

void Sim::CellInsertUnique(int sqr, int ref) {
	std::vector<int>& cell = blockingCells_[sqr];
	if (std::find(cell.begin(), cell.end(), ref) == cell.end()) cell.push_back(ref);
	blockingCellUsed_[size_t(sqr)] = 1;
}

void Sim::CellErase(int sqr, int ref) {
	const auto it = blockingCells_.find(sqr);
	if (it == blockingCells_.end()) return;
	std::vector<int>& cell = it->second;
	const auto pos = std::find(cell.begin(), cell.end(), ref);
	if (pos != cell.end()) cell.erase(pos);
	if (cell.empty()) {
		blockingCells_.erase(it);
		blockingCellUsed_[size_t(sqr)] = 0;
	}
}

// CGroundBlockingObjectMap::AddGroundBlockingObject (both forms). The unit's
// map position must already be in blockSx / blockSz.
void Sim::AddGroundBlockingObject(Unit& u, uint8_t mask) {
	const int xminSqr = u.blockSx, xmaxSqr = u.blockSx + u.xsize;
	const int zminSqr = u.blockSz, zmaxSqr = u.blockSz + u.zsize;
	const bool hasBlockMap = (GetBlockMap(u) != nullptr);

	u.blocksAsStructure = true;
	u.blockMask = mask;
	if (!u.IsMobile()) u.groundBlockPos = u.pos;   // CSolidObject::SetMapPos

	for (int z = zminSqr; z < zmaxSqr; z++) {
		for (int x = xminSqr; x < xmaxSqr; x++) {
			if (!map_.SquareInMap(x, z)) continue;
			if (hasBlockMap) {
				// if object has a yardmap, add it to map selectively
				// (checking the specific state of each yardmap cell)
				const uint8_t yardmapState = GetGroundBlockingMaskAtPos(u, x, z);
				uint8_t& status = yardmapStatus_[size_t(x) + size_t(z) * size_t(map_.mapx)];

				// Add Exit-only zone
				if (yardmapState & YARDMAP_EXITONLY) {
					status |= (YM_EXIT_ONLY | YM_BLOCK_BUILDING);
					pathLayers_.SetExitOnlySquare(x, z, true);
					continue;
				}
				if (yardmapState & YARDMAP_UNBUILDABLE) {
					status |= YM_BLOCK_BUILDING;
					continue;
				}

				if ((yardmapState & mask) == 0) continue;
			}

			path_.BlockSquare(x, z, +1, u.blockedUnderWater);
			if (u.moveDef == nullptr) CellInsertUnique(z * map_.mapx + x, u.id);
		}
	}

	// (only immobile objects change the pathfinder's map)
	if (u.moveDef != nullptr) return;

	pathLayers_.TerrainChange(xminSqr, zminSqr, xmaxSqr, zmaxSqr);
}

// CGroundBlockingObjectMap::RemoveGroundBlockingObject
void Sim::RemoveGroundBlockingObject(Unit& u) {
	const int bx = u.blockSx, bz = u.blockSz;
	const int sx = u.xsize, sz = u.zsize;
	const bool hasBlockMap = (GetBlockMap(u) != nullptr);

	u.blocksAsStructure = false;

	for (int z = bz; z < bz + sz; ++z) {
		for (int x = bx; x < bx + sx; ++x) {
			if (!map_.SquareInMap(x, z)) continue;
			if (hasBlockMap) {
				const uint8_t yardmapState = GetGroundBlockingMaskAtPos(u, x, z);
				uint8_t& status = yardmapStatus_[size_t(x) + size_t(z) * size_t(map_.mapx)];

				// Remove Exit-only zone
				if (yardmapState & YARDMAP_EXITONLY) {
					status &= uint8_t(~(YM_EXIT_ONLY | YM_BLOCK_BUILDING));
					pathLayers_.SetExitOnlySquare(x, z, false);
					continue;
				}
				if (yardmapState & YARDMAP_UNBUILDABLE) {
					status &= uint8_t(~YM_BLOCK_BUILDING);
					continue;
				}
				if (yardmapState & (YARDMAP_YARD | YARDMAP_YARDINV)) {
					status &= uint8_t(~YM_BLOCK_BUILDING);
					// may need to be removed from ground map
				}

				// the count per square needs exactly the squares that were added
				if ((yardmapState & u.blockMask) == 0) continue;
			}

			path_.BlockSquare(x, z, -1, u.blockedUnderWater);
			if (u.moveDef == nullptr) CellErase(z * map_.mapx + x, u.id);
		}
	}

	if (u.moveDef != nullptr) return;

	pathLayers_.TerrainChange(bx, bz, bx + sx, bz + sz);
}

// CSolidObject::Block / UnBlock for units: structures, and push-resistant
// mobile units while they stand still.
void Sim::BlockStructure(Unit& u, int delta) {
	if (delta > 0) {
		// (CSolidObject::Block: nothing that units cannot collide with)
		if (!u.solidObjects) return;
		if (u.blocksAsStructure) {
			// a structure the ground has moved since (a crater, a levelled site)
			// is taken off and put back; the pathfinder hears of both
			if (u.IsMobile() || u.groundBlockPos.Equals(u.pos)) return;
			RemoveGroundBlockingObject(u);
			GetMapPosStatic(u.pos, u.xsize, u.zsize, u.blockSx, u.blockSz);
			AddGroundBlockingObject(u, uint8_t(YARDMAP_BLOCKED));
			return;
		}
		// top-left footprint square, clamped so the footprint stays on the map
		GetMapPosStatic(u.pos, u.xsize, u.zsize, u.blockSx, u.blockSz);
		// (CSolidObject::IsUnderWater goes by the midpoint, which the sim has
		// not worked out yet when a structure is placed: half its height up)
		u.blockedUnderWater = !u.def->floatOnWater && ((u.pos.y + u.def->height * 0.5f + u.radius) < 0.0f);
		AddGroundBlockingObject(u, (u.yardOpen && u.def->isFactory) ? uint8_t(YARDMAP_YARDFREE) : uint8_t(YARDMAP_BLOCKED));
	} else {
		if (!u.blocksAsStructure) return;
		// clear the squares that were marked, wherever the unit is by now
		RemoveGroundBlockingObject(u);
	}
}

// Opens up a yard in a blocked area. When a factory opens up, for example.
bool Sim::OpenBlockingYard(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->blocksAsStructure) return false;
	RemoveGroundBlockingObject(*u);
	AddGroundBlockingObject(*u, YARDMAP_YARDFREE);
	u->yardOpen = true;
	// (a script's GET YARD_OPEN reads the unit's yardOpen)
	if (CUnitScript* script = scripts_.GetScript(unitId)) script->SetYardOpen(true);
	return true;
}

// Closes a yard, blocking the area. When a factory closes, for example.
bool Sim::CloseBlockingYard(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->blocksAsStructure) return false;
	RemoveGroundBlockingObject(*u);
	AddGroundBlockingObject(*u, YARDMAP_YARDBLOCKED);
	u->yardOpen = false;
	if (CUnitScript* script = scripts_.GetScript(unitId)) script->SetYardOpen(false);
	return true;
}

uint8_t Sim::YardmapStatus(int sx, int sz) const {
	if (!map_.SquareInMap(sx, sz) || yardmapStatus_.empty()) return 0;
	return yardmapStatus_[size_t(sx) + size_t(sz) * size_t(map_.mapx)];
}

// A mobile unit stands on the squares under its footprint (AMoveType::
// UpdateGroundBlockMap -> CSolidObject::Block with the unit's own xsize).
bool Sim::MobileUnitCoversSquare(const Unit& u, int sx, int sz) const {
	if (!u.IsMobile() || !u.def->collidable) return false;
	// off the map: what a transport carries, an aircraft in the air, a unit
	// above the ground or one Spring.SetUnitBlocking took off it
	if (!u.groundBlocking) return false;
	int mx, mz;
	GetMapPosStatic(u.pos, u.xsize, u.zsize, mx, mz);
	return (sx >= mx && sx < mx + u.xsize && sz >= mz && sz < mz + u.zsize);
}

// CGroundBlockingObjectMap::GroundBlocked(x, z): the first object in the
// square's cell. Structures and features come in the order they were put on
// the map; mobile units, which Recoil re-adds whenever they have moved, after
// them. `all`, when given, receives every object of the cell in that order.
int Sim::GroundBlockedObject(int sx, int sz, int ignoreUnit, std::vector<int>* all) const {
	if (all != nullptr) all->clear();
	if (!map_.SquareInMap(sx, sz)) return -1;

	int first = -1;
	const auto it = blockingCells_.find(sz * map_.mapx + sx);
	if (it != blockingCells_.end()) {
		for (const int ref : it->second) {
			if (ref == ignoreUnit) continue;
			if (first < 0) first = ref;
			if (all == nullptr) return first;
			all->push_back(ref);
		}
	}

	// mobile units whose footprint covers the square: they are within half a
	// footprint of it, and every unit is in the quads its radius touches
	const float reach = float((defs_.largestFootprintSizeH + 2) * SQUARE_SIZE);
	const float qs = float(quadSize_);
	const float cx = float(sx * SQUARE_SIZE), cz = float(sz * SQUARE_SIZE);
	const int minX = std::clamp(ToInt((cx - reach) / qs), 0, numQuadsX_ - 1);
	const int minZ = std::clamp(ToInt((cz - reach) / qs), 0, numQuadsZ_ - 1);
	const int maxX = std::clamp(ToInt((cx + reach) / qs), 0, numQuadsX_ - 1);
	const int maxZ = std::clamp(ToInt((cz + reach) / qs), 0, numQuadsZ_ - 1);
	int bestMobile = -1;
	for (int qz = minZ; qz <= maxZ; ++qz) {
		for (int qx = minX; qx <= maxX; ++qx) {
			for (const int id : quadUnits_[size_t(qz * numQuadsX_ + qx)]) {
				if (id == ignoreUnit) continue;
				const Unit& o = units_[size_t(id)];
				if (!MobileUnitCoversSquare(o, sx, sz)) continue;
				if (all != nullptr) {
					if (std::find(all->begin(), all->end(), id) == all->end()) all->push_back(id);
				}
				// several: the lowest id, so the answer does not depend on quad order
				if (bestMobile < 0 || id < bestMobile) bestMobile = id;
			}
		}
	}
	if (first < 0) first = bestMobile;
	return first;
}

// CGroundBlockingObjectMap::ObjectInCell
bool Sim::ObjectInCell(int sx, int sz, int ref) const {
	if (!map_.SquareInMap(sx, sz)) return false;
	const auto it = blockingCells_.find(sz * map_.mapx + sx);
	if (it == blockingCells_.end()) return false;
	for (const int r : it->second) if (r == ref) return true;
	return false;
}

int Sim::GroundBlocked(int sx, int sz) const {
	return GroundBlockedObject(sx, sz, -1, nullptr);
}

}  // namespace barsim
