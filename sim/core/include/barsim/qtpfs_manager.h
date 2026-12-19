// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// QTPFS path manager: owns every path and every queued search, decides when a
// search runs and when its result reaches the unit, shares routes between
// units with the same start and goal quads, and re-queues routes the map
// changed under. A function by function port of Recoil's Sim/Path/QTPFS
// PathManager.cpp (everything from Update on), PathCache.cpp,
// Utils/SyncUpdatedPathsSystemUtils.h and the three systems
// SyncUpdatedPaths, RemoveDeadPaths and RequeuePaths, with the components of
// Components/*.h. Names are Recoil's.
//
// Recoil keeps all of this in an entt registry (entt 3.10.3). Which path heads
// a share chain, the order searches run in and the ids paths get all follow
// from entt's storage order, so the pieces of entt that decide those are
// reproduced here (Registry below): packed pools with swap-and-pop removal,
// views that walk a pool back to front, the owning group
// group<PathSearch, ProcessPath>, and entity ids recycled last-freed-first
// with a version in the upper bits. A path's id is its entity, as in Recoil.
//
// Not here: threads (searches run one after another, in the order Recoil
// indexes them), unsynced and externally managed (Lua) paths (use
// qtpfs::ExecuteImmediate for those), path traces, timers.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/group_path.h"
#include "barsim/qtpfs_nodes.h"
#include "barsim/qtpfs_search.h"

namespace barsim {

class WorkerPool;
namespace qtpfs {

// QTPFS::entity (Registry.h): 20 bits of index, version above.
typedef std::int32_t entity;

// What PathManager reads from the object that owns a path
// (object->pos, object->team, object->objectUsable).
struct OwnerInfo {
	Vec3 pos;
	int team = 0;
	bool objectUsable = true;
};

// Filled in by the simulation; the manager never sees a unit.
class PathOwnerSource {
public:
	virtual ~PathOwnerSource() = default;
	// False when the object no longer exists (treated as not usable).
	virtual bool GetOwnerInfo(int ownerId, OwnerInfo& out) const = 0;
	// Around a raw (straight line) search made for this owner. Recoil hands
	// the owner to DoRawSearch as the collider so it does not block itself;
	// the native blocking map has no collider, so a simulation whose units
	// can stand on that map takes the owner off it for the duration.
	// Do they (for this owner)? Such a search takes one thread.
	virtual bool OwnerRawSearchChangesMap(int ownerId) const { (void)ownerId; return true; }
	virtual void BeginOwnerRawSearch(int ownerId) { (void)ownerId; }
	virtual void EndOwnerRawSearch(int ownerId) { (void)ownerId; }
};

// ---------------------------------------------------------------------------
// The parts of entt::basic_registry<QTPFS::entity> the path manager's
// results depend on.
// ---------------------------------------------------------------------------
class Registry {
public:
	enum Component {
		C_IPath = 0,
		C_SearchModeIPath,
		C_PathSearch,
		C_ProcessPath,
		C_PathIsTemp,
		C_PathIsDirty,
		C_PathIsToBeUpdated,
		C_PathUpdatedCounterIncrease,
		C_PathSearchRef,
		C_PathRequeueSearch,
		C_PathDelayedDelete,
		C_SharedPathChain,
		C_PartialSharedPathChain,
		NUM_COMPONENTS
	};

	static constexpr entity ENTITY_MASK = 0xFFFFF;
	static constexpr entity VERSION_MASK = 0x7;
	static constexpr int ENTITY_SHIFT = 20;

	// entt::basic_sparse_set with the swap_and_pop deletion policy: a packed
	// array of entities in insertion order; erasing moves the last one into
	// the hole.
	struct Pool {
		std::vector<entity> packed;
		std::vector<std::int32_t> sparse;   // entity index -> position in packed, -1 = none

		bool contains(entity e) const;
		size_t index(entity e) const { return size_t(sparse[size_t(e & ENTITY_MASK)]); }
		size_t size() const { return packed.size(); }
		void emplace(entity e);
		void erase(entity e);
		void swap_elements(entity lhs, entity rhs);
	};

	void clear();

	entity create();
	void destroy(entity e);
	bool valid(entity e) const;
	size_t alive() const;

	bool all_of(entity e, Component c) const { return pools[c].contains(e); }
	// registry.emplace<T>: the entity must not have the component yet.
	void emplace(entity e, Component c);
	// registry.remove<T>: no-op when the entity does not have it.
	void remove(entity e, Component c);
	void emplace_or_replace(entity e, Component c) { if (!all_of(e, c)) emplace(e, c); }

	const Pool& pool(Component c) const { return pools[c]; }
	// group<PathSearch, ProcessPath>().size(): the first groupLength entries
	// of the PathSearch pool, in the pool's order.
	size_t group_size() const { return groupLength; }

	const std::vector<entity>& entities_raw() const { return entities; }
	entity free_list_raw() const { return freeList; }

private:
	void maybe_valid_if(entity e);
	void discard_if(entity e);

	std::vector<entity> entities;
	entity freeList = ENTITY_MASK;   // index of the last destroyed entity; ENTITY_MASK = none
	Pool pools[NUM_COMPONENTS];
	size_t groupLength = 0;
};

// ---------------------------------------------------------------------------
// PathCache.h
// ---------------------------------------------------------------------------
struct PathCache {
	struct DirtyPathDetail {
		entity pathEntity;
		int autoRepathTrigger;
		int nodesAreCleanFromNodeId;
		bool clearSharing;
		bool clearPath;
	};

	void Init(int pathTypes) {
		dirtyPaths.clear();
		dirtyPaths.resize(size_t(pathTypes));
	}

	std::vector< std::vector<DirtyPathDetail> > dirtyPaths;
};

// ---------------------------------------------------------------------------
// PathManager.h
// ---------------------------------------------------------------------------
class PathManager {
public:
	// PathManager::PathManager + Load, without the node layers (those are
	// `layers`, built by the caller). Everything passed in must outlive the
	// manager. `owners` may be nullptr when no path will have an owner.
	void Init(
		NodeLayers* layers,
		const Map* map,
		const DefTable* defs,
		const GameRules* rules,
		const PathFinder* blocking,
		PathOwnerSource* owners
	);
	// Threads for the queued searches (null: none).
	void SetWorkers(WorkerPool* pool) { workers = pool; }
	bool IsFinalized() const { return isFinalized; }
	// Paths for groups (group_path.h), not Recoil's; off by default.
	void SetGroupPaths(bool on);
	const GroupPaths* GetGroupPaths() const { return groupPaths.get(); }
	// What the group paths add to the state (0: off).
	std::uint64_t GroupPathDigest() const;

	// gs->frameNum for calls made outside Update (DeletePath reads it).
	void SetFrameNum(int frame) { frameNum = frame; }

	// PathManager::Update. `frame` is gs->frameNum of the frame being
	// simulated; Recoil calls this once per frame after the units' update.
	// Also runs NodeLayers::Update(frame).
	void Update(int frame);

	bool PathUpdated(unsigned int pathID);
	void ClearPathUpdated(unsigned int pathID);

	void DeletePath(unsigned int pathID, bool force = false);
	void DeletePathEntity(entity pathEntity);

	// `object` may be nullptr (a synced request nobody owns: no raw check, no
	// sharing). Unsynced and immediate requests are not served here; use
	// qtpfs::ExecuteImmediate. Returns the path id, 0 when refused.
	unsigned int RequestPath(
		const PathOwner* object,
		int pathType,
		Vec3 sourcePoint,
		Vec3 targetPoint,
		float radius,
		bool synced,
		bool immediateResult = false
	);

	Vec3 NextWayPoint(
		const PathOwner* owner,
		unsigned int pathID,
		unsigned int numRetries,
		Vec3 point,
		float radius,
		bool synced
	);

	bool CurrentWaypointIsUnreachable(unsigned int pathID);
	bool NextWayPointIsUnreachable(unsigned int pathID);

	void GetPathWayPoints(unsigned int pathID, std::vector<Vec3>& points, std::vector<int>& starts) const;

	// x = updateDirtyPathRate, y = updateDirtyPathRemainder
	int2 GetNumQueuedUpdates() const;

	void RemovePathFromShared(entity e);
	void RemovePathFromPartialShared(entity e);

	unsigned int RequeueSearch(IPath* oldPath, const bool allowRawSearch, const bool allowPartialSearch, const bool allowRepair);

	struct Markable { float minX, minZ, maxX, maxZ; entity path; };
	std::vector<std::vector<Markable>> markable;           // by path type (NoteMarkable)
	void NoteMarkable();
	// PathCache::MarkDeadPaths
	bool MarkDeadPaths(const SRectangle& r, const NodeLayer& nodeLayer);

	const SearchContext& GetSearchContext() const { return searchContext; }

	// The live path with this id, or nullptr (GetPath in PathManager.cpp).
	const IPath* FindPath(unsigned int pathID) const;
	bool PathIsTemp(unsigned int pathID) const;
	bool PathIsDirty(unsigned int pathID) const;
	bool PathIsDelayedDelete(unsigned int pathID) const;
	bool PathHasSearch(unsigned int pathID) const;
	size_t NumPaths() const { return registry.pool(Registry::C_IPath).size(); }
	size_t NumSearches() const { return registry.pool(Registry::C_PathSearch).size(); }

	// Feeds every piece of synced state to `sink` in a fixed order (for
	// Sim::StateHash).
	template<typename Sink> void HashState(Sink&& sink) const;

private:
	struct Chain {
		entity prev = entity(QTPFS_NULL_ENTITY);
		entity next = entity(QTPFS_NULL_ENTITY);
	};

	// registry.get<T>(entity) for the components that carry data
	IPath* GetPath(entity e);
	IPath* GetSearchPath(entity e);
	PathSearch* GetSearch(entity e);

	void DestroyPathEntity(entity pathEntity);
	void DestroyPathSearchEntity(entity pathSearchEntity);
	entity CreateEntity();

	// ecs_dll::DoubleLinkList
	void InsertChain(Registry::Component c, entity head, entity newLink);
	void RemoveChain(Registry::Component c, entity removeLink);
	std::vector<Chain>& ChainStore(Registry::Component c) {
		return (c == Registry::C_SharedPathChain) ? sharedChain : partialSharedChain;
	}

	void ThreadUpdate();

	bool InitializeSearch(entity searchEntity);
	void RemovePathSearch(entity pathEntity);

	void ReadyQueuedSearches();
	void ExecuteQueuedSearches();
	void QueueDeadPathSearches();

	unsigned int QueueSearch(
		const PathOwner* object,
		int pathType,
		const Vec3& sourcePoint,
		const Vec3& targetPoint,
		const float radius,
		const bool synced,
		const bool externalRequest,
		const bool allowRawSearch
	);

	void PlanGroupStraight();
	void PlanGroupPaths();
	bool ExecuteGroupRoute(size_t queued, int worker);
	bool ExecuteSearch(PathSearch* search, NodeLayer& nodeLayer, unsigned int pathType, bool immediateSearch, int worker = 0);

	// Utils/SyncUpdatedPathsSystemUtils.h
	void FinishPathSearch(PathSearch* search);

	// Systems/*.cpp, in the order PathManager::Load connects them
	void SyncUpdatedPathsSystemUpdate();
	void RemoveDeadPathsSystemUpdate();
	void RequeuePathsSystemUpdate();

	bool OwnerUsable(const PathOwner* owner) const;
public:
	// 615d257c1 (2026.09.03): InitializeSearch, not ExecuteSearch, drops a
	// search whose owner is unusable (Sim::SetEngineVersion sets it)
	bool ownerCheckAtInit = false;
	// 8eb1a8f50 (2026.11.06): requests from outside the path system (units)
	// go to a second registry and get its ids; RequestPathInternalSystem
	// queues their searches in the internal registry at the next Update
	bool twoRegistries = false;
private:
	// RequestPathInternalSystem::Update
	void RequestPathInternalSystemUpdate();
	// PathManager::ResolvePath for the paths native serves: the internal
	// entity a path id (external with twoRegistries) stands for, or null
	entity ResolveInternal(unsigned int pathID) const;
	bool IsPendingRequest(unsigned int pathID) const;

	NodeLayers* nodeLayers = nullptr;
	PathOwnerSource* owners = nullptr;
	SearchContext searchContext;

	Registry registry;
	// component data, indexed by entity index
	std::vector<std::unique_ptr<IPath>> paths;
	std::vector<std::unique_ptr<IPath>> searchPaths;       // SearchModeIPath
	std::vector<std::unique_ptr<PathSearch>> searches;
	std::vector<entity> pathSearchRef;                     // PathSearchRef
	std::vector<std::uint8_t> pathRequeueSearch;           // PathRequeueSearch
	std::vector<int> pathDelayedDelete;                    // PathDelayedDelete
	std::vector<Chain> sharedChain;                        // SharedPathChain
	std::vector<Chain> partialSharedChain;                 // PartialSharedPathChain

	PathCache pathCache;

	// One per worker: every search re-initialises it
	// (PathSearch::InitializeThread), so nothing carries over between them.
	std::vector<SearchThreadData> searchThreadData{1};
	WorkerPool* workers = nullptr;
	struct QueuedSearch { PathSearch* search; unsigned int pathType; };
	std::vector<QueuedSearch> queuedSearches, rawAlone;

	std::unique_ptr<GroupPaths> groupPaths;                // none: the option is off
	std::vector<GroupPaths::Request> groupRequests;        // scratch of a frame
	std::vector<std::uint8_t> groupStraight;
	std::vector<PathSearch*> groupSearches;
	std::vector<int> groupRequestOf;                       // a queued search's request, -1: not a group's
	std::vector<std::uint8_t> groupWaits;                  // by path: frames it has waited for a group's
	std::vector<GroupPaths::Scratch> groupScratch;         // per worker
	std::vector<std::vector<uint32_t>> groupNodes;
	std::vector<std::vector<float2>> groupEntered;

	typedef std::map<PathHashType, entity> SharedPathMap;
	SharedPathMap sharedPaths;
	SharedPathMap partialSharedPaths;

	entity systemEntity = entity(QTPFS_NULL_ENTITY);

	// 8eb1a8f50: externalRegistry. Its C_PathIsTemp pool stands for
	// PendingPathRequestDetails, its C_PathSearchRef pool for
	// InternalPathEntityId; the internal ExternalPathEntityId is externalOf.
	struct PendingRequest {
		PathOwner owner;
		bool haveOwner = false;
		int pathType = 0;
		Vec3 startPos, endPos;
		float radius = 0.0f;
		bool allowRawSearch = false;
	};
	Registry externalRegistry;
	std::vector<PendingRequest> pendingRequests;   // by external index
	std::vector<entity> internalOf;                // by external index
	std::vector<entity> externalOf;                // by internal index; null: none
	entity extReserveEntity = entity(QTPFS_NULL_ENTITY);
	entity CreateExternalEntity();

	unsigned int searchStateOffset = 0;
	unsigned int numPathRequests = 0;

	std::int32_t refreshDirtyPathRateFrame = QTPFS_LAST_FRAME;
	std::int32_t updateDirtyPathRate = 0;
	std::int32_t updateDirtyPathRemainder = 0;

	// RemoveDeadPathsComponent
	int removeDeadPathsRefreshRate = 15;
	int removeDeadPathsRefreshOffset = 1;

	int frameNum = 0;   // gs->frameNum
	bool isFinalized = false;
};

template<typename Sink>
void PathManager::HashState(Sink&& sink) const {
	auto path = [&](const IPath& p) {
		sink.Put(p.pathID, std::uint32_t(p.pathType),
		         p.nextPointIndex, p.repathAtPointIndex, p.numPathUpdates, p.firstNodeIdOfCleanPath);
		p.hash.Say(sink); p.virtualHash.Say(sink);
		sink.Put(p.radius);
		sink.Put(std::uint32_t(p.synced) | (std::uint32_t(p.haveFullPath) << 1) | (std::uint32_t(p.havePartialPath) << 2)
		    | (std::uint32_t(p.boundingBoxOverride) << 3) | (std::uint32_t(p.isRawPath) << 4) | (std::uint32_t(p.repathTriggered) << 5));
		sink.Put(std::uint32_t(p.points.size()));
		for (const Vec3& pt : p.points) sink.Put(pt);
		sink.Put(std::uint32_t(p.nodes.size()));
		for (const IPath::PathNodeData& n : p.nodes) {
			sink.Put(n.nodeId, n.nodeNumber, n.netPoint.x, n.netPoint.y,
			         std::uint32_t(n.pathPointIndex), std::uint32_t(n.xmin), std::uint32_t(n.zmin),
			         std::uint32_t(n.xmax), std::uint32_t(n.zmax), std::uint32_t(n.badNode));
		}
		sink.Put(p.boundingBoxMins, p.boundingBoxMaxs, p.goalPosition,
		         std::uint32_t(p.owner.id));
	};

	sink.Put(std::uint32_t(frameNum),
	         std::uint32_t(refreshDirtyPathRateFrame), std::uint32_t(updateDirtyPathRate), std::uint32_t(updateDirtyPathRemainder),
	         std::uint32_t(registry.free_list_raw()),
	         std::uint32_t(registry.entities_raw().size()));
	static_assert(sizeof(entity) == 4);
	sink.Ids(registry.entities_raw().data(), registry.entities_raw().size());
	sink.Put(std::uint32_t(registry.group_size()));
	for (int c = 0; c < Registry::NUM_COMPONENTS; ++c) {
		const Registry::Pool& pool = registry.pool(Registry::Component(c));
		sink.Put(std::uint32_t(pool.size()));
		for (entity e : pool.packed) {
			sink.Put(std::uint32_t(e));
			const size_t i = size_t(e & Registry::ENTITY_MASK);
			switch (c) {
				case Registry::C_IPath: path(*paths[i]); break;
				case Registry::C_PathSearch: {
					const PathSearch& s = *searches[i];
					sink.Put(s.GetID(), s.GetTeam(), std::uint32_t(s.GetPathType()));
					sink.Put(std::uint32_t(s.rawPathCheck) | (std::uint32_t(s.allowPartialSearch) << 1) | (std::uint32_t(s.tryPathRepair) << 2)
					    | (std::uint32_t(s.initialized) << 3) | (std::uint32_t(s.pathRequestWaiting) << 4));
					sink.Put(s.fullSharedPathHead, s.partSharedPathHead);
				} break;
				case Registry::C_PathSearchRef: sink.Put(std::uint32_t(pathSearchRef[i])); break;
				case Registry::C_PathRequeueSearch: sink.Put(pathRequeueSearch[i]); break;
				case Registry::C_PathDelayedDelete: sink.Put(std::uint32_t(pathDelayedDelete[i])); break;
				case Registry::C_SharedPathChain: sink.Put(std::uint32_t(sharedChain[i].prev)); sink.Put(std::uint32_t(sharedChain[i].next)); break;
				case Registry::C_PartialSharedPathChain: sink.Put(std::uint32_t(partialSharedChain[i].prev)); sink.Put(std::uint32_t(partialSharedChain[i].next)); break;
				default: break;
			}
		}
	}
	// search-mode copies of paths still being searched carry the pending result
	for (entity e : registry.pool(Registry::C_PathSearchRef).packed) {
		const size_t i = size_t(e & Registry::ENTITY_MASK);
		if (registry.all_of(e, Registry::C_SearchModeIPath) && searchPaths[i]) path(*searchPaths[i]);
	}
	sink.Count(sharedPaths.size());
	for (const auto& kv : sharedPaths) { kv.first.Say(sink); sink.Put(std::uint32_t(kv.second)); }
	sink.Count(partialSharedPaths.size());
	for (const auto& kv : partialSharedPaths) { kv.first.Say(sink); sink.Put(std::uint32_t(kv.second)); }
	if (twoRegistries) {
		// 8eb1a8f50: the external registry, its pending requests and links
		sink.Put(std::uint32_t(externalRegistry.free_list_raw()), std::uint32_t(externalRegistry.entities_raw().size()));
		sink.Ids(externalRegistry.entities_raw().data(), externalRegistry.entities_raw().size());
		const Registry::Pool& pending = externalRegistry.pool(Registry::C_PathIsTemp);
		sink.Put(std::uint32_t(pending.size()));
		for (entity e : pending.packed) {
			const PendingRequest& r = pendingRequests[size_t(e & Registry::ENTITY_MASK)];
			sink.Put(std::uint32_t(e), std::uint32_t(r.haveOwner ? r.owner.id : -1), std::uint32_t(r.pathType));
			sink.Put(r.startPos, r.endPos);
			sink.Put(r.radius);
			sink.Put(std::uint32_t(r.allowRawSearch));
		}
		const Registry::Pool& links = externalRegistry.pool(Registry::C_PathSearchRef);
		sink.Put(std::uint32_t(links.size()));
		for (entity e : links.packed) sink.Put(std::uint32_t(e), std::uint32_t(internalOf[size_t(e & Registry::ENTITY_MASK)]));
	}
}

}  // namespace qtpfs
}  // namespace barsim
