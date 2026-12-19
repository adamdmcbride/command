// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// QTPFS path search. Port of Recoil's Sim/Path/QTPFS/PathSearch.cpp (and the
// pieces it calls: MoveDef::DoRawSearch, CCollisionHandler::IntersectBox,
// PathManager's immediate search sequence). Each function names the Recoil
// function it follows; expression order is Recoil's. Recoil's asserts,
// logging, tracy zones and QTPFS_TRACE_PATH_SEARCHES code are left out.
// Compiled variant: QTPFS_SUPPORT_PARTIAL_SEARCHES, QTPFS_SMOOTH_PATHS and
// QTPFS_CORNER_CONNECTED_NODES defined; QTPFS_ORTHOPROJECTED_EDGE_TRANSITIONS
// and QTPFS_TRACE_PATH_SEARCHES not (PathDefines.h).
#include "barsim/qtpfs_search.h"
#include "barsim/group_path.h"

#include <algorithm>
#include <deque>
#include <limits>
#include <new>

#include "barsim/defs.h"
#include "barsim/map.h"
#include "barsim/path.h"

namespace barsim {
namespace qtpfs {

namespace {

// float3::distance2D(const float3&)
inline float distance2D(const Vec3& a, const Vec3& f) {
	const float dx = a.x - f.x;
	const float dz = a.z - f.z;
	return Sqrt(dx*dx + dz*dz);
}

// float3::distance2D(const float2&)
inline float distance2D(const Vec3& a, const float2& f) {
	const float dx = a.x - f.x;
	const float dz = a.z - f.y;
	return Sqrt(dx*dx + dz*dz);
}

// type2<float>::Distance
inline float Distance(const float2& a, const float2& f) {
	const float dx = a.x - f.x;
	const float dy = a.y - f.y;
	return Sqrt(dx*dx + dy*dy);
}

// type2<float>::operator== (exact)
inline bool Same(const float2& a, const float2& b) { return (a.x == b.x) && (a.y == b.y); }

// float3::ClampInBounds: maxxpos = mapx * SQUARE_SIZE - 1
inline void ClampInBounds(Vec3& p, const Map& map) {
	p.x = std::clamp(p.x, 0.0f, map.MaxX());
	p.z = std::clamp(p.z, 0.0f, map.MaxZ());
}

// The bit shift needed for the power of two number that is slightly bigger than the given number.
// PathSearch.cpp: GetNextBitShift
int GetNextBitShift(int n)
{
	int c = 0;
	n = (n > 0) ? n - 1 : 0;
	while (n >>= 1) {
		c++;
	}
	return c + 1;
}

// PathSearch.cpp: CopyNodeBoundaries
void CopyNodeBoundaries(SearchNode& dest, const INode& src) {
	dest.xmin = src.xmin();
	dest.zmin = src.zmin();
	dest.xmax = src.xmax();
	dest.zmax = src.zmax();
}

// PathSearch.cpp: CircularEaseOut
float CircularEaseOut(float t) {
	// Only using 0-1 range.
	return Sqrt( 1 - Square(t-1) );
}

// PathSearch.cpp: GetChildId
unsigned int GetChildId(uint32_t nodeNumber, uint32_t i, uint32_t depth, uint32_t rootMask) {
	uint32_t shift = (INode::MaxDepth(rootMask) - (depth + 1)) * QTPFS_NODE_NUMBER_SHIFT_STEP;
	return nodeNumber + ((i + 1) << shift);
}

// CollisionQuery (Sim/Misc/CollisionHandler.h), the fields IntersectBox fills.
enum {
	CQ_POINT_NO_INT = 0,
	CQ_POINT_ON_RAY = 1,
	CQ_POINT_IN_VOL = 2,
};
struct CollisionQuery {
	bool InsideHit() const { return (b0 == CQ_POINT_IN_VOL); }
	bool IngressHit() const { return (b0 == CQ_POINT_ON_RAY); }
	bool EgressHit() const { return (b1 == CQ_POINT_ON_RAY); }
	Vec3 GetHitPos() const {
		if (IngressHit()) return p0;
		if (EgressHit()) return p1;
		if (InsideHit()) return p0;
		return Vec3();
	}

	int b0 = CQ_POINT_NO_INT;
	int b1 = CQ_POINT_NO_INT;
	float t0 = 0.0f;
	float t1 = 0.0f;
	Vec3 p0;
	Vec3 p1;
};

constexpr float COLLISION_VOLUME_EPS = 0.0000000001f;

// CCollisionHandler::IntersectBox. <ahs> is v->GetHScales().
bool IntersectBox(const Vec3& ahs, const Vec3& pi0, const Vec3& pi1, CollisionQuery* q)
{
	const bool ba = (Fabs(pi0.x) < ahs.x);
	const bool bb = (Fabs(pi0.y) < ahs.y);
	const bool bc = (Fabs(pi0.z) < ahs.z);

	if (ba && bb && bc) {
		// terminate early in the special case
		// that ray-segment originated within v
		if (q != nullptr) {
			q->b0 = CQ_POINT_IN_VOL; q->p0 = Vec3();
			q->b1 = CQ_POINT_IN_VOL; q->p1 = Vec3();
		}

		return true;
	}

	float tn = -9999999.9f;
	float tf =  9999999.9f;
	float t0 =  0.0f;
	float t1 =  0.0f;
	float t2 =  0.0f;

	const Vec3 dir = (pi1 - pi0).Normalized();

	if (Fabs(dir.x) < COLLISION_VOLUME_EPS) {
		if (Fabs(pi0.x) > ahs.x)
			return false;

	} else {
		if (dir.x > 0.0f) {
			t0 = (-ahs.x - pi0.x) / dir.x;
			t1 = ( ahs.x - pi0.x) / dir.x;
		} else {
			t1 = (-ahs.x - pi0.x) / dir.x;
			t0 = ( ahs.x - pi0.x) / dir.x;
		}

		if (t0 > t1) { t2 = t1; t1 = t0; t0 = t2; }
		if (t0 > tn) { tn = t0; }
		if (t1 < tf) { tf = t1; }
		if (tn > tf) { return false; }
		if (tf < 0.0f) { return false; }
	}

	if (Fabs(dir.y) < COLLISION_VOLUME_EPS) {
		if (Fabs(pi0.y) > ahs.y) {
			return false;
		}
	} else {
		if (dir.y > 0.0f) {
			t0 = (-ahs.y - pi0.y) / dir.y;
			t1 = ( ahs.y - pi0.y) / dir.y;
		} else {
			t1 = (-ahs.y - pi0.y) / dir.y;
			t0 = ( ahs.y - pi0.y) / dir.y;
		}

		if (t0 > t1) { t2 = t1; t1 = t0; t0 = t2; }
		if (t0 > tn) { tn = t0; }
		if (t1 < tf) { tf = t1; }
		if (tn > tf) { return false; }
		if (tf < 0.0f) { return false; }
	}

	if (Fabs(dir.z) < COLLISION_VOLUME_EPS) {
		if (Fabs(pi0.z) > ahs.z) {
			return false;
		}
	} else {
		if (dir.z > 0.0f) {
			t0 = (-ahs.z - pi0.z) / dir.z;
			t1 = ( ahs.z - pi0.z) / dir.z;
		} else {
			t1 = (-ahs.z - pi0.z) / dir.z;
			t0 = ( ahs.z - pi0.z) / dir.z;
		}

		if (t0 > t1) { t2 = t1; t1 = t0; t0 = t2; }
		if (t0 > tn) { tn = t0; }
		if (t1 < tf) { tf = t1; }
		if (tn > tf) { return false; }
		if (tf < 0.0f) { return false; }
	}

	// get the intersection points in volume-space
	const Vec3 p0 = pi0 + (dir * tn);
	const Vec3 p1 = pi0 + (dir * tf);
	// get the length of the ray segment in volume-space
	const float segLenSq = (pi1 - pi0).SqLength();
	// get the distances from the start of the ray
	// to the intersection points in volume-space
	const float dSq0 = (p0 - pi0).SqLength();
	const float dSq1 = (p1 - pi0).SqLength();
	// if one of the intersection points is closer to p0
	// than the end of the ray segment, the hit is valid
	const int b0 = (dSq0 <= segLenSq) * CQ_POINT_ON_RAY;
	const int b1 = (dSq1 <= segLenSq) * CQ_POINT_ON_RAY;

	if (q != nullptr) {
		q->b0 = b0; q->b1 = b1;
		q->t0 = tn; q->t1 = tf;
		q->p0 = p0; q->p1 = p1;
	}

	return (b0 == CQ_POINT_ON_RAY || b1 == CQ_POINT_ON_RAY);
}

// CMoveMath: FOOTPRINT_XSTEP / FOOTPRINT_ZSTEP
constexpr int FOOTPRINT_XSTEP = 2;
constexpr int FOOTPRINT_ZSTEP = 2;

// CMoveMath::RangeIsBlockedHashedMt, reduced to what the native blocking map
// can answer: a structure, or a feature the move class cannot crush, on any
// sampled square is BLOCK_STRUCTURE. Mobile units are never on that map.
int RangeIsBlocked(const PathFinder& blocking, const MoveDef& md, int xmin, int xmax, int zmin, int zmax)
{
	// footprints are point-symmetric around <xSquare, zSquare>
	for (int z = zmin; z <= zmax; z += FOOTPRINT_ZSTEP) {
		for (int x = xmin; x <= xmax; x += FOOTPRINT_XSTEP) {
			if (blocking.BlockCount(md, x, z) > 0 || blocking.FeatureBlocks(md, x, z))
				return BLOCK_STRUCTURE;
		}
	}
	return BLOCK_NONE;
}

constexpr uint32_t ONLY_NODE_ID_MASK = 0x80000000;

}  // namespace

// ---------------------------------------------------------------------------
// Path.h
// ---------------------------------------------------------------------------

// IPath::SetBoundingBox()
void IPath::SetBoundingBox() {
	boundingBoxMins.x = 1e6f; boundingBoxMaxs.x = -1e6f;
	boundingBoxMins.z = 1e6f; boundingBoxMaxs.z = -1e6f;

	const unsigned int begin = (nextPointIndex >= 2U) ? nextPointIndex - 2U : 0U;
	const unsigned int end = (unsigned int)points.size();

	for (unsigned int n = begin; n < end; n++) {
		boundingBoxMins.x = std::min(boundingBoxMins.x, points[n].x);
		boundingBoxMins.z = std::min(boundingBoxMins.z, points[n].z);
		boundingBoxMaxs.x = std::max(boundingBoxMaxs.x, points[n].x);
		boundingBoxMaxs.z = std::max(boundingBoxMaxs.z, points[n].z);
	}

	boundingBoxOverride = false;
}

// IPath::CalculateHash
uint32_t IPath::CalculateHash() const {
	uint32_t h = 2166136261u; // FNV-1a 32-bit offset basis
	constexpr uint32_t FNV_PRIME = 16777619u;

	for (const Vec3& p: points) {
		const uint32_t bx = HashBits(p.x);
		const uint32_t bz = HashBits(p.z);

		h ^= bx; h *= FNV_PRIME;
		h ^= bz; h *= FNV_PRIME;
	}

	return h;
}

// ---------------------------------------------------------------------------
// MoveDef::DoRawSearch
// ---------------------------------------------------------------------------
bool DoRawSearch(
	const SearchContext& ctx,
	const NodeLayer& layer,
	const Vec3 startPos,
	const Vec3 endPos,
	float goalRadius,
	bool testTerrain,
	bool testObjects,
	bool centerOnly,
	float* minSpeedModPtr,
	int* maxBlockBitPtr,
	int2* nearestSquare
) {
	const Map& map = *ctx.map;
	const MoveDef& md = ctx.defs->moveDefs[layer.GetNodelayer()];
	const int mapx = map.mapx;
	const int mapy = map.mapy;
	const int mapxm1 = mapx - 1;
	const int mapym1 = mapy - 1;

	// if the endPos sits on a cross section, shift the pos slightly to pick the most appropriate
	// block. If perfectly aligned with starPos then don't shift because the blocks will align.
	const float upDir    = (startPos.z == endPos.z) ? 0 : 1 - float(startPos.z < endPos.z) * 2.f;
	const float rightDir = (startPos.x == endPos.x) ? 0 : 1 - float(startPos.x < endPos.x) * 2.f;
	const float goalRadiusSq = Square(goalRadius);

	const int2 startBlock
		{ std::clamp(ToInt(startPos.x / SQUARE_SIZE), 0, mapxm1)
		, std::clamp(ToInt(startPos.z / SQUARE_SIZE), 0, mapym1)
		};
	const int2 endBlock
		{ std::clamp(ToInt((endPos.x + rightDir) / SQUARE_SIZE), 0, mapxm1)
		, std::clamp(ToInt((endPos.z + upDir) / SQUARE_SIZE), 0, mapym1)
		};
	const int2 diffBlk = {std::abs(endBlock.x - startBlock.x), std::abs(endBlock.y - startBlock.y)};
	const int2 diffBlk2 = {diffBlk.x * 2, diffBlk.y * 2};
	const float speedModThreshold = ctx.pfRawMoveSpeedThreshold;

	const auto StepFunc = [](const int2& dir, const int2& dif, int2& pos, int2& err) {
		pos.x += (dir.x * (err.y >= 0));
		pos.y += (dir.y * (err.y <= 0));
		err.x -= (dif.y * (err.y >= 0));
		err.x += (dif.x * (err.y <= 0));
	};

	if (nearestSquare != nullptr)
		*nearestSquare = endBlock;

	auto walkPath = [startBlock, endBlock, diffBlk, diffBlk2, &StepFunc, goalRadiusSq, nearestSquare](auto& f) -> bool {
		bool result = false;

		const int2 fwdStepDir = {int(endBlock.x > startBlock.x) * 2 - 1, int(endBlock.y > startBlock.y) * 2 - 1};
		const int2 revStepDir = {int(startBlock.x > endBlock.x) * 2 - 1, int(startBlock.y > endBlock.y) * 2 - 1};

		int2 blkStepCtr = {diffBlk.x + diffBlk.y, diffBlk.x + diffBlk.y};
		int2 fwdStepErr = {diffBlk.x - diffBlk.y, diffBlk.x - diffBlk.y};
		int2 revStepErr = fwdStepErr;
		int2 fwdTestBlk = startBlock;
		int2 revTestBlk = endBlock;

		int2 walkedNearestSqr{-1,-1};

		for (blkStepCtr.x += 1, blkStepCtr.y += 1; (blkStepCtr.x > 0 && blkStepCtr.y > 0); blkStepCtr.x -= 1, blkStepCtr.y -= 1) {
			// Check forward search.
			result = f(fwdTestBlk.x, fwdTestBlk.y);
			if (result) {
				// Forward search has got close enough, drop out early.
				if (float((endBlock).DistanceSq(fwdTestBlk)*(SQUARE_SIZE * SQUARE_SIZE)) < goalRadiusSq) {
					if (nearestSquare != nullptr)
						walkedNearestSqr = fwdTestBlk;
					break;
				}

				// Now check reverse search.
				result = f(revTestBlk.x, revTestBlk.y);

				// Keep record of the current reverse test block to correctly report it as the nearest node.
				int2 curRevTestBlk = revTestBlk;

				// Need to step the reverse forward early to assess whether the next test will be within the goal
				// radius if the current block test fails. As long as there's at least one more reverse block inside
				// the goal radius, then a failure in the reverse search doesn't mean the walk is a failure.
				StepFunc(revStepDir, diffBlk2, revTestBlk, revStepErr);
				if (result) {
					if (walkedNearestSqr.x == -1)
						walkedNearestSqr = curRevTestBlk;
				} else {
					walkedNearestSqr = int2{-1, -1};

					// Allow reverse search to continue if it is still within the goal radius.
					result = ( float((endBlock).DistanceSq(revTestBlk)*(SQUARE_SIZE * SQUARE_SIZE)) < goalRadiusSq );
				}
			}
			if (!result) { break; }

			// NOTE: for odd-length paths, center square is tested twice
			if ((std::abs(fwdTestBlk.x - revTestBlk.x) <= 1) && (std::abs(fwdTestBlk.y - revTestBlk.y) <= 1)) {
				// This is to catch the case where the reverse never finds an open square but was always in the goal
				// radius, and the forward search never reached the goal radius. I.e. they stopped on the squares
				// that bordered either side of the goal radius.
				result = (walkedNearestSqr.x != -1);
				break;
			}

			StepFunc(fwdStepDir, diffBlk2, fwdTestBlk, fwdStepErr);
			// StepFunc(revStepDir, diffBlk * 2, revTestBlk, revStepErr); - done earlier now.

			// skip if exactly crossing a vertex (in either direction)
			blkStepCtr.x -= (fwdStepErr.y == 0);
			blkStepCtr.y -= (revStepErr.y == 0);
			fwdStepErr.y  = fwdStepErr.x;
			revStepErr.y  = revStepErr.x;
		}

		if (result && nearestSquare != nullptr)
			*nearestSquare = walkedNearestSqr;

		return result;
	};

	auto walkPathFwdOnly = [startBlock, endBlock, diffBlk, diffBlk2, &StepFunc, goalRadiusSq, nearestSquare](auto& f) -> bool {
		bool result = false;

		const int2 fwdStepDir = {int(endBlock.x > startBlock.x) * 2 - 1, int(endBlock.y > startBlock.y) * 2 - 1};

		int blkStepCtr = diffBlk.x + diffBlk.y;
		int2 fwdStepErr = {diffBlk.x - diffBlk.y, diffBlk.x - diffBlk.y};
		int2 fwdTestBlk = startBlock;

		for (blkStepCtr += 1; blkStepCtr > 0; blkStepCtr -= 1) {
			// Check forward search.
			result = f(fwdTestBlk.x, fwdTestBlk.y);
			if (!result) {
				break;
			} else {
				// Forward search has got close enough, drop out early.
				float dist = float((endBlock).DistanceSq(fwdTestBlk)*(SQUARE_SIZE * SQUARE_SIZE));
				if (dist < goalRadiusSq) {
					if (nearestSquare != nullptr) {
						// Move the nearest square further out if the unit would hit an exit only zone sooner
						float origDist = float((endBlock).DistanceSq(*nearestSquare)*(SQUARE_SIZE * SQUARE_SIZE));
						if (dist > origDist)
							*nearestSquare = fwdTestBlk;
					}
					break;
				}
			}

			StepFunc(fwdStepDir, diffBlk2, fwdTestBlk, fwdStepErr);

			// skip if exactly crossing a vertex (in either direction)
			blkStepCtr -= (fwdStepErr.y == 0);
			fwdStepErr.y  = fwdStepErr.x;
		}

		return result;
	};

	float minSpeedMod = std::numeric_limits<float>::max();
	int   maxBlockBit = BLOCK_NONE;

	// md->allowDirectionalPathing is always false under QTPFS
	// (IPathManager::AllowDirectionalPathing), so only the non-directional
	// CMoveMath::GetPosSpeedMod is used.
	auto terrainTest = [&](int x, int z) -> bool {
		if (x >= mapx || x < 0 || z >= mapy || z < 0) { return true; }

		const float speedMod = SquareSpeedMod(md, map, *ctx.rules, x, z);
		minSpeedMod = std::min(minSpeedMod, speedMod);

		return (speedMod > speedModThreshold);
	};

	// (lane M) a complex submersible's virtual collider, at the start square first
	// (MoveDef::UpdateCheckCollisionQuery(virtualObject, queryState, startBlock))
	const bool isSubmersible = ctx.blocking->HeightChecks(md);
	SubmersibleCollider virtualObject;
	if (isSubmersible) virtualObject.MoveTo(md, map, startBlock.x, startBlock.y);

	auto objectsTest = [&](int x, int z) -> bool {
		const int xmin = std::max(x - md.xsizeh * (1 - centerOnly), 0);
		const int zmin = std::max(z - md.zsizeh * (1 - centerOnly), 0);
		const int xmax = std::min(x + md.xsizeh * (1 - centerOnly), mapxm1);
		const int zmax = std::min(z + md.zsizeh * (1 - centerOnly), mapym1);

		// Height affects whether units in water collide or not, so the new y positions need
		// to be considered or else we will get incorrect results.
		if (isSubmersible) virtualObject.MoveTo(md, map, x, z);

		const int blockBits = isSubmersible
			? ctx.blocking->ObjectQuery()->RangeIsBlockedWithHeights(md, xmin, xmax, zmin, zmax, virtualObject.y, virtualObject.cache)
			: RangeIsBlocked(*ctx.blocking, md, xmin, xmax, zmin, zmax);
		maxBlockBit = blockBits;
		return ((blockBits & BLOCK_STRUCTURE) == 0);
	};

	// Keep track of the exit only status on the path. A unit starting in exit only is allowed to leave, but it is not
	// permitted to enter an exit only square if the path has left an exit-only zone or never started in exit-only.
	bool curExitOnlyState = true;
	auto exitOnlytest = [&layer, &curExitOnlyState](int x, int z) -> bool {
		bool canProceed = true;
		bool nextExitOnlyState = layer.IsInExitOnly(x, z);
		if (!curExitOnlyState)
			canProceed = !nextExitOnlyState;

		curExitOnlyState = nextExitOnlyState;
		return (canProceed);
	};

	auto test = [testTerrain, testObjects, &terrainTest, &objectsTest](int x, int z) {
		return (!testTerrain || terrainTest(x, z)) && (!testObjects || objectsTest(x, z));
	};
	const bool retTestMove = walkPath(test) && walkPathFwdOnly(exitOnlytest);

	// don't use std::min or |= because the ptr values might be garbage
	if (minSpeedModPtr != nullptr) *minSpeedModPtr = minSpeedMod;
	if (maxBlockBitPtr != nullptr) *maxBlockBitPtr = maxBlockBit;

	return retTestMove;
}

// ---------------------------------------------------------------------------
// PathSearch.cpp
// ---------------------------------------------------------------------------

// PathSearch::Initialize
void PathSearch::Initialize(
	const SearchContext* context,
	NodeLayer* layer,
	const Vec3& sourcePoint,
	const Vec3& targetPoint,
	const PathOwner* owner
) {
	ctx = context;

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];

	fwd.srcPoint = sourcePoint; ClampInBounds(fwd.srcPoint, *ctx->map); fwd.srcPoint.y = 0.f;
	fwd.tgtPoint = targetPoint; ClampInBounds(fwd.tgtPoint, *ctx->map); fwd.tgtPoint.y = 0.f;

	goalPos = fwd.tgtPoint;

	auto& bwd = directionalSearchData[SearchThreadData::SEARCH_BACKWARD];
	bwd.srcPoint = fwd.tgtPoint;
	bwd.tgtPoint = fwd.srcPoint;

	if (owner != nullptr && owner->id >= 0) {
		pathOwnerData = *owner;
		pathOwner = &pathOwnerData;
	} else {
		pathOwnerData = PathOwner{};
		pathOwner = nullptr;
	}
	nodeLayer = layer;

	const uint32_t srcX = uint32_t(ToInt64(fwd.srcPoint.x / SQUARE_SIZE));
	const uint32_t srcZ = uint32_t(ToInt64(fwd.srcPoint.z / SQUARE_SIZE));
	const uint32_t tgtX = uint32_t(ToInt64(fwd.tgtPoint.x / SQUARE_SIZE));
	const uint32_t tgtZ = uint32_t(ToInt64(fwd.tgtPoint.z / SQUARE_SIZE));

	INode* srcNode = nodeLayer->GetNode(srcX, srcZ);
	INode* tgtNode = nodeLayer->GetNode(tgtX, tgtZ);

	pathSearchHash = GenerateHash(srcNode, tgtNode);
	pathPartialSearchHash = GenerateVirtualHash(srcNode, tgtNode);

	doPartialSearch = false;
	pathRequestWaiting = false;
	rejectPartialSearch = false;

	fwdNodesSearched = 0;
	bwdNodesSearched = 0;
}

// PathSearch::InitializeThread
void PathSearch::InitializeThread(SearchThreadData* threadData, IPath* pathToRepair) {
	searchThreadData = threadData;

	badGoal = false;

	// Note initializing the sparse thread is fairly expensive, so want to avoid doing it more than
	// necessary by not initializing it for raw path checks, which don't use it.
	if (rawPathCheck)
		return;

	// add 2 just in case the start and end nodes are closed. They can escape those nodes and check
	// all the open nodes. No more is required because nodes don't link themselves to closed nodes.
	searchThreadData->Init(nodeLayer->GetMaxNodesAlloced(), nodeLayer->GetNumOpenNodes() + 2);

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
	auto& bwd = directionalSearchData[SearchThreadData::SEARCH_BACKWARD];

	const float qtRefreshPathMinDist = ctx->qtRefreshPathMinDist;
	const auto isRemainingPathLongEnoughForRetrigger = [qtRefreshPathMinDist](const IPath *pathToRepair) {
		const uint32_t firstCleanPointId = pathToRepair->GetFirstNodeIdOfCleanPath();
		const uint32_t pointCount = pathToRepair->GetGoodNodeCount() + 1;
		const Vec3& prevPoint = pathToRepair->GetPoint(firstCleanPointId);
		uint32_t pathLength = 0;
		for (auto i = firstCleanPointId + 1; i < pointCount; ++i) {
			const Vec3& nextPoint = pathToRepair->GetPoint(i);
			// uint32 += float: the sum is formed in float and truncated back, as in Recoil
			pathLength = uint32_t(ToInt64(float(pathLength) + distance2D(nextPoint, prevPoint)));
			if (float(pathLength) >= qtRefreshPathMinDist)
				return true;
		}
		return false;
	};

	// Path repairs need only search to the point of finding the beginning of the renaming clean part of the old path.
	// Such searches are also restricted in the area they can search to avoid creating poor paths that would be better
	// off being recreated from scratch.
	doPathRepair = tryPathRepair
			&& (rawPathCheck == false)
			&& (pathToRepair != nullptr)
			&& (pathToRepair->IsRawPath() == false)
			&& (pathToRepair->GetFirstNodeIdOfCleanPath() > 0)
			&& (pathToRepair->GetFirstNodeIdOfCleanPath() < (pathToRepair->GetGoodNodeCount() - 1) )
			&& (pathToRepair->IsFullPath()
					|| pathToRepair->GetRepathTriggerIndex() == 0
					|| isRemainingPathLongEnoughForRetrigger(pathToRepair) );

	auto getTgtNode = [this, &fwd, pathToRepair](bool doPathRepair) {
		if (doPathRepair) {
			int firstCleanNodeId = pathToRepair->GetFirstNodeIdOfCleanPath();
			const IPath::PathNodeData& firstCleanNode = pathToRepair->GetNode(firstCleanNodeId);

			auto curNode = nodeLayer->GetPoolNode(firstCleanNode.nodeId);
			return curNode;
		}
		return nodeLayer->GetNode(uint32_t(ToInt64(fwd.tgtPoint.x / SQUARE_SIZE)), uint32_t(ToInt64(fwd.tgtPoint.z / SQUARE_SIZE)));
	};

	INode* srcNode = nodeLayer->GetNode(uint32_t(ToInt64(fwd.srcPoint.x / SQUARE_SIZE)), uint32_t(ToInt64(fwd.srcPoint.z / SQUARE_SIZE)));
	INode* tgtNode = getTgtNode(doPathRepair);

	// This shouldn't happen, but if it does for some reason, fall-back to full pathing.
	if (doPathRepair && tgtNode->AllSquaresImpassable()){
		tgtNode = nodeLayer->GetNode(uint32_t(ToInt64(fwd.tgtPoint.x / SQUARE_SIZE)), uint32_t(ToInt64(fwd.tgtPoint.z / SQUARE_SIZE)));
		doPathRepair = false;
	}

	const bool moveTargetOutOfExitOnly = ( tgtNode->IsExitOnly() && (!srcNode->IsExitOnly()) );

	if (moveTargetOutOfExitOnly || tgtNode->AllSquaresImpassable()) {
		// find nearest acceptable node because this will otherwise trigger a full walk of every pathable node.
		int searchWidth = std::max(ToInt(goalDistance)/SQUARE_SIZE, 16);
		INode* altTgtNode = nodeLayer->GetNearestNodeInArea
			( SRectangle
					( std::max(int(tgtNode->xmin()) - searchWidth, 0)
					, std::max(int(tgtNode->zmin()) - searchWidth, 0)
					, std::min(int(tgtNode->xmax()) + searchWidth, ctx->map->mapx)
					, std::min(int(tgtNode->zmax()) + searchWidth, ctx->map->mapy)
					)
			, int2{ToInt(fwd.tgtPoint.x / SQUARE_SIZE), ToInt(fwd.tgtPoint.z / SQUARE_SIZE)}
			, searchThreadData->tmpNodesStore
		);
		if (altTgtNode != nullptr) {
			tgtNode = altTgtNode;
			badGoal = true;
		}
	}

	fwd.srcSearchNode = &searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_FORWARD].InsertINode(srcNode->GetIndex());
	fwd.tgtSearchNode = &searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_FORWARD].InsertINodeIfNotPresent(tgtNode->GetIndex());

	// note src and tgt are swapped when searching backwards.
	bwd.srcSearchNode = &searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_BACKWARD].InsertINode(tgtNode->GetIndex());
	bwd.tgtSearchNode = &searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_BACKWARD].InsertINodeIfNotPresent(srcNode->GetIndex());

	fwd.srcSearchNode->nodeNumber = srcNode->GetNodeNumber();
	fwd.tgtSearchNode->nodeNumber = tgtNode->GetNodeNumber();

	bwd.srcSearchNode->nodeNumber = tgtNode->GetNodeNumber();
	bwd.tgtSearchNode->nodeNumber = srcNode->GetNodeNumber();

	for (int i=0; i<SearchThreadData::SEARCH_DIRECTIONS; ++i) {
		auto& data = directionalSearchData[i];
		data.openNodes = &searchThreadData->openNodes[i];
		data.minSearchNode = data.srcSearchNode;

		while (!data.openNodes->empty())
			data.openNodes->pop();
	}

	// Set search boundaries for path repairs. If a repair cannot be made within the boundaries then the path is better
	// off being fully rebuilt.
	if (doPathRepair) {
		int firstCleanNodeId = pathToRepair->GetFirstNodeIdOfCleanPath();
		fwd.tgtPoint = pathToRepair->GetPoint(firstCleanNodeId);

		const Vec3 diff = (fwd.tgtPoint  - fwd.srcPoint) / 2.f;
		const Vec3 midPoint = fwd.srcPoint + diff;
		const float searchHalfWidth = std::max(Fabs(diff.x), Fabs(diff.z));

		// float3 - float / float3 + float act on every component
		searchLimitMins = Vec3(midPoint.x - searchHalfWidth, midPoint.y - searchHalfWidth, midPoint.z - searchHalfWidth);
		searchLimitMaxs = Vec3(midPoint.x + searchHalfWidth, midPoint.y + searchHalfWidth, midPoint.z + searchHalfWidth);
	}

	curSearchNode = nullptr;
	nextSearchNode = nullptr;
}

// PathSearch::PreLoadNode
void PathSearch::PreLoadNode(uint32_t dir, uint32_t nodeId, uint32_t prevNodeId, const float2& netPoint, uint32_t stepIndex){
	auto& searchNodes = searchThreadData->allSearchedNodes[dir];
	auto& searchData = directionalSearchData[dir];

	SearchNode& searchNode = (nodeId != searchData.srcSearchNode->index && nodeId != searchData.tgtSearchNode->index)
				? searchNodes.InsertINode(nodeId)
				: searchNodes[nodeId];
	SearchNode* prevSearchNode = (prevNodeId != uint32_t(-1)) ? &searchNodes.InsertINodeIfNotPresent(prevNodeId) : nullptr;
	searchNode.SetPrevNode(prevSearchNode);
	searchNode.SetNeighborEdgeTransitionPoint(netPoint);
	searchNode.SetStepIndex(stepIndex);

	auto* curNode = nodeLayer->GetPoolNode(nodeId);
	CopyNodeBoundaries(searchNode, *curNode);
	searchNode.nodeNumber = curNode->GetNodeNumber();
	searchNode.badNode = (stepIndex == 999999);
}

// PathSearch::LoadPartialPath
void PathSearch::LoadPartialPath(IPath* path) {
	auto& nodes = path->GetNodeList();

	searchEarlyDrop = false;

	uint32_t badNodeCount = 0;
	{
		uint32_t stepIndex = 1;
		uint32_t prevNodeId = -1;
		uint32_t badPrevNodeId = -1;
		std::for_each(nodes.begin(), nodes.end(), [this, &prevNodeId, &badPrevNodeId, &stepIndex, &badNodeCount](const IPath::PathNodeData& node){
			if (!node.IsNodeBad()) {
				PreLoadNode(SearchThreadData::SEARCH_FORWARD, node.nodeId, prevNodeId, node.netPoint, stepIndex++);
				prevNodeId = node.nodeId;
			} else {
				// mark node being on an incomplete route and won't link back to forward src.
				// used by reverse partial search to drop out early. Set stepindex to non-zero so
				// it can't be confused with a genuine search step by the forward searcher.
				PreLoadNode(SearchThreadData::SEARCH_FORWARD, node.nodeId, badPrevNodeId, node.netPoint, 999999);
				badPrevNodeId = node.nodeId;
				badNodeCount++;
			}
		});
	}
	{
		uint32_t stepIndex = uint32_t(nodes.size()) - badNodeCount;
		float2 prevNetPoint;
		uint32_t prevNodeId = -1;
		std::for_each(nodes.rbegin(), nodes.rend(), [this, &prevNodeId, &prevNetPoint, &stepIndex](const IPath::PathNodeData& node){
			if (!node.IsNodeBad()) {
				PreLoadNode(SearchThreadData::SEARCH_BACKWARD, node.nodeId, prevNodeId, prevNetPoint, stepIndex--);
				prevNodeId = node.nodeId;
				prevNetPoint = node.netPoint;
			}
			// we don't need to set incomplete route step indices because the reverse path
			// explicitly doesn't capture the step index if it hits an early drop out.
		});
	}
	expectIncompletePartialSearch = (badNodeCount > 0);
}

// PathSearch::LoadRepairPath
void PathSearch::LoadRepairPath(IPath* pathToRepair) {
	const uint32_t firstCleanNodeId = pathToRepair->GetFirstNodeIdOfCleanPath();
	const uint32_t nodeCount = pathToRepair->GetGoodNodeCount();

	// The +1 is because the bwd.srcSearchNode will be the firstCleanNodeId node. So start from the next one on.
	uint32_t stepIndex = nodeCount - (firstCleanNodeId + 1);
	uint32_t prevNodeId = -1;
	float2 prevNetPoint = {goalPos.x, goalPos.z};

	// Only preload the reverse search results. We don't want to preload in the forward search results because the
	// reverse search may think it has connected with the forward search and create a path loop.
	// The firstCleanNodeId node should have step 0 so as to avoid the reverse search refusing to search, due to the
	// repair-special check where it tries to avoid damaging any preloaded nodes.
	for (auto i = nodeCount - 1; i >= firstCleanNodeId; --i) {
		const IPath::PathNodeData& node = pathToRepair->GetNode(i);

		PreLoadNode(SearchThreadData::SEARCH_BACKWARD, node.nodeId, prevNodeId, prevNetPoint, stepIndex--);
		prevNodeId = node.nodeId;
		prevNetPoint = node.netPoint;
	}

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];

	auto& bwd = directionalSearchData[SearchThreadData::SEARCH_BACKWARD];
	auto& bwdSearchNodes = searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_BACKWARD];

	int nodeId = pathToRepair->GetNode(nodeCount - 1).nodeId;

	SearchNode& searchNode = bwdSearchNodes[nodeId];
	bwd.repairPathRealSrcSearchNode = &searchNode;

	// This should always be true.
	if (bwdSearchNodes.isSet(fwd.srcSearchNode->GetIndex())) {
		const SearchNode& bwdNode = bwdSearchNodes[fwd.srcSearchNode->index];

		// Check whether the repair is starting on the clean path.
		if (bwdNode.GetStepIndex() > 0) {
			const float2& edgePoint = bwdNode.GetNeighborEdgeTransitionPoint();
			const Vec3 newTgtPoint{edgePoint.x, 0.f, edgePoint.y};

			fwd.tgtPoint = goalPos;
			fwd.tgtSearchNode = fwd.srcSearchNode;
			bwd.tgtPoint = newTgtPoint;
			bwd.tgtSearchNode = bwdNode.prevNode;
			bwd.srcSearchNode = bwd.repairPathRealSrcSearchNode;
		}
	}
}

// PathSearch::Execute
bool PathSearch::Execute(unsigned int searchStateOffset) {
	(void)searchStateOffset;

	if (rawPathCheck)
		return ExecuteRawSearch();

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
	auto& bwd = directionalSearchData[SearchThreadData::SEARCH_BACKWARD];

	haveFullPath = (fwd.srcSearchNode == fwd.tgtSearchNode);
	havePartPath = false;

	// early-out, but not for a repair path because it needs to build out the remaining path, but not if there is no
	// further path to build out.
	if (haveFullPath && (!doPathRepair || bwd.srcSearchNode->prevNode == nullptr)) {
		// Ensure the node data is pulled
		{
		auto* curNode = nodeLayer->GetPoolNode(fwd.srcSearchNode->GetIndex());
		InitSearchNodeData(fwd.srcSearchNode, curNode);
		}
		{ // bwd node may not be the same as fwd if path repair is on
		auto* curNode = nodeLayer->GetPoolNode(bwd.srcSearchNode->GetIndex());
		InitSearchNodeData(bwd.srcSearchNode, curNode);
		}
		return true;
	}

	return ExecutePathSearch();
}

// (not Recoil's: see the header)
bool PathSearch::ExecuteRoute(const uint32_t* nodes, const float2* entered, size_t count) {
	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
	if (badGoal || count == 0) return false;
	if (nodes[0] != fwd.srcSearchNode->GetIndex() || nodes[count - 1] != fwd.tgtSearchNode->GetIndex()) return false;

	auto& searchNodes = searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_FORWARD];
	SearchNode* prev = nullptr;
	for (size_t i = 0; i < count; ++i) {
		SearchNode* node = &searchNodes.InsertINodeIfNotPresent(int(nodes[i]));
		const INode* leaf = nodeLayer->GetPoolNode(nodes[i]);
		CopyNodeBoundaries(*node, *leaf);
		node->nodeNumber = leaf->GetNodeNumber();
		node->SetPrevNode(prev);
		node->SetNeighborEdgeTransitionPoint(entered[i]);
		prev = node;
	}
	haveFullPath = true;
	havePartPath = false;
	useFwdPathOnly = true;
	return true;
}

// PathSearch::InitStartingSearchNodes
void PathSearch::InitStartingSearchNodes() {
	fwdPathConnected = false;
	bwdPathConnected = false;

	// max nodes is split between forward and reverse search.
	if (pathOwner != nullptr){
		float relativeModifier = std::max(ctx->mapRelativeMaxNodesSearched, ctx->qtMaxNodesSearchedRelativeToMapOpenNodes);
		int relativeLimit = ToInt(float(nodeLayer->GetNumOpenNodes()) * relativeModifier);
		int absoluteLimit = std::max(ctx->mapMaxNodesSearched, ctx->qtMaxNodesSearched);

		nodeSearchLimit = std::max(absoluteLimit, relativeLimit) >> 1;
	} else {
		nodeSearchLimit = std::numeric_limits<int>::max();
	}

	searchThreadData->ResetQueue();

	for (int i = 0; i < SEARCH_DIRS; ++i) {
		auto& data = directionalSearchData[i];

		// Path repair holds the reverse source node in a different place. We use a nearer node to speed up the search
		// so that we are only search for a path in the damaged area, rather than the whole map.
		auto* srcNode = data.srcSearchNode;

		// In a path repair the backwards start point is linked to the rest of the original path that we want to keep.
		// Don't clear the previous node otherwise the clean/kept path won't be unwind.
		bool keepPrevNode = (doPathRepair && i == SearchThreadData::SEARCH_BACKWARD);
		SearchNode *prevNode = (keepPrevNode) ? srcNode->GetPrevNode() : nullptr;
		Vec3 srcPoint = (keepPrevNode)
			? Vec3(srcNode->GetNeighborEdgeTransitionPoint().x, 0.f, srcNode->GetNeighborEdgeTransitionPoint().y)
			: data.srcPoint;

		ResetState(srcNode, data, srcPoint);
		UpdateNode(srcNode, prevNode, 0);

		auto* curNode = nodeLayer->GetPoolNode(data.srcSearchNode->GetIndex());
		CopyNodeBoundaries(*data.srcSearchNode, *curNode);
	}
}

// PathSearch::UpdateHcostMult
void PathSearch::UpdateHcostMult() {
	// be as optimistic as possible: assume the remainder of our path will
	// cover only flat terrain with maximum speed-modifier between nxtPoint
	// and tgtPoint
	switch (searchType) {
		case PATH_SEARCH_ASTAR:
			{
				// comp.relSpeedModinfos[nodeLayer->GetNodelayer()].max
				hCostMult = 1.0f / nodeLayer->GetMaxRelSpeedMod();
			}
			break;
		case PATH_SEARCH_DIJKSTRA:
			hCostMult = 0.0f;
			break;
	}

	// Path repair is special in that we are fully linking paths, no early out is permitted.
	adjustedGoalDistance = (doPathRepair) ? -1.f : goalDistance * hCostMult;
}

// PathSearch::RemoveOutdatedOpenNodesFromQueue
void PathSearch::RemoveOutdatedOpenNodesFromQueue(int searchDir) {
	// Remove any out-of-date node entries in the queue.
	DirectionalSearchData& searchData = directionalSearchData[searchDir];

	while (!(*searchData.openNodes).empty()) {
		SearchQueueNode curOpenNode = (*searchData.openNodes).top();
		curSearchNode = &searchThreadData->allSearchedNodes[searchDir][curOpenNode.nodeIndex];

		// Check if this node entity is valid
		if (curOpenNode.heapPriority <= curSearchNode->GetHeapPriority())
			break;

		// remove the entry
		(*searchData.openNodes).pop();
	}
}

// PathSearch::IsNodeActive
bool PathSearch::IsNodeActive(const SearchNode& curSearchNode) const {
	// prevNode catches all cases except the starting node.
	// Path H-cost will avoid reporting unwalked target node as a false positive, but catch starting node.
	// Step index check ensures even the initial node of a partial-share path is picked up. The first node fails the
	// first two checks.
	return (curSearchNode.GetPrevNode() != nullptr)
		|| (curSearchNode.GetPathCost(NODE_PATH_COST_H) != std::numeric_limits<float>::infinity())
		|| (curSearchNode.GetStepIndex() > 0);
}

// PathSearch::SetNodeSearchLimit
void PathSearch::SetNodeSearchLimit() {
	if (pathOwner == nullptr) return;

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];

	// math::SQRT2 is the ratio of the distance between a square's diagonals and it's side. (approx 1.41)
	// We need to approximate the average distance a QTPFS node presents. Just using the length would leave us quite
	// short because paths generally don't cross nodes on only orthogonal angles. Using the diagonal lenth may be too
	// much. So let's take the average of the two.
	constexpr float SQRT2 = 1.41421356237f;
	constexpr float LENGTH_ADJUST_RATIO = (1.f + SQRT2) * 0.5;

	const float dist = distance2D(fwd.tgtPoint, fwd.srcPoint);
	const int mapSquares = ctx->map->mapx * ctx->map->mapy;
	const float avgNodeLength = Sqrt(float(mapSquares) / float(nodeLayer->GetNumLeafNodes())) * LENGTH_ADJUST_RATIO * SQUARE_SIZE;

	// Approximate the distance the pathing system can search out to. The calculation takes into account that we use
	// bi-directional path finding.
	const float maxDist = Sqrt(float(ctx->qtMaxNodesSearched>>1)) * 2 * avgNodeLength;

	constexpr int minNodesSearched = 256;
	const int limit = ctx->qtMaxNodesSearched>>1;

	const float interp = std::clamp(dist / maxDist, 0.f, 1.f);
	nodeSearchLimit = std::max(minNodesSearched, ToInt(limit * CircularEaseOut(interp)));
}

// The reverseTrace lambda of PathSearch::ExecutePathSearch
void PathSearch::ReverseTrace(int dir) {
	auto& fwd = directionalSearchData[dir];
	auto& bwd = directionalSearchData[1 - dir];
	auto& fwdSearchNodes = searchThreadData->allSearchedNodes[dir];
	auto& revSearchNodes = searchThreadData->allSearchedNodes[1 - dir];
	auto* prevFwdNode = fwd.tgtSearchNode;
	SearchNode* fwdCurNode = fwd.tgtSearchNode;
	bool expectedNodeIsBad = ((dir == SearchThreadData::SEARCH_BACKWARD) & searchEarlyDrop);

	if (!revSearchNodes.isSet(fwd.tgtSearchNode->GetIndex()))
		return;

	SearchNode* revCurNode = &revSearchNodes[fwd.tgtSearchNode->GetIndex()];
	SearchNode* revStartingNode = &revSearchNodes[bwd.srcSearchNode->GetIndex()];
	float2 nextTransitionPoint = revCurNode->selectedNetpoint;
	revCurNode = revCurNode->GetPrevNode();
	while (revCurNode != nullptr) {

		if (expectedNodeIsBad && (revCurNode->isNodeBad() == false)) {
			// Recoil indexes with [dir - 1]; expectedNodeIsBad implies
			// dir == SEARCH_BACKWARD, so this is directionalSearchData[0].
			auto& bwd = directionalSearchData[dir - 1];

			// Surprise! We've found a route between forward and back routes! All the reverse route should have
			// been bad nodes, but we've just connected with a good node. Set the search results accordingly.

			fwd.tgtSearchNode = prevFwdNode;
			fwd.minSearchNode = fwd.tgtSearchNode;
			bwd.tgtSearchNode = revCurNode;
			bwd.minSearchNode = bwd.tgtSearchNode;
			const float2& searchTransitionPoint = nextTransitionPoint;

			// we know this is really the reverse search.
			fwd.tgtPoint = Vec3(searchTransitionPoint.x, 0.f, searchTransitionPoint.y);

			haveFullPath = true;
			useFwdPathOnly = false;
			searchEarlyDrop = false;
			return;
		}

		// The backwards search doesn't have the bad nodes data loaded (so as not to confuse the forward search.)
		// We should make sure that it is loaded if it will now be used.
		// Note: for the first iteration of this loop, this check will always be false, we're starting from a
		// searched node, which are always loaded.
		if (fwdSearchNodes.isSet(revCurNode->GetIndex()) == false) {
			fwdCurNode = &fwdSearchNodes.InsertINode(revCurNode->GetIndex());
			fwdCurNode->CopyGeneralNodeData(*revCurNode);
			fwdCurNode->prevNode = prevFwdNode;
			fwdCurNode->selectedNetpoint = nextTransitionPoint;
		} else {
			fwdCurNode = &fwdSearchNodes[revCurNode->GetIndex()];

			// Can happen for bad path loading - it is present on fwd. It it gets partially loaded on bwd due to
			// being a neighbour, but didn't get fully loaded because it wasn't visited in the bwd search.
			if (fwdCurNode->xmax == 0) {
				fwdCurNode->CopyGeneralNodeData(*revCurNode);
				fwdCurNode->prevNode = prevFwdNode;
				fwdCurNode->selectedNetpoint = nextTransitionPoint;
			}
		}
		prevFwdNode = fwdCurNode;
		nextTransitionPoint = revCurNode->selectedNetpoint;

		// If we reach the source node of the reverse of this search then we can stop. It is possible that the path
		// can continue because the shared path may run through the source node.
		if (revCurNode->GetIndex() == revStartingNode->GetIndex()) {
			break;
		}

		revCurNode = revCurNode->GetPrevNode();
	}

	// If we've traced a path to the target node, so we have a full path.
	if (dir == SearchThreadData::SEARCH_FORWARD) {
		if (fwdCurNode->GetIndex() == fwd.tgtSearchNode->GetIndex() || fwdCurNode->GetIndex() == revStartingNode->GetIndex()) {
			haveFullPath = true;
			useFwdPathOnly = true;
			searchEarlyDrop = false;
		}
	}

	fwd.tgtSearchNode = fwdCurNode;
	fwd.minSearchNode = fwd.tgtSearchNode;
}

// PathSearch::ExecutePathSearch
bool PathSearch::ExecutePathSearch() {
	UpdateHcostMult();
	InitStartingSearchNodes();

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
	auto& fwdSearchNodes = searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_FORWARD];

	auto& bwd = directionalSearchData[SearchThreadData::SEARCH_BACKWARD];
	auto& bwdSearchNodes = searchThreadData->allSearchedNodes[SearchThreadData::SEARCH_BACKWARD];

	bool continueSearching = !(*fwd.openNodes).empty();

	bool isFullSearch = !doPartialSearch;

	auto nodeIsEarlyDrop = [](const SearchNode& curSearchNode) {
		return (curSearchNode.isNodeBad());
	};

	auto reverseTrace = [this](int dir) { ReverseTrace(dir); };

	auto copyNodeBoundary = [this](SearchNode& dest) {
		if (!(dest.xmax > 0 || dest.zmax > 0)) {
			auto* curNode = nodeLayer->GetPoolNode(dest.GetIndex());
			CopyNodeBoundaries(dest, *curNode);
			dest.nodeNumber = curNode->GetNodeNumber();
		}
	};

	if (badGoal) {
		// Move the reverse search start point to the closest point to the goalPos.
		auto* curNode = nodeLayer->GetPoolNode(bwd.srcSearchNode->GetIndex());
		float2 tmpPoint
			{ float(curNode->xmid() * SQUARE_SIZE)
			, float(curNode->zmid() * SQUARE_SIZE)};

		bwd.srcSearchNode->SetNeighborEdgeTransitionPoint(tmpPoint);
		bwd.srcPoint = FindNearestPointOnNodeToGoal(*bwd.srcSearchNode, goalPos);
		bwd.srcSearchNode->SetNeighborEdgeTransitionPoint({bwd.srcPoint.x, bwd.srcPoint.z});
	}

	// The early out check didn't apply to path repairs because it needs to build out the rest of the path. Check for
	// it now and trigger a reverse path build. We don't need to go through the search loop.
	if (doPathRepair) {
		// If true, this means the forward and reverse searches are staring on the same node.
		if (haveFullPath) {
			const float2& searchTransitionPoint = bwd.srcSearchNode->GetNeighborEdgeTransitionPoint();

			// step back into the exist reverse path. The forward search needs to point to the current node.
			bwd.tgtSearchNode = bwd.srcSearchNode->prevNode;
			fwd.tgtSearchNode->SetNeighborEdgeTransitionPoint(searchTransitionPoint);
			bwd.tgtPoint = Vec3(searchTransitionPoint.x, 0.f, searchTransitionPoint.y);

			continueSearching = false;
		}
	}

	while (continueSearching) {
		if (!(*fwd.openNodes).empty()) {
			fwdNodesSearched++;
			IterateNodes(SearchThreadData::SEARCH_FORWARD);

			// Search area limits are only used when the reverse search has determined that the
			// goal is not reachable. UPDATE: not anymore, they are now always in effect due to
			// several scenarios that impact performance.
			// 1. Maps with huge islands.
			// 2. Players wall off the map in PvE modes, create huge artificial islands.
			if (fwdNodesSearched >= size_t(nodeSearchLimit))
				searchThreadData->ResetQueue(SearchThreadData::SEARCH_FORWARD);

			if (bwdSearchNodes.isSet(curSearchNode->GetIndex())) {
				SearchNode& bwdNode = bwdSearchNodes[curSearchNode->GetIndex()];
				fwdPathConnected = IsNodeActive(bwdNode);
				if (fwdPathConnected){
					fwdStepIndex = curSearchNode->GetStepIndex();
					copyNodeBoundary(bwdNode);

					// If step Index is 0, then a full path was found. This can happen for partial
					// searches, if the partial path isn't actually close enough.
					if (curSearchNode->GetStepIndex() == 0) { isFullSearch = true; }

					// If the current node is the target node and the is was a partial search, then we is now a full search.
					// This is here to catch the situation where the reverse path are bad nodes.
					if (curSearchNode == fwd.tgtSearchNode && !isFullSearch) {
						isFullSearch = true;
					}

					fwd.tgtSearchNode = curSearchNode;
					searchThreadData->ResetQueue(SearchThreadData::SEARCH_FORWARD);

					// Check whether the connected path ends within the goal distance.
					// Find the last node in the bwd path.
					auto* lastNode = &bwdNode;
					while (lastNode->prevNode != nullptr) {
						lastNode = lastNode->prevNode;
					}

					// If we trace back to the bwd source node, then we have a full path already.
					// No need to worry about goal distance.
					if (lastNode != bwd.srcSearchNode) {
						// helper functions
						const auto SqDistance2D = [](const Vec3& p0, const float2& p1) -> float {
							const float dx = p0.x - p1.x;
							const float dz = p0.z - p1.y;
							return (dx * dx + dz * dz);
						};
						// the float3 overload picked for FindNearestPointOnNodeToGoal's result
						// (float2 has a converting constructor from anything with .x/.y:
						// a float3 argument becomes float2(x, y), so p1.y is the float3's y)
						const auto SqDistance2DVec = [](const Vec3& p0, const Vec3& p1) -> float {
							const float dx = p0.x - p1.x;
							const float dz = p0.z - p1.y;
							return (dx * dx + dz * dz);
						};

						// Find the nearest point on that node to the goal.
						const auto* curNode = nodeLayer->GetPoolNode(lastNode->GetIndex());
						float distToGoalSq = 0;
						if (curNode->GetNeighbours().size() > 0) {
							// std::ranges::min_element with a projection: the first minimum
							const auto& ngbs = curNode->GetNeighbours();
							const INode::NeighbourPoints* nearestPoint = &ngbs[0];
							float nearestDist = SqDistance2D(fwd.tgtPoint, nearestPoint->netpoints[0]);
							for (size_t n = 1; n < ngbs.size(); n++) {
								const float d = SqDistance2D(fwd.tgtPoint, ngbs[n].netpoints[0]);
								if (d < nearestDist) {
									nearestDist = d;
									nearestPoint = &ngbs[n];
								}
							}

							// Configure the search result params if the path ends within the goal distance.
							distToGoalSq = SqDistance2D(fwd.tgtPoint, nearestPoint->netpoints[0]);
						} else {
							// If this node has no neighbours, then it is a dead end. Just check the distance from the
							// node itself. This will only happen if the search starts within an isolated node, which
							// is a very fringe case, but it is possible.
							distToGoalSq = SqDistance2DVec(fwd.tgtPoint, FindNearestPointOnNodeToGoal(*lastNode, goalPos));
						}
						if ( distToGoalSq <= goalDistance*goalDistance ){
							useFwdPathOnly = true;
							expectIncompletePartialSearch = true;
							badGoal = false;
							searchThreadData->ResetQueue(SearchThreadData::SEARCH_BACKWARD);
						}
					}
				}

				haveFullPath = (isFullSearch) ? fwdPathConnected : bwdPathConnected & fwdPathConnected;
				if (haveFullPath){
					if (searchEarlyDrop) {
						// Turns out that there was a path after all.
						searchEarlyDrop = false;
					}

					if (curSearchNode->GetPrevNode() == nullptr) {
						// Can only happen with path repairs, because partial paths require both fwd and bwd to set
						// haveFullPath, which means the fwd going first can't get here if the starting node is on a
						// shared path.
						bwd.tgtSearchNode = bwdNode.prevNode;
						fwd.tgtSearchNode = fwd.minSearchNode = curSearchNode;

						const float2& searchTransitionPoint = bwdNode.GetNeighborEdgeTransitionPoint();
						bwd.tgtPoint = Vec3(searchTransitionPoint.x, 0.f, searchTransitionPoint.y);
					} else {
						fwd.tgtSearchNode = curSearchNode->GetPrevNode();
						bwd.tgtSearchNode = &bwdNode;

						const float2& searchTransitionPoint = curSearchNode->GetNeighborEdgeTransitionPoint();
						bwd.tgtPoint = Vec3(searchTransitionPoint.x, 0.f, searchTransitionPoint.y);
					}

					searchThreadData->ResetQueue(SearchThreadData::SEARCH_BACKWARD);
				}
			} else if (curSearchNode->GetPathCost(NODE_PATH_COST_H) <= adjustedGoalDistance) {
				// if the forward search has got close enough to the goal, then we don't need the
				// reverse search.
				useFwdPathOnly = true;

				// Technically it is a full path.
				haveFullPath = true;
				fwd.tgtSearchNode = curSearchNode;

				// It turns out that the goal isn't bad any more.
				badGoal = false;

				searchThreadData->ResetQueue(SearchThreadData::SEARCH_FORWARD);
				searchThreadData->ResetQueue(SearchThreadData::SEARCH_BACKWARD);
			}
			RemoveOutdatedOpenNodesFromQueue(SearchThreadData::SEARCH_FORWARD);

			// We're done with the forward path and we expect the reverse path to fail so stop it right there.
			if ((*fwd.openNodes).empty() && expectIncompletePartialSearch){
				SetNodeSearchLimit();
			}
		}

		if (!(*bwd.openNodes).empty()) {
			bwdNodesSearched++;
			IterateNodes(SearchThreadData::SEARCH_BACKWARD);

			if (bwdNodesSearched >= size_t(nodeSearchLimit))
				searchThreadData->ResetQueue(SearchThreadData::SEARCH_BACKWARD);

			if (fwdSearchNodes.isSet(curSearchNode->GetIndex())) {
				SearchNode& fwdNode = fwdSearchNodes[curSearchNode->GetIndex()];

				searchEarlyDrop = nodeIsEarlyDrop(fwdNode);
				if (!searchEarlyDrop) {
					bwdPathConnected = IsNodeActive(fwdNode);
				}
				if (bwdPathConnected) {
					bwdStepIndex = curSearchNode->GetStepIndex();
					copyNodeBoundary(fwdNode);

					// If step Index is 0, then a full path was found. This can happen for partial
					// searches, if the partial path isn't actually close enough.
					if (curSearchNode->GetStepIndex() == 0) { isFullSearch = true; }
				}
				if (bwdPathConnected || searchEarlyDrop) {
					bwd.tgtSearchNode = curSearchNode;
					searchThreadData->ResetQueue(SearchThreadData::SEARCH_BACKWARD);
				}

				haveFullPath = (isFullSearch) ? bwdPathConnected : bwdPathConnected & fwdPathConnected;
				if (haveFullPath) {
					if (curSearchNode->GetPrevNode() == nullptr) {
						useFwdPathOnly = true;
						fwd.tgtSearchNode = &fwdNode;
					} else {
						bwd.tgtSearchNode = curSearchNode->GetPrevNode();
						fwd.tgtSearchNode = &fwdNode;

						const float2& searchTransitionPoint = curSearchNode->GetNeighborEdgeTransitionPoint();
						bwd.tgtPoint = Vec3(searchTransitionPoint.x, 0.f, searchTransitionPoint.y);
					}
					searchThreadData->ResetQueue(SearchThreadData::SEARCH_FORWARD);
				}
			}
			RemoveOutdatedOpenNodesFromQueue(SearchThreadData::SEARCH_BACKWARD);

			// Limit forward search to avoid excessively costly searches when the path cannot be
			// joined. This should be okay for partial searches as well.
			if ((*bwd.openNodes).empty() && !bwdPathConnected)
				SetNodeSearchLimit();
		}

		// stop if forward search is done, even if reverse search can continue. If forward search
		// is done, then no path can be found and we have the nearest node if one is present.
		// Reverse search will have to make do with what is has established for the sake of faster
		// earlier drop out checks in related partial-shared searches. We can't stop if reverse
		// search is done because we need the nearest node, which can only be found by the forward
		// search.
		if (isFullSearch)
			continueSearching = !(*fwd.openNodes).empty();
		else
			continueSearching = (fwdPathConnected) ? !(*bwd.openNodes).empty() : !(*fwd.openNodes).empty();
	}

	if (doPathRepair) {
		// Move the backwards source node to where it would be if this was complete path search, rather than a repair.
		bwd.srcSearchNode = bwd.repairPathRealSrcSearchNode;
	}

	if (searchEarlyDrop) {
		// move forward only needed for incomplete partial searches,
		// but only if forward was able to find the partially shared path.
		if (fwdPathConnected)
			reverseTrace(SearchThreadData::SEARCH_FORWARD);
		if (bwdPathConnected && !useFwdPathOnly)
			reverseTrace(SearchThreadData::SEARCH_BACKWARD);
	} else if (doPartialSearch) {
		// Sanity check the path is properly connected. Partial searches can fail this check.
		// If a partial search found a full path instead of connecting to the partial path, then
		// isFullSearch is set to true and a check isn't needed.
		if (haveFullPath) {
			if (!isFullSearch) {
				if (fwdStepIndex > bwdStepIndex){
					haveFullPath = havePartPath = false;
					rejectPartialSearch = true;
					return false;
				}
			}
		} else {
			if (fwdPathConnected) {
				// if the partial path could not connect the reverse path, then we need to reject.
				if (!bwdPathConnected && !expectIncompletePartialSearch) {
					haveFullPath = havePartPath = false;
					rejectPartialSearch = true;
					return false;
				}

				// Connected part path needs to be walked. It is done if searchEarlyDrop == true,
				// but it also needs to be done if the backward search didn't connect.
				reverseTrace(SearchThreadData::SEARCH_FORWARD);
			}
		}
	}

	if (doPathRepair && !haveFullPath) {
		// Prevent this request from being processed further.
		haveFullPath = havePartPath = false;

		// This will have the path request rescheduled for the next frame.
		pathRequestWaiting = true;

		// If a complete repair path cannot be found, then abort this search and switch to a full repath.
		return false;
	}

	havePartPath = (fwd.minSearchNode != fwd.srcSearchNode)
				// Normally now, we would count this as a part path to avoid units smashing against
				// walls because elsewhere the pathing cannot fail, but as units can be trapped then
				// allow them to force their movement. The path manager forces paths incase the unit
				// is trapped in a wreck or something.
				|| (!nodeLayer->GetPoolNode(fwd.srcSearchNode->GetIndex())->AllSquaresImpassable());

	// QTPFS_SUPPORT_PARTIAL_SEARCHES
	// adjust the target-point if we only got a partial result
	// NOTE:
	//   movement code has handles special cases where the last waypoint isn't reachable so there
	//   is no need to change the target point anymore.
	if (!haveFullPath && havePartPath) {
		fwd.tgtSearchNode = fwd.minSearchNode;

		// used to trace a bad path to give partial searches a chance of an early out
		// in reverse searches.
		bwd.tgtSearchNode = bwd.minSearchNode;

		// Final position needs to be the closest point on the last quad to the goal.
		fwd.tgtPoint = FindNearestPointOnNodeToGoal(*fwd.tgtSearchNode, goalPos);
	} else if (badGoal) {
		// reverse source point has already been setup as the closest point to the goalPos.
		fwd.tgtPoint = bwd.srcPoint;
	} else if (useFwdPathOnly) {
		fwd.tgtPoint = FindNearestPointOnNodeToGoal(*fwd.tgtSearchNode, goalPos);
	}

	return (haveFullPath || havePartPath);
}

// PathSearch::ExecuteRawSearch
bool PathSearch::ExecuteRawSearch() {
	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];

	int2 nearestSquare;

	if (groupRaw) {
		haveFullPath = useFwdPathOnly = GroupPaths::Straight(*nodeLayer, fwd.srcPoint, fwd.tgtPoint);
		return haveFullPath;
	}

	haveFullPath = DoRawSearch( *ctx, *nodeLayer, fwd.srcPoint, fwd.tgtPoint, goalDistance
						 , true, true, false, nullptr, nullptr, &nearestSquare);

	if (haveFullPath) {
		useFwdPathOnly = true;

		// Check whether the nearest point has to be moved.
		int2 pos2 = {(nearestSquare.x * SQUARE_SIZE) + (SQUARE_SIZE/2), (nearestSquare.y * SQUARE_SIZE) + (SQUARE_SIZE/2)};
		Vec3 pos(float(pos2.x), 0.f, float(pos2.y));

		// Slightly higher than cos(45)*8, but smaller than a square width.
		// Position is taken from the mid point of a square so we need a little tolerance to check whether it is the
		// same square.
		const int tolerance = (SQUARE_SIZE * 3) / 4;
		if (pos.SqDistance2D(fwd.tgtPoint) > float(tolerance * tolerance))
			fwd.tgtPoint = pos;
	}

	return haveFullPath;
}

// PathSearch::ResetState
void PathSearch::ResetState(SearchNode* node, struct DirectionalSearchData& searchData, const Vec3& srcPoint) {
	// will be copied into srcNode by UpdateNode()
	netPoints[0] = {srcPoint.x, srcPoint.z};

	gDists[0] = 0.0f;
	hDists[0] = distance2D(srcPoint, searchData.tgtPoint);
	gCosts[0] = 0.0f;
	hCosts[0] = hDists[0] * hCostMult;

	for (unsigned int i = 1; i < QTPFS_MAX_NETPOINTS_PER_NODE_EDGE; i++) {
		netPoints[i] = {0.0f, 0.0f};

		gDists[i] = 0.0f;
		hDists[i] = 0.0f;
		gCosts[i] = 0.0f;
		hCosts[i] = 0.0f;
	}

	(*searchData.openNodes).emplace(node->GetIndex(), 0.f);
}

// PathSearch::LocalUpdateNode
void PathSearch::LocalUpdateNode(SearchNode* nextNode, SearchNode* prevNode, float gCost, float hCost, const float2& netPoint) {
	// NOTE:
	//   the heuristic must never over-estimate the distance,
	//   but this is *impossible* to achieve on a non-regular
	//   grid on which any node only has an average move-cost
	//   associated with it --> paths will be "nearly optimal"
	nextNode->SetPrevNode(prevNode);
	nextNode->SetPathCosts(gCost, hCost);
	nextNode->SetNeighborEdgeTransitionPoint(netPoint);
}

// PathSearch::UpdateNode
void PathSearch::UpdateNode(SearchNode* nextNode, SearchNode* prevNode, unsigned int netPointIdx) {
	nextNode->SetPrevNode(prevNode);
	nextNode->SetPathCosts(gCosts[netPointIdx], hCosts[netPointIdx]);
	nextNode->SetNeighborEdgeTransitionPoint(netPoints[netPointIdx]);
}

// PathSearch::IterateNodes
void PathSearch::IterateNodes(unsigned int searchDir) {
	DirectionalSearchData& searchData = directionalSearchData[searchDir];

	SearchQueueNode curOpenNode = (*searchData.openNodes).top();
	(*searchData.openNodes).pop();

	curSearchNode = &searchThreadData->allSearchedNodes[searchDir][curOpenNode.nodeIndex];

	if (curSearchNode->xmax == 0) {
		auto* curNode = nodeLayer->GetPoolNode(curOpenNode.nodeIndex);
		InitSearchNodeData(curSearchNode, curNode);
	}

	// Path repairs are restricted to the area in which they can search.
	if (doPathRepair) {
		if (curSearchNode->xmin*SQUARE_SIZE > searchLimitMaxs.x) { return; }
		if (curSearchNode->xmax*SQUARE_SIZE < searchLimitMins.x) { return; }
		if (curSearchNode->zmin*SQUARE_SIZE > searchLimitMaxs.z) { return; }
		if (curSearchNode->zmax*SQUARE_SIZE < searchLimitMins.z) { return; }
	}

	// Check if we've linked up with the other search
	auto& otherNodes = searchThreadData->allSearchedNodes[1 - searchDir];
	if (otherNodes.isSet(curSearchNode->GetIndex())){
		// Check whether it has been processed yet
		if (IsNodeActive(otherNodes[curSearchNode->GetIndex()])) {
			return;
		}
	}

	// QTPFS_SUPPORT_PARTIAL_SEARCHES
	// remember the node with lowest h-cost in case the search fails to reach tgtNode
	if (curSearchNode->GetPathCost(NODE_PATH_COST_H) < searchData.minSearchNode->GetPathCost(NODE_PATH_COST_H))
		searchData.minSearchNode = curSearchNode;

	// Early drop out for forward searches that have reached close enough to the goal. The main search loop
	// will check and handle this.
	if (searchDir == SearchThreadData::SEARCH_FORWARD) {
		if (curSearchNode->GetPathCost(NODE_PATH_COST_H) <= adjustedGoalDistance)
			return;
	}

	auto* curNode = nodeLayer->GetPoolNode(curOpenNode.nodeIndex);

	IterateNodeNeighbors(curNode, searchDir);
}

// PathSearch::IterateNodeNeighbors
void PathSearch::IterateNodeNeighbors(const INode* curNode, unsigned int searchDir) {
	DirectionalSearchData& searchData = directionalSearchData[searchDir];

	const float2& curPoint2 = curSearchNode->GetNeighborEdgeTransitionPoint();

	// TODO: get rid of the need for this!!
	// Allow units to escape if starting in a closed node - a cost of infinity would prevent them escaping.
	const float curNodeSanitizedCost = curNode->AllSquaresImpassable() ? QTPFS_CLOSED_NODE_COST : curNode->GetMoveCost();

	const auto& nxtNodes = curNode->GetNeighbours();
	for (unsigned int i = 0; i < nxtNodes.size(); i++) {
		// NOTE:
		//   this uses the actual distance that edges of the final path will cover,
		//   from <curPoint> (initialized to sourcePoint) to a position on the edge
		//   shared between <curNode> and <nxtNode>
		//   (each individual path-segment is weighted by the average move-cost of
		//   the node it crosses, which is the reciprocal of the average speed-mod)
		// NOTE:
		//   short paths that should have 3 points (2 nodes) can contain 4 (3 nodes);
		//   this happens when a path takes a "detour" through a corner neighbor of
		//   srcNode if the shared corner vertex is closer to the goal position than
		//   any transition-point on the edge between srcNode and tgtNode
		// NOTE:
		//   H needs to be of the same order as G, otherwise the search reduces to
		//   Dijkstra (if G dominates H) or becomes inadmissable (if H dominates G)
		//   in the first case we would explore many more nodes than necessary (CPU
		//   nightmare), while in the second we would get low-quality paths (player
		//   nightmare)
		int nxtNodesId = nxtNodes[i].nodeId;

		nextSearchNode = &searchThreadData->allSearchedNodes[searchDir].InsertINodeIfNotPresent(nxtNodesId);

		// Don't process the node we just came from. We can't improve on the route by doubling back on ourselves.
		if (curSearchNode->GetPrevNode() == nextSearchNode)
			continue;

		// Forbid the reverse search from trampling on it's preloaded nodes for path repair, because even though the
		// search resticted is to an AABB, the remaining existing path can flow in and out of this region. If we
		// connect the reverse in this particular scenario, it will create an infinite loop.
		if ( doPathRepair && (searchDir == SearchThreadData::SEARCH_BACKWARD) && (nextSearchNode->GetStepIndex() > 0) ) {
			continue;
		}

		const bool isTarget = (nextSearchNode == searchData.tgtSearchNode);
		INode *nxtNode = nullptr;
		if (isTarget) {
			nxtNode = nodeLayer->GetPoolNode(nxtNodesId);
		}

		// if only one transition-point is allowed per edge,
		// this will always be the edge's center --> no need
		// to be fancy (note that this is not always the best
		// option, it causes local and global sub-optimalities
		// which SmoothPath can only partially address)
		const float2& netPoint = nxtNodes[i].netpoints[0];

		const float gDist = Distance(curPoint2, netPoint);
		float gCost =
			curSearchNode->GetPathCost(NODE_PATH_COST_G) +
			curNodeSanitizedCost * gDist;

		// (most neighbours are no better reached from here; the heuristic is for the others)
		if (!isTarget && gCost >= nextSearchNode->GetPathCost(NODE_PATH_COST_G))
			continue;

		const float hDist = distance2D(searchData.tgtPoint, netPoint);
		const float hCost = hDist * hCostMult * float(!isTarget);

		if (isTarget) {
			gCost += nxtNode->GetMoveCost() * hDist;
		}

		if (gCost >= nextSearchNode->GetPathCost(NODE_PATH_COST_G))
			continue;

		LocalUpdateNode(nextSearchNode, curSearchNode, gCost, hCost, netPoint);
		(*searchData.openNodes).emplace(nextSearchNode->GetIndex(), nextSearchNode->GetHeapPriority());
	}
}

// PathSearch::Finalize
void PathSearch::Finalize(IPath* path) {
	path->SetRepathTriggerIndex(0);
	path->SetIsRawPath(rawPathCheck);
	if (!rawPathCheck) {
		TracePath(path);

		// QTPFS_SMOOTH_PATHS
		SmoothPath(path);
	} else {

		auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
		path->AllocPoints(2);
		path->SetSourcePoint({fwd.srcPoint.x, 0.f, fwd.srcPoint.z});
		path->SetTargetPoint({fwd.tgtPoint.x, 0.f, fwd.tgtPoint.z});
	}
	path->SetNextPointIndex(0);
	path->SetRepathTriggered(false);
	path->SetFirstNodeIdOfCleanPath(0);

	if (!path->IsBoundingBoxOverriden())
		path->SetBoundingBox();

	// Bad path is a special path where we did a full path to the nearest good node instead of
	// doing an exhaustive search to find a route to node we know cannot be found. This means
	// we need to adjust the search results to reflect that - i.e. it shouldn't look like a fully
	// successful path request.
	havePartPath |= (badGoal & haveFullPath);
	haveFullPath = (badGoal == true) ? false : haveFullPath;

	path->SetHasFullPath(haveFullPath);
	path->SetHasPartialPath(havePartPath);
}

// PathSearch::GetRectangleCollisionVolume. Recoil builds a CollisionVolume
// box (InitShape: scales clamped to >= 1, half scales = scales * 0.5); only
// the half scales reach IntersectBox, so they are returned directly.
void PathSearch::GetRectangleCollisionVolume(const SearchNode& snode, Vec3& hs, Vec3& rm) const {
	Vec3 vScales;

	// We cannot guarantee that the searchNode has been loaded with the quad dimensions.
	const INode* node = nodeLayer->GetPoolNode(snode.GetIndex());

	// rectangle dimensions (WS)
	vScales.x = float((node->xmax() - node->xmin()) * SQUARE_SIZE);
	vScales.z = float((node->zmax() - node->zmin()) * SQUARE_SIZE);
	vScales.y = 1.0f;

	// rectangle mid-point (WS)
	rm.x = float(((node->xmax() + node->xmin()) * SQUARE_SIZE) >> 1);
	rm.z = float(((node->zmax() + node->zmin()) * SQUARE_SIZE) >> 1);
	rm.y = 0.0f;

	// CollisionVolume::InitShape: float3::max(scales, OnesVector), then
	// SetAxisScales: halfAxisScales = fullAxisScales * 0.5f
	const Vec3 clampedScales(std::max(vScales.x, 1.0f), std::max(vScales.y, 1.0f), std::max(vScales.z, 1.0f));
	hs = clampedScales * 0.5f;
}

// PathSearch::FindNearestPointOnNodeToGoal
Vec3 PathSearch::FindNearestPointOnNodeToGoal(const SearchNode& node, const Vec3& goalPos) const {
	Vec3 hs;
	CollisionQuery cq;
	Vec3 rm;

	const float2& lastPoint2 = node.GetNeighborEdgeTransitionPoint();
	if (Same(lastPoint2, float2{goalPos.x, goalPos.z})) {
		return goalPos;
	}

	const Vec3 lastPoint(lastPoint2.x, 0.f, lastPoint2.y);
	GetRectangleCollisionVolume(node, hs, rm);
	bool collide = IntersectBox(hs, goalPos - rm, lastPoint - rm, &cq);
	if (collide) {
		// If the goalPos is inside the node, then the goalPos should be used.
		return (cq.InsideHit()) ? goalPos : cq.GetHitPos() + rm;
	}

	// No collision means the nearest point was really the nearest point. We can't do better.
	return  lastPoint;
}

// PathSearch::TracePath
void PathSearch::TracePath(IPath* path) {
	struct TracePoint{
		Vec3 point;
		uint32_t nodeId;
		uint32_t nodeNumber;
		int xmin;
		int zmin;
		int xmax;
		int zmax;
		bool isBad = false;
		float dist = 0.f;
		uint32_t index = 0;
	};
	std::deque<TracePoint> points;
	int nodesWithoutPoints = 0;

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
	auto& bwd = directionalSearchData[SearchThreadData::SEARCH_BACKWARD];

	Vec3 boundaryMins(std::numeric_limits<float>::infinity(), 0.f, std::numeric_limits<float>::infinity());
	Vec3 boundaryMaxs(-1.f, 0.f, -1.f);

	if (fwd.srcSearchNode->GetIndex() != bwd.srcSearchNode->GetIndex())
	{
		// Only a bad path will be associated with the reverse path
		if (!haveFullPath)
		{
			const SearchNode* tmpNode = bwd.tgtSearchNode;

			Vec3 prvPoint = bwd.tgtPoint;

			while (tmpNode != nullptr) {
				// reverse path didn't connect so record each point as bad for early drop out
				// for other partial searches.

				const float2& tmpPoint2 = tmpNode->GetNeighborEdgeTransitionPoint();
				const Vec3  tmpPoint  = {tmpPoint2.x, 0.0f, tmpPoint2.y};

				points.push_back(TracePoint{prvPoint
						, tmpNode->GetIndex() | ONLY_NODE_ID_MASK
						, tmpNode->nodeNumber
						, tmpNode->xmin, tmpNode->zmin
						, tmpNode->xmax, tmpNode->zmax
						, true});
				nodesWithoutPoints++;
				boundaryMins.x = std::min(boundaryMins.x, float(tmpNode->xmin*SQUARE_SIZE));
				boundaryMins.z = std::min(boundaryMins.z, float(tmpNode->zmin*SQUARE_SIZE));
				boundaryMaxs.x = std::max(boundaryMaxs.x, float(tmpNode->xmax*SQUARE_SIZE));
				boundaryMaxs.z = std::max(boundaryMaxs.z, float(tmpNode->zmax*SQUARE_SIZE));

				prvPoint = tmpPoint;
				tmpNode = tmpNode->GetPrevNode();
			}
		}
		else if (!useFwdPathOnly) {
			const SearchNode* tmpNode = bwd.tgtSearchNode;
			const SearchNode* nextNode = nullptr;

			Vec3 prvPoint = bwd.tgtPoint;

			while (tmpNode != nullptr) {
				nextNode = tmpNode->GetPrevNode();

				const float2& tmpPoint2 = tmpNode->GetNeighborEdgeTransitionPoint();
				const Vec3  tmpPoint  = {tmpPoint2.x, 0.0f, tmpPoint2.y};

				// NOTE:
				//   waypoints should NEVER have identical coordinates
				//   one exception: tgtPoint can legitimately coincide
				//   with first transition-point, which we must ignore
				points.push_back(TracePoint{prvPoint
						, tmpNode->GetIndex()
						, tmpNode->nodeNumber
						, tmpNode->xmin, tmpNode->zmin
						, tmpNode->xmax, tmpNode->zmax});
				boundaryMins.x = std::min(boundaryMins.x, float(tmpNode->xmin*SQUARE_SIZE));
				boundaryMins.z = std::min(boundaryMins.z, float(tmpNode->zmin*SQUARE_SIZE));
				boundaryMaxs.x = std::max(boundaryMaxs.x, float(tmpNode->xmax*SQUARE_SIZE));
				boundaryMaxs.z = std::max(boundaryMaxs.z, float(tmpNode->zmax*SQUARE_SIZE));

				prvPoint = tmpPoint;
				tmpNode = nextNode;
			}
		}

		const SearchNode* tmpNode = fwd.tgtSearchNode;

		const SearchNode* nextNode = (tmpNode != nullptr) ? tmpNode->GetPrevNode() : nullptr;

		while ((nextNode != nullptr) && (tmpNode != fwd.srcSearchNode)) {
			const float2& tmpPoint2 = tmpNode->GetNeighborEdgeTransitionPoint();
			const Vec3  tmpPoint  = {tmpPoint2.x, 0.0f, tmpPoint2.y};

			// NOTE:
			//   waypoints should NEVER have identical coordinates
			//   one exception: tgtPoint can legitimately coincide
			//   with first transition-point, which we must ignore
			points.push_front(TracePoint{tmpPoint
					, tmpNode->GetIndex()
					, tmpNode->nodeNumber
					, tmpNode->xmin, tmpNode->zmin
					, tmpNode->xmax, tmpNode->zmax});
			boundaryMins.x = std::min(boundaryMins.x, float(tmpNode->xmin*SQUARE_SIZE));
			boundaryMins.z = std::min(boundaryMins.z, float(tmpNode->zmin*SQUARE_SIZE));
			boundaryMaxs.x = std::max(boundaryMaxs.x, float(tmpNode->xmax*SQUARE_SIZE));
			boundaryMaxs.z = std::max(boundaryMaxs.z, float(tmpNode->zmax*SQUARE_SIZE));

			tmpNode = nextNode;
			nextNode = tmpNode->GetPrevNode();
		}

		// ensure the starting quad is shared with other path searches.
		if (tmpNode != nullptr) {
			points.push_front(TracePoint{Vec3()
					, tmpNode->GetIndex() | ONLY_NODE_ID_MASK
					, tmpNode->nodeNumber
					, tmpNode->xmin, tmpNode->zmin
					, tmpNode->xmax, tmpNode->zmax});
			nodesWithoutPoints++;
			boundaryMins.x = std::min(boundaryMins.x, float(tmpNode->xmin*SQUARE_SIZE));
			boundaryMins.z = std::min(boundaryMins.z, float(tmpNode->zmin*SQUARE_SIZE));
			boundaryMaxs.x = std::max(boundaryMaxs.x, float(tmpNode->xmax*SQUARE_SIZE));
			boundaryMaxs.z = std::max(boundaryMaxs.z, float(tmpNode->zmax*SQUARE_SIZE));
		}
	}

	// if source equals target, we need only two points
	if (!points.empty()) {
		path->AllocPoints((unsigned int)(points.size() + (-nodesWithoutPoints) + 2));
		path->AllocNodes((unsigned int)points.size());

		path->SetBoundingBox(boundaryMins, boundaryMaxs);
	} else {
		path->AllocPoints(2);
		path->AllocNodes(0);
	}

	if (doPathRepair) {
		// Set this back the final destination so the path will setup correctly for the full path.
		fwd.tgtPoint = goalPos;
	}

	// set waypoints with indices [1, N - 2] (if any)
	int pointIndex = 1;
	int nodeIndex = 0;
	float pathDist = 0.f;
	Vec3 lastPoint(fwd.srcPoint);

	for (TracePoint& curPoint : points) {
		int nodePointIndex = -1;
		Vec3& point   = curPoint.point;
		uint32_t nodeId = curPoint.nodeId;

		if ( (nodeId & ONLY_NODE_ID_MASK) == 0 ){
			pathDist += distance2D(point, lastPoint);
			curPoint.dist = pathDist;
			curPoint.index = pointIndex;

			nodePointIndex = pointIndex;
			path->SetPoint(pointIndex++, point);

			lastPoint = point;
		}

		path->SetNode(nodeIndex, nodeId & ~ONLY_NODE_ID_MASK, curPoint.nodeNumber, float2{point.x, point.z}, nodePointIndex, curPoint.isBad);
		path->SetNodeBoundary(nodeIndex, curPoint.xmin, curPoint.zmin, curPoint.xmax, curPoint.zmax);

		nodeIndex++;
	}

	uint32_t repathIndex = 0;
	// Unowned paths do not allow repaths - they always perform a full path search.
	if (!haveFullPath && pathOwner != nullptr) {
		const float minRepathLength = ctx->qtRefreshPathMinDist;
		bool pathIsBigEnoughForRepath = (pathDist >= minRepathLength);

		// This may result in a short path still not finding an index, but that's fine:
		// it isn't supposed to be perfect. It is more a helper.
		if (pathIsBigEnoughForRepath) {
			float halfWay = pathDist * 0.5f;
			float maxDist = pathDist - (minRepathLength/4);
			float minDist = (minRepathLength/4);

			for (auto it = points.rbegin(); it != points.rend(); ++it) {
				TracePoint& curPoint = *it;

				if ( (curPoint.nodeId & ONLY_NODE_ID_MASK) != 0 )
					continue;
				if (curPoint.dist > maxDist) // too close to end
					continue;
				if (curPoint.dist < minDist) // too close to beginning
					break;
				if (repathIndex != 0 && curPoint.dist < halfWay) // try to get point close to the middle.
					break;
				// prevent a repath being triggered immediately when the first two points are taken immediately.
				if (curPoint.index <= 2)
					break;

				repathIndex = curPoint.index;
			}
		}
	}

	// set the first (0) and last (N - 1) waypoint
	path->SetSourcePoint(fwd.srcPoint);
	path->SetTargetPoint(fwd.tgtPoint);
	path->SetGoalPosition(goalPos);
	path->SetRepathTriggerIndex(repathIndex);
}

// PathSearch::SmoothPath
void PathSearch::SmoothPath(IPath* path) {
	if (path->NumPoints() == 2)
		return;

	for (unsigned int k = 0; k < QTPFS_MAX_SMOOTHING_ITERATIONS; k++) {
		if (!SmoothPathIter(path)) {
			// all waypoints stopped moving
			break;
		}
	}
}

// PathSearch::SmoothPathIter
bool PathSearch::SmoothPathIter(IPath* path) {
	// smooth in reverse order (target to source)
	//
	// should terminate when waypoints stop moving,
	// or after a small fixed number of iterations
	unsigned int ni = path->NumPoints() - 1;
	unsigned int nm = 0;

	auto& nodePath = path->GetNodeList();

	int nodeIdx = ni - 1;

	IPath::PathNodeData* n1 = &nodePath[nodeIdx];
	IPath::PathNodeData* n0 = n1;
	INode* nn0 = nodeLayer->GetPoolNode(n1->nodeId);
	INode* nn1 = nn0;

	// Three points are needed to smooth a path entry.
	constexpr unsigned int firstNode = 2;

	for (; ni >= firstNode; --ni) {
		nodeIdx = ni - 1;

		n0 = n1;
		n1 = &nodePath[nodeIdx - 1];

		nn0 = nn1;
		nn1 = nodeLayer->GetPoolNode(n1->nodeId);

		const Vec3 p0 = path->GetPoint(ni    );
		const Vec3 p1 = path->GetPoint(ni - 1);
		const Vec3 p2 = path->GetPoint(ni - 2);

		Vec3 pi;
		if (SmoothPathPoints(nn0, nn1, p0, p1, p2, pi)) {
			nm++;
			// float3::operator== (epsilon compare)
			if (pi.Equals(p0) || pi.Equals(p2)) {

				// TODO: switching to a diagonal needs the net selected point to be changed as well
				// otherwise there is no valid connection between the nodes.

				// the point is effectively removed.
				path->RemovePoint(ni - 1);

				int curNodeIdx = 0;
				if (pi.Equals(p0)) {
					path->RemoveNode(nodeIdx);
					curNodeIdx = (ni < path->NumPoints()) ? nodeIdx : nodeIdx - 1;
				} else {
					// The starting point overlaps the middle point. Remove first quad.
					path->RemoveNode(nodeIdx - 1);

					// move point forward so that the previous two nodes can be compared.
					curNodeIdx = --nodeIdx;
				}

				if (curNodeIdx > 0) {
					n0 = &nodePath[curNodeIdx];
					n1 = &nodePath[curNodeIdx - 1];

					auto* nodeCur = (n0->getWidth() <= n1->getWidth()) ? n0 : n1;
					auto* nodeRev = (n0->getWidth() <= n1->getWidth()) ? n1 : n0;

					int neighbourStatus = nodeCur->GetNeighborRelationStatus(*nodeRev);
					int width = nodeCur->getWidth();

					if (nodeCur->IsNeighbourCorner(neighbourStatus)) {
						float xpos = float((nodeCur->xmin + width*nodeCur->GetLongitudeNeighbourSide(neighbourStatus)) * SQUARE_SIZE);
						float zpos = float((nodeCur->zmin + width*nodeCur->GetLatitudeNeighbourSide(neighbourStatus)) * SQUARE_SIZE);

						n0->netPoint = float2{xpos, zpos};
						pi = Vec3(xpos, 0.f, zpos);
					} else {
						if (nodeCur->IsNeighbourLatitude(neighbourStatus)) {
							float xpos = (nodeCur->xmin + width*0.5f) * SQUARE_SIZE;
							float zpos = float((nodeCur->zmin + width*nodeCur->GetLatitudeNeighbourSide(neighbourStatus)) * SQUARE_SIZE);

							n0->netPoint = float2{xpos, zpos};

							pi.x = std::clamp(pi.x, float(nodeCur->xmin * SQUARE_SIZE), float(nodeCur->xmax * SQUARE_SIZE));
							pi.z = zpos;
						} else {
							float xpos = float((nodeCur->xmin + width*nodeCur->GetLongitudeNeighbourSide(neighbourStatus)) * SQUARE_SIZE);
							float zpos = (nodeCur->zmin + width*0.5f) * SQUARE_SIZE;

							n0->netPoint = float2{xpos, zpos};

							pi.x = xpos;
							pi.z = std::clamp(pi.z, float(nodeCur->zmin * SQUARE_SIZE), float(nodeCur->zmax * SQUARE_SIZE));
						}
					}
				}

			} else {
				path->SetPoint(ni - 1, pi);
			}
		}
	}

	return (nm != 0);
}

// PathSearch::SmoothSharedPath
// Only smooths the beginning of the path.
void PathSearch::SmoothSharedPath(IPath* path) {
	// No smoothing can be done on 2 points.
	if (path->NumPoints() <= 2)
		return;

	auto& nodePath = path->GetNodeList();

	auto getNextNodeIndex = [&nodePath](int i){
		auto last = nodePath.size() - 1;
		// int vs size_t: compared unsigned, as in Recoil
		while (size_t(++i) < last) {
			const IPath::PathNodeData* node = &nodePath[i];
			if (node->pathPointIndex > -1)
				break;
		}
		return i;
	};

	// First three points are indices: 0, 1, 2
	int pi = 2;
	int nodeIndex1 = 0;
	int nodeIndex0 = getNextNodeIndex(nodeIndex1);

	const IPath::PathNodeData* n0 = &nodePath[nodeIndex0];
	const IPath::PathNodeData* n1 = &nodePath[nodeIndex1];

	INode* nn0 = nodeLayer->GetPoolNode(n0->nodeId);
	INode* nn1 = nodeLayer->GetPoolNode(n1->nodeId);

	const Vec3 p0 = path->GetPoint(pi    );
	const Vec3 p1 = path->GetPoint(pi - 1);
	const Vec3 p2 = path->GetPoint(pi - 2);

	Vec3 newPoint;
	int nm = SmoothPathPoints(nn0, nn1, p0, p1, p2, newPoint);
	if (nm > 0) {
		// update node;
		path->SetPoint(pi - 1, newPoint);
	}
}

// PathSearch::SmoothPathPoints
int PathSearch::SmoothPathPoints(const INode* nn0, const INode* nn1, const Vec3& p0, const Vec3& p1, const Vec3& p2, Vec3& result) const {
	Vec3 pi = Vec3();

	const unsigned int ngbRel = nn0->GetNeighborRelation(nn1);

	// check if we can reduce the angle between segments
	// p0-p1 and p1-p2 (ideally to zero degrees, making
	// p0-p2 a straight line) without causing either of
	// the segments to cross into other nodes
	//
	// p1 always lies on the node to the right and/or to
	// the bottom of the shared edge between p0 and p2,
	// and we move it along the edge-dimension (x or z)
	// between [xmin, xmax] or [zmin, zmax]
	const Vec3 p1p0 = (p1 - p0).Normalized();
	const Vec3 p2p1 = (p2 - p1).Normalized();
	const Vec3 p2p0 = (p2 - p0).Normalized();
	const float   dot = p1p0.Dot(p2p1);

	// if segments are already nearly parallel, skip
	if (dot >= 0.995f)
		return 0;

	// figure out if p1 is on a horizontal or a vertical edge
	// (if both of these are true, it is in fact in a corner)
	const bool hEdge = (((ngbRel & REL_NGB_EDGE_T) != 0) || ((ngbRel & REL_NGB_EDGE_B) != 0));
	const bool vEdge = (((ngbRel & REL_NGB_EDGE_L) != 0) || ((ngbRel & REL_NGB_EDGE_R) != 0));

	// QTPFS_CORNER_CONNECTED_NODES
	constexpr float borderAdjustInElmos = 0;

	// establish the x- and z-range within which p1 can be moved
	const float xmin = (std::max(nn1->xmin(), nn0->xmin()) * SQUARE_SIZE) + borderAdjustInElmos;
	const float zmin = (std::max(nn1->zmin(), nn0->zmin()) * SQUARE_SIZE) + borderAdjustInElmos;
	const float xmax = (std::min(nn1->xmax(), nn0->xmax()) * SQUARE_SIZE) - borderAdjustInElmos;
	const float zmax = (std::min(nn1->zmax(), nn0->zmax()) * SQUARE_SIZE) - borderAdjustInElmos;

	{
		// calculate intersection point between ray (p2 - p0) and edge
		// if pi lies between bounds, use that and move to next triplet
		//
		// cases:
		//     A) p0-p1-p2 (p2p0.xz >= 0 -- p0 in n0, p2 in n1)
		//     B) p2-p1-p0 (p2p0.xz <= 0 -- p2 in n1, p0 in n0)
		//
		// x- and z-distances to edge between n0 and n1
		const float dfx = (p2p0.x > 0.0f)?
			((nn0->xmax() * SQUARE_SIZE) - p0.x): // A(x)
			((nn0->xmin() * SQUARE_SIZE) - p0.x); // B(x)
		const float dfz = (p2p0.z > 0.0f)?
			((nn0->zmax() * SQUARE_SIZE) - p0.z): // A(z)
			((nn0->zmin() * SQUARE_SIZE) - p0.z); // B(z)

		const float dx = (Fabs(p2p0.x) > 0.001f)? p2p0.x: 0.001f;
		const float dz = (Fabs(p2p0.z) > 0.001f)? p2p0.z: 0.001f;
		const float tx = dfx / dx;
		const float tz = dfz / dz;

		bool ok = true;

		if (hEdge) {
			pi.x = p0.x + p2p0.x * tz;
			pi.z = p1.z;
		}
		if (vEdge) {
			pi.x = p1.x;
			pi.z = p0.z + p2p0.z * tx;
		}

		ok = ok && (pi.x >= xmin && pi.x <= xmax);
		ok = ok && (pi.z >= zmin && pi.z <= zmax);

		if (ok) {
			result = pi;
			return ((pi - p1).SqLength2D() > Square(0.05f));
		}
	}

	if (hEdge != vEdge) {
		// get the edge end-points
		Vec3 e0 = p1;
		Vec3 e1 = p1;

		if (hEdge) {
			e0.x = xmin;
			e1.x = xmax;
		}
		if (vEdge) {
			e0.z = zmin;
			e1.z = zmax;
		}

		// figure out what the angle between p0-p1 and p1-p2
		// would be after substituting the edge-ends for p1
		// (we want dot-products as close to 1 as possible)
		//
		// p0-e0-p2
		const Vec3 e0p0 = (e0 - p0).Normalized();
		const Vec3 p2e0 = (p2 - e0).Normalized();
		const float  dot0 = e0p0.Dot(p2e0);
		// p0-e1-p2
		const Vec3 e1p0 = (e1 - p0).Normalized();
		const Vec3 p2e1 = (p2 - e1).Normalized();
		const float  dot1 = e1p0.Dot(p2e1);

		// if neither end-point is an improvement, skip
		if (dot >= std::max(dot0, dot1))
			return 0;

		if (dot0 > std::max(dot1, dot)) { pi = e0; }
		if (dot1 >= std::max(dot0, dot)) { pi = e1; }

		result = pi;
		return ((pi - p1).SqLength2D() > Square(0.05f));
	}
	return 0;
}

// PathSearch::SharedFinalize
bool PathSearch::SharedFinalize(const IPath* srcPath, IPath* dstPath) {
	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];

	// copy <srcPath> to <dstPath>
	dstPath->CopyPoints(*srcPath);
	dstPath->CopyNodes(*srcPath);
	dstPath->SetSourcePoint(fwd.srcPoint);
	if (srcPath->IsFullPath())
		dstPath->SetTargetPoint(fwd.tgtPoint);
	else
		dstPath->SetTargetPoint(srcPath->GetTargetPoint());

	if (srcPath->IsBoundingBoxOverriden()) {
		const Vec3& mins = srcPath->GetBoundingBoxMins();
		const Vec3& maxs = srcPath->GetBoundingBoxMaxs();
		dstPath->SetBoundingBox(mins, maxs);
	} else {
		dstPath->SetBoundingBox();
	}
	dstPath->SetFirstNodeIdOfCleanPath(0);
	dstPath->SetHasFullPath(srcPath->IsFullPath());
	dstPath->SetHasPartialPath(srcPath->IsPartialPath());
	// SetSearchTime: wall-clock statistic, not ported
	dstPath->SetRepathTriggerIndex(srcPath->GetRepathTriggerIndex());
	dstPath->SetRepathTriggered(false);
	dstPath->SetGoalPosition(goalPos);
	dstPath->SetIsRawPath(srcPath->IsRawPath());

	haveFullPath = srcPath->IsFullPath();
	havePartPath = srcPath->IsPartialPath();

	SmoothSharedPath(dstPath);

	return true;
}

// PathSearch::GenerateHash
PathHashType PathSearch::GenerateHash(const INode* srcNode, const INode* tgtNode) const {
	uint32_t nodeSize = srcNode->xsize();

	if (rawPathCheck)
		return BAD_HASH;
	if (!allowPartialSearch)
		return BAD_HASH;
	if (nodeSize < QTPFS_SHARE_PATH_MIN_SIZE)
		return BAD_HASH;

	const MoveDef* md = &ctx->defs->moveDefs[nodeLayer->GetNodelayer()];
	int shift = GetNextBitShift(md->xsize);

	// is the node too small to have multiple units within it?
	if (nodeSize < uint32_t(1<<shift))
		return BAD_HASH;

	// is the unit too big to be able to share paths?
	if (uint32_t(1<<shift) > QTPFS_SHARE_PATH_MAX_SIZE)
		return BAD_HASH;

	auto& fwd = directionalSearchData[SearchThreadData::SEARCH_FORWARD];
	uint32_t srcNodeNumber = GenerateVirtualNodeNumber(*nodeLayer, srcNode, QTPFS_SHARE_PATH_MAX_SIZE, ToInt(fwd.srcPoint.x / SQUARE_SIZE), ToInt(fwd.srcPoint.z / SQUARE_SIZE));

	return GenerateHash2(srcNodeNumber, tgtNode->GetNodeNumber());
}

// PathSearch::GenerateVirtualHash
PathHashType PathSearch::GenerateVirtualHash(const INode* srcNode, const INode* tgtNode) const {
	if (rawPathCheck)
		return BAD_HASH;

	const MoveDef* md = &ctx->defs->moveDefs[nodeLayer->GetNodelayer()];
	int shift = GetNextBitShift(md->xsize);

	// is the unit too big to be able to share paths?
	if (uint32_t(1<<shift) > QTPFS_PARTIAL_SHARE_PATH_MAX_SIZE)
		return BAD_HASH;

	int srcX = srcNode->xmid();
	int srcZ = srcNode->zmid();
	INode* srcRootNode = nodeLayer->GetRootNode(srcX, srcZ);

	int tgtX = tgtNode->xmid();
	int tgtZ = tgtNode->zmid();
	INode* tgtRootNode = nodeLayer->GetRootNode(tgtX, tgtZ);

	std::uint32_t vSrcNodeId = GenerateVirtualNodeNumber(*nodeLayer, srcRootNode, QTPFS_PARTIAL_SHARE_PATH_MAX_SIZE, srcX, srcZ);
	std::uint32_t vTgtNodeId = GenerateVirtualNodeNumber(*nodeLayer, tgtRootNode, QTPFS_PARTIAL_SHARE_PATH_MAX_SIZE, tgtX, tgtZ);

	return GenerateHash2(vSrcNodeId, vTgtNodeId);
}

// PathSearch::GenerateHash2
PathHashType PathSearch::GenerateHash2(uint32_t src, uint32_t dest) const {
	std::uint64_t k = nodeLayer->GetNodelayer();
	PathHashType result(std::uint64_t(src) + ((std::uint64_t(dest) << 32)), k);

	return result;
}

// PathSearch::GenerateVirtualNodeNumber
std::uint32_t PathSearch::GenerateVirtualNodeNumber(const NodeLayer& nodeLayer, const INode* startNode, int nodeMaxSize, int x, int z, uint32_t* retDepth) {
	(void)nodeLayer;
	uint32_t nodeSize = startNode->xsize();
	uint32_t srcNodeNumber = startNode->GetNodeNumber();
	uint32_t xoff = startNode->xmin();
	uint32_t zoff = startNode->zmin();

	// int vs uint32_t comparisons are unsigned, as in Recoil
	int depth = 0;
	while (nodeSize > uint32_t(nodeMaxSize)) {
		// build the rest of the virtual node number
		bool isRight = uint32_t(x) >= xoff + (nodeSize >> 1);
		bool isDown = uint32_t(z) >= zoff + (nodeSize >> 1);
		int offset = 1*(isRight) + 2*(isDown);

		// TODO: sanity check if it isn't possible to go down this many levels?
		srcNodeNumber = GetChildId(srcNodeNumber, offset, depth, nodeLayer.GetRootMask());
		nodeSize >>= 1;

		xoff += nodeSize*isRight;
		zoff += nodeSize*isDown;
		++depth;
	}
	if (retDepth != nullptr)
		*retDepth = depth;
	return srcNodeNumber;
}

// CCollisionHandler::IntersectBox(v, pi0, pi1, nullptr)
bool IntersectBoxSegment(const Vec3& ahs, const Vec3& pi0, const Vec3& pi1) {
	return IntersectBox(ahs, pi0, pi1, nullptr);
}

// ---------------------------------------------------------------------------
// PathManager::RequestPath (immediateResult) -> QueueSearch +
// ExecuteImmediateSearch -> InitializeSearch + ExecuteSearch, for a path
// without an owner.
// ---------------------------------------------------------------------------
bool ExecuteImmediate(
	const SearchContext& ctx,
	NodeLayer& nodeLayer,
	SearchThreadData& threadData,
	const Vec3& source,
	const Vec3& target,
	float radius,
	IPath& outPath,
	bool synced
) {
	// QueueSearch(object, moveDef, source, target, radius, synced,
	//             externalRequest = true, allowRawSearch = (synced && object != nullptr) = false)
	IPath* newPath = &outPath;
	*newPath = IPath();
	PathSearch newSearch(PATH_SEARCH_ASTAR);

	Vec3 sourceClamped = source; ClampInBounds(sourceClamped, *ctx.map);
	Vec3 targetClamped = target; ClampInBounds(targetClamped, *ctx.map);

	newPath->SetRadius(radius);
	newPath->SetSynced(synced);
	newPath->AllocPoints(2);
	newPath->AllocNodes(0);
	newPath->ClearOwner();
	newPath->SetSourcePoint(sourceClamped);
	newPath->SetTargetPoint(targetClamped);
	newPath->SetGoalPosition(newPath->GetTargetPoint());
	newPath->SetPathType(nodeLayer.GetNodelayer());

	newSearch.SetID(newPath->GetID());
	newSearch.SetTeam(0);   // teamHandler.ActiveTeams(); never read by the search
	newSearch.SetPathType(newPath->GetPathType());
	newSearch.SetGoalDistance(newPath->GetRadius());
	newSearch.rawPathCheck = false;
	newSearch.allowPartialSearch = true;
	newSearch.initialized = false;
	newSearch.synced = synced;

	// InitializeSearch
	PathSearch* search = &newSearch;
	IPath* path = newPath;
	search->Initialize(&ctx, &nodeLayer, path->GetSourcePoint(), path->GetGoalPosition(), path->GetOwner());
	path->SetHash(search->GetHash());
	path->SetVirtualHash(search->GetPartialSearchHash());
	// no owner: the path joins no share chain
	search->initialized = true;

	// ExecuteSearch(search, nodeLayer, pathType, immediateSearch = true)
	// no owner: no partial / shared search; tryPathRepair stays false
	bool isHeadOfPathSharing = !search->doPartialSearch;
	search->tryPathRepair &= isHeadOfPathSharing;

	search->InitializeThread(&threadData, path);

	if (search->Execute(0)) {
		search->Finalize(path);
	}

	return search->PathWasFound();
}

}  // namespace qtpfs
}  // namespace barsim
