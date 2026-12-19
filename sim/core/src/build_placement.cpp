// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Where something may be built: Recoil's CGameHelper::Pos2BuildPos,
// GetBuildHeight, TestUnitBuildSquare, TestBuildSquare, CheckTerrainConstraints,
// TestBlockSquareForBuildOnly, GetYardMapIndex, BuggerOffRectangle and
// GetClosestFriendlyUnit.
//
// Not ported: line of sight (every unit and feature counts as seen, where
// Recoil lets a builder's own ally team overlook what it cannot see), the
// building mask map (BAR sets none), and the test whether a buildee with a
// move class would be blocked by what stands there (mobile units are built by
// factories).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {

// CGameHelper::GetYardMapIndex
int GetYardMapIndex(int buildFacing, int yardPosX, int yardPosZ, int x1, int x2, int z1, int z2) {
	int yardX = yardPosX - x1;
	int yardZ = yardPosZ - z1;
	int yardXR = x2 - x1;
	int yardZR = z2 - z1;

	switch (buildFacing) {
		default: {
			// FACING_SOUTH don't need to do any remapping
		} break;

		case 2: {   // FACING_NORTH
			yardX = yardXR - yardX - 1; //mirror yardX
			yardZ = yardZR - yardZ - 1; //mirror yardZ
		} break;

		case 1: {   // FACING_EAST
			yardZ = yardZR - yardZ - 1; //mirror yardZ
			std::swap(yardX , yardZ );  //swap yard{X,Z}
			std::swap(yardXR, yardZR);  //swap yard{XR,ZR}
		} break;

		case 3: {   // FACING_WEST
			yardX = yardXR - yardX - 1; //mirror yardX
			std::swap(yardX , yardZ );  //swap yard{X,Z}
			std::swap(yardXR, yardZR);  //swap yard{XR,ZR}
		} break;
	}

	return yardX + yardXR * yardZ;
}

}  // namespace

// QueuedBuildOverlap::Test (3929fd229, 2026.11.06): whether a proposed build
// overlaps an earlier queued one (OVERLAP), inside the cancellation rectangle
// too (CANCEL), or neither. With the mod rule useYardmapsForQueuedBuildOverlap
// only the cells the two yardmaps block count; else (or without a yardmap) the
// whole footprints.
Sim::QueuedOverlap Sim::QueuedBuildOverlapTest(const BuildInfo& earlier, const BuildInfo& proposed) const {
	if (earlier.def == nullptr || proposed.def == nullptr) return QueuedOverlap::None;

	const int ex = earlier.GetXSize(), ez = earlier.GetZSize();
	const int px = proposed.GetXSize(), pz = proposed.GetZSize();
	const int eMinX = int(earlier.pos.x / float(SQUARE_SIZE)) - (ex >> 1), eMinZ = int(earlier.pos.z / float(SQUARE_SIZE)) - (ez >> 1);
	const int pMinX = int(proposed.pos.x / float(SQUARE_SIZE)) - (px >> 1), pMinZ = int(proposed.pos.z / float(SQUARE_SIZE)) - (pz >> 1);
	const int eMaxX = eMinX + ex, eMaxZ = eMinZ + ez, pMaxX = pMinX + px, pMaxZ = pMinZ + pz;
	const int oMinX = std::max(eMinX, pMinX), oMinZ = std::max(eMinZ, pMinZ);
	const int oMaxX = std::min(eMaxX, pMaxX), oMaxZ = std::min(eMaxZ, pMaxZ);
	if (!(oMinX < oMaxX && oMinZ < oMaxZ)) return QueuedOverlap::None;

	// QueuedBuildOverlap::IsInsideCancellationRectangle
	const bool inside = Fabs(earlier.pos.x - proposed.pos.x) * 2 <= float(std::max(ex, px) * SQUARE_SIZE)
	                 && Fabs(earlier.pos.z - proposed.pos.z) * 2 <= float(std::max(ez, pz) * SQUARE_SIZE);
	const QueuedOverlap overlap = inside ? QueuedOverlap::Cancel : QueuedOverlap::Overlap;

	const std::vector<uint8_t>& eYard = earlier.def->yardmapCells;
	const std::vector<uint8_t>& pYard = proposed.def->yardmapCells;
	if (!rules_.useYardmapsForQueuedBuildOverlap || eYard.size() != size_t(earlier.def->xsize * earlier.def->zsize)) return overlap;
	const bool proposedHasYardMap = (pYard.size() == size_t(proposed.def->xsize * proposed.def->zsize));

	for (int z = oMinZ; z < oMaxZ; ++z) {
		for (int x = oMinX; x < oMaxX; ++x) {
			// CellOverlapTest::BlocksCell
			const int es = eYard[size_t(GetYardMapIndex(earlier.buildFacing, x, z, eMinX, eMaxX, eMinZ, eMaxZ))];
			const int ps = proposedHasYardMap ? pYard[size_t(GetYardMapIndex(proposed.buildFacing, x, z, pMinX, pMaxX, pMinZ, pMaxZ))] : int(YARDMAP_BLOCKED);
			bool blocks;
			if (es & (YARDMAP_EXITONLY | YARDMAP_UNBUILDABLE)) blocks = (ps > YARDMAP_STACKABLE);
			else if ((es & YARDMAP_BLOCKED) == 0) blocks = false;
			else if (ps <= YARDMAP_GEOSTACKABLE) blocks = false;
			else blocks = (es != YARDMAP_BUILDONLY);
			if (blocks) return overlap;
		}
	}
	return QueuedOverlap::None;
}

// CGameHelper::Pos2BuildPos
Vec3 Sim::Pos2BuildPos(const BuildInfo& buildInfo) const {
	Vec3 pos;

	// snap build-positions to 16-elmo grid
	if (buildInfo.GetXSize() & 2)
		pos.x = BuildFloor((buildInfo.pos.x                     ) / float(BUILD_SQUARE_SIZE)) * float(BUILD_SQUARE_SIZE) + float(SQUARE_SIZE);
	else
		pos.x = BuildFloor((buildInfo.pos.x + float(SQUARE_SIZE)) / float(BUILD_SQUARE_SIZE)) * float(BUILD_SQUARE_SIZE);

	if (buildInfo.GetZSize() & 2)
		pos.z = BuildFloor((buildInfo.pos.z                     ) / float(BUILD_SQUARE_SIZE)) * float(BUILD_SQUARE_SIZE) + float(SQUARE_SIZE);
	else
		pos.z = BuildFloor((buildInfo.pos.z + float(SQUARE_SIZE)) / float(BUILD_SQUARE_SIZE)) * float(BUILD_SQUARE_SIZE);

	pos.y = GetBuildHeight(pos, *buildInfo.def);
	return pos;
}

Vec3 Sim::Pos2BuildPos(int unitDefId, float x, float z, int facing) const {
	BuildInfo bi;
	bi.def = defs_.Find(unitDefId);
	if (bi.def == nullptr) return Vec3(x, 0.0f, z);
	bi.pos = Vec3(x, 0.0f, z);
	bi.buildFacing = (facing < 0 ? -facing : facing) % NUM_FACINGS;
	return Pos2BuildPos(bi);
}

// find the reference height for a build-position
// against which to compare all footprint squares
float Sim::GetBuildHeight(const Vec3& pos, const UnitDef& unitdef) const {
	// we are not going to terraform the ground for mobile units
	// (so we do not care about maxHeightDif constraints either)
	if (!unitdef.isImmobile || !unitdef.levelGround) {
		const float h = map_.HeightReal(pos.x, pos.z);
		if (unitdef.floatOnWater) return std::max(h, 0.0f);    // CGround::GetHeightAboveWater
		return h;
	}

	const std::vector<float>& orgHeightMap = map_.originalCorner;
	const std::vector<float>& curHeightMap = map_.corner;

	const float maxDifHgt = unitdef.maxHeightDif;

	float minHgt = map_.currMinHeight;
	float maxHgt = map_.currMaxHeight;

	unsigned int numBorderSquares = 0;
	float sumBorderSquareHeight = 0.0f;

	constexpr int xsize = 1;
	constexpr int zsize = 1;

	// top-left footprint corner (sans clamping)
	const int px = ToInt((pos.x - float(xsize * (SQUARE_SIZE >> 1))) / float(SQUARE_SIZE));
	const int pz = ToInt((pos.z - float(zsize * (SQUARE_SIZE >> 1))) / float(SQUARE_SIZE));
	// top-left and bottom-right footprint corner (clamped)
	const int x1 = std::clamp(px        , 0, map_.mapx);
	const int z1 = std::clamp(pz        , 0, map_.mapy);
	const int x2 = std::clamp(x1 + xsize, 0, map_.mapx);
	const int z2 = std::clamp(z1 + zsize, 0, map_.mapy);
	const int mapxp1 = map_.mapx + 1;

	for (int x = x1; x <= x2; x++) {
		for (int z = z1; z <= z2; z++) {
			const float sqOrgHgt = orgHeightMap[size_t(z * mapxp1 + x)];
			const float sqCurHgt = curHeightMap[size_t(z * mapxp1 + x)];
			const float sqMinHgt = std::min(sqCurHgt, sqOrgHgt);
			const float sqMaxHgt = std::max(sqCurHgt, sqOrgHgt);

			if (x == x1 || x == x2 || z == z1 || z == z2) {
				sumBorderSquareHeight += sqCurHgt;
				numBorderSquares += 1;
			}

			// restrict the range of {min,max}Hgt to
			// the minimum and maximum square height
			// within the footprint
			minHgt = std::max(minHgt, sqMinHgt - maxDifHgt);
			maxHgt = std::min(maxHgt, sqMaxHgt + maxDifHgt);
		}
	}

	// find the average height of the footprint-border squares
	float avgHgt = sumBorderSquareHeight / float(numBorderSquares);

	// and clamp it to [minH, maxH] if necessary
	if (avgHgt < minHgt && minHgt < maxHgt) { avgHgt = minHgt + 0.01f; }
	if (avgHgt > maxHgt && maxHgt > minHgt) { avgHgt = maxHgt - 0.01f; }

	if (avgHgt < 0.0f && unitdef.floatOnWater) avgHgt = -unitdef.waterline;

	return avgHgt;
}

// CGameHelper::CheckTerrainConstraints
bool Sim::CheckTerrainConstraints(const UnitDef& unitDef, const MoveDef* moveDef, float wantedHeight, float groundHeight, float groundSlope) const {
	bool depthCheck = true;
	bool slopeCheck = false;

	float minDepth = -1e6f;     // MoveDef::GetDefaultMinWaterDepth
	float maxDepth = +1e6f;     // MoveDef::GetDefaultMaxWaterDepth
	float maxSlope = 90.0f;
	bool isFloating;

	if (moveDef != nullptr) {
		// we are a mobile ground-unit, use MoveDef limits
		if (moveDef->speedModClass == MoveDef::Ship) {
			minDepth = moveDef->depth;
		} else {
			maxDepth = moveDef->depth;
		}

		maxSlope = moveDef->maxSlope;
		isFloating = moveDef->FloatOnWater();
	} else {
		// we are a building, use UnitDef limits (aircraft are not here)
		minDepth = unitDef.minWaterDepth;
		maxDepth = unitDef.maxWaterDepth;
		isFloating = unitDef.floatOnWater;
	}

	if (unitDef.isImmobile)
		slopeCheck |= (Fabs(wantedHeight - groundHeight) <= unitDef.maxHeightDif);
	else
		slopeCheck |= (groundSlope <= maxSlope);

	// floaters don't mind the slope of the seafloor
	slopeCheck |= (isFloating && groundHeight <= 0.0f);

	// <groundHeight> must lie in the range [-maxDepth, -minDepth]
	depthCheck &= (groundHeight >= -maxDepth);
	depthCheck &= (groundHeight <= -minDepth);

	return (depthCheck && slopeCheck);
}

// CGameHelper::TestBlockSquareForBuildOnly: whether the structure standing
// on a square allows building there (a "build only" yardmap square).
bool Sim::TestBlockSquareForBuildOnly(const Unit& so, int sqx, int sqz) const {
	if (so.moveDef != nullptr || !(so.def->isBuilding || so.def->isFactory) || so.def->yardmapCells.empty()) return false;

	const int sox1 = ToSquare(so.pos.x / float(SQUARE_SIZE)) - (so.xsize >> 1), sox2 = sox1 + so.xsize;
	const int soz1 = ToSquare(so.pos.z / float(SQUARE_SIZE)) - (so.zsize >> 1), soz2 = soz1 + so.zsize;

	const int soYmIdx = GetYardMapIndex(so.buildFacing, sqx, sqz, sox1, sox2, soz1, soz2);
	if (soYmIdx < 0 || size_t(soYmIdx) >= so.def->yardmapCells.size()) return false;
	// While the square is blocked for walking, it is open for building.
	return (so.def->yardmapCells[size_t(soYmIdx)] == YARDMAP_BUILDONLY);
}

// CGameHelper::TestBuildSquare. `pos` is the square's corner with the build
// height as y; the ranges are the footprint in squares.
// CMoveMath::IsNonBlocking(so, CheckCollisionQuery(moveDef, pos)): `so` is a
// unit id or a feature id + RECOIL_MAX_UNITS
bool Sim::MoveClassPasses(int so, const MoveDef& md, const Vec3& pos) const {
	Vec3 at;
	float height = 0.0f;
	bool inWater = false;
	if (so >= RECOIL_MAX_UNITS) {
		const Feature* f = GetFeature(so - RECOIL_MAX_UNITS);
		if (f == nullptr || !f->collidable || !f->blocking) return true;
		at = f->pos;
		height = Fabs(f->height);
		inWater = f->inWater;
	} else {
		const Unit& u = units_[size_t(so)];
		if (!u.solidObjects || (u.IsMobile() ? !u.groundBlocking : !u.blocksAsStructure)) return true;
		at = u.pos;
		height = (u.moveDef != nullptr) ? u.moveDef->height : Fabs(u.def->height);
		inWater = u.inWater;
	}
	if (!InBounds(at)) return true;
	const int sx = ToInt(std::clamp(pos.x, 0.0f, map_.MaxX())) / SQUARE_SIZE, sz = ToInt(std::clamp(pos.z, 0.0f, map_.MaxZ())) / SQUARE_SIZE;
	const float y = std::max(map_.maxHeight[size_t(sx) + size_t(sz) * size_t(map_.mapx)], -md.waterline);
	if (y < 0.0f && inWater) {
		if ((y + md.height) < at.y) return true;
		if ((at.y + height) < y) return true;
	}
	return false;
}

BuildSquareStatus Sim::TestBuildSquare(const Vec3& pos, int x1, int x2, int z1, int z2, const BuildInfo& buildInfo,
                                       const MoveDef* moveDef, int& featureId, int allyteam) const {
	// (features: BAR's featureVisibility makes every feature seen by everyone)

	const int sqx = int(unsigned(pos.x)) / SQUARE_SIZE;
	const int sqz = int(unsigned(pos.z)) / SQUARE_SIZE;

	const float groundHeight = map_.center[size_t(sqx) + size_t(sqz) * size_t(map_.mapx)];
	const UnitDef& unitDef = *buildInfo.def;

	// CGround::GetSlope
	const float groundSlope = map_.slope[size_t(std::clamp(sqx / 2, 0, map_.hmapx - 1)) + size_t(std::clamp(sqz / 2, 0, map_.hmapy - 1)) * size_t(map_.hmapx)];
	if (!CheckTerrainConstraints(unitDef, moveDef, pos.y, groundHeight, groundSlope))
		return BUILDSQUARE_BLOCKED;

	// buildingMaskMap.TestTileMaskUnsafe(sqx >> 1, sqz >> 1, unitDef->buildingMask): only
	// once Lua has set a mask (Spring.SetSquareBuildingMask, lua_api_terrain.cpp); the
	// definitions carry no buildingMask tag yet, so Recoil's default 1
	if (!buildingMask_.empty()) {
		constexpr uint16_t defMask = 1;
		if ((buildingMask_[size_t((sqx >> 1) + (sqz >> 1) * map_.hmapx)] & defMask) != defMask) return BUILDSQUARE_BLOCKED;
	}

	BuildSquareStatus ret = BUILDSQUARE_OPEN;
	const int ymIdx = GetYardMapIndex(buildInfo.buildFacing, sqx, sqz, x1, x2, z1, z2);
	const std::vector<uint8_t>& yardmap = unitDef.yardmapCells;
	const bool ymValid = (ymIdx >= 0 && size_t(ymIdx) < yardmap.size());

	if ((YardmapStatus(sqx, sqz) & YM_BLOCK_BUILDING) != 0) {
		const bool isStackable = (ymValid && yardmap[size_t(ymIdx)] <= YARDMAP_STACKABLE);
		if (!isStackable) return BUILDSQUARE_BLOCKED;
	}

	const int so = GroundBlockedObject(sqx, sqz, -1, nullptr);

	if (so >= 0) {
		if (so >= RECOIL_MAX_UNITS) {
			const Feature* f = GetFeature(so - RECOIL_MAX_UNITS);
			if (f != nullptr) {
				if (!f->def->reclaimable) {
					ret = BUILDSQUARE_BLOCKED;
				} else {
					ret = BUILDSQUARE_RECLAIMABLE;
					featureId = f->id;
				}
			}
		} else {
			const Unit& u = units_[size_t(so)];
			if ((allyteam >= 0) && (UnitLosStatus(u, allyteam) & LOS_INLOS) == 0) {
				// a unit the builder's ally team does not see does not count
				// (all are seen while line of sight is off)
			} else if (u.immobile) {
				const bool isStackable = (ymValid && yardmap[size_t(ymIdx)] <= YARDMAP_GEOSTACKABLE);
				ret = isStackable ? BUILDSQUARE_OPEN :
						(TestBlockSquareForBuildOnly(u, sqx, sqz) ? BUILDSQUARE_OPEN : BUILDSQUARE_BLOCKED);
			} else {
				ret = BUILDSQUARE_OCCUPIED;
			}
		}

		// a to-be-buildee with a MoveDef: what would not be in its way there is none
		// (CMoveMath::IsNonBlocking, with a query of the move class's at the place)
		if (moveDef != nullptr && (ret == BUILDSQUARE_BLOCKED || ret == BUILDSQUARE_OCCUPIED) && MoveClassPasses(so, *moveDef, pos)) ret = BUILDSQUARE_OPEN;

		if (ret == BUILDSQUARE_BLOCKED) return ret;
	}

	return ret;
}

// CGameHelper::TestUnitBuildSquare, synced form
BuildSquareStatus Sim::TestUnitBuildSquare(const BuildInfo& buildInfo, int& featureId, int allyteam, bool synced) {
	featureId = -1;

	const int xsize = buildInfo.GetXSize();
	const int zsize = buildInfo.GetZSize();

	const Vec3 testPos = buildInfo.pos;
	Vec3 sqrPos;

	const int x1 = ToSquare(testPos.x / float(SQUARE_SIZE)) - (xsize >> 1), x2 = x1 + xsize;
	const int z1 = ToSquare(testPos.z / float(SQUARE_SIZE)) - (zsize >> 1), z2 = z1 + zsize;

	const MoveDef* moveDef = (buildInfo.def->moveDef >= 0) ? &defs_.moveDefs[size_t(buildInfo.def->moveDef)] : nullptr;

	sqrPos.y = GetBuildHeight(testPos, *buildInfo.def);

	BuildSquareStatus testStatus = BUILDSQUARE_OPEN;

	if (buildInfo.def->needGeo) {
		testStatus = BUILDSQUARE_BLOCKED;

		QuadFeaturesExact(testPos, float(std::max(xsize, zsize) * 6), featureScratch_, true);

		const int mindx = xsize * (SQUARE_SIZE >> 1) - (SQUARE_SIZE >> 1);
		const int mindz = zsize * (SQUARE_SIZE >> 1) - (SQUARE_SIZE >> 1);

		// look for a nearby geothermal feature if we need one
		for (const int fid : featureScratch_) {
			const Feature* f = GetFeature(fid);
			if (f == nullptr || !f->def->geoThermal) continue;

			const float dx = Fabs(f->pos.x - testPos.x);
			const float dz = Fabs(f->pos.z - testPos.z);

			if (dx < float(mindx) && dz < float(mindz)) {
				testStatus = BUILDSQUARE_OPEN;
				break;
			}
		}
	}

	// Units update their positions on slow update. Synced code must avoid building and trapping
	// units - so check that all nearby mobile units have correctly accurate positions up to date.
	// (The tests below look mobile units up where they stand; the refresh is
	// kept for what else reads those positions: a factory's blocked-pad test.)
	// Only a synced test: a question must not change the match.
	if (synced) {
		const int largestMoveTypSizeH = defs_.largestFootprintSizeH + 1;
		const int bufferSize = SQUARE_SIZE * rules_.unitQuadPositionUpdateRate * 2 + largestMoveTypSizeH + 1;
		const Vec3 min(float((x1 - bufferSize) * SQUARE_SIZE), 0.0f, float((z1 - bufferSize) * SQUARE_SIZE));
		const Vec3 max(float((x2 + bufferSize) * SQUARE_SIZE), 0.0f, float((z2 + bufferSize) * SQUARE_SIZE));

		std::vector<int> nearby;
		QuadUnitsRect(min, max, nearby);
		for (const int id : nearby) {
			Unit& unit = units_[size_t(id)];
			if (unit.IsMobile()) UpdateGroundBlockMap(unit);
		}
	}

	// out of map?
	if (unsigned(x1) > unsigned(map_.mapx) || unsigned(x2) > unsigned(map_.mapx) ||
	    unsigned(z1) > unsigned(map_.mapy) || unsigned(z2) > unsigned(map_.mapy)) {
		return BUILDSQUARE_BLOCKED;
	}

	for (int z = z1; z < z2; z++) {
		for (int x = x1; x < x2; x++) {
			sqrPos.x = float(x * SQUARE_SIZE);
			sqrPos.z = float(z * SQUARE_SIZE);

			const BuildSquareStatus sqrStatus = TestBuildSquare(sqrPos, x1, x2, z1, z2, buildInfo, moveDef, featureId, allyteam);

			if ((testStatus = std::min(testStatus, sqrStatus)) == BUILDSQUARE_BLOCKED) {
				return BUILDSQUARE_BLOCKED;
			}
		}
	}

	return testStatus;
}

BuildSquareStatus Sim::TestUnitBuildSquare(int unitDefId, const Vec3& buildPos, int facing, int* featureId, bool synced) {
	BuildInfo bi;
	bi.def = defs_.Find(unitDefId);
	int feature = -1;
	if (featureId != nullptr) *featureId = -1;
	if (bi.def == nullptr) return BUILDSQUARE_BLOCKED;
	bi.pos = buildPos;
	bi.buildFacing = (facing < 0 ? -facing : facing) % NUM_FACINGS;
	const BuildSquareStatus status = TestUnitBuildSquare(bi, feature, -1, synced);
	if (featureId != nullptr) *featureId = feature;
	return status;
}

// CQuadField::GetUnitsExact(mins, maxs): units whose position is inside the
// rectangle, in quad order.
void Sim::QuadUnitsRect(const Vec3& mins, const Vec3& maxs, std::vector<int>& out) {
	out.clear();
	const float qs = float(quadSize_);
	// WorldPosToQuadField clamps to the grid
	const int minX = std::clamp(ToInt(mins.x / qs), 0, numQuadsX_ - 1);
	const int minZ = std::clamp(ToInt(mins.z / qs), 0, numQuadsZ_ - 1);
	const int maxX = std::clamp(ToInt(maxs.x / qs), 0, numQuadsX_ - 1);
	const int maxZ = std::clamp(ToInt(maxs.z / qs), 0, numQuadsZ_ - 1);
	if (maxZ < minZ || maxX < minX) return;

	const uint32_t stamp = ++queryStamp_;
	for (int z = minZ; z <= maxZ; ++z) {
		for (int x = minX; x <= maxX; ++x) {
			for (const int id : quadUnits_[size_t(z * numQuadsX_ + x)]) {
				Unit& o = units_[size_t(id)];
				if (o.queryStamp == stamp) continue;
				o.queryStamp = stamp;

				if (o.pos.x < mins.x || o.pos.x > maxs.x) continue;
				if (o.pos.z < mins.z || o.pos.z > maxs.z) continue;

				out.push_back(id);
			}
		}
	}
}

// version of bugger off that takes into account the unit's movedef footprint, which is what gets
// used to check for square testing for building other units.
void Sim::BuggerOffRectangle(const Vec3& mins, const Vec3& maxs, bool forced, int teamId, int excludeUnit) {
	const float bufferSize = float((defs_.largestFootprintSizeH + 1) * SQUARE_SIZE);
	const Vec3 min((mins.x - bufferSize), mins.y, (mins.z - bufferSize));
	const Vec3 max((maxs.x + bufferSize), maxs.y, (maxs.z + bufferSize));

	const Vec3 baseBufferOffLengths = (maxs - mins) * 0.5f;
	const Vec3 centreOfBuggerOff = mins + baseBufferOffLengths;
	const float baseBuggerOffRadius = baseBufferOffLengths.Length2D() + float(SQUARE_SIZE);

	// copy on purpose since BuggerOff can call risky stuff
	std::vector<int> found;
	QuadUnitsRect(min, max, found);
	const int allyTeamId = AllyTeamOf(teamId);

	for (const int id : found) {
		Unit* u = Find(id);
		if (u == nullptr) continue;
		if (u->def->isImmobile) continue;

		// apparently air units may not have a move def.
		const bool useMoveDef = (u->moveDef != nullptr);

		const float footPrintX = float(((useMoveDef ? u->moveDef->xsizeh : u->xsize / 2) + 1) * SQUARE_SIZE);
		const float footPrintZ = float(((useMoveDef ? u->moveDef->zsizeh : u->zsize / 2) + 1) * SQUARE_SIZE);

		if (u->pos.x + footPrintX < mins.x) continue;
		if (u->pos.z + footPrintZ < mins.z) continue;
		if (u->pos.x - footPrintX > maxs.x) continue;
		if (u->pos.z - footPrintZ > maxs.z) continue;

		if (u->id == excludeUnit) continue;

		// don't send BuggerOff commands to enemy units
		if (u->allyTeam != allyTeamId) continue;
		if (!forced && u->mover.pushResistant) continue;

		const float footPrintRadius = Sqrt(footPrintX * footPrintX + footPrintZ * footPrintZ);
		const float buggerOffRadius = baseBuggerOffRadius + footPrintRadius;

		BuggerOff(*u, centreOfBuggerOff, buggerOffRadius);
	}
}

// CGameHelper::GetClosestFriendlyUnit(nullptr, pos, radius, allyteam). Recoil
// measures to a unit's model midpoint; the model's offset is not known here,
// so the unit's position is used.
int Sim::GetClosestFriendlyUnit(const Vec3& pos, float searchRadius, int searchAllyteam) {
	GetQuads(pos, searchRadius, quadScratch_);
	const uint32_t stamp = ++queryStamp_;
	float closeSqDist = searchRadius * searchRadius;
	int closeUnit = -1;

	for (const int qi : quadScratch_) {
		for (const int id : quadUnits_[size_t(qi)]) {
			Unit& o = units_[size_t(id)];
			if (o.queryStamp == stamp) continue;
			o.queryStamp = stamp;
			if (o.allyTeam != searchAllyteam) continue;

			const float sqDist = (pos - o.pos).SqLength2D();
			if (sqDist <= closeSqDist) {
				closeSqDist = sqDist;
				closeUnit = id;
			}
		}
	}
	return closeUnit;
}

}  // namespace barsim
