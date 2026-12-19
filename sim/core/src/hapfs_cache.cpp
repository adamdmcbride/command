// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// HAPFS part 4 (lane M, R-0277): Recoil's PathCache.cpp (USE_NONCOLLIDABLE_HASH).
#include "barsim/hapfs_path.h"

#include <algorithm>

namespace barsim::hapfs {

namespace {

constexpr size_t MAX_CACHE_QUEUE_SIZE = 200;
constexpr int MAX_PATH_LIFETIME_SECS = 6;

}  // namespace

PathCache::PathCache(int blocksX, int blocksZ)
	: numBlocksX(uint32_t(blocksX))
	, numBlocksZ(uint32_t(blocksZ))
	, numBlocks(uint64_t(numBlocksX * numBlocksZ)) {
	cachedPaths.reserve(4096);
}

bool PathCache::AddPath(const IPath::Path* path, IPath::SearchResult result, Int2 strtBlock, Int2 goalBlock,
                        float goalRadius, int pathType, int frameNum) {
	if (cacheQue.size() > MAX_CACHE_QUEUE_SIZE) RemoveFrontQueItem();

	const uint64_t hash = GetHash(strtBlock, goalBlock, uint32_t(goalRadius), pathType);
	const uint32_t cols = numHashCollisions;
	const auto iter = cachedPaths.find(hash);

	// register any hash collisions
	if (iter != cachedPaths.end())
		return ((numHashCollisions += uint32_t(HashCollision(iter->second, strtBlock, goalBlock, goalRadius, pathType))) != cols);

	cachedPaths[hash] = CacheItem{result, *path, strtBlock, goalBlock, goalRadius, pathType};

	const int lifeTime = (result == IPath::Ok) ? GAME_SPEED * MAX_PATH_LIFETIME_SECS : GAME_SPEED * (MAX_PATH_LIFETIME_SECS / 2);
	cacheQue.push_back({frameNum + lifeTime, hash});
	maxCacheSize = std::max<uint64_t>(maxCacheSize, cacheQue.size());

	return false;
}

const PathCache::CacheItem& PathCache::GetCachedPath(Int2 strtBlock, Int2 goalBlock, float goalRadius, int pathType) {
	const uint64_t hash = GetHash(strtBlock, goalBlock, uint32_t(goalRadius), pathType);

	const auto iter = cachedPaths.find(hash);
	if (iter != cachedPaths.end() && iter->second.strtBlock == strtBlock && iter->second.goalBlock == goalBlock &&
	    iter->second.pathType == pathType) {
		++numCacheHits;
		return iter->second;
	}

	++numCacheMisses;
	return dummyCacheItem;
}

void PathCache::Update(int frameNum) {
	while (!cacheQue.empty() && (cacheQue.front().timeout) < frameNum) RemoveFrontQueItem();
}

void PathCache::RemoveFrontQueItem() {
	const auto it = cachedPaths.find(cacheQue.front().hash);
	if (it != cachedPaths.end()) cachedPaths.erase(it);
	cacheQue.pop_front();
}

uint64_t PathCache::GetHash(Int2 strtBlk, Int2 goalBlk, uint32_t goalRadius, int32_t pathType) const {
	const uint64_t N = numBlocks;
	const uint32_t NX = numBlocksX;
	// map into linear space, cannot collide unless given non-integer radii
	const uint64_t index =
		uint64_t(uint32_t(strtBlk.y) * NX + uint32_t(strtBlk.x)) +
		uint64_t(uint32_t(goalBlk.y) * NX + uint32_t(goalBlk.x)) * N;
	const uint64_t offset =
		uint64_t(int64_t(pathType)) * N * N +
		uint64_t(std::max<uint32_t>(1, goalRadius)) * N * N * N;
	return (index + offset);
}

bool PathCache::HashCollision(const CacheItem& ci, Int2 strtBlk, Int2 goalBlk, float goalRadius, int pathType) const {
	bool hashColl = false;
	hashColl |= (ci.strtBlock != strtBlk || ci.goalBlock != goalBlk);
	hashColl |= (ci.pathType != pathType || ci.goalRadius != goalRadius);
	return hashColl;
}

}  // namespace barsim::hapfs
