// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// QTPFS node layers. Ported function by function from Recoil's
// Sim/Path/QTPFS/{Node,NodeLayer,PathManager}.cpp, PathThreads.h and
// Systems/PathSpeedModInfoSystem.cpp; each function names the one it follows.
// Arithmetic and evaluation order are Recoil's on purpose, including the
// places that look wrong (see the NOTE comments). Threads become plain loops
// in index order; nothing here depends on the order layers are processed in.
#include "barsim/sync_writes.h"
#include "barsim/qtpfs_nodes.h"
#include "barsim/worker_pool.h"

#include <algorithm>
#include <cassert>
#include <cstdio>

#include "barsim/defs.h"
#include "barsim/map.h"
#include "barsim/path.h"

namespace barsim {
namespace qtpfs {

unsigned int INode::MIN_SIZE_X = 8;
unsigned int INode::MIN_SIZE_Z = 8;
unsigned int INode::MAX_DEPTH = 16;

unsigned int NodeLayer::NUM_SPEEDMOD_BINS = 10;
float        NodeLayer::MIN_SPEEDMOD_VALUE = 0.0f;
float        NodeLayer::MAX_SPEEDMOD_VALUE = 2.0f;

namespace {

// PathManager.h
constexpr unsigned int DAMAGE_MAP_BLOCK_SIZE = 16;

// PathSpeedModInfoSystemComponent::STATES
enum {
	STATE_INIT,
	STATE_READY,
	STATE_UPDATING,
};
constexpr int NEXT_FRAME_NEVER = std::numeric_limits<int>::max();

inline int ClampI(int v, int lo, int hi) { return v < lo ? lo : (hi < v ? hi : v); }

}  // namespace

// ===========================================================================
// Node.cpp
// ===========================================================================

// QTPFS::INode::GetDistance
float INode::GetDistance(const INode* n, unsigned int type) const {
	const float dx = float(xmid() * SQUARE_SIZE) - float(n->xmid() * SQUARE_SIZE);
	const float dz = float(zmid() * SQUARE_SIZE) - float(n->zmid() * SQUARE_SIZE);

	switch (type) {
		case NODE_DIST_EUCLIDEAN: { return (Sqrt((dx * dx) + (dz * dz))); } break;
		case NODE_DIST_MANHATTAN: { return (Fabs(dx) + Fabs(dz)); } break;
	}

	return -1.0f;
}

// QTPFS::INode::GetNeighborRelation
unsigned int INode::GetNeighborRelation(const INode* ngb) const {
	unsigned int rel = 0;

	rel |= ((xmin() == ngb->xmax()) * REL_NGB_EDGE_L);
	rel |= ((xmax() == ngb->xmin()) * REL_NGB_EDGE_R);
	rel |= ((zmin() == ngb->zmax()) * REL_NGB_EDGE_T);
	rel |= ((zmax() == ngb->zmin()) * REL_NGB_EDGE_B);

	return rel;
}

// QTPFS::INode::GetRectangleRelation
unsigned int INode::GetRectangleRelation(const SRectangle& r) const {
	// NOTE: we consider "interior" to be the set of all
	// legal indices, and conversely "exterior" the set
	// of all illegal indices (min-edges are inclusive,
	// max-edges are exclusive)
	//
	if ((r.x1 >= xmin() && r.x2 <  xmax()) && (r.z1 >= zmin() && r.z2 <  zmax())) { return REL_RECT_INTERIOR_NODE; }
	if ((r.x1 >= xmax() || r.x2 <  xmin()) || (r.z1 >= zmax() || r.z2 <  zmin())) { return REL_RECT_EXTERIOR_NODE; }
	if ((r.x1 <  xmin() && r.x2 >= xmax()) && (r.z1 <  zmin() && r.z2 >= zmax())) { return REL_NODE_INTERIOR_RECT; }

	return REL_NODE_OVERLAPS_RECT;
}

// QTPFS::INode::GetNeighborEdgeTransitionPoint
// (QTPFS_ORTHOPROJECTED_EDGE_TRANSITIONS is not defined: <pos> is unused)
float2 INode::GetNeighborEdgeTransitionPoint(const INode* ngb, const Vec3& pos, float alpha) const {
	(void)pos;
	float2 p;

	const unsigned int
		minx = std::max(xmin(), ngb->xmin()),
		maxx = std::min(xmax(), ngb->xmax());
	const unsigned int
		minz = std::max(zmin(), ngb->zmin()),
		maxz = std::min(zmax(), ngb->zmax());

	// NOTE:
	//     do not use integer arithmetic for the mid-points,
	//     the path-backtrace expects all waypoints to have
	//     unique world-space coordinates (ortho-projection
	//     mode is broken in that regard) and this would not
	//     hold for a path through multiple neighboring nodes
	//     with xsize and/or zsize equal to 1 heightmap square
	const float
		midx = minx * (1.0f - alpha) + maxx * (0.0f + alpha),
		midz = minz * (1.0f - alpha) + maxz * (0.0f + alpha);

	switch (GetNeighborRelation(ngb)) {
		// corners
		case REL_NGB_EDGE_T | REL_NGB_EDGE_L: { p.x = xmin() * SQUARE_SIZE; p.y = zmin() * SQUARE_SIZE; } break;
		case REL_NGB_EDGE_T | REL_NGB_EDGE_R: { p.x = xmax() * SQUARE_SIZE; p.y = zmin() * SQUARE_SIZE; } break;
		case REL_NGB_EDGE_B | REL_NGB_EDGE_R: { p.x = xmax() * SQUARE_SIZE; p.y = zmax() * SQUARE_SIZE; } break;
		case REL_NGB_EDGE_B | REL_NGB_EDGE_L: { p.x = xmin() * SQUARE_SIZE; p.y = zmax() * SQUARE_SIZE; } break;

		// edges
		case REL_NGB_EDGE_T:                  { p.x = midx   * SQUARE_SIZE; p.y = zmin() * SQUARE_SIZE; } break;
		case REL_NGB_EDGE_R:                  { p.x = xmax() * SQUARE_SIZE; p.y = midz   * SQUARE_SIZE; } break;
		case REL_NGB_EDGE_B:                  { p.x = midx   * SQUARE_SIZE; p.y = zmax() * SQUARE_SIZE; } break;
		case REL_NGB_EDGE_L:                  { p.x = xmin() * SQUARE_SIZE; p.y = midz   * SQUARE_SIZE; } break;

		// <ngb> had better be an actual neighbor
		case 0: { assert(false); } break;
	}

	return p;
}

// QTPFS::INode::ClipRectangle
// clip an OVERLAPPING rectangle against our boundaries
SRectangle INode::ClipRectangle(const SRectangle& r) const {
	SRectangle cr = r;
	cr.x1 = std::max(int(xmin()), r.x1);
	cr.z1 = std::max(int(zmin()), r.z1);
	cr.x2 = std::min(int(xmax()), r.x2);
	cr.z2 = std::min(int(zmax()), r.z2);
	return cr;
}

// QTPFS::QTNode::InitStatic, with the defaults Map/MapInfo.cpp gives
// pfs.qtpfsConstants (minNodeSizeX = 8, minNodeSizeZ = 8, maxNodeDepth = 16).
void INode::InitStatic() {
	InitStatic(8, 8, 16);
}

void INode::InitStatic(unsigned int minNodeSizeX, unsigned int minNodeSizeZ, unsigned int maxNodeDepth) {
	MIN_SIZE_X = std::max(1u, minNodeSizeX);
	MIN_SIZE_Z = std::max(1u, minNodeSizeZ);
	MAX_DEPTH  = std::max(1u, maxNodeDepth);
}

// QTPFS::QTNode::Init
void INode::Init(
	const INode* parent,
	unsigned int nn,
	unsigned int x1, unsigned int z1,
	unsigned int x2, unsigned int z2,
	unsigned int idx
) {
	assert(MIN_SIZE_X > 0);
	assert(MIN_SIZE_Z > 0);

	nodeNumber = nn;

	// for leafs, all children remain NULL
	childBaseIndex = -1u;

	points[0] = static_cast<unsigned short>(x1);
	points[1] = static_cast<unsigned short>(x2);
	points[2] = static_cast<unsigned short>(z1);
	points[3] = static_cast<unsigned short>(z2);

	assert(x2 < (1 << 16));
	assert(z2 < (1 << 16));
	assert(xsize() != 0);
	assert(zsize() != 0);

	moveCostAvg = -1.0f;
	uint32_t depth = (parent != nullptr) ? (parent->GetDepth() + 1) : 0;
	index = (idx & NODE_INDEX_MASK) + ((depth << DEPTH_BIT_OFFSET) & DEPTH_MASK);

	neighbours.clear();
}

// QTPFS::QTNode::CanSplit
bool INode::CanSplit(unsigned int depth, bool forced, uint32_t rootMask) const {
	// NOTE: caller must additionally check IsLeaf() before calling Split()
	if (forced)
		return ((xsize() >> 1) > 0 && (zsize() >> 1) > 0);

	if (depth >= MaxDepth(rootMask))
		return false;

	// aggressive splitting, important with respect to yardmaps
	// (one yardmap square represents four heightmap squares; a
	// node represents MIN_SIZE_X by MIN_SIZE_Z of such squares)
	if (((xsize() >> 1) ==          0) || ((zsize() >> 1) ==          0)) return false;
	if (( xsize()       <= MIN_SIZE_X) && ( zsize()       <= MIN_SIZE_Z)) return false;

	return true;
}

// QTPFS::QTNode::Split
bool INode::Split(NodeLayer& nl, unsigned int depth, bool forced) {
	if (!CanSplit(depth, forced, nl.GetRootMask()))
		return false;

	// can only split leaf-nodes (ie. nodes with no children)
	assert(IsLeaf());

	unsigned int childIndices[QTNODE_CHILD_COUNT];

	// silently refuse to split further if pool is exhausted
	if ((childIndices[NODE_IDX_TL] = nl.AllocPoolNode(this, GetChildID(NODE_IDX_TL, nl.GetRootMask()),  xmin(), zmin(),  xmid(), zmid())) == -1u) return false;
	if ((childIndices[NODE_IDX_TR] = nl.AllocPoolNode(this, GetChildID(NODE_IDX_TR, nl.GetRootMask()),  xmid(), zmin(),  xmax(), zmid())) == -1u) return false;
	if ((childIndices[NODE_IDX_BL] = nl.AllocPoolNode(this, GetChildID(NODE_IDX_BL, nl.GetRootMask()),  xmin(), zmid(),  xmid(), zmax())) == -1u) return false;
	if ((childIndices[NODE_IDX_BR] = nl.AllocPoolNode(this, GetChildID(NODE_IDX_BR, nl.GetRootMask()),  xmid(), zmid(),  xmax(), zmax())) == -1u) return false;

	assert(childIndices[1] == (childIndices[0] + 1));
	assert(childIndices[2] == (childIndices[1] + 1));
	assert(childIndices[3] == (childIndices[2] + 1));

	childBaseIndex = childIndices[0];

	neighbours.clear();

	if (AllSquaresImpassable()) {
		nl.DecreaseClosedNodeCounter();
	} else {
		nl.DecreaseOpenNodeCounter();
	}

	nl.SetNumLeafNodes(nl.GetNumLeafNodes() + (4 - 1));
	assert(!IsLeaf());
	return true;
}

// QTPFS::QTNode::Merge
bool INode::Merge(NodeLayer& nl) {
	if (IsLeaf()) {
		if (AllSquaresImpassable()) {
			nl.DecreaseClosedNodeCounter();
		} else {
			nl.DecreaseOpenNodeCounter();
		}

		return false;
	}

	neighbours.clear();

	// get rid of our children completely
	for (unsigned int i = 0; i < QTNODE_CHILD_COUNT; i++) {
		nl.GetPoolNode(childBaseIndex + i)->Merge(nl);
	}

	// NOTE: return indices in reverse order (BL, BR, TR, TL) of allocation by Split
	nl.FreePoolNode(childBaseIndex + 3);
	nl.FreePoolNode(childBaseIndex + 2);
	nl.FreePoolNode(childBaseIndex + 1);
	nl.FreePoolNode(childBaseIndex + 0);

	childBaseIndex = -1u;

	nl.SetNumLeafNodes(nl.GetNumLeafNodes() - (4 - 1));
	assert(IsLeaf());
	return true;
}

// QTPFS::QTNode::PreTesselate (QTPFS_SLOW_ACCURATE_TESSELATION not defined)
void INode::PreTesselate(NodeLayer& nl, const SRectangle& r, SRectangle& ur, unsigned int depth, const UpdateThreadData* threadData) {
	const unsigned int rel = GetRectangleRelation(r);

	// use <r> if it is fully inside <this>, otherwise clip against our edges
	const SRectangle cr = (rel != REL_RECT_INTERIOR_NODE)? ClipRectangle(r): r;

	if ((cr.x2 - cr.x1) <= 0 || (cr.z2 - cr.z1) <= 0)
		return;

	// continue recursion while our CHILDREN are still larger than the clipped rectangle
	//
	// NOTE: this is a trade-off between minimizing the number of leaf-nodes (achieved by
	// re-tesselating in its entirety the deepest node that fully contains <r>) and cost
	// of re-tesselating (which grows as the node-count decreases, kept under control by
	// breaking <r> up into pieces while descending further)
	//
	// NOTE: the size comparisons are unsigned in Recoil too (unsigned > int)
	const bool leaf = IsLeaf();
	const bool cont = (rel == REL_RECT_INTERIOR_NODE) ||
		(((xsize() >> 1) > static_cast<unsigned int>(cr.x2 - cr.x1)) &&
		 ((zsize() >> 1) > static_cast<unsigned int>(cr.z2 - cr.z1)));

	// TODO: re-merge back up the root node if necessary
	if (leaf || !cont) {
		Merge(nl);
		Tesselate(nl, r, depth, threadData);
		return;
	}

	for (unsigned int i = 0; i < QTNODE_CHILD_COUNT; i++) {
		nl.GetPoolNode(childBaseIndex + i)->PreTesselate(nl, r, ur, depth + 1, threadData);
	}
}

// QTPFS::QTNode::Tesselate
void INode::Tesselate(NodeLayer& nl, const SRectangle& r, unsigned int depth, const UpdateThreadData* threadData) {
	unsigned int numNewBinSquares = 0; // nr. of squares in <r> that changed bin after deformation
	unsigned int numDifBinSquares = 0; // nr. of different bin-types across all squares within <r>
	unsigned int numClosedSquares = 0;

	// if true, we are at the bottom of the recursion
	bool wantSplit = false;
	bool needSplit = false;

	// (see Recoil for the long comment: the whole node is always re-read)
	UpdateMoveCost(threadData, nl, r, numNewBinSquares, numDifBinSquares, numClosedSquares, wantSplit, needSplit);
	if (!needSplit && !AllSquaresImpassable()) {
		UpdateExitOnly(nl, needSplit);
	}

	if ((wantSplit && Split(nl, depth, false)) || (needSplit && Split(nl, depth, true))) {
		for (unsigned int i = 0; i < QTNODE_CHILD_COUNT; i++) {
			QTNode* cn = nl.GetPoolNode(childBaseIndex + i);
			cn->Tesselate(nl, r, depth + 1, threadData);
			assert(cn->GetMoveCost() != -1.0f);
		}
	}
}

// QTPFS::QTNode::UpdateMoveCost
bool INode::UpdateMoveCost(
	const UpdateThreadData* threadData,
	NodeLayer& nl,
	const SRectangle& r,
	unsigned int& numNewBinSquares,
	unsigned int& numDifBinSquares,
	unsigned int& numClosedSquares,
	bool& wantSplit,
	bool& needSplit
) {
	(void)threadData;
	(void)numNewBinSquares;
	const std::vector<SpeedBinType>& curSpeedBins = nl.GetCurSpeedBins();
	const std::vector<SpeedModType>& curSpeedMods = nl.GetCurSpeedMods();

	assert(int(xmin()) >= r.x1);
	assert(int(xmax()) <= r.x2);
	assert(int(zmin()) >= r.z1);
	assert(int(zmax()) <= r.z2);

	const int rw = r.GetWidth();
	const SpeedBinType refSpeedBin = curSpeedBins[(zmin() - r.z1) * rw + (xmin() - r.x1)];

	// <this> can either just have been merged or added as
	// new child of split parent; in the former case we can
	// restrict ourselves to <r> and update the sum in part
	// (as well as checking homogeneousness just for squares
	// in <r> with a single reference point outside it)

	float speedModSum = 0.0f;

	for (unsigned int hmz = zmin(); hmz < static_cast<unsigned int>(zmax()); hmz++) {
		for (unsigned int hmx = xmin(); hmx < static_cast<unsigned int>(xmax()); hmx++) {
			const unsigned int sqrIdx = (hmz - r.z1) * rw + (hmx - r.x1);

			assert(sqrIdx < curSpeedBins.size());
			assert(sqrIdx < curSpeedMods.size());

			const SpeedBinType curSpeedBin = curSpeedBins[sqrIdx];

			numDifBinSquares += int(curSpeedBin != refSpeedBin);
			numClosedSquares += int(curSpeedMods[sqrIdx] <= 0);

			speedModSum += (curSpeedMods[sqrIdx] / float(NodeLayer::MaxSpeedModTypeValue()));
		}
	}

	// (re-)calculate the average cost of this node
	assert(speedModSum >= 0.0f);

	float speedModAvg = speedModSum / area();
	moveCostAvg = (speedModAvg <= 0.001f) ? QTPFS_POSITIVE_INFINITY : (nl.UseShortestPath() ? 1.f : (1.f /  speedModAvg));

	// no node can have ZERO traversal cost
	assert(moveCostAvg > 0.0f);

	wantSplit |= (numDifBinSquares > 0);
	needSplit |= (numClosedSquares > 0 && numClosedSquares < area());

	// if we are not going to tesselate this node further
	// and there is at least one impassable square inside
	// it, make sure the pathfinder will not pick us
	//
	// HACK:
	//   set the cost for *!PARTIALLY!* closed nodes to a
	//   non-infinite value since these are often created
	//   along factory exit lanes (most on non-square maps
	//   or when MIN_SIZE_X > 1 or MIN_SIZE_Z > 1), but do
	//   ensure their cost is still high enough so they get
	//   expanded only when absolutely necessary
	//
	// NOTE: xsize() * xsize(), not xsize() * zsize(): Recoil's expression.
	if (numClosedSquares > 0) {
		if (numClosedSquares < area()) {
			moveCostAvg = QTPFS_CLOSED_NODE_COST * (numClosedSquares / float(xsize() * xsize()));
		} else {
			moveCostAvg = QTPFS_POSITIVE_INFINITY;
		}
	}

	if (AllSquaresImpassable()) {
		nl.IncreaseClosedNodeCounter();
	} else {
		nl.IncreaseOpenNodeCounter();
	}

	// For performance reasons, the maximum node size should match the damage size because mutliple damaged regions
	// that doesn't result in a subdivision will cause the entire node to be re-evaluated over several frames. The
	// larger the node, the larger the performance impact. This often occurs for impassable terrain or hard terrain
	// such as metal.
	needSplit |= (xsize() > QTPFS_MAP_DAMAGE_SIZE);

	wantSplit &= (xsize() > 16); // try not to split below 16 if possible.
	wantSplit &= !(nl.UseShortestPath());

	return (wantSplit || needSplit);
}

// QTPFS::QTNode::UpdateExitOnly
// NOTE: assigns needSplit (does not OR into it) and only ever sets the
// exit-only bit; the bit is cleared again only when the pool node is re-Init'ed.
bool INode::UpdateExitOnly(NodeLayer& nl, bool& needSplit) {
	bool hasExitOnly = false;
	auto checkRangeForSplit = [this, &nl, &hasExitOnly]() -> bool {
		const auto cacheView = nl.GetExitOnlyCacheView(xmin(), zmin());
		bool hasNormal = false;

		uint32_t xWidth = xsize();
		uint32_t zWidth = zsize();
		for (uint32_t z = 0; z < zWidth; ++z) {
			for (uint32_t x = 0; x < xWidth; ++x) {
				const uint32_t i = (cacheView.zOffset + z) * cacheView.stride
				                 + (cacheView.xOffset + x);

				if (cacheView.data[i].IsExitOnly())
					hasExitOnly = true;
				else
					hasNormal = true;

				if (hasNormal && hasExitOnly) return true;
			}
		}
		return false;
	};

	needSplit = checkRangeForSplit();

	if (hasExitOnly)
		index |= (1u << EXIT_ONLY_BIT_OFFSET);

	return needSplit;
}

// QTPFS::QTNode::GetMaxNumNeighbors
// get the maximum number of neighbors this node
// can have, based on its position / size and the
// assumption that all neighbors are 1x1
//
// NOTE: this intentionally does not count corners
unsigned int INode::GetMaxNumNeighbors(const NodeLayer& nl) const {
	unsigned int n = 0;

	if (xmin() > (               0)) { n += zsize(); } // count EDGE_L ngbs
	if (xmax() < (nl.GetMapX() - 1)) { n += zsize(); } // count EDGE_R ngbs
	if (zmin() > (               0)) { n += xsize(); } // count EDGE_T ngbs
	if (zmax() < (nl.GetMapZ() - 1)) { n += xsize(); } // count EDGE_B ngbs

	return n;
}

// QTPFS::QTNode::UpdateNeighborCache
// The order neighbours are appended in is part of the result: kept old
// neighbours (swap-removed while scanning backwards), then west, east, north,
// south edge walks, then the TL, BL, TR, BR corners.
bool INode::UpdateNeighborCache(NodeLayer& nodeLayer, UpdateThreadData& threadData) {
	assert(IsLeaf());

	unsigned int ngbRels = 0;
	unsigned int maxNgbs = GetMaxNumNeighbors(nodeLayer);

	int newNeighbors = 0;

	// number of size-1 quad neighbours around the 4 edges + 4 corners.
	constexpr size_t maxNumberOfNeighbours = QTPFS_MAX_NODE_SIZE*4 + 4;
	std::array<INode*, maxNumberOfNeighbours> neighborCache;

	auto allowExitLink = [this](INode* ngb) {
		return IsExitOnly() || !ngb->IsExitOnly();
	};

	// regenerate our neighbor cache
	if (maxNgbs > 0) {

		// Build Map Area
		SRectangle& r = threadData.areaRelinked;
		int rWidth = r.GetWidth();

		SRectangle relinkArea(xmin() - 1, zmin() - 1, xmax() + 1, zmax() + 1);
		relinkArea.ClampIn(r);

		SRectangle nodeArea(xmin(), zmin(), xmax(), zmax());
		nodeArea.ClampIn(threadData.areaRelinkedInner);

		if (RectIntersects(threadData.areaRelinkedInner)) {
			neighbours.clear();
		} else {
			for (int ni = neighbours.size(); ni-- > 0;) {
				auto curNode = nodeLayer.GetPoolNode(neighbours[ni].nodeId);
				if (curNode->NodeDeactivated()
					|| !curNode->IsLeaf()
					|| curNode->RectIntersects(threadData.areaRelinkedInner)
				) {
					neighbours[ni] = neighbours.back();
					neighbours.pop_back();
				}
			}
		}

		if (xmin() > relinkArea.x1) {
			INode* ngb = nullptr;
			const unsigned int hmx = xmin() - 1;

			// walk along EDGE_L (west) neighbors
			for (unsigned int hmz = nodeArea.z1; hmz < static_cast<unsigned int>(nodeArea.z2); ) {
				int relinkNodeindex = (hmz - r.z1) * rWidth + (hmx - r.x1);
				ngb = threadData.relinkNodeGrid[relinkNodeindex];

				hmz = ngb->zmax();

				if (!ngb->AllSquaresImpassable() && allowExitLink(ngb))
					neighborCache[newNeighbors++] = ngb;

				assert(GetNeighborRelation(ngb) != 0);
				assert(ngb->GetNeighborRelation(this) != 0);
				assert(ngb->IsLeaf());
			}

			int insideEdge = !(nodeArea.z1 == nodeArea.z2 && xmin() == nodeArea.x1);
			ngbRels |= REL_NGB_EDGE_L * insideEdge;
		}
		if (xmax() < relinkArea.x2) {
			INode* ngb = nullptr;
			const unsigned int hmx = xmax() + 0;

			// walk along EDGE_R (east) neighbors
			for (unsigned int hmz = nodeArea.z1; hmz < static_cast<unsigned int>(nodeArea.z2); ) {
				int relinkNodeindex = (hmz - r.z1) * rWidth + (hmx - r.x1);
				ngb = threadData.relinkNodeGrid[relinkNodeindex];

				hmz = ngb->zmax();

				if (!ngb->AllSquaresImpassable() && allowExitLink(ngb))
					neighborCache[newNeighbors++] = ngb;

				assert(GetNeighborRelation(ngb) != 0);
				assert(ngb->GetNeighborRelation(this) != 0);
				assert(ngb->IsLeaf());
			}

			int insideEdge = !(nodeArea.z1 == nodeArea.z2 && xmax() == nodeArea.x2);
			ngbRels |= REL_NGB_EDGE_R * insideEdge;
		}

		if (zmin() > relinkArea.z1) {
			INode* ngb = nullptr;
			const unsigned int hmz = zmin() - 1;

			// walk along EDGE_T (north) neighbors
			for (unsigned int hmx = nodeArea.x1; hmx < static_cast<unsigned int>(nodeArea.x2); ) {
				int relinkNodeindex = (hmz - r.z1) * rWidth + (hmx - r.x1);
				ngb = threadData.relinkNodeGrid[relinkNodeindex];

				hmx = ngb->xmax();

				if (!ngb->AllSquaresImpassable() && allowExitLink(ngb))
					neighborCache[newNeighbors++] = ngb;

				assert(GetNeighborRelation(ngb) != 0);
				assert(ngb->GetNeighborRelation(this) != 0);
				assert(ngb->IsLeaf());
			}

			int insideEdge = !(nodeArea.x1 == nodeArea.x2 && zmin() == nodeArea.z1);
			ngbRels |= REL_NGB_EDGE_T * insideEdge;
		}
		if (zmax() < relinkArea.z2) {
			INode* ngb = nullptr;
			const unsigned int hmz = zmax() + 0;

			// walk along EDGE_B (south) neighbors
			for (unsigned int hmx = nodeArea.x1; hmx < static_cast<unsigned int>(nodeArea.x2); ) {
				int relinkNodeindex = (hmz - r.z1) * rWidth + (hmx - r.x1);
				ngb = threadData.relinkNodeGrid[relinkNodeindex];

				hmx = ngb->xmax();

				if (!ngb->AllSquaresImpassable() && allowExitLink(ngb))
					neighborCache[newNeighbors++] = ngb;

				assert(GetNeighborRelation(ngb) != 0);
				assert(ngb->GetNeighborRelation(this) != 0);
				assert(ngb->IsLeaf());
			}

			int insideEdge = !(nodeArea.x1 == nodeArea.x2 && zmax() == nodeArea.z2);
			ngbRels |= REL_NGB_EDGE_B * insideEdge;
		}

		// QTPFS_CORNER_CONNECTED_NODES
		// top- and bottom-left corners
		if ((ngbRels & REL_NGB_EDGE_L) != 0) {
			if ((ngbRels & REL_NGB_EDGE_T) != 0) {
				const unsigned int hmx = xmin() - r.x1;
				const unsigned int hmz = zmin() - r.z1;
				const INode* ngbL = threadData.relinkNodeGrid[(hmz + 0) * rWidth + (hmx - 1)];
				const INode* ngbT = threadData.relinkNodeGrid[(hmz - 1) * rWidth + (hmx + 0)];
					  INode* ngbC = threadData.relinkNodeGrid[(hmz - 1) * rWidth + (hmx - 1)];

				// VERT_TL ngb must be distinct from EDGE_L and EDGE_T ngbs
				if (ngbC != ngbL && ngbC != ngbT) {
					if (ngbL->AllSquaresAccessible() && ngbT->AllSquaresAccessible()) {
						if (!ngbC->AllSquaresImpassable() && allowExitLink(ngbC))
							neighborCache[newNeighbors++] = ngbC;

						assert(GetNeighborRelation(ngbC) != 0);
						assert(ngbC->GetNeighborRelation(this) != 0);
						assert(ngbC->IsLeaf());
					}
				}
			}
			if ((ngbRels & REL_NGB_EDGE_B) != 0) {
				const unsigned int hmx = xmin() - r.x1;
				const unsigned int hmz = zmax() - r.z1;
				const INode* ngbL = threadData.relinkNodeGrid[(hmz - 1) * rWidth + (hmx - 1)];
				const INode* ngbB = threadData.relinkNodeGrid[(hmz + 0) * rWidth + (hmx + 0)];
					  INode* ngbC = threadData.relinkNodeGrid[(hmz + 0) * rWidth + (hmx - 1)];

				// VERT_BL ngb must be distinct from EDGE_L and EDGE_B ngbs
				if (ngbC != ngbL && ngbC != ngbB) {
					if (ngbL->AllSquaresAccessible() && ngbB->AllSquaresAccessible()) {
						if (!ngbC->AllSquaresImpassable() && allowExitLink(ngbC))
							neighborCache[newNeighbors++] = ngbC;

						assert(GetNeighborRelation(ngbC) != 0);
						assert(ngbC->GetNeighborRelation(this) != 0);
						assert(ngbC->IsLeaf());
					}
				}
			}
		}

		// top- and bottom-right corners
		if ((ngbRels & REL_NGB_EDGE_R) != 0) {
			if ((ngbRels & REL_NGB_EDGE_T) != 0) {
				const unsigned int hmx = xmax() - r.x1;
				const unsigned int hmz = zmin() - r.z1;
				const INode* ngbR = threadData.relinkNodeGrid[(hmz + 0) * rWidth + (hmx + 0)];
				const INode* ngbT = threadData.relinkNodeGrid[(hmz - 1) * rWidth + (hmx - 1)];
					  INode* ngbC = threadData.relinkNodeGrid[(hmz - 1) * rWidth + (hmx + 0)];

				// VERT_TR ngb must be distinct from EDGE_R and EDGE_T ngbs
				if (ngbC != ngbR && ngbC != ngbT) {
					if (ngbR->AllSquaresAccessible() && ngbT->AllSquaresAccessible()) {
						if (!ngbC->AllSquaresImpassable() && allowExitLink(ngbC))
							neighborCache[newNeighbors++] = ngbC;

						assert(GetNeighborRelation(ngbC) != 0);
						assert(ngbC->GetNeighborRelation(this) != 0);
						assert(ngbC->IsLeaf());
					}
				}
			}
			if ((ngbRels & REL_NGB_EDGE_B) != 0) {
				const unsigned int hmx = xmax() - r.x1;
				const unsigned int hmz = zmax() - r.z1;
				const INode* ngbR = threadData.relinkNodeGrid[(hmz - 1) * rWidth + (hmx + 0)];
				const INode* ngbB = threadData.relinkNodeGrid[(hmz + 0) * rWidth + (hmx - 1)];
					  INode* ngbC = threadData.relinkNodeGrid[(hmz + 0) * rWidth + (hmx + 0)];

				// VERT_BR ngb must be distinct from EDGE_R and EDGE_B ngbs
				if (ngbC != ngbR && ngbC != ngbB) {
					if (ngbR->AllSquaresAccessible() && ngbB->AllSquaresAccessible()) {
						if (!ngbC->AllSquaresImpassable() && allowExitLink(ngbC))
							neighborCache[newNeighbors++] = ngbC;

						assert(GetNeighborRelation(ngbC) != 0);
						assert(ngbC->GetNeighborRelation(this) != 0);
						assert(ngbC->IsLeaf());
					}
				}
			}
		}

		assert(size_t(newNeighbors) < maxNumberOfNeighbours);

		maxNgbs = neighbours.size() + newNeighbors;
		// (a list that has to grow again takes a little more: not one more allocation each time)
		if (maxNgbs > neighbours.capacity()) neighbours.reserve(neighbours.capacity() == 0 ? maxNgbs : (maxNgbs + 3u) & ~3u);

		for (int i = 0; i < newNeighbors; i++) {
			INode* ngb = neighborCache[i];
			NeighbourPoints newNeighbour;
			newNeighbour.nodeId = ngb->GetIndex();
			for (unsigned int j = 0; j < QTPFS_MAX_NETPOINTS_PER_NODE_EDGE; j++) {
				newNeighbour.netpoints[j] = (INode::GetNeighborEdgeTransitionPoint(ngb, {}, QTPFS_NETPOINT_EDGE_SPACING_SCALE * (j + 1)));
			}
			neighbours.emplace_back(newNeighbour);
		}
	}

	return true;
}

// ===========================================================================
// PathThreads.h
// ===========================================================================

// QTPFS::UpdateThreadData::InitUpdate
void UpdateThreadData::InitUpdate(const SRectangle& area, const INode& topNode, const MoveDef& md, int newThreadId, int mapx, int mapy) {
	(void)area;
	moveDef = &md;
	auto mapRect = SRectangle(0, 0, mapx, mapy);

	areaRelinkedInner = SRectangle  ( topNode.xmin()
									, topNode.zmin()
									, topNode.xmax()
									, topNode.zmax());
	areaRelinked = SRectangle   ( topNode.xmin() - 1
								, topNode.zmin() - 1
								, topNode.xmax() + 1
								, topNode.zmax() + 1);
	areaMaxBlockBits = SRectangle   ( topNode.xmin() - md.xsizeh
									, topNode.zmin() - md.zsizeh
									, topNode.xmax() + md.xsizeh
									, topNode.zmax() + md.zsizeh);
	areaRelinked.ClampIn(mapRect);
	areaMaxBlockBits.ClampIn(mapRect);

	// area must be at least big enough for the unit to be queried from its center point.
	if (areaMaxBlockBits.GetWidth() < md.xsize){
		if (areaMaxBlockBits.x1 == 0)
			areaMaxBlockBits.x2 = md.xsize;
		else
			areaMaxBlockBits.x1 = mapRect.x2 - md.xsize;
	}
	if (areaMaxBlockBits.GetHeight() < md.zsize) {
		if (areaMaxBlockBits.z1 == 0)
			areaMaxBlockBits.z2 = md.zsize;
		else
			areaMaxBlockBits.z1 = mapRect.z2 - md.zsize;
	}

	maxBlockBits.reserve(areaMaxBlockBits.GetArea());
	relinkNodeGrid.reserve(areaRelinked.GetArea());

	threadId = newThreadId;
}

// QTPFS::UpdateThreadData::Reset
void UpdateThreadData::Reset() {
	areaRelinked = SRectangle(0, 0, 0, 0);
	areaMaxBlockBits = areaRelinked;
	areaRelinkedInner = areaRelinked;
	relinkNodeGrid.resize(0);
	relinkNodeGrid.shrink_to_fit();
	maxBlockBits.resize(0);
	maxBlockBits.shrink_to_fit();
	moveDef = nullptr;
}

// ===========================================================================
// NodeLayer.cpp
// ===========================================================================

namespace {

// CMoveMath::FloodFillRangeIsBlocked(md, nullptr, area, results, thread) for
// what is on the native blocking map. In Recoil each cell lists the objects on
// it and ObjectBlockType() classifies them against a virtual collider
// (CheckCollisionQuery(md, pos), height checks enabled):
//   immobile object   -> BLOCK_STRUCTURE when CrushResistant(md, obj)
//                        (not crushable, or crushResistance > crushStrength)
//   mobile unit       -> BLOCK_MOVING / BLOCK_MOBILE / BLOCK_MOBILE_BUSY, or
//                        BLOCK_STRUCTURE when it stands still and is push
//                        resistant
// Natively: structures (PathFinder::BlockCount) are never crushable; features
// block when FeatureCrush > crushStrength; mobile units are not on the map, so
// the BLOCK_MOBILE* bits (which NodeLayer::Update ignores anyway) and the
// push-resistant-idle-unit case are not produced. IsNonBlocking's in-water
// height separation test (collider and obstacle both in water and vertically
// apart) is not ported either: the native map has no object heights.
// (returns whether any square is blocked)
bool FloodFillRangeIsBlocked(const MoveDef& moveDef, const PathFinder* blocking, const SRectangle& areaToSample, std::vector<std::uint8_t>& results) {
	const int width = areaToSample.GetWidth();
	results.resize(size_t(std::max(areaToSample.GetArea(), 0)));
	if (blocking == nullptr) {
		std::fill(results.begin(), results.end(), std::uint8_t(BLOCK_NONE));
		return false;
	}
	bool any = false;
	std::uint8_t* out = results.data();
	for (int z = areaToSample.z1; z < areaToSample.z2; ++z, out += width) {
		any = blocking->StructureRow(moveDef, areaToSample.x1, areaToSample.x2, z, BLOCK_STRUCTURE, out) || any;
	}
	return any;
}

}  // namespace

// QTPFS::NodeLayer::InitStatic, with the defaults Map/MapInfo.cpp gives
// pfs.qtpfsConstants (numSpeedModBins = 10, minSpeedModVal = 0, maxSpeedModVal = 2).
void NodeLayer::InitStatic() {
	InitStatic(10, 0.0f, 2.0f);
}

void NodeLayer::InitStatic(unsigned int numSpeedModBins, float minSpeedModVal, float maxSpeedModVal) {
	NUM_SPEEDMOD_BINS  = std::max(  1u, numSpeedModBins);
	MIN_SPEEDMOD_VALUE = std::max(0.0f, minSpeedModVal);
	MAX_SPEEDMOD_VALUE = std::min(8.0f, maxSpeedModVal);
}

// QTPFS::NodeLayer::Init
void NodeLayer::Init(unsigned int layerNum, const Map* map_, const MoveDef* md, const GameRules* rules_, const PathFinder* blocking_) {
	assert((NodeLayer::NUM_SPEEDMOD_BINS + 1) <= MaxSpeedBinTypeValue());

	map = map_;
	moveDef = md;
	rules = rules_;
	blocking = blocking_;

	constexpr size_t initialNodeReserve = 256;
	openNodes.reserve(initialNodeReserve);
	selectedNodes.reserve(initialNodeReserve);

	// pre-count the root
	numLeafNodes = 1;
	layerNumber = layerNum;

	xsize = map->mapx;
	zsize = map->mapy;

	{
		// chunks are reserved OTF
		// (Recoil fills nodeIndcs with POOL_TOTAL_SIZE-1 .. 0; see AllocPoolNode)
		freedIndcs.clear();
		nextNewIndex = 0;
	}

	curSpeedMods.resize(QTPFS_MAX_NODE_SIZE*QTPFS_MAX_NODE_SIZE,  0);
	curSpeedBins.resize(QTPFS_MAX_NODE_SIZE*QTPFS_MAX_NODE_SIZE, SpeedBinType(-1));

	// md->preferShortestPath (movedefs.lua, default false; BAR sets it nowhere),
	// which MoveDefHandler::PostSimInit keeps under QTPFS (AllowShortestPath)
	useShortestPath = md->preferShortestPath;

	const uint32_t mapSize = xsize * zsize;
	mapSquareStatusCache.clear();
	mapSquareStatusCache.resize( mapSize / NODE_CACHE_SECTOR_SIZE );
}

// QTPFS::NodeLayer::Clear
void NodeLayer::Clear() {
	curSpeedMods.clear();
	curSpeedBins.clear();
	mapSquareStatusCache.clear();
}

// QTPFS::NodeLayer::InitialUpdate
bool NodeLayer::InitialUpdate(UpdateThreadData& threadData) {
	return Update(threadData, true);
}

// QTPFS::NodeLayer::IncrementalUpdate
bool NodeLayer::IncrementalUpdate(UpdateThreadData& threadData) {
	// Due to strength of the invariants on the update areas during the match, we have these two functions wrapping
	// Update().
	assert( threadData.areaRelinkedInner.GetWidth() == int(QTPFS_MAP_DAMAGE_SIZE) );
	assert( threadData.areaRelinkedInner.GetHeight() == int(QTPFS_MAP_DAMAGE_SIZE) );

	return Update(threadData, false);
}

void NodeLayer::SetExitOnlySquare(int x, int z, bool exitOnly) {
	if (x < 0 || z < 0 || x >= int(xsize) || z >= int(zsize)) return;
	if (!exitOnlySquares)
		exitOnlySquares = std::make_shared<std::vector<uint8_t>>();
	std::vector<uint8_t>& squares = *exitOnlySquares;
	if (squares.empty()) {
		if (!exitOnly) return;
		squares.assign(size_t(xsize) * size_t(zsize), 0);
	}
	squares[size_t(x) + size_t(z) * size_t(xsize)] = exitOnly ? 1 : 0;
}

// MoveDef::IsInExitOnly(int xmid, int zmid) + CMoveMath::RangeHasExitOnly
bool NodeLayer::IsInExitOnly(int xmid, int zmid) const {
	if (!HasExitOnlySquares())
		return false;
	const std::vector<uint8_t>& squares = *exitOnlySquares;

	const int xmin = std::max(xmid - moveDef->xsizeh, 0);
	const int zmin = std::max(zmid - moveDef->zsizeh, 0);
	const int xmax = std::min(xmid + moveDef->xsizeh, int(xsize) - 1);
	const int zmax = std::min(zmid + moveDef->zsizeh, int(zsize) - 1);

	for (int z = zmin; z <= zmax; z += 2/*FOOTPRINT_ZSTEP*/) {
		for (int x = xmin; x <= xmax; x += 2/*FOOTPRINT_XSTEP*/)
			if (squares[size_t(x) + size_t(z) * size_t(xsize)] != 0) return true;
	}
	return false;
}

bool NodeLayer::AnyExitOnlyIn(const SRectangle& r) const {
	if (!HasExitOnlySquares())
		return false;
	const std::vector<uint8_t>& squares = *exitOnlySquares;
	const int x1 = std::max(r.x1, 0), x2 = std::min(r.x2, int(xsize));
	for (int z = std::max(r.z1, 0); z < std::min(r.z2, int(zsize)); ++z) {
		const uint8_t* const row = squares.data() + size_t(z) * size_t(xsize);
		unsigned any = 0;
		for (int x = x1; x < x2; ++x) any |= row[x];
		if (any != 0) return true;
	}
	return false;
}

// QTPFS::NodeLayer::Update
//
// The IsComplexSubmersible() branch (lane M): submersibleRangeIsBlocked, a
// virtual collider moved to each square, so that obstacles above or below it
// in water do not block. The flood fill still runs for it, to find blocks
// with no structure in reach (with heights fewer objects block, never more).
bool NodeLayer::Update(UpdateThreadData& threadData, bool isInitialUpdate) {
	unsigned int numClosedSquares = 0;

	// areaUpdated is always 16x16 squares. areaRelinkedInner could be bigger; this doesn't happen as often and once the
	// nodes have divided they will never again grow larger than 16x16 squares in a match.
	const SRectangle& r = threadData.areaRelinkedInner;
	const MoveDef* md = threadData.moveDef;

	auto &blockRect = threadData.areaMaxBlockBits;
	auto &blockBits = threadData.maxBlockBits;

	// (most blocks of a map have no structure in reach: nothing to look at then)
	// (lane M: a complex submersible looks at every object, which may block it
	// with heights where the counts say it would not: a submarine under a
	// floating structure that reaches down to it)
	const bool isSubmersible = blocking != nullptr && blocking->HeightChecks(*md);
	// (AnyObject tests what StructureRow tests for a class that follows the
	// ground and is not a submarine: the flood fill has answered it then)
	const bool anyStructure = FloodFillRangeIsBlocked(*md, blocking, threadData.areaMaxBlockBits, threadData.maxBlockBits)
	                          || (isSubmersible && (md->isSubmarine || !md->followGround) && blocking->AnyObject(*md, threadData.areaMaxBlockBits));

	// (the squares every footprint of the loop below covers: its centres are
	// clamped so that a footprint stays on the layer)
	const int fx1 = ClampI(r.x1, md->xsizeh, int(xsize) - 1 - md->xsizeh) - md->xsizeh;
	const int fx2 = ClampI(r.x2 - 1, md->xsizeh, int(xsize) - 1 - md->xsizeh) + md->xsizeh;
	const int fz1 = ClampI(r.z1, md->zsizeh, int(zsize) - 1 - md->zsizeh) - md->zsizeh;
	const int fz2 = ClampI(r.z2 - 1, md->zsizeh, int(zsize) - 1 - md->zsizeh) + md->zsizeh;
	// (not in Recoil: once a factory has marked squares the layer has an exit-only
	// map for good; with none of them under any footprint here, IsInExitOnly is
	// false for every square and the block is an open one)
	const bool exitOnlyNear = AnyExitOnlyIn(SRectangle(fx1, fz1, fx2 + 1, fz2 + 1));

	if (!isInitialUpdate && !anyStructure && !exitOnlyNear && md->speedModClass != MoveDef::Ship && r.x2 <= int(xsize) && r.z2 <= int(zsize))
		return UpdateOpenBlock(threadData);

	auto rangeIsBlocked = [&blockRect, anyStructure](const MoveDef& md, int chmx, int chmz, const std::uint8_t* blockBits){
		if (!anyStructure) return 0;
		const int xmin = (chmx - md.xsizeh) - blockRect.x1;
		const int zmin = (chmz - md.zsizeh) - blockRect.z1;
		const int xmax = (chmx + md.xsizeh) - blockRect.x1;
		const int zmax = (chmz + md.zsizeh) - blockRect.z1;
		const int blockRectWidth = blockRect.GetWidth();
		int ret = 0;

		// footprints are point-symmetric around <xSquare, zSquare>
		for (int z = zmin; z <= zmax; z += 2/*FOOTPRINT_ZSTEP*/) {
			for (int x = xmin; x <= xmax; x += 2/*FOOTPRINT_XSTEP*/) {
				ret |= blockBits[z * blockRectWidth + x];
				if ((ret & BLOCK_STRUCTURE) != 0)
					return ret;
			}
		}

		return ret;
	};

	// Collisions around above/below water units is messy in the engine and trying to pass flags
	// down through the multiple function calls will make it even messier. Creating a querying
	// based on a virtual object, which can then be moved per query may be the simplest approach.
	// We can't flood fill collision data like normal because the squares that collide can change
	// as the unit's centre square's height changes.
	SubmersibleCollider virtualObject;
	// (the squares of blockRect a query could find anything on, summed: a
	// footprint over none of them answers BLOCK_NONE without the query; and
	// when no object there is in water, a query's answer does not depend on
	// the collider's height: the OR of each square's bits, as rangeIsBlocked)
	thread_local std::vector<int> objectSums;
	thread_local std::vector<uint8_t> objectSquares;
	const int sumWidth = blockRect.GetWidth() + 1;
	bool objectsInWater = true;
	if (isSubmersible && anyStructure) {
		const int w = blockRect.GetWidth(), h = blockRect.GetHeight();
		objectSquares.resize(size_t(std::max(w * h, 0)));
		objectsInWater = blocking->ObjectQuery()->ObjectSquares(*md, blockRect.x1, blockRect.z1, blockRect.x2, blockRect.z2, objectSquares.data());
		if (objectsInWater) {
			objectSums.assign(size_t(sumWidth) * size_t(h + 1), 0);
			for (int z = 0; z < h; ++z) {
				int row = 0;
				for (int x = 0; x < w; ++x) {
					row += int((objectSquares[size_t(z * w + x)] & BlockingObjectQuery::OBJECT_SQUARE) != 0);
					objectSums[size_t((z + 1) * sumWidth + x + 1)] = objectSums[size_t(z * sumWidth + x + 1)] + row;
				}
			}
		}
	}
	// (every footprint of the loop below inside blockRect: then, with no object
	// in water, no query runs and the collider is never used)
	const bool dryInside = !objectsInWater && fx1 >= blockRect.x1 && fz1 >= blockRect.z1 && fx2 < blockRect.x2 && fz2 < blockRect.z2;
	// (dry and inside: the squares' bits, without the marker, read as the
	// structure bits are)
	if (dryInside) {
		for (uint8_t& bits : objectSquares) bits &= uint8_t(~BlockingObjectQuery::OBJECT_SQUARE);
	}
	auto submersibleRangeIsBlocked = [this, &virtualObject, anyStructure, &blockRect, sumWidth, objectsInWater, dryInside](const MoveDef& md, int chmx, int chmz){
		if (!anyStructure) return 0;
		const int xmin = (chmx - md.xsizeh);
		const int zmin = (chmz - md.zsizeh);
		const int xmax = (chmx + md.xsizeh);
		const int zmax = (chmz + md.zsizeh);

		if (!dryInside) virtualObject.MoveTo(md, *map, chmx, chmz);
		if (xmin >= blockRect.x1 && zmin >= blockRect.z1 && xmax < blockRect.x2 && zmax < blockRect.z2) {
			const int ax = xmin - blockRect.x1, az = zmin - blockRect.z1;
			if (!objectsInWater) {
				const int w = blockRect.GetWidth();
				int ret = 0;
				// footprints are point-symmetric around <xSquare, zSquare>
				for (int z = az; z <= zmax - blockRect.z1; z += 2/*FOOTPRINT_ZSTEP*/) {
					for (int x = ax; x <= xmax - blockRect.x1; x += 2/*FOOTPRINT_XSTEP*/) {
						ret |= (objectSquares[size_t(z * w + x)] & ~BlockingObjectQuery::OBJECT_SQUARE);
						if ((ret & BLOCK_STRUCTURE) != 0) return ret;
					}
				}
				return ret;
			}
			const int bx = xmax + 1 - blockRect.x1, bz = zmax + 1 - blockRect.z1;
			const int n = objectSums[size_t(bz * sumWidth + bx)] - objectSums[size_t(az * sumWidth + bx)]
			            - objectSums[size_t(bz * sumWidth + ax)] + objectSums[size_t(az * sumWidth + ax)];
			if (n == 0) return 0;
		}
		return blocking->ObjectQuery()->RangeIsBlockedWithHeights(md, xmin, xmax, zmin, zmax, virtualObject.y, virtualObject.cache);
	};

	// (the footprint test of the loop below for every square at once: how many
	// squares of blockRect hold a structure up to each square, counting every
	// second row and column, so that a footprint's samples are four reads; only
	// BLOCK_STRUCTURE of the answer is ever looked at)
	const std::uint8_t* const footprintBits = !anyStructure ? nullptr : !isSubmersible ? blockBits.data() : dryInside ? objectSquares.data() : nullptr;
	thread_local std::vector<int> structureSums;
	const int sumsWidth = blockRect.GetWidth() + 2;
	if (footprintBits != nullptr) {
		const int w = blockRect.GetWidth(), h = blockRect.GetHeight();
		structureSums.assign(size_t(sumsWidth) * size_t(h + 2), 0);
		for (int z = 0; z < h; ++z) {
			int* const q = structureSums.data() + size_t(z + 2) * size_t(sumsWidth) + 2;
			const int* const above = q - 2 * sumsWidth;
			const std::uint8_t* const s = footprintBits + size_t(z) * size_t(w);
			for (int x = 0; x < w; ++x) q[x] = int((s[x] & BLOCK_STRUCTURE) != 0) + q[x - 2] + above[x] - above[x - 2];
		}
	}
	const auto footprintBlocked = [&](int chmx, int chmz) -> int {
		const int x0 = chmx - md->xsizeh - blockRect.x1, x1 = chmx + md->xsizeh - blockRect.x1;
		const int z0 = chmz - md->zsizeh - blockRect.z1, z1 = chmz + md->zsizeh - blockRect.z1;
		// (a footprint past blockRect, which the update's area rules out: the squares one by one)
		if (x0 < 0 || z0 < 0 || x1 >= blockRect.GetWidth() || z1 >= blockRect.GetHeight()) return rangeIsBlocked(*md, chmx, chmz, footprintBits);
		const int* const q = structureSums.data() + 2 * sumsWidth + 2;
		const int n = q[z1 * sumsWidth + x1] - q[(z0 - 2) * sumsWidth + x1] - q[z1 * sumsWidth + x0 - 2] + q[(z0 - 2) * sumsWidth + x0 - 2];
		return (n != 0) ? int(BLOCK_STRUCTURE) : 0;
	};

	// (CMoveMath::GetPosSpeedMod of a dry square of a ground or hover class: no
	// water, no depth limit and a depth modifier of 1, and the slope and the
	// terrain type are of 2 x 2 squares, so one computation for the four; as
	// UpdateOpenBlock. Any other square goes to SquareSpeedMod.)
	const bool memoSpeed = md->speedModClass != MoveDef::Ship;
	const bool hoverClass = md->speedModClass == MoveDef::Hover;
	const float dryFloor = hoverClass ? 0.0f : std::max(0.0f, std::max(-md->depthModMinHeight, -md->depth));
	const int halfX1 = r.x1 >> 1, halfZ1 = r.z1 >> 1;
	const int halfWidth = ((r.x2 + 1) >> 1) - halfX1;
	thread_local std::vector<float> halfSpeedMods;
	if (memoSpeed) halfSpeedMods.assign(size_t(std::max(halfWidth, 0)) * size_t(std::max(((r.z2 + 1) >> 1) - halfZ1, 0)), -1.0f);
	const auto speedModAt = [&](int x, int z) -> float {
		if (memoSpeed && map->SquareInMap(x, z) && map->maxHeight[size_t(x) + size_t(z) * size_t(map->mapx)] > dryFloor) {
			float& known = halfSpeedMods[size_t((z >> 1) - halfZ1) * size_t(halfWidth) + size_t((x >> 1) - halfX1)];
			if (!(known >= 0.0f)) {
				const size_t half = size_t(x >> 1) + size_t(z >> 1) * size_t(map->hmapx);
				const float slope = map->slope[half];
				const TerrainType& tt = map->terrainTypes[map->typeMap[half]];
				const float typeSpeed = hoverClass ? tt.hoverSpeed : (md->speedModClass == MoveDef::Tank) ? tt.tankSpeed : tt.kbotSpeed;
				known = ((slope > md->maxSlope) ? 0.0f : 1.0f / (1.0f + slope * md->slopeMod)) * typeSpeed;
			}
			return known;
		}
		return SquareSpeedMod(*md, *map, *rules, x, z);
	};

	// Initial updates always require updates. After that it may not always be the case.
	bool updateRequired = isInitialUpdate;
	NodeLayer::NodeSpeedBinCache* sectorCache = &mapSquareStatusCache[GetSectorIndex(r.x1, r.z1)];

	const int mapxm1 = int(xsize) - 1;
	const int mapym1 = int(zsize) - 1;

	// divide speed-modifiers into bins
	unsigned int recIdx =  0;
	for (unsigned int hmz = r.z1; hmz < static_cast<unsigned int>(r.z2); ++hmz) {
		for (unsigned int hmx = r.x1; hmx < static_cast<unsigned int>(r.x2); ++hmx, ++recIdx) {
			// don't tesselate map edges when footprint extends across them in IsBlocked*
			const int chmx = ClampI(int(hmx), md->xsizeh, mapxm1 + (-md->xsizeh));
			const int chmz = ClampI(int(hmz), md->zsizeh, mapym1 + (-md->zsizeh));

			// (no footprintBits and no query: no structure in reach)
			int maxBlockBit = (footprintBits != nullptr)        ? footprintBlocked(chmx, chmz)
			                : (!isSubmersible || dryInside)     ? 0
			                                                    : submersibleRangeIsBlocked(*md, chmx, chmz);

			// NOTE:
			//   movetype code checks ONLY the *CENTER* square of a unit's footprint
			//   to get the current speedmod affecting it, and the default pathfinder
			//   only takes the entire footprint into account for STRUCTURE-blocking
			//   tests --> do the same here because full-footprint checking for both
			//   structures AND terrain is much slower (and if not handled correctly
			//   units will get stuck everywhere)

			float newAbsSpeedMod = 0.f;

			if ((maxBlockBit & BLOCK_STRUCTURE) == 0) {
				// CMoveMath::GetPosSpeedMod(*md, hmx, hmz): the unclamped square
				const float minSpeedMod = speedModAt(int(hmx), int(hmz));
				newAbsSpeedMod = Clamp(minSpeedMod, MIN_SPEEDMOD_VALUE, MAX_SPEEDMOD_VALUE);
			}
			const float newRelSpeedMod = Clamp((newAbsSpeedMod - MIN_SPEEDMOD_VALUE) / (MAX_SPEEDMOD_VALUE - MIN_SPEEDMOD_VALUE), 0.0f, 1.0f);

			const SpeedBinType newSpeedModBin = GetSpeedModBin(newAbsSpeedMod, newRelSpeedMod);
			numClosedSquares += int(newSpeedModBin == NodeLayer::NUM_SPEEDMOD_BINS);

			// need to keep track of these for Tesselate
			// NOTE: truncated into an unsigned char (0..255)
			curSpeedMods[recIdx] = static_cast<SpeedModType>(newRelSpeedMod * float(MaxSpeedModTypeValue()));
			curSpeedBins[recIdx] = newSpeedModBin;

			const bool isExitOnlyZone = exitOnlyNear && IsInExitOnly(chmx, chmz);
			MapSquareData curSquareState(curSpeedBins[recIdx], isExitOnlyZone);

			unsigned int cacheIdx =  recIdx;

			// The initial map update will span across multiple status cache sectors.
			// Afterwards this updates only impact a single sector.
			if (isInitialUpdate){
				sectorCache = &mapSquareStatusCache[GetSectorIndex(hmx, hmz)];
				cacheIdx = hmx % NODE_CACHE_SECTOR_STRIDE + (hmz % NODE_CACHE_SECTOR_STRIDE) * NODE_CACHE_SECTOR_STRIDE;
			}

			if (curSquareState != (*sectorCache)[cacheIdx]) {
				assert( cacheIdx < NODE_CACHE_SECTOR_SIZE );
				(*sectorCache)[cacheIdx] = curSquareState;
				updateRequired = true;
			}
		}
	}
	(void)numClosedSquares;
	return updateRequired;
}

// NodeLayer::Update for the block a match nearly always has: no structure in reach
// and no exit-only zones. The same numbers; the slope and the terrain type are of
// 2 x 2 squares, so where the ground is dry the four are one computation.
bool NodeLayer::UpdateOpenBlock(UpdateThreadData& threadData) {
	const SRectangle& r = threadData.areaRelinkedInner;
	const MoveDef& md = *threadData.moveDef;
	MapSquareData* cache = mapSquareStatusCache[GetSectorIndex(r.x1, r.z1)].data();
	SpeedModType* mods = curSpeedMods.data();
	SpeedBinType* bins = curSpeedBins.data();
	const int width = r.GetWidth();
	bool updateRequired = false;

	const auto classify = [this](float speedMod, SpeedModType& mod, SpeedBinType& bin) {
		const float absMod = Clamp(speedMod, MIN_SPEEDMOD_VALUE, MAX_SPEEDMOD_VALUE);
		const float relMod = Clamp((absMod - MIN_SPEEDMOD_VALUE) / (MAX_SPEEDMOD_VALUE - MIN_SPEEDMOD_VALUE), 0.0f, 1.0f);
		mod = static_cast<SpeedModType>(relMod * float(MaxSpeedModTypeValue()));
		bin = GetSpeedModBin(absMod, relMod);
	};
	const bool hover = md.speedModClass == MoveDef::Hover;
	// above this GroundSpeedMod and HoverSpeedMod go by the slope only: no water,
	// no depth limit and a depth modifier of 1
	const float dryFloor = hover ? 0.0f : std::max(0.0f, std::max(-md.depthModMinHeight, -md.depth));

	for (int z = r.z1; z < r.z2; z += 2) {
		const float* heights = &map->maxHeight[size_t(z) * size_t(map->mapx)];
		const size_t halfRow = size_t(z >> 1) * size_t(map->hmapx);
		for (int x = r.x1; x < r.x2; x += 2) {
			const size_t idx[4] = {size_t((z - r.z1) * width + (x - r.x1)), size_t((z - r.z1) * width + (x - r.x1)) + 1,
			                       size_t((z - r.z1 + 1) * width + (x - r.x1)), size_t((z - r.z1 + 1) * width + (x - r.x1)) + 1};
			const float h[4] = {heights[x], heights[x + 1], heights[x + map->mapx], heights[x + map->mapx + 1]};
			SpeedModType mod;
			SpeedBinType bin;
			if (h[0] > dryFloor && h[1] > dryFloor && h[2] > dryFloor && h[3] > dryFloor) {
				const size_t half = halfRow + size_t(x >> 1);
				const float slope = map->slope[half];
				const TerrainType& tt = map->terrainTypes[map->typeMap[half]];
				const float typeSpeed = hover ? tt.hoverSpeed : (md.speedModClass == MoveDef::Tank) ? tt.tankSpeed : tt.kbotSpeed;
				classify(((slope > md.maxSlope) ? 0.0f : 1.0f / (1.0f + slope * md.slopeMod)) * typeSpeed, mod, bin);
				for (const size_t i : idx) {
					mods[i] = mod;
					bins[i] = bin;
					const MapSquareData state(bin, false);
					updateRequired |= (state != cache[i]);
					cache[i] = state;
				}
				continue;
			}
			for (int k = 0; k < 4; ++k) {
				const size_t i = idx[k];
				classify(SquareSpeedMod(md, *map, *rules, x + (k & 1), z + (k >> 1)), mod, bin);
				mods[i] = mod;
				bins[i] = bin;
				const MapSquareData state(bin, false);
				updateRequired |= (state != cache[i]);
				cache[i] = state;
			}
		}
	}
	return updateRequired;
}

// QTPFS::NodeLayer::GetSpeedModBin
SpeedBinType NodeLayer::GetSpeedModBin(float absSpeedMod, float relSpeedMod) const {
	// NOTE:
	//     bins N and N+1 are reserved for modifiers <= min and >= max
	//     respectively; blocked squares MUST be in their own category
	const SpeedBinType defBin = static_cast<SpeedBinType>(NUM_SPEEDMOD_BINS * relSpeedMod);
	const SpeedBinType maxBin = static_cast<SpeedBinType>(NUM_SPEEDMOD_BINS - 1);

	SpeedBinType speedModBin = std::clamp(defBin, static_cast<SpeedBinType>(0), maxBin);

	if (absSpeedMod <= MIN_SPEEDMOD_VALUE) { speedModBin = static_cast<SpeedBinType>(NUM_SPEEDMOD_BINS + 0); }
	if (absSpeedMod >= MAX_SPEEDMOD_VALUE) { speedModBin = static_cast<SpeedBinType>(NUM_SPEEDMOD_BINS + 1); }

	return speedModBin;
}

// QTPFS::NodeLayer::ExecNodeNeighborCacheUpdates
void NodeLayer::ExecNodeNeighborCacheUpdates(const SRectangle& ur, UpdateThreadData& threadData) {
	// account for the rim of nodes around the bounding box
	// (whose neighbors also changed during re-tesselation)
	const int xmin = std::max(ur.x1 - 1, 0), xmax = std::min(ur.x2 + 1, int(xsize));
	const int zmin = std::max(ur.z1 - 1, 0), zmax = std::min(ur.z2 + 1, int(zsize));

	// ------------------------------------------------------
	// find all leaf nodes
	// go through each level - check for children in area.
	SRectangle searchArea(xmin, zmin, xmax, zmax);
	GetNodesInArea(searchArea, selectedNodes);

	threadData.relinkNodeGrid.assign(threadData.areaRelinked.GetArea(), nullptr);

	// Build grid with selected nodes.
	for (INode* curNode : selectedNodes) {
		SRectangle& r = threadData.areaRelinked;
		SRectangle nodeArea(curNode->xmin(), curNode->zmin(), curNode->xmax(), curNode->zmax());
		nodeArea.ClampIn(r);
		int width = r.GetWidth();
		int zlast = nodeArea.z2 - 1;
		for (int z = nodeArea.z1; z < nodeArea.z2; ++z) {
			int zoff = (z - r.z1) * width;
			if (z == nodeArea.z1 || z == zlast){
				for (int x = nodeArea.x1; x < nodeArea.x2; ++x) {
					unsigned int index = zoff + (x - r.x1);
					assert(index < threadData.relinkNodeGrid.size());
					threadData.relinkNodeGrid[index] = curNode;
				}
			} else {
				// only fill edges, inner body is never consulted.
				{
					int x = nodeArea.x1;
					unsigned int index = zoff + (x - r.x1);
					assert(index < threadData.relinkNodeGrid.size());
					threadData.relinkNodeGrid[index] = curNode;
				}
				{
					int x = nodeArea.x2 - 1;
					unsigned int index = zoff + (x - r.x1);
					assert(index < threadData.relinkNodeGrid.size());
					threadData.relinkNodeGrid[index] = curNode;
				}
			}
		}
	}

	// now update the selected nodes
	for (INode* curNode : selectedNodes) {
		curNode->UpdateNeighborCache(*this, threadData);
	}
}

// QTPFS::NodeLayer::GetNodesInArea
void NodeLayer::GetNodesInArea(const SRectangle& areaToSearch, std::vector<INode*>& nodesFound) {
	openNodes.clear();
	nodesFound.clear();

	const int xmin = areaToSearch.x1, xmax = areaToSearch.x2;
	const int zmin = areaToSearch.z1, zmax = areaToSearch.z2;

	SRectangle rootNodes
		( xmin / rootNodeSize
		, zmin / rootNodeSize
		, (xmax-1) / rootNodeSize
		, (zmax-1) / rootNodeSize
	);

	for (int z = rootNodes.z1; z <= rootNodes.z2; ++z) {
		int i = z * xRootNodes;
		for (int x = rootNodes.x1; x <= rootNodes.x2; ++x) {
			INode* curNode = GetPoolNode(i + x);
			openNodes.emplace_back(curNode);
		}
	}

	while (!openNodes.empty()) {
		INode* curNode = openNodes.back();
		openNodes.pop_back();

		if (curNode->IsLeaf()) {
			nodesFound.emplace_back(curNode);
			continue;
		}

		// (the children are TL, TR, BL, BR around the middle: which of them the
		// area reaches is known without looking at them)
		const int xmid = int(curNode->xmid()), zmid = int(curNode->zmid());
		const bool left   = xmin < xmid && xmax > curNode->xmin();
		const bool right  = xmax > xmid && xmin < curNode->xmax();
		const bool top    = zmin < zmid && zmax > curNode->zmin();
		const bool bottom = zmax > zmid && zmin < curNode->zmax();
		const unsigned int base = curNode->GetChildBaseIndex();
		if (top && left)     openNodes.emplace_back(GetPoolNode(base + NODE_IDX_TL));
		if (top && right)    openNodes.emplace_back(GetPoolNode(base + NODE_IDX_TR));
		if (bottom && left)  openNodes.emplace_back(GetPoolNode(base + NODE_IDX_BL));
		if (bottom && right) openNodes.emplace_back(GetPoolNode(base + NODE_IDX_BR));
	}
}

// QTPFS::NodeLayer::GetNearestNodeInArea
INode* NodeLayer::GetNearestNodeInArea
		( const SRectangle& areaToSearch
		, int2 referencePoint
		, std::vector<INode*>& tmpNodes
		) {
	tmpNodes.clear();
	INode* bestNode = nullptr;
	uint64_t bestDistScore = std::numeric_limits<uint64_t>::max();

	const int xmin = areaToSearch.x1, xmax = areaToSearch.x2;
	const int zmin = areaToSearch.z1, zmax = areaToSearch.z2;

	// The xmin (0), xmax (1), zmin (2), zmax (3) can be accessed by (index.)
	// The these are the indices needed to make the 4 corners of a quad.
	static constexpr int2 cornerPoints[] =
		{ {0, 2}, {1, 2}
		, {0, 3}, {1, 3}
		};

	SRectangle rootNodes
		( xmin / rootNodeSize
		, zmin / rootNodeSize
		, (xmax-1) / rootNodeSize
		, (zmax-1) / rootNodeSize
	);

	for (int z = rootNodes.z1; z <= rootNodes.z2; ++z) {
		int i = z * xRootNodes;
		for (int x = rootNodes.x1; x <= rootNodes.x2; ++x) {
			INode* curNode = GetPoolNode(i + x);
			tmpNodes.emplace_back(curNode);
		}
	}

	auto getNodeScore = [referencePoint](const INode* curNode) -> uint64_t {
		int2 midRef{int(curNode->xmid()), int(curNode->zmid())};
		int midDist = referencePoint.DistanceSq(midRef);
		int closestPointDist = midDist;
		int bestIndex = 0;
		for (int i = 0; i < 4; ++i) {
			int2 ref{int(curNode->point(cornerPoints[i].x)), int(curNode->point(cornerPoints[i].y))};
			int dist = referencePoint.DistanceSq(ref);
			if (dist < closestPointDist) {
				closestPointDist = dist;
				bestIndex = i;
			}
		}
		return ((uint64_t)closestPointDist << 32) + ((uint64_t)midDist << 2) + (uint64_t)bestIndex;
	};

	while (!tmpNodes.empty()) {
		INode* curNode = tmpNodes.back();
		tmpNodes.pop_back();

		if (curNode->IsLeaf()) {
			// Lowest score is better
			uint64_t curDistScore = getNodeScore(curNode);
			if (curDistScore < bestDistScore) {
				bestDistScore = curDistScore;
				bestNode = curNode;
			}
			continue;
		}

		for (int i = 0; i < QTNODE_CHILD_COUNT; ++i) {
			int childIndex = curNode->GetChildBaseIndex() + i;
			INode* childNode = GetPoolNode(childIndex);

			if (xmax <= childNode->xmin()) { continue; }
			if (xmin >= childNode->xmax()) { continue; }
			if (zmax <= childNode->zmin()) { continue; }
			if (zmin >= childNode->zmax()) { continue; }
			if (childNode->AllSquaresImpassable()) { continue; }
			if (childNode->IsExitOnly()) { continue; }

			tmpNodes.emplace_back(childNode);
		}
	}

	return bestNode;
}

// QTPFS::NodeLayer::GetNodeThatEncasesPowerOfTwoArea
INode* NodeLayer::GetNodeThatEncasesPowerOfTwoArea(const SRectangle& areaToEncase) {
	INode* selectedNode = nullptr;
	int length = rootNodeSize;
	int iz = (areaToEncase.z1 / length) * xRootNodes;
	int ix = (areaToEncase.x1 / length);
	int i = iz + ix;
	INode* curNode = GetPoolNode(i);

	while (curNode->RectIsInside(areaToEncase)) {
		selectedNode = curNode;
		if (curNode->IsLeaf()) { break; }

		bool isRight = areaToEncase.x1 >= int(curNode->xmid());
		bool isDown = areaToEncase.z1 >= int(curNode->zmid());
		int offset = 1*(isRight) + 2*(isDown);
		int nextIndex = curNode->GetChildBaseIndex() + offset;
		curNode = GetPoolNode(nextIndex);
	}
	assert(selectedNode != nullptr);
	return selectedNode;
}

// Debugging aid (not in Recoil).
std::string NodeLayer::DumpLeaves() const {
	std::vector<const INode*> leaves;
	std::vector<const INode*> stack;
	for (int i = numRootNodes; i-- > 0;) stack.push_back(GetPoolNode(i));
	while (!stack.empty()) {
		const INode* n = stack.back();
		stack.pop_back();
		if (n->IsLeaf()) { leaves.push_back(n); continue; }
		for (int i = 0; i < QTNODE_CHILD_COUNT; ++i) stack.push_back(GetPoolNode(n->GetChildBaseIndex() + i));
	}
	std::sort(leaves.begin(), leaves.end(), [](const INode* a, const INode* b) {
		if (a->zmin() != b->zmin()) return a->zmin() < b->zmin();
		return a->xmin() < b->xmin();
	});

	std::string out;
	char line[128];
	for (const INode* n : leaves) {
		std::snprintf(line, sizeof(line), "%d %d %d %d %.9g %d\n", n->xmin(), n->zmin(), n->xmax(), n->zmax(),
		              double(n->GetMoveCost()), int(n->GetNeighbours().size()));
		out += line;
	}
	return out;
}

// ===========================================================================
// PathManager.cpp (node-layer parts) and Systems/PathSpeedModInfoSystem.cpp
// ===========================================================================

// QTPFS::PathManager::PathManager (the InitStatic calls), ::Load and
// ::InitNodeLayersThreaded
#ifdef BARSIM_SYNC_WRITES
// QTNode::GetCheckSum, over every layer's roots (PathManager::Load). Recoil hashes a
// node's bytes twice, the second time without childBaseIndex; the rest cancels out,
// so what counts is the shape of the trees and where their children lie in the pool.
static uint64_t NodeCheckSum(const NodeLayer& nl, const INode& n) {
	uint64_t sum = 0;
	for (int i = 0; i < 4; ++i) sum ^= uint64_t(20 + i + 1) * 256u * ((n.GetChildBaseIndex() >> (8 * i)) & 255u);
	if (!n.IsLeaf()) {
		for (unsigned int i = 0; i < 4; ++i) sum ^= ((n.GetNodeNumber() << 8) + 1) * NodeCheckSum(nl, *nl.GetPoolNode(n.GetChildBaseIndex() + i));
	}
	return sum;
}
static uint32_t TreeCheckSum(const std::vector<NodeLayer>& layers) {
	uint32_t sum = 0;
	for (const NodeLayer& nl : layers) {
		for (int i = 0; i < nl.GetRootNodeCount(); ++i) sum ^= uint32_t(NodeCheckSum(nl, *nl.GetPoolNode(unsigned(i))));
	}
	return sum;
}
#endif

void NodeLayers::Init(const Map* map_, const DefTable* defs_, const GameRules* rules_, const PathFinder* blocking_) {
	map = map_;
	defs = defs_;
	rules = rules_;
	blocking = blocking_;

	QTNode::InitStatic();
	NodeLayer::InitStatic();

	nodeLayers.clear();
	mapChangeTrackers.clear();
	nodeLayerUpdatePriorityOrder.clear();
	updatedRects.clear();
	relSpeedModinfos.clear();
	speedInfoSweeps.clear();
	speedModSystemActive = false;
	speedInfoState = STATE_INIT;
	frameNum = 0;

	// Not Recoil: its root nodes would reach past the map edge here (it only
	// asserts). Refuse instead; see Valid().
	if (map == nullptr || map->mapx <= 0 || map->mapy <= 0 ||
	    (map->mapx % int(QTPFS_BAD_ROOT_NODE_SIZE)) != 0 || (map->mapy % int(QTPFS_BAD_ROOT_NODE_SIZE)) != 0)
		return;

	const SRectangle MAP_RECTANGLE(0, 0, map->mapx, map->mapy);
	const int numMoveDefs = int(defs->moveDefs.size());

	nodeLayers.resize(numMoveDefs);

	exitOnlySquares = std::make_shared<std::vector<uint8_t>>();
	for (NodeLayer& nl : nodeLayers) nl.ShareExitOnlySquares(exitOnlySquares);

	InitRootSize(MAP_RECTANGLE);

	nodeLayerUpdatePriorityOrder.resize(numMoveDefs);

	damageMapWidth = map->mapx / DAMAGE_MAP_BLOCK_SIZE;
	damageMapHeight = map->mapy / DAMAGE_MAP_BLOCK_SIZE;

	mapChangeTrackers.reserve(numMoveDefs);
	for (int i = 0; i < numMoveDefs; ++i) {
		{
			MapChangeTrack newChangeTrack;
			newChangeTrack.damageMap.resize(damageMapWidth*damageMapHeight);
			mapChangeTrackers.emplace_back(newChangeTrack);
		}
		nodeLayerUpdatePriorityOrder[i] = i;
	}

	// This will be used to determine the order in which the threads process the layers. Start if
	// the layers with larger footprints because they require more processing to complete.
	std::stable_sort(nodeLayerUpdatePriorityOrder.begin(), nodeLayerUpdatePriorityOrder.end(), [this](int a, int b){
		return (defs->moveDefs[a].xsize > defs->moveDefs[b].xsize);
	});

	// InitNodeLayersThreaded(MAP_RECTANGLE)
	const SRectangle& rect = MAP_RECTANGLE;
	for (int layerNum = 0; layerNum < numMoveDefs; layerNum++) {
		NodeLayer& layer = nodeLayers[layerNum];

		InitNodeLayer(layerNum, rect);

		INode* rootNode = layer.GetPoolNode(0);

		std::vector<SRectangle> rootRects;
		rootRects.reserve(layer.GetRootNodeCount());

		int rootXMax = rootNode->xmax();
		int rootZMax = rootNode->zmax();
		for (int hmz = rect.z1; hmz < rect.z2; hmz += rootZMax) {
			for (int hmx = rect.x1; hmx < rect.x2; hmx += rootXMax) {
				rootRects.emplace_back(hmx, hmz, hmx + rootXMax, hmz + rootZMax);
			}
		}

		for (const SRectangle& rootRect : rootRects) {
			UpdateNodeLayer(layerNum, rootRect, 0, updatedRects);
		}
	}

	// Full map-wide allocations have been made, we shouldn't need that much memory in future.
	updateThreadData.clear();

	SYNC_VALUE(TreeCheckSum(nodeLayers), 0);

	PathSpeedModInfoSystemInit();

	// the initial build is not something paths need to hear about
	updatedRects.clear();
}

// QTPFS::PathManager::InitRootSize
void NodeLayers::InitRootSize(const SRectangle& r) {
	// setup the root node system
	int width = r.x2 - r.x1;
	int height = r.z2 - r.z1;

	// Optimal function of QTPFS relies on power of 2 squares. Find the largest 2^x squares that
	// fit the map. 64 is the smallest as understood by map makers. So use 32 here to detect a map
	// that falls below that threshold.
	rootSize = QTPFS_BAD_ROOT_NODE_SIZE;
	int limit = std::min(width, height);
	for (int factor = rootSize<<1; factor <= limit; factor <<= 1) {
		if (width % factor == 0 && height % factor == 0)
			rootSize = factor;
	}
	// Don't allow the root size to get too big to limit memory usage.
	int maxRootSize = QTPFS_MAX_NODE_SIZE;
	rootSize = rootSize > maxRootSize ? maxRootSize : rootSize;

	// Prevent too big a size being picked due to 15 levels of node Indexing possible: 2^(steps -1) (steps=(bits-2)/2)
	// (Recoil: math::pow(2.f, (sizeof(uint32_t)*4)-2) = 16384; never reached, the root is at most 64)
	const int maxNodeSize = 1 << ((sizeof(uint32_t)*4)-2);
	rootSize = rootSize > maxNodeSize ? maxNodeSize : rootSize;
}

// QTPFS::PathManager::InitNodeLayer
void NodeLayers::InitNodeLayer(unsigned int layerNum, const SRectangle& r) {
	NodeLayer& nl = nodeLayers[layerNum];

	nl.Init(layerNum, map, &defs->moveDefs[layerNum], rules, blocking);

	int numRootCount = 0;
	int zRootNodes = 0;
	for (int z = r.z1; z < r.z2; z += rootSize) {
		for (int x = r.x1; x < r.x2; x += rootSize) {
			int idx = nl.AllocPoolNode(nullptr, -1, x, z, x + rootSize, z + rootSize);

			// Keep the counters balanced.
			nl.IncreaseOpenNodeCounter();

			assert(idx == numRootCount);
			(void)idx;
			numRootCount++;
		}
		zRootNodes++;
	}

	nl.SetNumLeafNodes(numRootCount);

	// Root Mask is the part of the node number reserved for root nodes.
	// This limits the maximum number of levels of nodes we can create unique, position ids for.
	// (MAX_DEPTH)
	// NOTE: this overwrites the static MAX_DEPTH that InitStatic set from
	// maxNodeDepth; the value is the same for every layer of a map.
	uint32_t rootShift = 30;
	for (int factor = 4; factor < numRootCount; factor <<= 2) {
		rootShift -= 2;
	}
	// (QTNode::MAX_DEPTH = rootShift / QTPFS_NODE_NUMBER_SHIFT_STEP in Recoil:
	// INode::MaxDepth(rootMask) gives the same number per layer)
	uint32_t rootMask = (~0u) << rootShift;
	nl.SetRootMask(rootMask);

	for (int i=0; i<numRootCount; ++i) {
		nl.GetPoolNode(i)->SetNodeNumber(static_cast<unsigned int>(i) << rootShift);
	}
	nl.SetRootNodeCountAndDimensions(numRootCount, (numRootCount/zRootNodes), zRootNodes, rootSize);
	assert((numRootCount/zRootNodes)*zRootNodes == numRootCount);
}

// QTPFS::PathManager::UpdateNodeLayer
// called during initialization (rect = a root node) and from Update with
// rect = (0,0,0,0), which means "take the next queued damage quad".
void NodeLayers::UpdateNodeLayer(unsigned int layerNum, const SRectangle& rect, int currentThread, std::vector<UpdatedRect>& updated) {
	const MoveDef* md = &defs->moveDefs[layerNum];

	const bool isIncrementalUpdate = (rect.x1 == 0 && rect.x2 == 0);
	SRectangle r(rect);

	if (isIncrementalUpdate) {
		auto& nlMapDmgTracker = mapChangeTrackers[layerNum];

		// No more damaged areas. Finish up.
		if (nlMapDmgTracker.damageQueue.size() == 0) { return; }

		const int sectorId = nlMapDmgTracker.damageQueue.front();
		const int blockIdxX = (sectorId % damageMapWidth) * DAMAGE_MAP_BLOCK_SIZE;
		const int blockIdxY = (sectorId / damageMapWidth) * DAMAGE_MAP_BLOCK_SIZE;

		nlMapDmgTracker.damageMap[sectorId] = false;
		nlMapDmgTracker.damageQueue.pop_front();

		r = SRectangle
			( blockIdxX
			, blockIdxY
			, blockIdxX + DAMAGE_MAP_BLOCK_SIZE
			, blockIdxY + DAMAGE_MAP_BLOCK_SIZE
			);
	}

	INode* containingNode = nodeLayers[layerNum].GetNodeThatEncasesPowerOfTwoArea(r);
	SRectangle re(containingNode->xmin(), containingNode->zmin(), containingNode->xmax(), containingNode->zmax());

	if (size_t(currentThread) >= updateThreadData.size()) updateThreadData.resize(size_t(currentThread) + 1);
	UpdateThreadData& threadData = updateThreadData[size_t(currentThread)];
	threadData.InitUpdate(r, *containingNode, *md, currentThread, map->mapx, map->mapy);
	const bool needTesselation = isIncrementalUpdate
		? nodeLayers[layerNum].IncrementalUpdate(threadData)
		: nodeLayers[layerNum].InitialUpdate(threadData);

	// process the affected root nodes.

	if (needTesselation) {
		SRectangle ur(re.x1, re.z1, re.x2, re.z2);

		// NOTE: depth 0 whatever the depth of containingNode is.
		containingNode->PreTesselate(nodeLayers[layerNum], re, ur, 0, &threadData);

		// Recoil: pathCache.SetLayerPathCount(layerNum, INITIAL_PATH_RESERVE);
		//         pathCache.MarkDeadPaths(re, nodeLayer);
		updated.push_back({int(layerNum), re});

		nodeLayers[layerNum].ExecNodeNeighborCacheUpdates(ur, threadData);
	}
}

// QTPFS::PathManager::TerrainChange
// note that this is called twice per object:
// height-map changes, then blocking-map does
void NodeLayers::TerrainChange(int x1, int z1, int x2, int z2) {
	if (!Valid())
		return;

	MapChanged(x1, z1, x2, z2);
}

// QTPFS::PathManager::MapChanged
void NodeLayers::MapChanged(int x1, int y1, int x2, int y2) {
	const int res = DAMAGE_MAP_BLOCK_SIZE;

	const int layers = int(nodeLayers.size());
	for (int i = 0; i < layers; ++i) {
		auto& nlChangeTracker = mapChangeTrackers[i];
		const int w = damageMapWidth;
		const int h = damageMapHeight;

		const MoveDef* moveDef = &defs->moveDefs[i];
		int xsizeh = moveDef->xsizeh;
		int zsizeh = moveDef->zsizeh;
		// NOTE: (x1-xsizeh) / res truncates toward zero, as in Recoil.
		const int2 min  { std::max((x1-xsizeh) / res, 0)
						, std::max((y1-zsizeh) / res, 0)};
		const int2 max  { std::min((x2+xsizeh) / res, (w-1))
						, std::min((y2+zsizeh) / res, (h-1))};

		for (int y = min.y; y <= max.y; ++y) {
			int quad = min.x + y*w;
			for (int x = min.x; x <= max.x; ++x, ++quad) {
				if (!nlChangeTracker.damageMap[quad]) {
					nlChangeTracker.damageMap[quad] = true;
					nlChangeTracker.damageQueue.emplace_back(quad);
				}
			}
		}
	}
}

// QTPFS::PathManager::Update, up to and including the layer updates.
// Recoil's order: systemUtils.NotifyUpdate() (which runs
// PathSpeedModInfoSystem::Update), RequestMaxSpeedModRefreshForLayer(0),
// then the damage quads.
void NodeLayers::Update(int frame) {
	frameNum = frame;
	updatedRects.clear();

	if (!Valid())
		return;

	PathSpeedModInfoSystemUpdate();

	RequestMaxSpeedModRefreshForLayer(0);

	auto numBlocksToUpdate = [this](int layerNum) {
		int blocksToUpdate = 0;
		int updatedBlocks = int(mapChangeTrackers[layerNum].damageQueue.size());
		{
			constexpr int BLOCKS_TO_UPDATE = 16;
			// std::ceil(updatedBlocks * (1.f / (BLOCKS_TO_UPDATE<<3)) * modInfo.pfUpdateRateScale)
			const float progress = updatedBlocks * (1.f / (BLOCKS_TO_UPDATE<<3)) * pfUpdateRateScale;
			int progressiveUpdates = ToInt(progress);
			if (float(progressiveUpdates) < progress) progressiveUpdates++;
			constexpr int MIN_BLOCKS_TO_UPDATE = 0;
			constexpr int MAX_BLOCKS_TO_UPDATE = std::max<int>(BLOCKS_TO_UPDATE, MIN_BLOCKS_TO_UPDATE);

			blocksToUpdate = ClampI(progressiveUpdates, MIN_BLOCKS_TO_UPDATE, MAX_BLOCKS_TO_UPDATE);
		}
		return blocksToUpdate;
	};

	const SRectangle rect(0,0,0,0);
	const int threads = (workers != nullptr) ? workers->Threads() : 1;
	if (updateThreadData.size() < size_t(threads)) updateThreadData.resize(size_t(threads));
	if (threads == 1) {
		for (size_t index = 0; index < nodeLayers.size(); index++) {
			int layerNum = nodeLayerUpdatePriorityOrder[index];
			int blocksToUpdate = numBlocksToUpdate(layerNum);
			for (int i = 0; i < blocksToUpdate; ++i) { UpdateNodeLayer(layerNum, rect, 0, updatedRects); }
		}
		return;
	}
	layerUpdatedRects.resize(nodeLayers.size());
	int blocks = 0;
	for (size_t index = 0; index < nodeLayers.size(); index++) {
		layerUpdatedRects[index].clear();
		blocks += numBlocksToUpdate(nodeLayerUpdatePriorityOrder[index]);
	}
	if (blocks == 0) return;
	workers->Run(nodeLayers.size(), 1, (blocks < 4) ? nodeLayers.size() + 1 : 0, [&](int worker, size_t begin, size_t end) {
		for (size_t index = begin; index < end; index++) {
			int layerNum = nodeLayerUpdatePriorityOrder[index];
			int blocksToUpdate = numBlocksToUpdate(layerNum);
			for (int i = 0; i < blocksToUpdate; ++i) { UpdateNodeLayer(layerNum, rect, worker, layerUpdatedRects[index]); }
		}
	});
	for (const std::vector<UpdatedRect>& rects : layerUpdatedRects) updatedRects.insert(updatedRects.end(), rects.begin(), rects.end());
}

// QTPFS::PathManager::PostFinalizeRefresh
void NodeLayers::PostFinalizeRefresh() {
	updatedRects.clear();

	if (!HasPendingUpdates())
		return;

	// Rescan the map otherwise random maps won't work correctly.
	SRectangle rect(0,0,0,0);
	for (size_t index = 0; index < nodeLayers.size(); index++) {
		int layerNum = nodeLayerUpdatePriorityOrder[index];
		int blocksToUpdate = int(mapChangeTrackers[layerNum].damageQueue.size());
		for (int i = 0; i < blocksToUpdate; ++i) { UpdateNodeLayer(layerNum, rect, 0, updatedRects); }
	}

	PathSpeedModInfoSystemInit();
}

bool NodeLayers::HasPendingUpdates() const {
	for (const MapChangeTrack& ct : mapChangeTrackers) {
		if (ct.damageQueue.size() > 0) return true;
	}
	return false;
}

int NodeLayers::GetNumQueuedUpdates() const {
	int n = 0;
	for (const MapChangeTrack& ct : mapChangeTrackers) n += int(ct.damageQueue.size());
	return n;
}

void NodeLayers::SetExitOnlySquare(int x, int z, bool exitOnly) {
	// Recoil writes every layer's map; they all hold this one (see Init).
	if (!nodeLayers.empty()) nodeLayers.front().SetExitOnlySquare(x, z, exitOnly);
}

// QTPFS::RequestMaxSpeedModRefreshForLayer (the layer number is unused there too)
void NodeLayers::RequestMaxSpeedModRefreshForLayer(int layerNum) {
	(void)layerNum;
	if (startRefreshOnFrame == NEXT_FRAME_NEVER)
		startRefreshOnFrame = frameNum + refeshDelayInFrames;
}

// ScanForPathSpeedModInfo (PathSpeedModInfoSystem.cpp)
// Walks pool indices [0, GetMaxNodesAlloced()) in refreshTimeInFrames equal
// slices, one slice per frame.
// NOTE: every pool slot that IsLeaf() is counted, including slots that were
// freed by a Merge (they keep their last move cost), exactly as in Recoil.
void NodeLayers::ScanForPathSpeedModInfo(int frameModulus) {
	int dataChunk = frameModulus;

	// Initialization
	if (frameModulus <= 0) {
		for (NodeLayerSpeedInfoSweep& layer : speedInfoSweeps) {
			auto& nodeLayer = nodeLayers[layer.layerNum];
			layer.updateCurMaxSpeed = (-std::numeric_limits<float>::infinity());
			layer.updateMaxNodes = nodeLayer.GetMaxNodesAlloced();
			layer.updateInProgress = true;
			layer.updateCurSumSpeed = 0.f;
			layer.updateNumLeafNodes = 0.f;
		}
		dataChunk = 0;
	}

	// One thread per layer: get maximum speed mod from the nodes walked thus far.
	for (NodeLayerSpeedInfoSweep& layer : speedInfoSweeps) {
		const int idxBeg = ((dataChunk + 0) * layer.updateMaxNodes) / refreshTimeInFrames;
		const int idxEnd = ((dataChunk + 1) * layer.updateMaxNodes) / refreshTimeInFrames;

		auto& nodeLayer = nodeLayers[layer.layerNum];
		for (int i = idxBeg; i < idxEnd; ++i) {
			auto* curNode = nodeLayer.GetPoolNode(i);
			if (curNode->IsLeaf()) {
				float speedMod = curNode->GetSpeedMod();
				layer.updateCurMaxSpeed = std::max(layer.updateCurMaxSpeed, speedMod);
				layer.updateCurSumSpeed += speedMod;
				layer.updateNumLeafNodes++;
			}
		}
	}

	// Finished search
	if (dataChunk == refreshTimeInFrames + (-1)) {
		for (NodeLayerSpeedInfoSweep& layer : speedInfoSweeps) {
			relSpeedModinfos[layer.layerNum].max = layer.updateCurMaxSpeed;
			relSpeedModinfos[layer.layerNum].mean = layer.updateCurSumSpeed / layer.updateNumLeafNodes;
			layer.updateInProgress = false;

			nodeLayers[layer.layerNum].SetSpeedModInfo(relSpeedModinfos[layer.layerNum]);
		}
	}
}

// ScanWholeMap (PathSpeedModInfoSystem.cpp)
void NodeLayers::ScanWholeMap() {
	// Scan whole map for initial max speed for hCost
	refreshTimeInFrames = 1;
	ScanForPathSpeedModInfo(-1);
	refreshTimeInFrames = GAME_SPEED * 30;
}

// PathSpeedModInfoSystem::Init (with InitLayers)
void NodeLayers::PathSpeedModInfoSystemInit() {
	if (speedModSystemActive) {
		ScanWholeMap();
		return;
	}
	speedModSystemActive = true;

	const int numLayers = int(nodeLayers.size());
	relSpeedModinfos.assign(numLayers, PathSpeedModInfo());
	speedInfoSweeps.assign(numLayers, NodeLayerSpeedInfoSweep());
	for (int i = 0; i < numLayers; ++i) {
		speedInfoSweeps[i].layerNum = i;
		speedInfoSweeps[i].updateCurMaxSpeed = 0.f;
	}

	ScanWholeMap();

	startRefreshOnFrame = NEXT_FRAME_NEVER;
	refeshDelayInFrames = GAME_SPEED;

	speedInfoState = STATE_READY;
}

// PathSpeedModInfoSystem::Update
void NodeLayers::PathSpeedModInfoSystemUpdate() {
	auto nextFrameNum = frameNum + 1;

	switch (speedInfoState) {
	case STATE_UPDATING:
		ScanForPathSpeedModInfo(frameNum % refreshTimeInFrames);
		if (nextFrameNum % refreshTimeInFrames == 0)
			speedInfoState = STATE_READY;
		break;
	case STATE_READY:
		if ( (nextFrameNum >= startRefreshOnFrame) && (nextFrameNum % refreshTimeInFrames == 0) ) {
			speedInfoState = STATE_UPDATING;
			startRefreshOnFrame = NEXT_FRAME_NEVER;
		}
		break;
	default:
		assert(false);
	}
}

}  // namespace qtpfs
}  // namespace barsim
