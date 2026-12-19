// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// QTPFS path search: bidirectional A* over the quad-tree leaves of a
// NodeLayer, path tracing, smoothing, shared / partial / repair paths and the
// raw (straight line) search. A function by function port of Recoil's
// Sim/Path/QTPFS PathSearch.{h,cpp}, Path.h, the search half of Node.h and
// PathThreads.h, plus MoveDef::DoRawSearch and the box test of
// CCollisionHandler that the search calls. Names are Recoil's; arithmetic and
// operation order are kept as written there because the waypoints must equal
// the engine's. The node layers live in qtpfs_nodes.{h,cpp}.
//
// Not here: threads, PathSearchTrace, drawing, logging and the entt registry.
// The caller (a later PathManager port) owns paths and searches; where Recoil
// looks something up in the registry the object is a parameter here.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <queue>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/qtpfs_nodes.h"

namespace barsim {

class Map;
class DefTable;
class PathFinder;
struct GameRules;
struct MoveDef;

namespace qtpfs {

// ---------------------------------------------------------------------------
// What the search reads through globals in Recoil.
//   map, defs, rules, blocking: mapDims / float3::maxxpos, moveDefHandler,
//     CMoveMath::GetPosSpeedMod and the ground blocking map (raw search).
//   qt*: modInfo.* (Sim/Misc/ModInfo.cpp). Defaults are the engine's, which
//     BAR does not override. modInfo.pfRawDistMult is not here: QTPFS never
//     reads it (only HAPFS does).
//   pfRawMoveSpeedThreshold: modInfo; BAR sets 0 (also the engine default).
//   mapMaxNodesSearched / mapRelativeMaxNodesSearched:
//     mapInfo->pfs.qtpfs_constants.maxNodesSearched / maxRelativeNodesSearched
//     as clamped by PathSearch::InitStatic (both default to 0).
// The search never reads gs->frameNum (only the disabled tracing does).
// ---------------------------------------------------------------------------
struct SearchContext {
	const Map* map = nullptr;
	const DefTable* defs = nullptr;         // moveDefs[pathType] is the layer's MoveDef
	const GameRules* rules = nullptr;
	const PathFinder* blocking = nullptr;   // native blocking map (raw search only)

	int qtMaxNodesSearched = 8192;
	float qtMaxNodesSearchedRelativeToMapOpenNodes = 0.25f;
	float qtRefreshPathMinDist = 512.0f;
	float pfRawMoveSpeedThreshold = 0.0f;

	int mapMaxNodesSearched = 0;                 // PathSearch::MAP_MAX_NODES_SEARCHED
	float mapRelativeMaxNodesSearched = 0.0f;    // PathSearch::MAP_RELATIVE_MAX_NODES_SEARCHED
};

// The object that requested a path (const CSolidObject* in Recoil). The
// search itself only tests whether there is one (node search limit, repath
// trigger index) and hands it to DoRawSearch as the collider, where the
// native blocking map has no use for it. PathManager additionally reads
// owner->team, owner->objectUsable and owner->pos; a manager port keeps those
// next to its units. id < 0 means "no owner".
struct PathOwner {
	int id = -1;
	int team = -1;
};

// PathSearch::fullSharedPathHead / partSharedPathHead are entt entities in
// Recoil; here they are path IDs chosen by the caller.
constexpr uint32_t QTPFS_NULL_ENTITY = 0xFFFFFFFFu;   // entt::null

// ---------------------------------------------------------------------------
// Path.h
// ---------------------------------------------------------------------------
struct IPath {
	struct PathNodeData {
		uint32_t nodeId = -1U;
		uint32_t nodeNumber = -1U;
		float2 netPoint;
		int pathPointIndex = -1;
		int xmin = 0;
		int zmin = 0;
		int xmax = 0;
		int zmax = 0;
		bool badNode = false;

		bool IsNodeBad() const { return badNode; }
		void SetNodeBad(bool state) { badNode = state; }

		int getWidth() const { return xmax - xmin; }

		static constexpr int NEIGHBOUR_LEFT = 0x0;
		static constexpr int NEIGHBOUR_RIGHT = 0x1;
		static constexpr int NEIGHBOUR_TOP = 0x0;
		static constexpr int NEIGHBOUR_BOTTOM = 0x2;
		static constexpr int NEIGHBOUR_NO_TOUCH = 0x0;
		static constexpr int NEIGHBOUR_LONGITUDE_TOUCH = 0x4;
		static constexpr int NEIGHBOUR_LATITUDE_TOUCH = 0x8;

		static constexpr int NEIGHBOUR_TOUCH = (NEIGHBOUR_LONGITUDE_TOUCH|NEIGHBOUR_LATITUDE_TOUCH);

		static int GetLongitudeNeighbourSide(int neighbourRelationStatus) {
			return (neighbourRelationStatus & NEIGHBOUR_RIGHT);
		}
		static int GetLatitudeNeighbourSide(int neighbourRelationStatus) {
			return (neighbourRelationStatus & NEIGHBOUR_BOTTOM) >> 1;
		}
		static int IsNeighbourCorner(int neighbourRelationStatus) {
			return (neighbourRelationStatus & NEIGHBOUR_TOUCH) == NEIGHBOUR_TOUCH;
		}
		static int IsNeighbourLatitude(int neighbourRelationStatus) {
			return (neighbourRelationStatus & NEIGHBOUR_TOUCH) == NEIGHBOUR_LATITUDE_TOUCH;
		}

		int GetNeighborRelationStatus(const PathNodeData& other) const {
			bool top = (zmin == other.zmax);
			bool bottom = (zmax == other.zmin);
			bool left = (xmin == other.xmax);
			bool right = (xmax == other.xmin);

			return (NEIGHBOUR_BOTTOM * bottom) + (NEIGHBOUR_RIGHT * right)
					+ (NEIGHBOUR_LONGITUDE_TOUCH * (left|right))
					+ (NEIGHBOUR_LATITUDE_TOUCH  * (top|bottom));
		}
	};

	void SetID(unsigned int pathID_) { pathID = pathID_; }
	unsigned int GetID() const { return pathID; }

	void SetNextPointIndex(unsigned int n) { nextPointIndex = n; }
	void SetNumPathUpdates(unsigned int n) { numPathUpdates = n; }
	unsigned int GetNextPointIndex() const { return nextPointIndex; }
	unsigned int GetNumPathUpdates() const { return numPathUpdates; }

	void SetHash(PathHashType hash_) { hash = hash_; }
	void SetVirtualHash(PathHashType virtualHash_) { virtualHash = virtualHash_; }
	void SetRadius(float radius_) { radius = radius_; }
	void SetSynced(bool synced_) { synced = synced_; }
	void SetHasFullPath(bool fullPath) { haveFullPath = fullPath; }
	void SetHasPartialPath(bool partialPath) { havePartialPath = partialPath; }
	void SetRepathTriggered(bool triggered) { repathTriggered = triggered; }
	bool IsRepathTriggered() const { return repathTriggered; }

	float GetRadius() const { return radius; }
	PathHashType GetHash() const { return hash; }
	PathHashType GetVirtualHash() const { return virtualHash; }
	bool IsSynced() const { return synced; }
	bool IsFullPath() const { return haveFullPath; }
	bool IsPartialPath() const { return havePartialPath; }

	void SetBoundingBox();
	void SetBoundingBox(Vec3 mins, Vec3 maxs) {
		boundingBoxMins = mins;
		boundingBoxMaxs = maxs;
		boundingBoxOverride = true;
	}
	bool IsBoundingBoxOverriden() const { return boundingBoxOverride; }

	const Vec3& GetBoundingBoxMins() const { return boundingBoxMins; }
	const Vec3& GetBoundingBoxMaxs() const { return boundingBoxMaxs; }

	void SetPoint(unsigned int i, const Vec3& p) { points[i < NumPoints() - 1 ? i : NumPoints() - 1] = p; }
	const Vec3& GetPoint(unsigned int i) const { return points[i < NumPoints() - 1 ? i : NumPoints() - 1]; }

	void RemovePoint(unsigned int index) {
		const unsigned int start = (index < NumPoints() - 1 ? index : NumPoints() - 1);
		points.erase(points.begin() + start);
		if (index < repathAtPointIndex) repathAtPointIndex--;
	}

	void SetNode(unsigned int i, uint32_t nodeId, uint32_t nodeNumber, float2&& netpoint, int pointIdx, bool isBad) {
		nodes[i].netPoint = netpoint;
		nodes[i].nodeNumber = nodeNumber;
		nodes[i].nodeId = nodeId;
		nodes[i].pathPointIndex = pointIdx;
		nodes[i].SetNodeBad(isBad);
	}

	const PathNodeData& GetNode(unsigned int i) const { return nodes[i]; }

	void RemoveNode(size_t index) {
		if (index >= nodes.size()) { return; }
		nodes.erase(nodes.begin() + std::ptrdiff_t(index));
	}

	void SetNodeBoundary(unsigned int i, int xmin, int zmin, int xmax, int zmax) {
		nodes[i].xmin = xmin;
		nodes[i].zmin = zmin;
		nodes[i].xmax = xmax;
		nodes[i].zmax = zmax;
	}
	// There are always (points - 1) valid path nodes.
	uint32_t GetGoodNodeCount() const { return uint32_t(points.size() - 1); }

	void SetSourcePoint(const Vec3& p) { points[                0] = p; }
	void SetTargetPoint(const Vec3& p) { points[points.size() - 1] = p; }
	const Vec3& GetSourcePoint() const { return points[                0]; }
	const Vec3& GetTargetPoint() const { return points[points.size() - 1]; }

	// id < 0 clears the owner (Recoil: SetOwner(nullptr)).
	void SetOwner(const PathOwner& o) { owner = o; }
	void ClearOwner() { owner = PathOwner{}; }
	// nullptr when the path has no owner, as in Recoil.
	const PathOwner* GetOwner() const { return (owner.id >= 0) ? &owner : nullptr; }

	unsigned int NumPoints() const { return (unsigned int)(points.size()); }
	void AllocPoints(unsigned int n) {
		points.clear();
		points.resize(n);
	}
	void CopyPoints(const IPath& p) {
		AllocPoints(p.NumPoints());
		for (unsigned int n = 0; n < p.NumPoints(); n++) {
			points[n] = p.GetPoint(n);
		}
	}
	void AllocNodes(unsigned int n) {
		nodes.clear();
		nodes.resize(n);
	}
	void CopyNodes(const IPath& p) {
		AllocNodes((unsigned int)p.nodes.size());
		for (unsigned int n = 0; n < p.nodes.size(); n++) {
			nodes[n] = p.GetNode(n);
		}
	}

	// Debugging aid in Recoil too: FNV-1a over the x/z bit patterns.
	uint32_t CalculateHash() const;

	void SetPathType(int newPathType) { pathType = newPathType; }
	int GetPathType() const { return pathType; }

	std::vector<PathNodeData>& GetNodeList() { return nodes; }
	const std::vector<PathNodeData>& GetNodeList() const { return nodes; }
	const std::vector<Vec3>& GetPoints() const { return points; }

	// Incomplete paths need to be rebuilt from time to time as the owner makes progress.
	unsigned int GetRepathTriggerIndex() const { return repathAtPointIndex; }
	void SetRepathTriggerIndex(unsigned int index) { repathAtPointIndex = index; }

	Vec3 GetGoalPosition() const { return goalPosition; }
	void SetGoalPosition(Vec3 point) { goalPosition = point; }

	unsigned int GetFirstNodeIdOfCleanPath() const { return firstNodeIdOfCleanPath; }
	void SetFirstNodeIdOfCleanPath(int nodeId) { firstNodeIdOfCleanPath = nodeId; }

	bool IsRawPath() const { return isRawPath; }
	void SetIsRawPath(bool enable) { isRawPath = enable; }

	// Members are private in Recoil; public here so a manager and the state
	// hash can reach them without friend declarations.
	unsigned int pathID = 0;
	int pathType = 0;                        // index into DefTable::moveDefs

	unsigned int nextPointIndex = 0;         // index of the next waypoint to be visited
	unsigned int repathAtPointIndex = 0;     // minimum index of the waypoint to trigger a repath
	unsigned int numPathUpdates = 0;         // number of times this path was invalidated
	unsigned int firstNodeIdOfCleanPath = 0;

	// Identifies the layer, target quad and source quad of a search so that
	// similar searches can be combined.
	PathHashType hash = BAD_HASH;
	// Like hash, but on virtual quads of QTPFS_PARTIAL_SHARE_PATH_MAX_SIZE;
	// used for partially shared path searches.
	PathHashType virtualHash = BAD_HASH;
	float radius = 0.f;

	bool synced = true;
	bool haveFullPath = true;
	bool havePartialPath = false;
	bool boundingBoxOverride = false;
	bool isRawPath = false;
	bool repathTriggered = false;

	std::vector<Vec3> points;
	std::vector<PathNodeData> nodes;

	// corners of the bounding-box containing all our points
	Vec3 boundingBoxMins;
	Vec3 boundingBoxMaxs;

	// Used for incomplete paths to allow repathing attempts to the real goal.
	Vec3 goalPosition;

	// object that requested this path (id < 0 if none)
	PathOwner owner;
};

// ---------------------------------------------------------------------------
// Node.h: SearchNode
// ---------------------------------------------------------------------------
struct SearchNode {
	SearchNode() {}
	SearchNode(int nodeId) : index(nodeId) {}

	// As in Recoil, copying does NOT carry the costs (reset to infinity), the
	// transition point or the step index.
	SearchNode(const SearchNode& other) { operator=(other); }
	SearchNode& operator=(const SearchNode& other) {
		fCost = QTPFS_POSITIVE_INFINITY;
		gCost = QTPFS_POSITIVE_INFINITY;
		hCost = QTPFS_POSITIVE_INFINITY;
		index = other.index;
		prevNode = other.prevNode;
		xmin = other.xmin;
		zmin = other.zmin;
		xmax = other.xmax;
		zmax = other.zmax;
		nodeNumber = other.nodeNumber;
		badNode = other.badNode;
		return *this;
	}

	void CopyGeneralNodeData(const SearchNode& other) {
		index = other.index;
		xmin = other.xmin;
		zmin = other.zmin;
		xmax = other.xmax;
		zmax = other.zmax;
		nodeNumber = other.nodeNumber;
	}

	float GetHeapPriority() const { return GetPathCost(NODE_PATH_COST_F); }

	bool operator <  (const SearchNode* n) const { return (fCost <  n->fCost); }
	bool operator >  (const SearchNode* n) const { return (fCost >  n->fCost); }
	bool operator == (const SearchNode* n) const { return (fCost == n->fCost); }
	bool operator <= (const SearchNode* n) const { return (fCost <= n->fCost); }
	bool operator >= (const SearchNode* n) const { return (fCost >= n->fCost); }

	void SetPathCosts(float g, float h) { fCost = g + h; gCost = g; hCost = h; }
	float GetPathCost(unsigned int type) const {
		return (type == NODE_PATH_COST_F) ? fCost : ((type == NODE_PATH_COST_G) ? gCost : hCost);
	}

	void SetPrevNode(SearchNode* n) { prevNode = n; }
	SearchNode* GetPrevNode() const { return prevNode; }

	unsigned int GetIndex() const { return index; }

	void SetNeighborEdgeTransitionPoint(const float2& point) { selectedNetpoint = point; }
	const float2& GetNeighborEdgeTransitionPoint() const { return selectedNetpoint; }

	uint32_t GetStepIndex() const { return stepIndex; }
	void SetStepIndex(uint32_t idx) { stepIndex = idx; }

	bool isNodeBad() const { return badNode; }
	void SetNodeBad(bool state) { badNode = state; }

	unsigned int index = 0;

	float fCost = QTPFS_POSITIVE_INFINITY;
	float gCost = QTPFS_POSITIVE_INFINITY;
	float hCost = QTPFS_POSITIVE_INFINITY;

	// points back to previous node in path
	SearchNode* prevNode = nullptr;

	float2 selectedNetpoint;

	uint32_t stepIndex = 0;

	int xmin = 0;
	int zmin = 0;
	int xmax = 0;
	int zmax = 0;

	unsigned int nodeNumber = -1u;
	bool badNode = false;
};

// ---------------------------------------------------------------------------
// PathThreads.h: SparseData, the open queue, SearchThreadData
// ---------------------------------------------------------------------------
// Sparse index (by pool node id) into a dense array of search nodes, with a
// generation counter so a new search does not have to clear the index.
// Recoil's dense store is a recoil::ChunkedArray<T, 1024>; the store here is
// the same idea (fixed chunks, so element addresses never move: SearchNodes
// point at each other through prevNode). Order of insertion, isSet() and the
// generation wrap are as in Recoil.
template<typename T>
struct SparseData {
	std::vector<uint32_t> sparseIndex;

	struct DenseStore {
		static constexpr size_t CHUNK_SIZE = 1024;
		std::vector<std::unique_ptr<T[]>> chunks;
		size_t count = 0;

		size_t size() const { return count; }
		void reset() { count = 0; }
		void reserve(size_t n) {
			while (chunks.size() * CHUNK_SIZE < n)
				chunks.emplace_back(new T[CHUNK_SIZE]);
		}
		T& operator[](size_t i) { return chunks[i / CHUNK_SIZE][i % CHUNK_SIZE]; }
		const T& operator[](size_t i) const { return chunks[i / CHUNK_SIZE][i % CHUNK_SIZE]; }
		void emplace_back(const T& data) {
			reserve(count + 1);
			T* slot = &(*this)[count];
			// construct in place from <data>, exactly like emplace_back(data)
			slot->~T();
			new (slot) T(data);
			count++;
		}
	};
	DenseStore denseData;

	uint32_t currentGeneration = 0;

	// std::bit_width(POOL_TOTAL_SIZE) - 1
	static constexpr uint32_t DENSE_BITS = 19;
	static constexpr uint32_t GEN_BITS   = (sizeof(uint32_t) * 8) - DENSE_BITS;
	static constexpr uint32_t DENSE_MASK = (1u << DENSE_BITS) - 1; // 0x0007FFFF
	static constexpr uint32_t GEN_SHIFT  = DENSE_BITS;

	static_assert((POOL_TOTAL_SIZE - 1) == DENSE_MASK);
	static_assert(DENSE_BITS + GEN_BITS == sizeof(uint32_t) * 8);

	void Reset(size_t sparseSize) {
		sparseIndex.assign(sparseSize, 0);
		denseData.reset();
	}

	void InitNewSearch() {
		currentGeneration = (currentGeneration + 1) % (1u << GEN_BITS);
		if (currentGeneration == 0) {
			// generation wrapped around, need to clear sparseIndex to avoid confusion with old generations
			Reset(POOL_TOTAL_SIZE);
			currentGeneration = 1; // start from 1 to avoid confusion with default-initialized values in sparseIndex
		} else
			denseData.reset();
	}

	uint32_t GetDenseIndex(size_t index) const { return sparseIndex[index] & DENSE_MASK; }

	void InsertAtIndex(T&& data, int index) {
		if ( !isSet(index) ) {
			denseData.emplace_back(data);
			sparseIndex[index] = uint32_t(denseData.size() - 1) | (currentGeneration << GEN_SHIFT);
		} else {
			denseData[GetDenseIndex(index)] = data;
		}
	}

	T& InsertINode(int nodeId) {
		InsertAtIndex(T(nodeId), nodeId);
		return operator[](nodeId);
	}

	T& InsertINodeIfNotPresent(int nodeId) {
		if ( !isSet(nodeId) )
			InsertAtIndex(T(nodeId), nodeId);
		return operator[](nodeId);
	}

	T& operator[](const size_t i) { return denseData[GetDenseIndex(i)]; }
	const T& operator[](const size_t i) const { return denseData[GetDenseIndex(i)]; }

	bool isSet(size_t i) const {
		uint32_t gen = sparseIndex[i] >> GEN_SHIFT;
		return (gen == currentGeneration);
	}
};

struct SearchQueueNode {
	SearchQueueNode(int index, float newPriorty)
		: heapPriority(newPriorty)
		, nodeIndex(index)
		{}

	float heapPriority;
	int nodeIndex;
};

/// Functor to define node priority: lowest priority first, ties broken by the
/// lower node index. A strict total order on (priority, index), so the pop
/// order does not depend on the heap implementation.
struct ShouldMoveTowardsBottomOfPriorityQueue {
	inline bool operator() (const SearchQueueNode& lhs, const SearchQueueNode& rhs) const {
		if (lhs.heapPriority != rhs.heapPriority)
			return (lhs.heapPriority > rhs.heapPriority);
		return (lhs.nodeIndex > rhs.nodeIndex);
	}
};

// The open list: a 4-ary heap of 64-bit keys, (priority << 32 | index), smallest on
// top. The priority's bits are mapped so that unsigned order is float order (-0 is
// +0), which makes key order the order above: the pops are the same as those of
// std::priority_queue with that functor, whatever the heap's shape (no NaN pushed;
// tests TestSearchQueueOrder). Fewer levels and no float compares: about 5 % fewer
// instructions in a burst of searches (CPU-2, P10).
struct SearchPriorityQueue {
	static uint64_t Key(float priority, int index) {
		uint32_t b; std::memcpy(&b, &priority, sizeof b);
		if ((b << 1) == 0) b = 0;  // -0 as +0
		b = (b & 0x80000000u) ? ~b : (b | 0x80000000u);
		return (uint64_t(b) << 32) | uint32_t(index);
	}
	static SearchQueueNode Node(uint64_t key) {
		uint32_t b = uint32_t(key >> 32);
		b = (b & 0x80000000u) ? (b & 0x7FFFFFFFu) : ~b;
		float priority; std::memcpy(&priority, &b, sizeof priority);
		return SearchQueueNode(int(uint32_t(key)), priority);
	}
	bool empty() const { return heap.empty(); }
	size_t size() const { return heap.size(); }
	void clear() { heap.clear(); }
	SearchQueueNode top() const { return Node(heap.front()); }
	void emplace(int index, float priority) {
		const uint64_t key = Key(priority, index);
		size_t i = heap.size();
		heap.push_back(key);
		uint64_t* h = heap.data();
		while (i > 0) {
			const size_t parent = (i - 1) >> 2;
			if (h[parent] <= key) break;
			h[i] = h[parent];
			i = parent;
		}
		h[i] = key;
	}
	void pop() {
		const uint64_t last = heap.back();
		heap.pop_back();
		const size_t n = heap.size();
		if (n == 0) return;
		uint64_t* h = heap.data();
		size_t i = 0;
		for (;;) {
			const size_t first = 4 * i + 1;
			if (first >= n) break;
			size_t best = first;
			const size_t end = (first + 4 < n) ? first + 4 : n;
			for (size_t c = first + 1; c < end; ++c)
				if (h[c] < h[best]) best = c;
			if (h[best] >= last) break;
			h[i] = h[best];
			i = best;
		}
		h[i] = last;
	}
private:
	std::vector<uint64_t> heap;
};

struct SearchThreadData {
	static constexpr int SEARCH_FORWARD = 0;
	static constexpr int SEARCH_BACKWARD = 1;
	static constexpr int SEARCH_DIRECTIONS = 2;

	SparseData<SearchNode> allSearchedNodes[SEARCH_DIRECTIONS];
	SearchPriorityQueue openNodes[SEARCH_DIRECTIONS];
	std::vector<INode*> tmpNodesStore;
	int threadId = 0;

	// Recoil: SearchThreadData(size_t nodeCount, int curThreadId); nodeCount is unused there too.
	SearchThreadData() {
		for (int i=0; i<SEARCH_DIRECTIONS; ++i) {
			allSearchedNodes[i].Reset(POOL_TOTAL_SIZE);
		}
	}

	void ResetQueue() { for (int i=0; i<SEARCH_DIRECTIONS; ++i) ResetQueue(i); }
	void ResetQueue(int i) { openNodes[i].clear(); }

	void Init(size_t sparseSize, size_t denseSize) {
		(void)sparseSize;
		constexpr size_t tmpNodeStoreInitialReserve = 128;

		for (int i=0; i<SEARCH_DIRECTIONS; ++i) {
			allSearchedNodes[i].InitNewSearch();
			allSearchedNodes[i].denseData.reserve(denseSize);
		}
		tmpNodesStore.reserve(tmpNodeStoreInitialReserve);
		ResetQueue();
	}
};

// ---------------------------------------------------------------------------
// MoveDef::DoRawSearch (Sim/MoveTypes/MoveDefHandler.cpp): walks the squares
// on the line from startPos to endPos from both ends and tests terrain speed
// and structure blocking for the footprint, then walks it once more forward
// for exit-only zones. `layer` supplies the move class and the exit-only
// status (MoveDef::IsInExitOnly). Recoil's `collider` and `thread` parameters
// are gone: the native blocking map holds structures and uncrushable features
// only, so there is nothing a collider would be excluded from.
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
);

// CCollisionHandler::IntersectBox for a box volume centred on the origin with
// half scales <ahs>: does the segment pi0 -> pi1 (in the box's space) touch
// it. The same routine the search uses; PathCache::MarkDeadPaths needs it too.
bool IntersectBoxSegment(const Vec3& ahs, const Vec3& pi0, const Vec3& pi1);

// ---------------------------------------------------------------------------
// PathSearch.h
// ---------------------------------------------------------------------------
struct PathSearch {
	void SetID(unsigned int n) { searchID = n; }
	void SetTeam(unsigned int n) { searchTeam = n; }
	unsigned int GetID() const { return searchID; }
	unsigned int GetTeam() const { return searchTeam; }

	PathSearch() {}
	PathSearch(unsigned int pathSearchType) { searchType = pathSearchType; }

	// Recoil: Initialize(layer, sourcePoint, targetPoint, owner). `owner` may
	// be nullptr. `ctx` must outlive the search.
	void Initialize(
		const SearchContext* ctx,
		NodeLayer* layer,
		const Vec3& sourcePoint,
		const Vec3& targetPoint,
		const PathOwner* owner
	);
	// pathToRepair: the path this search will finalize (may be nullptr).
	void InitializeThread(SearchThreadData* threadData, IPath* pathToRepair);
	void PreLoadNode(uint32_t dir, uint32_t nodeId, uint32_t prevNodeId, const float2& netPoint, uint32_t stepIndex);
	void LoadPartialPath(IPath* path);
	void LoadRepairPath(IPath* pathToRepair);
	bool Execute(unsigned int searchStateOffset = 0);
	// Not Recoil's (group_path.h): the result of the search given as the leaves it
	// crosses, source's to goal's, and where each is entered. After InitializeThread,
	// instead of Execute; Finalize as ever. False: not a route for this request.
	bool ExecuteRoute(const uint32_t* nodes, const float2* entered, size_t count);
	void Finalize(IPath* path);
	bool SharedFinalize(const IPath* srcPath, IPath* dstPath);

	PathHashType GetHash() const { return pathSearchHash; }
	PathHashType GetPartialSearchHash() const { return pathPartialSearchHash; }

	bool PathWasFound() const { return haveFullPath | havePartPath; }

	void SetPathType(int newPathType) { pathType = newPathType; }
	int GetPathType() const { return pathType; }

	void SetGoalDistance(float dist) { goalDistance = dist; }

	static std::uint32_t GenerateVirtualNodeNumber(const NodeLayer& nodeLayer, const INode* startNode, int nodeMaxSize, int x, int z, uint32_t* depth = nullptr);

private:
	struct DirectionalSearchData {
		// this relies on the queue ordering to pop nodes by increasing f-cost
		SearchPriorityQueue* openNodes = nullptr;

		SearchNode *srcSearchNode = nullptr, *tgtSearchNode = nullptr;
		Vec3 srcPoint, tgtPoint;
		SearchNode *minSearchNode = nullptr;
		SearchNode *repairPathRealSrcSearchNode = nullptr;
	};

	void ResetState(SearchNode* node, struct DirectionalSearchData& searchData, const Vec3& srcPoint);
	void UpdateNode(SearchNode* nextNode, SearchNode* prevNode, unsigned int netPointIdx);
	void LocalUpdateNode(SearchNode* nextNode, SearchNode* prevNode, float gCost, float hCost, const float2& netPoint);

	void InitSearchNodeData(SearchNode* curSearchNode, INode* curNode) const {
		curSearchNode->xmin = curNode->xmin();
		curSearchNode->xmax = curNode->xmax();
		curSearchNode->zmin = curNode->zmin();
		curSearchNode->zmax = curNode->zmax();
		curSearchNode->nodeNumber = curNode->GetNodeNumber();
	}

	void IterateNodes(unsigned int searchDir);
	void IterateNodeNeighbors(const INode* curNode, unsigned int searchDir);

	Vec3 FindNearestPointOnNodeToGoal(const SearchNode& node, const Vec3& goalPos) const;

	void TracePath(IPath* path);
	void SmoothPath(IPath* path);
	bool SmoothPathIter(IPath* path);
	void SmoothSharedPath(IPath* path);
	int SmoothPathPoints(const INode* nn0, const INode* nn1, const Vec3& p0, const Vec3& p1, const Vec3& p2, Vec3& result) const;

	void InitStartingSearchNodes();
	void UpdateHcostMult();
	void RemoveOutdatedOpenNodesFromQueue(int searchDir);
	bool IsNodeActive(const SearchNode& curSearchNode) const;

	bool ExecutePathSearch();
	bool ExecuteRawSearch();

	void SetNodeSearchLimit();

	// CollisionVolume box of a node: half scales <hs> and mid-point <rm>.
	void GetRectangleCollisionVolume(const SearchNode& snode, Vec3& hs, Vec3& rm) const;

	PathHashType GenerateHash(const INode* srcNode, const INode* tgtNode) const;
	PathHashType GenerateHash2(uint32_t p1, uint32_t p2) const;
	PathHashType GenerateVirtualHash(const INode* srcNode, const INode* tgtNode) const;

	// Part of ExecutePathSearch in Recoil (the reverseTrace lambda).
	void ReverseTrace(int dir);

protected:
	unsigned int searchID = 0;     // links us to the temp-path that this search will finalize
	unsigned int searchTeam = 0;   // which team queued this search

	unsigned int searchType = 0;   // indicates if Dijkstra (h==0) or A* (h!=0) search is employed
	unsigned int searchState = 0;  // unused, as in Recoil

private:
	const SearchContext* ctx = nullptr;
	SearchThreadData* searchThreadData = nullptr;

	// Identifies the layer, target quad and source quad for a search query so
	// that similar searches can be combined.
	PathHashType pathSearchHash;
	// See IPath::virtualHash.
	PathHashType pathPartialSearchHash;

	PathOwner pathOwnerData;
	const PathOwner* pathOwner = nullptr;   // &pathOwnerData or nullptr
	NodeLayer* nodeLayer = nullptr;
	int pathType = 0;

	SearchNode *curSearchNode = nullptr, *nextSearchNode = nullptr;

	DirectionalSearchData directionalSearchData[2];

	float2 netPoints[QTPFS_MAX_NETPOINTS_PER_NODE_EDGE];
	Vec3 goalPos;
	Vec3 searchLimitMins;
	Vec3 searchLimitMaxs;

	float gDists[QTPFS_MAX_NETPOINTS_PER_NODE_EDGE];
	float hDists[QTPFS_MAX_NETPOINTS_PER_NODE_EDGE];
	float gCosts[QTPFS_MAX_NETPOINTS_PER_NODE_EDGE];
	float hCosts[QTPFS_MAX_NETPOINTS_PER_NODE_EDGE];

	float hCostMult = 0.0f;
	float goalDistance = 0.f;
	float adjustedGoalDistance = 0.f;

	int fwdStepIndex = 0;
	int bwdStepIndex = 0;

	int nodeSearchLimit = 0;

	size_t fwdNodesSearched = 0;
	size_t bwdNodesSearched = 0;

	bool haveFullPath = false;
	bool havePartPath = false;
	bool badGoal = false;

public:
	bool rawPathCheck = false;
	bool groupRaw = false;               // (group_path.h: the straight line is looked up in the leaves)
	bool synced = false;
	bool pathRequestWaiting = false;
	bool doPartialSearch = false;
	bool tryPathRepair = false;
	bool rejectPartialSearch = false;
	bool allowPartialSearch = false;
	bool expectIncompletePartialSearch = false;
	bool searchEarlyDrop = false;
	bool initialized = false;
	bool partialReverseTrace = false;
	bool doPathRepair = false;

	bool fwdPathConnected = false;
	bool bwdPathConnected = false;
	bool useFwdPathOnly = false;
	uint32_t fullSharedPathHead = QTPFS_NULL_ENTITY;
	uint32_t partSharedPathHead = QTPFS_NULL_ENTITY;
};

// ---------------------------------------------------------------------------
// PathManager::RequestPath(object = nullptr, immediateResult = true):
// QueueSearch + ExecuteImmediateSearch (InitializeSearch, ExecuteSearch) for
// a path without an owner. `nodeLayer` is the layer of the move class
// (pathType = nodeLayer.GetNodelayer()). On return outPath holds the result;
// the return value is PathSearch::PathWasFound() (full or partial path).
// Recoil deletes the path when this is false; here outPath is then left with
// its two initial points and must not be used.
// `synced` only tags the path (IPath::IsSynced); it does not change the
// search.
// ---------------------------------------------------------------------------
bool ExecuteImmediate(
	const SearchContext& ctx,
	NodeLayer& nodeLayer,
	SearchThreadData& threadData,
	const Vec3& source,
	const Vec3& target,
	float radius,
	IPath& outPath,
	bool synced = true
);

}  // namespace qtpfs
}  // namespace barsim
