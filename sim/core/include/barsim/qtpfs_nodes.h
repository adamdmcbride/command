// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// QTPFS node layers: the quad tree every move class paths over. A function by
// function port of Recoil's Sim/Path/QTPFS Node, NodeLayer, UpdateThreadData,
// PathSpeedModInfoSystem and the node-layer parts of PathManager. The tree,
// the node costs, the pool indices, the node numbers and the neighbour lists
// (including their order) are meant to equal the engine's; names are Recoil's.
// The path search itself lives in qtpfs_search.{h,cpp}.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "barsim/fmath.h"

namespace barsim {

class WorkerPool;

class Map;
class DefTable;
class PathFinder;
struct GameRules;
struct MoveDef;

namespace qtpfs {

// ---------------------------------------------------------------------------
// PathDefines.h
// ---------------------------------------------------------------------------
constexpr int QTPFS_MAX_SMOOTHING_ITERATIONS = 1;

constexpr int QTPFS_MAX_NETPOINTS_PER_NODE_EDGE = 1;
constexpr float QTPFS_NETPOINT_EDGE_SPACING_SCALE = (1.0f / (QTPFS_MAX_NETPOINTS_PER_NODE_EDGE + 1));

constexpr float QTPFS_POSITIVE_INFINITY = (std::numeric_limits<float>::infinity());
constexpr float QTPFS_CLOSED_NODE_COST = (1 << 24);

constexpr int QTPFS_LAST_FRAME = (std::numeric_limits<int>::max());

constexpr uint32_t QTPFS_MAX_NODE_SIZE = 64;
constexpr uint32_t QTPFS_BAD_ROOT_NODE_SIZE = 32;

constexpr uint32_t QTPFS_SHARE_PATH_MIN_SIZE = 2;
constexpr uint32_t QTPFS_SHARE_PATH_MAX_SIZE = 16;
constexpr uint32_t QTPFS_PARTIAL_SHARE_PATH_MAX_SIZE = 32;

constexpr uint32_t QTPFS_MAP_DAMAGE_SIZE = 16;

constexpr unsigned int POOL_TOTAL_SIZE = (1024 * 1024) / 2;

// Though there are four quads per level, having nothing is like a 5th state.
// So 3 bits, not 2, is needed per level.
constexpr uint32_t QTPFS_NODE_NUMBER_SHIFT_STEP = 3;

constexpr int SEARCH_DIRS = 2;

struct PathHashType {
private:
	uint64_t low;
	uint64_t high;

public:
	constexpr PathHashType() : low(0), high(0) {}
	constexpr PathHashType(uint64_t _low, uint64_t _high) : low(_low), high(_high) {}

	template<typename Sink> void Say(Sink& sink) const { sink.U64(low); sink.U64(high); }

	constexpr bool operator==(const PathHashType& other) const {
		return (high == other.high) ? (low == other.low) : false;
	}
	constexpr bool operator!=(const PathHashType& other) const {
		return (high != other.high) ? true : (low != other.low);
	}
	constexpr bool operator<(const PathHashType& other) const {
		return (high < other.high) ? true : ((high == other.high) ? (low < other.low) : false);
	}
};

constexpr uint64_t BAD_HASH_PART = std::numeric_limits<std::uint64_t>::max();
constexpr PathHashType BAD_HASH{BAD_HASH_PART, BAD_HASH_PART};

// ---------------------------------------------------------------------------
// PathEnums.h
// ---------------------------------------------------------------------------
enum {
	REL_RECT_INTERIOR_NODE = 0, // rect is in interior of node
	REL_RECT_EXTERIOR_NODE = 1, // rect is in exterior (~interior) of node
	REL_NODE_INTERIOR_RECT = 2, // node is in interior of rect
	REL_NODE_OVERLAPS_RECT = 3, // rect and node overlap partially
};
enum {
	REL_NGB_EDGE_T = 1, // top-edge neighbor
	REL_NGB_EDGE_R = 2, // right-edge neighbor
	REL_NGB_EDGE_B = 4, // bottom-edge neighbor
	REL_NGB_EDGE_L = 8, // left-edge neighbor
};
enum {
	NODE_STATE_OPEN   = 0,
	NODE_STATE_CLOSED = 1,
	NODE_STATE_OFFSET = 2,
};
enum {
	NODE_DIST_EUCLIDEAN = 0,
	NODE_DIST_MANHATTAN = 1,
};
enum {
	NODE_IDX_TL = 0,
	NODE_IDX_TR = 1,
	NODE_IDX_BL = 2,
	NODE_IDX_BR = 3,
};
enum {
	NODE_PATH_COST_F = 0,
	NODE_PATH_COST_G = 1,
	NODE_PATH_COST_H = 2,
};
enum {
	PATH_SEARCH_ASTAR    = 0,
	PATH_SEARCH_DIJKSTRA = 1,
};
enum {
	PATH_TYPE_TEMP = 0,
	PATH_TYPE_LIVE = 1,
	PATH_TYPE_DEAD = 2,
};

constexpr int QTNODE_CHILD_COUNT = 4;

// PathThreads.h
typedef unsigned char SpeedModType;
typedef unsigned char SpeedBinType;

// CMoveMath::BlockTypes (Sim/MoveTypes/MoveMath/MoveMath.h). Only
// BLOCK_STRUCTURE is ever produced natively; see NodeLayer::Update.
enum BlockTypes {
	BLOCK_NONE        = 0,
	BLOCK_MOVING      = 1,
	BLOCK_MOBILE      = 2,
	BLOCK_MOBILE_BUSY = 4,
	BLOCK_STRUCTURE   = 8,
	BLOCK_IMPASSABLE  = 24 // := 16 | BLOCK_STRUCTURE;
};

// ---------------------------------------------------------------------------
// System/type2.h, System/Rectangle.h (only what QTPFS uses)
// ---------------------------------------------------------------------------
struct float2 {
	float x = 0, y = 0;
};

struct int2 {
	int x = 0, y = 0;

	constexpr int DistanceSq(const int2& f) const {
		const int dx = x - f.x;
		const int dy = y - f.y;
		return int(dx * dx + dy * dy);
	}
};

struct SRectangle {
	int x1 = 0, z1 = 0, x2 = 0, z2 = 0;

	constexpr SRectangle() = default;
	constexpr SRectangle(int x1_, int z1_, int x2_, int z2_) : x1(x1_), z1(z1_), x2(x2_), z2(z2_) {}

	constexpr int GetWidth() const { return x2 - x1; }
	constexpr int GetHeight() const { return z2 - z1; }
	constexpr int GetArea() const { return (GetWidth() * GetHeight()); }

	// note: *min inclusive, *max exclusive
	constexpr bool Inside(const int2 pos) const {
		return (pos.x >= x1 && pos.x < x2) && (pos.y >= z1 && pos.y < z2);
	}
	// rect inside *this
	constexpr bool Inside(const SRectangle& rect) const {
		return x1 <= rect.x1 && z1 <= rect.z1 && x2 >= rect.x2 && z2 >= rect.z2;
	}

	void ClampIn(const SRectangle& rect) {
		x1 = ClampInt(x1, rect.x1, rect.x2);
		x2 = ClampInt(x2, rect.x1, rect.x2);
		z1 = ClampInt(z1, rect.z1, rect.z2);
		z2 = ClampInt(z2, rect.z1, rect.z2);
	}

	constexpr bool CheckOverlap(const SRectangle& rect) const {
		return x1 < rect.x2 && x2 > rect.x1 && z1 < rect.z2 && z2 > rect.z1;
	}

	constexpr bool operator<(const SRectangle& other) const {
		if (x1 == other.x1)
			return (z1 < other.z1);
		return (x1 < other.x1);
	}
	constexpr bool operator==(const SRectangle& other) const {
		return x1 == other.x1 && z1 == other.z1 && x2 == other.x2 && z2 == other.z2;
	}

private:
	static constexpr int ClampInt(int v, int lo, int hi) { return v < lo ? lo : (hi < v ? hi : v); }
};

struct NodeLayer;
struct UpdateThreadData;

// ---------------------------------------------------------------------------
// Node.h (QTNode is INode in Recoil too)
// ---------------------------------------------------------------------------
struct INode {
public:
	struct NeighbourPoints {
		int nodeId;
		std::array<float2, QTPFS_MAX_NETPOINTS_PER_NODE_EDGE> netpoints;
	};

	// recoil::CompactVector in the engine; only order and content matter.
	typedef std::vector<NeighbourPoints> NeighbourPointsType;

	void SetNodeNumber(unsigned int n) { nodeNumber = n; }
	unsigned int GetNodeNumber() const { return nodeNumber; }

	unsigned int GetNeighborRelation(const INode* ngb) const;
	unsigned int GetRectangleRelation(const SRectangle& r) const;
	float GetDistance(const INode* n, unsigned int type) const;
	float2 GetNeighborEdgeTransitionPoint(const INode* ngb, const Vec3& pos, float alpha) const;
	SRectangle ClipRectangle(const SRectangle& r) const;

	unsigned int GetIndex() const { return index & NODE_INDEX_MASK; }
	bool IsExitOnly() const { return !!(index & EXIT_ONLY_MASK); }

	unsigned int GetDepth() const { return (index & DEPTH_MASK) >> DEPTH_BIT_OFFSET; }

	~INode() = default;
	INode() = default;
	INode(const INode& n) = delete;
	INode(INode&& n) = default;

	INode& operator=(const INode& n) = delete;
	INode& operator=(INode&& n) = default;

	// Recoil reads mapInfo->pfs.qtpfs_constants; the native sim has no
	// mapinfo override yet, so the defaults of Map/MapInfo.cpp are used.
	static void InitStatic();
	static void InitStatic(unsigned int minNodeSizeX, unsigned int minNodeSizeZ, unsigned int maxNodeDepth);

	void Init(
		const INode* parent,
		unsigned int nn,
		unsigned int x1, unsigned int z1,
		unsigned int x2, unsigned int z2,
		unsigned int idx
	);

	// NOTE:
	//     root-node identifier is always 0
	//     <i> is a NODE_IDX index in [0, 3]
	unsigned int GetChildID(unsigned int i, uint32_t rootMask) const {
		uint32_t shift = (MaxDepth(rootMask) - (GetDepth() + 1)) * QTPFS_NODE_NUMBER_SHIFT_STEP;
		return nodeNumber + ((i + 1) << shift);
	}

	void PreTesselate(NodeLayer& nl, const SRectangle& r, SRectangle& ur, unsigned int depth, const UpdateThreadData* threadData);
	void Tesselate(NodeLayer& nl, const SRectangle& r, unsigned int depth, const UpdateThreadData* threadData);

	bool IsLeaf() const { return (childBaseIndex == -1u); }
	bool CanSplit(unsigned int depth, bool forced, uint32_t rootMask) const;

	bool Split(NodeLayer& nl, unsigned int depth, bool forced);
	bool Merge(NodeLayer& nl);

	unsigned int GetMaxNumNeighbors(const NodeLayer& nl) const;
	bool UpdateNeighborCache(NodeLayer& nodeLayer, UpdateThreadData& threadData);

	int xmin() const { return points[0]; }
	int zmin() const { return points[2]; }
	int xmax() const { return points[1]; }
	int zmax() const { return points[3]; }
	unsigned int xmid() const { return ((xmin() + xmax()) >> 1); }
	unsigned int zmid() const { return ((zmin() + zmax()) >> 1); }
	unsigned int xsize() const { return (xmax() - xmin()); }
	unsigned int zsize() const { return (zmax() - zmin()); }
	unsigned int area() const { return (xsize() * zsize()); }
	// 0 = xmin, 1 = xmax, 2 = zmin, 3 = zmax (the engine's union layout)
	unsigned int point(int i) const { return points[i]; }

	bool RectIsInside(const SRectangle& rect) const {
		return
			xmin() <= rect.x1 && zmin() <= rect.z1 &&
			xmax() >= rect.x2 && zmax() >= rect.z2;
	}

	bool RectIntersects(const SRectangle& rect) const {
		return  !( xmin() >= rect.x2
				|| xmax() <= rect.x1
				|| zmin() >= rect.z2
				|| zmax() <= rect.z1);
	}

	// true if this node is fully open (partially open nodes have larger but non-infinite cost)
	bool AllSquaresAccessible() const { return (moveCostAvg < (QTPFS_CLOSED_NODE_COST / float(area()))); }
	bool AllSquaresImpassable() const { return (moveCostAvg == QTPFS_POSITIVE_INFINITY); }

	float GetSpeedMod() const { return 1.0f / moveCostAvg; }
	float GetMoveCost() const { return moveCostAvg; }

	unsigned int GetChildBaseIndex() const { return childBaseIndex; }


	const NeighbourPointsType& GetNeighbours() const {
		return neighbours;
	}

	void DeactivateNode() { points[0] = std::numeric_limits<unsigned short>::max(); }
	bool NodeDeactivated() const { return (points[0] == std::numeric_limits<unsigned short>::max()); }

private:
	bool UpdateMoveCost(
		const UpdateThreadData* threadData,
		NodeLayer& nl,
		const SRectangle& r,
		unsigned int& numNewBinSquares,
		unsigned int& numDifBinSquares,
		unsigned int& numClosedSquares,
		bool& wantSplit,
		bool& needSplit
	);

	bool UpdateExitOnly(
		NodeLayer& nl,
		bool& needSplit
	);

	static unsigned int MIN_SIZE_X;
	static unsigned int MIN_SIZE_Z;

public:
	// Recoil keeps the deepest level a map's node numbers have room for in a
	// static (QTNode::MAX_DEPTH, overwritten by InitRootSize from the map's
	// size). Two Sims on maps of different size would share it, so here it is
	// read off the layer's root mask, which InitRootSize sets from the same
	// number: rootMask = ~0 << rootShift, depth = rootShift / shift step.
	static unsigned int MaxDepth(uint32_t rootMask) {
		unsigned int rootShift = 0;
		while (rootShift < 32 && ((rootMask >> rootShift) & 1u) == 0) ++rootShift;
		return rootShift / QTPFS_NODE_NUMBER_SHIFT_STEP;
	}
	static unsigned int MAX_DEPTH;      // InitStatic's value; not read (see MaxDepth)

private:
	static constexpr unsigned int NODE_INDEX_MASK = 0x000fffff;

	static constexpr unsigned int EXIT_ONLY_BIT_OFFSET = 31;
	static constexpr unsigned int EXIT_ONLY_MASK = (0x1u << EXIT_ONLY_BIT_OFFSET);

	static constexpr unsigned int DEPTH_BIT_OFFSET = 20;
	static constexpr unsigned int DEPTH_MASK = (0xf << DEPTH_BIT_OFFSET);

	unsigned int nodeNumber = -1u;
	unsigned int index = 0;

	// _xmin, _xmax, _zmin, _zmax in that order
	std::array<unsigned short, 4> points = {};

	float moveCostAvg = -1.0f;

	unsigned int childBaseIndex = -1u;

	NeighbourPointsType neighbours;
};

typedef INode QTNode;

// ---------------------------------------------------------------------------
// Components/PathSpeedModInfo.h
// ---------------------------------------------------------------------------
// Per layer: the mean and the maximum of GetSpeedMod() (= 1 / moveCost) over
// the layer's leaf nodes, as last sampled. The search uses `max` to scale its
// heuristic (PathSearch: hCostMult = 1 / GetMaxSpeedModForLayer(layer)).
// The values are refreshed by a sweep that is staggered over frames; see
// NodeLayers::Update.
struct PathSpeedModInfo {
	float mean = 0.0f;
	float max = 0.0f;
};

// ---------------------------------------------------------------------------
// PathThreads.h: UpdateThreadData (one is reused per layer update)
// ---------------------------------------------------------------------------
struct UpdateThreadData {
	std::vector<std::uint8_t> maxBlockBits;
	std::vector<INode*> relinkNodeGrid;
	SRectangle areaRelinkedInner;
	SRectangle areaRelinked;
	SRectangle areaMaxBlockBits;
	const MoveDef* moveDef = nullptr;
	int threadId = 0;

	void InitUpdate(const SRectangle& area, const INode& topNode, const MoveDef& md, int newThreadId, int mapx, int mapy);
	void Reset();
};

// ---------------------------------------------------------------------------
// NodeLayer.h
// ---------------------------------------------------------------------------
struct NodeLayer {
public:
	// Recoil reads mapInfo->pfs.qtpfs_constants; defaults of MapInfo.cpp.
	static void InitStatic();
	static void InitStatic(unsigned int numSpeedModBins, float minSpeedModVal, float maxSpeedModVal);
	static size_t MaxSpeedModTypeValue() { return (std::numeric_limits<SpeedModType>::max()); }
	static size_t MaxSpeedBinTypeValue() { return (std::numeric_limits<SpeedBinType>::max()); }

	struct MapSquareData {
		SpeedBinType bin = 0;

		static constexpr SpeedBinType EXIT_ONLY_MASK = 0x80;
		static constexpr SpeedBinType BIN_VALUE_MASK = 0x7F;

		MapSquareData() = default;
		MapSquareData(SpeedBinType binValue, bool exitOnly) { SetBinAndExitOnly(binValue, exitOnly); }

		bool IsExitOnly() const { return !!(bin & EXIT_ONLY_MASK); }
		SpeedBinType GetBinValue() const { return bin & BIN_VALUE_MASK; }
		void SetBinAndExitOnly(SpeedBinType value, bool exitOnly) {
			bin = SpeedBinType((value & BIN_VALUE_MASK) | (exitOnly ? EXIT_ONLY_MASK : 0));
		}

		bool operator==(const MapSquareData& other) const { return bin == other.bin; }
		bool operator!=(const MapSquareData& other) const { return bin != other.bin; }
	};

	constexpr static unsigned int NODE_CACHE_SECTOR_SIZE   = QTPFS_MAP_DAMAGE_SIZE * QTPFS_MAP_DAMAGE_SIZE;
	constexpr static unsigned int NODE_CACHE_SECTOR_STRIDE = QTPFS_MAP_DAMAGE_SIZE;

	struct NodeSpeedBinCache : public std::array<MapSquareData, NODE_CACHE_SECTOR_SIZE> {};

	struct ExitOnlyCacheView {
		const NodeSpeedBinCache& data;
		uint32_t stride;
		uint32_t xOffset;
		uint32_t zOffset;
	};

	NodeLayer() = default;
	NodeLayer(NodeLayer&& nl) = default;
	NodeLayer& operator=(const NodeLayer& nl) = delete;
	NodeLayer& operator=(NodeLayer&& nl) = default;

	// Recoil's Init(layerNum) reads mapDims, moveDefHandler and the blocking
	// map through globals; here they are handed in. `md` is the layer's move
	// class (DefTable::moveDefs[layerNum]).
	void Init(unsigned int layerNum, const Map* map, const MoveDef* md, const GameRules* rules, const PathFinder* blocking);
	void Clear();

	bool InitialUpdate(UpdateThreadData& threadData);
	bool IncrementalUpdate(UpdateThreadData& threadData);
	// the part of it without structures and exit-only zones (tests: the same as without it)
	bool UpdateOpenBlock(UpdateThreadData& threadData);

	void ExecNodeNeighborCacheUpdates(const SRectangle& ur, UpdateThreadData& threadData);

	const INode* GetNode(unsigned int x, unsigned int z) const {
		int iz = (z / rootNodeSize) * xRootNodes;
		int ix = (x / rootNodeSize);
		int i = iz + ix;

		const INode* curNode = GetPoolNode(i);

		while (!curNode->IsLeaf()) {
			bool isRight = x >= curNode->xmid();
			bool isDown = z >= curNode->zmid();
			int offset = 1*(isRight) + 2*(isDown);
			int nextIndex = curNode->GetChildBaseIndex() + offset;
			curNode = GetPoolNode(nextIndex);
		}

		return curNode;
	}
	INode* GetNode(unsigned int x, unsigned int z) {
		const auto* cthis = this;
		return const_cast<INode*>(cthis->GetNode(x, z));
	}

	const INode* GetPoolNode(unsigned int i) const { return &poolNodes[i / POOL_CHUNK_SIZE][i % POOL_CHUNK_SIZE]; }
	      INode* GetPoolNode(unsigned int i)       { return &poolNodes[i / POOL_CHUNK_SIZE][i % POOL_CHUNK_SIZE]; }

	// Recoil keeps every free number in a stack (nodeIndcs: all POOL_TOTAL_SIZE
	// of them, pushed in descending order, so the first pops are 0, 1, 2, ...;
	// a freed number is pushed on top). Here the same stack is held as the
	// numbers freed since (popped first, last in first out) above the run of
	// never-used ones [nextNewIndex, POOL_TOTAL_SIZE), popped in ascending
	// order: the same numbers in the same order, in a few KB instead of 2 MB.
	unsigned int AllocPoolNode(const INode* parent, unsigned int nn,  unsigned int x1, unsigned int z1, unsigned int x2, unsigned int z2) {
		unsigned int idx = -1u;

		if (freedIndcs.empty()) {
			if (nextNewIndex >= POOL_TOTAL_SIZE)
				return idx;
			idx = nextNewIndex;
		} else {
			idx = freedIndcs.back();
		}

		if (poolNodes[idx / POOL_CHUNK_SIZE].empty())
			poolNodes[idx / POOL_CHUNK_SIZE].resize(POOL_CHUNK_SIZE);

		poolNodes[idx / POOL_CHUNK_SIZE][idx % POOL_CHUNK_SIZE].Init(parent, nn, x1, z1, x2, z2, idx);
		if (freedIndcs.empty()) {
			nextNewIndex++;
		} else {
			freedIndcs.pop_back();
		}

		if (int32_t(idx) >= maxNodesAlloced) { maxNodesAlloced = idx + 1; }

		return idx;
	}

	int GetMaxNodesAlloced() const { return maxNodesAlloced; }

	void FreePoolNode(unsigned int nodeIndex) {
		freedIndcs.push_back(nodeIndex);
		auto* curNode = GetPoolNode(nodeIndex);
		curNode->DeactivateNode();
	}

	void DecreaseOpenNodeCounter() { numOpenNodes -= (numOpenNodes > 0); }
	void DecreaseClosedNodeCounter() { numClosedNodes -= (numClosedNodes > 0); }

	void IncreaseOpenNodeCounter() { numOpenNodes++; }
	void IncreaseClosedNodeCounter() { numClosedNodes++; }

	unsigned int GetNumOpenNodes() const { return numOpenNodes; }
	unsigned int GetNumClosedNodes() const { return numClosedNodes; }

	const std::vector<SpeedBinType>& GetCurSpeedBins() const { return curSpeedBins; }
	const std::vector<SpeedModType>& GetCurSpeedMods() const { return curSpeedMods; }
	const NodeSpeedBinCache& GetNodeSpeedBinCache(int x, int z) const {
		return mapSquareStatusCache[GetSectorIndex(x, z)];
	}

	ExitOnlyCacheView GetExitOnlyCacheView(uint32_t x1, uint32_t z1) const {
		return {
			mapSquareStatusCache[GetSectorIndex(x1, z1)],
			NODE_CACHE_SECTOR_STRIDE,
			x1 % NODE_CACHE_SECTOR_STRIDE,
			z1 % NODE_CACHE_SECTOR_STRIDE
		};
	}

	void SetNumLeafNodes(unsigned int n) { numLeafNodes = n; }
	unsigned int GetNumLeafNodes() const { return numLeafNodes; }

	SpeedBinType GetSpeedModBin(float absSpeedMod, float relSpeedMod) const;

	void SetRootNodeCountAndDimensions(int numRoots, int xsize, int zside, int maxNodeSize) {
		numRootNodes = numRoots;
		xRootNodes = xsize;
		zRootNodes = zside;
		rootNodeSize = maxNodeSize;
	}

	int GetRootNodeCount() const { return numRootNodes; }

	int GetNodeCount() const { return int(nextNewIndex) - int(freedIndcs.size()); }

	int GetNodelayer() const { return layerNumber; }

	void GetNodesInArea(const SRectangle& areaToSearch, std::vector<INode*>& nodesFound);
	INode* GetNearestNodeInArea(const SRectangle& areaToSearch, int2 referencePoint, std::vector<INode*>& openNodes);
	INode* GetNodeThatEncasesPowerOfTwoArea(const SRectangle& areaToEncase);

	bool UseShortestPath() const { return useShortestPath; }

	// The layer's PathSpeedModInfo (Recoil keeps it in a system component,
	// read through GetMaxSpeedModForLayer(layerNum)). Written by NodeLayers.
	float GetMaxRelSpeedMod() const { return speedModInfo.max; }
	float GetAvgRelSpeedMod() const { return speedModInfo.mean; }
	void SetSpeedModInfo(const PathSpeedModInfo& info) { speedModInfo = info; }

	// Map size in squares (Recoil: mapDims.mapx / mapDims.mapy).
	int GetMapX() const { return int(xsize); }
	int GetMapZ() const { return int(zsize); }

	// Exit-only zones (Recoil: MoveDef::IsInExitOnly, the factory yard
	// status map). Nothing feeds it natively yet: every square is normal
	// unless a caller marks it here and then damages the area.
	void SetExitOnlySquare(int x, int z, bool exitOnly);
	// MoveDef::IsInExitOnly(xmid, zmid): any sampled footprint square (every
	// second one, as CMoveMath::RangeHasExitOnly) lies in an exit-only zone.
	bool IsInExitOnly(int xmid, int zmid) const;
	// Not in Recoil: whether any square of `r` (clamped to the layer) is
	// exit-only. False for every footprint inside `r` when it is false.
	bool AnyExitOnlyIn(const SRectangle& r) const;

	// Debugging aid, not in Recoil: one line per leaf,
	// "xmin zmin xmax zmax moveCost numNeighbours", sorted by (zmin, xmin).
	std::string DumpLeaves() const;

	// Recoil: 16 chunks of 32,768 nodes. Chunks of 4,096 (48 B a node) leave
	// at most 192 KB of a layer's last chunk unused instead of 1.5 MB; the
	// node numbers, and so the results, are the same.
	static constexpr unsigned int NUM_POOL_CHUNKS = 128;
	static constexpr unsigned int POOL_CHUNK_SIZE = POOL_TOTAL_SIZE / NUM_POOL_CHUNKS;

	void SetRootMask(uint32_t newMask) { rootMask = newMask; }
	uint32_t GetRootMask() const { return rootMask; }

	QTNode* GetRootNode(int x, int z) {
		int iz = (z / rootNodeSize) * xRootNodes;
		int ix = (x / rootNodeSize);
		int i = iz + ix;
		return GetPoolNode(i);
	}
	const QTNode* GetRootNode(int x, int z) const {
		return const_cast<NodeLayer*>(this)->GetRootNode(x, z);
	}

	// NOTE:
	//   we need a fixed range that does not become wider / narrower
	//   during terrain deformations (otherwise the bins would change
	//   across ALL nodes)
	static unsigned int NUM_SPEEDMOD_BINS;
	static float        MIN_SPEEDMOD_VALUE;
	static float        MAX_SPEEDMOD_VALUE;

private:
	bool Update(UpdateThreadData& threadData, bool isInitialUpdate);

	uint32_t GetSectorIndex(uint32_t x, uint32_t z) const {
		const uint32_t sectorsPerRow = xsize / NODE_CACHE_SECTOR_STRIDE;
		return (z / NODE_CACHE_SECTOR_STRIDE) * sectorsPerRow
		     + (x / NODE_CACHE_SECTOR_STRIDE);
	}

	std::vector<QTNode> poolNodes[NUM_POOL_CHUNKS];
	std::vector<unsigned int> freedIndcs;   // with nextNewIndex: Recoil's nodeIndcs (see AllocPoolNode)
	unsigned int nextNewIndex = 0;

	std::vector<INode*> selectedNodes;
	std::vector<INode*> openNodes;

	std::vector<SpeedModType> curSpeedMods;
	std::vector<SpeedBinType> curSpeedBins;

	std::vector<NodeSpeedBinCache> mapSquareStatusCache;

	unsigned int layerNumber = 0;
	unsigned int numLeafNodes = 0;
	unsigned int numOpenNodes = 0;
	unsigned int numClosedNodes = 0;

	int32_t maxNodesAlloced = 0;
	int32_t numRootNodes = 0;
	int32_t xRootNodes = 0;
	int32_t zRootNodes = 0;
	int32_t rootNodeSize = 0;
	uint32_t rootMask = 0;

	unsigned int xsize = 0;
	unsigned int zsize = 0;

	PathSpeedModInfo speedModInfo;
	bool useShortestPath = false;

	// native inputs (globals in Recoil)
	const Map* map = nullptr;
	const MoveDef* moveDef = nullptr;
	const GameRules* rules = nullptr;
	const PathFinder* blocking = nullptr;
	// The exit-only map, a byte a square (empty = none). Every layer gets the
	// same writes (NodeLayers::SetExitOnlySquare), so NodeLayers gives all its
	// layers one map; a layer on its own makes its own when first marked.
	std::shared_ptr<std::vector<uint8_t>> exitOnlySquares;
	bool HasExitOnlySquares() const { return exitOnlySquares && !exitOnlySquares->empty(); }

public:
	void ShareExitOnlySquares(const std::shared_ptr<std::vector<uint8_t>>& squares) { exitOnlySquares = squares; }
};

// ---------------------------------------------------------------------------
// The node-layer parts of PathManager plus PathSpeedModInfoSystem.
// One NodeLayer per move class; pathType = index into DefTable::moveDefs.
// ---------------------------------------------------------------------------
class NodeLayers {
public:
	// A quad a layer re-tesselated during Update(). Recoil calls
	// pathCache.MarkDeadPaths(rect, nodeLayer) at this point
	// (PathManager::UpdateNodeLayer); the caller does that with these.
	struct UpdatedRect {
		int layerNum;
		SRectangle rect;
	};

	// PathManager::Load -> InitStatic, InitNodeLayersThreaded (InitRootSize,
	// InitNodeLayer per layer), PathSpeedModInfoSystem::Init.
	void Init(const Map* map, const DefTable* defs, const GameRules* rules, const PathFinder* blocking);

	// PathManager::TerrainChange / MapChanged: queue the 16x16 damage quads
	// the rectangle touches (inclusive bounds, in squares) for every layer.
	void TerrainChange(int x1, int z1, int x2, int z2);
	void MapChanged(int x1, int z1, int x2, int z2);

	// PathManager::Update, node-layer part: rate-limited re-tesselation of
	// queued damage quads, then PathSpeedModInfoSystem::Update. `frame` is
	// gs->frameNum of the frame being simulated.
	void Update(int frame);

	// Quads re-tesselated by the last Update() call, in processing order.
	// Threads for Update (null: none). A layer's blocks read the map and write
	// the layer only; layers are shared out, each done in its queue's order.
	void SetWorkers(WorkerPool* pool) { workers = pool; }
	const std::vector<UpdatedRect>& GetUpdatedRects() const { return updatedRects; }

	NodeLayer& GetLayer(int pathType) { return nodeLayers[pathType]; }
	const NodeLayer& GetLayer(int pathType) const { return nodeLayers[pathType]; }
	int GetNumLayers() const { return int(nodeLayers.size()); }

	// Utils/PathSpeedModInfoSystemUtils.h
	float GetMaxSpeedModForLayer(int layerNum) const { return relSpeedModinfos[layerNum].max; }
	void RequestMaxSpeedModRefreshForLayer(int layerNum);

	// True while damage quads are still queued for any layer.
	bool HasPendingUpdates() const;
	// PathManager::GetNumQueuedUpdates, summed over the layers.
	int GetNumQueuedUpdates() const;
	// The same for one layer (the queue of that move class).
	int GetNumQueuedUpdates(int layerNum) const {
		return (layerNum >= 0 && size_t(layerNum) < mapChangeTrackers.size()) ? int(mapChangeTrackers[size_t(layerNum)].damageQueue.size()) : 0;
	}
	// The damage queues, per layer in queue order, for the state hash.
	template<typename Sink> void HashQueuedUpdates(Sink&& sink) const {
		for (const MapChangeTrack& ct : mapChangeTrackers) {
			sink.U32(std::uint32_t(ct.damageQueue.size()));
			for (const int quad : ct.damageQueue) sink.I32(quad);
		}
	}

	// PathManager::PostFinalizeRefresh (Game.cpp calls it once after the
	// game finished loading): drains every queued damage quad at once and
	// rescans the speed-mod info. Use it after the start features and
	// structures were put on the blocking map.
	void PostFinalizeRefresh();

	// False when Init refused the map: Recoil needs the map tiled by square
	// roots of at least QTPFS_BAD_ROOT_NODE_SIZE (32) squares; with other
	// sizes its root nodes hang over the map edge. No layers exist then.
	bool Valid() const { return !nodeLayers.empty(); }

	// modInfo.pfUpdateRateScale (modrules system.pfUpdateRateScale; engine
	// default and BAR value 1).

	// Marks a square of the exit-only (factory yard) map for every layer.
	// Follow with TerrainChange over the squares so the layers pick it up.
	void SetExitOnlySquare(int x, int z, bool exitOnly);

	int GetRootSize() const { return rootSize; }

private:
	struct MapChangeTrack {
		std::vector<bool> damageMap;
		std::deque<int> damageQueue;
	};
	struct NodeLayerSpeedInfoSweep {
		int updateMaxNodes = 0;
		float updateCurMaxSpeed = 0.f;
		float updateCurSumSpeed = 0.f;
		float updateNumLeafNodes = 0.f;
		int layerNum = -1;
		bool updateInProgress = false;
	};

	void InitRootSize(const SRectangle& r);
	void InitNodeLayer(unsigned int layerNum, const SRectangle& r);
	void UpdateNodeLayer(unsigned int layerNum, const SRectangle& r, int currentThread, std::vector<UpdatedRect>& updated);
	void ScanForPathSpeedModInfo(int frameModulus);
	void ScanWholeMap();
	void PathSpeedModInfoSystemInit();
	void PathSpeedModInfoSystemUpdate();

	const Map* map = nullptr;
	const DefTable* defs = nullptr;
	const GameRules* rules = nullptr;
	const PathFinder* blocking = nullptr;

	std::vector<NodeLayer> nodeLayers;
	std::vector<MapChangeTrack> mapChangeTrackers;
	std::vector<int> nodeLayerUpdatePriorityOrder;
	std::vector<UpdatedRect> updatedRects;
	std::vector<std::vector<UpdatedRect>> layerUpdatedRects;      // (per layer, put together in their order afterwards)
	std::vector<UpdateThreadData> updateThreadData;               // per worker
	WorkerPool* workers = nullptr;

	std::shared_ptr<std::vector<uint8_t>> exitOnlySquares;   // the layers' shared exit-only map

	int rootSize = 0;
	int damageMapWidth = 0;           // nodeLayersMapDamageTrack.width
	int damageMapHeight = 0;
	int frameNum = 0;                 // gs->frameNum
	float pfUpdateRateScale = 1.0f;
	bool speedModSystemActive = false;

	// PathSpeedModInfoSystemComponent
	std::vector<PathSpeedModInfo> relSpeedModinfos;
	std::vector<NodeLayerSpeedInfoSweep> speedInfoSweeps;
	int refreshTimeInFrames = 0;
	int startRefreshOnFrame = 0;
	int refeshDelayInFrames = 0;
	int speedInfoState = 0;
};

}  // namespace qtpfs
}  // namespace barsim
