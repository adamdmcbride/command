// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// HAPFS part 4 (lane M, R-0277): Recoil's IPath.h and PathCache.h/.cpp. A
// found path (waypoints and squares), the search results, and the cache of
// recent paths per (start block, goal block, goal radius, path type). The
// frame number is passed in (Recoil reads gs->frameNum). Nothing in the sim
// reads this header yet.
#pragma once

#include <cstdint>
#include <deque>
#include <unordered_map>
#include <vector>

#include "barsim/hapfs_constants.h"

namespace barsim::hapfs {

namespace IPath {
	// note: ordered from best to worst
	enum SearchResult {
		Ok,
		CantGetCloser,
		GoalOutOfRange,
		Error,
		Unitialized
	};

	using path_list_type = std::vector<Vec3>;
	using square_list_type = std::vector<Int2>;

	struct Path {
		path_list_type path;
		square_list_type squares;
		Vec3 desiredGoal;   // requested goal-position
		Vec3 pathGoal;      // generated goal-position
		float goalRadius = -1.0f;
		float pathCost = -1.0f;
	};
}

inline bool operator==(const Int2& a, const Int2& b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(const Int2& a, const Int2& b) { return !(a == b); }

class PathCache {
public:
	PathCache(int blocksX, int blocksZ);

	struct CacheItem {
		IPath::SearchResult result = IPath::Error;
		IPath::Path path;
		Int2 strtBlock{-1, -1};
		Int2 goalBlock{-1, -1};
		float goalRadius = -1.0f;
		int pathType = -1;
	};

	// drops the paths whose time is up
	void Update(int frameNum);
	// true on a hash collision (the path is not stored then)
	bool AddPath(const IPath::Path* path, IPath::SearchResult result, Int2 strtBlock, Int2 goalBlock,
	             float goalRadius, int pathType, int frameNum);
	const CacheItem& GetCachedPath(Int2 strtBlock, Int2 goalBlock, float goalRadius, int pathType);

	uint32_t NumCacheHits() const { return numCacheHits; }
	uint32_t NumCacheMisses() const { return numCacheMisses; }
	uint32_t NumHashCollisions() const { return numHashCollisions; }
	size_t Size() const { return cachedPaths.size(); }

private:
	void RemoveFrontQueItem();
	uint64_t GetHash(Int2 strtBlk, Int2 goalBlk, uint32_t goalRadius, int32_t pathType) const;
	bool HashCollision(const CacheItem& ci, Int2 strtBlk, Int2 goalBlk, float goalRadius, int pathType) const;

	struct CacheQueItem {
		int32_t timeout;
		uint64_t hash;
	};

	// returned on any cache-miss
	CacheItem dummyCacheItem;

	std::deque<CacheQueItem> cacheQue;
	std::unordered_map<uint64_t, CacheItem> cachedPaths;   // ints are sync-safe keys

	uint32_t numBlocksX;
	uint32_t numBlocksZ;
	uint64_t numBlocks;
	uint64_t maxCacheSize = 0;

	uint32_t numCacheHits = 0;
	uint32_t numCacheMisses = 0;
	uint32_t numHashCollisions = 0;
};

}  // namespace barsim::hapfs
