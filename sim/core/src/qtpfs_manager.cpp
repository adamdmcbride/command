// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// QTPFS path manager. Port of Recoil's Sim/Path/QTPFS/PathManager.cpp,
// PathCache.cpp, Utils/SyncUpdatedPathsSystemUtils.h, Systems/
// SyncUpdatedPathsSystem.cpp, RemoveDeadPathsSystem.cpp and
// RequeuePathsSystem.cpp. Each function names the Recoil function it follows;
// statement order is Recoil's. Asserts, logging, timers and path traces are
// left out. See qtpfs_manager.h for what is reproduced of entt.
#include "barsim/qtpfs_manager.h"
#include "barsim/worker_pool.h"

#include <algorithm>

#include "barsim/defs.h"
#include "barsim/map.h"

namespace barsim {
namespace qtpfs {

namespace {

constexpr entity NULL_ENTITY = entity(QTPFS_NULL_ENTITY);

inline size_t Idx(entity e) { return size_t(e & Registry::ENTITY_MASK); }

// float3::cClampInBounds: maxxpos = mapx * SQUARE_SIZE - 1
inline Vec3 cClampInBounds(Vec3 p, const Map& map) {
	p.x = std::clamp(p.x, 0.0f, map.MaxX());
	p.z = std::clamp(p.z, 0.0f, map.MaxZ());
	return p;
}

template<typename T>
inline void Grow(std::vector<T>& v, size_t index) {
	if (v.size() <= index) v.resize(index + 1);
}

}  // namespace

// ---------------------------------------------------------------------------
// Registry (entt 3.10.3: entity/registry.hpp, sparse_set.hpp, group.hpp)
// ---------------------------------------------------------------------------

// basic_sparse_set::contains: the stored entity must match, version included.
bool Registry::Pool::contains(entity e) const {
	const size_t i = Idx(e);
	if (e == NULL_ENTITY || i >= sparse.size() || sparse[i] < 0) return false;
	return packed[size_t(sparse[i])] == e;
}

// swap_and_pop policy: try_emplace appends
void Registry::Pool::emplace(entity e) {
	const size_t i = Idx(e);
	if (sparse.size() <= i) sparse.resize(i + 1, -1);
	sparse[i] = std::int32_t(packed.size());
	packed.push_back(e);
}

// basic_sparse_set::swap_and_pop
void Registry::Pool::erase(entity e) {
	const size_t i = Idx(e);
	const std::int32_t pos = sparse[i];
	const entity back = packed.back();
	sparse[Idx(back)] = pos;
	packed[size_t(pos)] = back;
	sparse[i] = -1;
	packed.pop_back();
}

// basic_sparse_set::swap_elements
void Registry::Pool::swap_elements(entity lhs, entity rhs) {
	const size_t li = Idx(lhs), ri = Idx(rhs);
	const std::int32_t from = sparse[li];
	const std::int32_t to = sparse[ri];
	packed[size_t(from)] = rhs;
	packed[size_t(to)] = lhs;
	sparse[li] = to;
	sparse[ri] = from;
}

void Registry::clear() {
	entities.clear();
	freeList = ENTITY_MASK;
	for (Pool& p : pools) { p.packed.clear(); p.sparse.clear(); }
	groupLength = 0;
}

// basic_registry::create: generate_identifier / recycle_identifier
entity Registry::create() {
	if (freeList == ENTITY_MASK) {
		const entity e = entity(entities.size());   // version 0
		entities.push_back(e);
		return e;
	}
	const entity curr = freeList;
	const entity stored = entities[size_t(curr)];
	freeList = stored & ENTITY_MASK;
	// combine(curr, stored): the index, plus the stored version cut to
	// version_mask (so versions run 0..6 and wrap; 7 is the tombstone)
	return (entities[size_t(curr)] = (curr & ENTITY_MASK) | (stored & (VERSION_MASK << ENTITY_SHIFT)));
}

bool Registry::valid(entity e) const {
	const size_t pos = Idx(e);
	return (pos < entities.size() && entities[pos] == e);
}

size_t Registry::alive() const {
	size_t sz = entities.size();
	for (entity curr = freeList; curr != ENTITY_MASK; --sz)
		curr = entities[size_t(curr)] & ENTITY_MASK;
	return sz;
}

// basic_registry::destroy(entity): every pool drops it, then release_entity
// with version + 1 (skipping the tombstone version)
void Registry::destroy(entity e) {
	for (int c = NUM_COMPONENTS; c > 0; --c)
		remove(e, Component(c - 1));

	const std::uint8_t version = std::uint8_t(std::uint8_t(e >> ENTITY_SHIFT) + 1u);
	const std::uint8_t vers = std::uint8_t(version + (version == std::uint8_t(VERSION_MASK)));
	entities[Idx(e)] = (freeList & ENTITY_MASK) | (entity(vers) << ENTITY_SHIFT);
	freeList = e & ENTITY_MASK;
}

void Registry::emplace(entity e, Component c) {
	pools[c].emplace(e);
	// on_construct listeners of the owning group
	if (c == C_PathSearch || c == C_ProcessPath)
		maybe_valid_if(e);
}

void Registry::remove(entity e, Component c) {
	if (!pools[c].contains(e))
		return;
	// on_destroy listeners of the owning group run before the element goes
	if (c == C_PathSearch || c == C_ProcessPath)
		discard_if(e);
	pools[c].erase(e);
}

// group_handler<exclude_t<>, get_t<>, PathSearch, ProcessPath>::maybe_valid_if
void Registry::maybe_valid_if(entity e) {
	Pool& p0 = pools[C_PathSearch];
	Pool& p1 = pools[C_ProcessPath];
	const bool is_valid = p0.contains(e) && p1.contains(e);

	if (is_valid && !(p0.index(e) < groupLength)) {
		const size_t pos = groupLength++;
		p0.swap_elements(p0.packed[pos], e);
		p1.swap_elements(p1.packed[pos], e);
	}
}

// group_handler::discard_if
void Registry::discard_if(entity e) {
	Pool& p0 = pools[C_PathSearch];
	Pool& p1 = pools[C_ProcessPath];
	if (p0.contains(e) && (p0.index(e) < groupLength)) {
		const size_t pos = --groupLength;
		p0.swap_elements(p0.packed[pos], e);
		p1.swap_elements(p1.packed[pos], e);
	}
}

// ---------------------------------------------------------------------------
// PathManager
// ---------------------------------------------------------------------------

// GetPath (PathManager.cpp); only the synced IPath variant exists here
IPath* PathManager::GetPath(entity e) {
	if (!registry.valid(e)) return nullptr;
	if (!registry.all_of(e, Registry::C_IPath)) return nullptr;
	return paths[Idx(e)].get();
}

const IPath* PathManager::FindPath(unsigned int pathID) const {
	const entity e = ResolveInternal(pathID);
	return (e == NULL_ENTITY) ? nullptr : const_cast<PathManager*>(this)->GetPath(e);
}

// PathManager::ResolvePath (8eb1a8f50): an external id stands for its internal twin
entity PathManager::ResolveInternal(unsigned int pathID) const {
	if (!twoRegistries) return entity(pathID);
	const entity ext = entity(pathID);
	if (!externalRegistry.valid(ext) || !externalRegistry.all_of(ext, Registry::C_PathSearchRef)) return NULL_ENTITY;
	const entity in = internalOf[Idx(ext)];
	return registry.valid(in) ? in : NULL_ENTITY;
}

// a PendingPathRequestDetails not yet moved to the internal registry
bool PathManager::IsPendingRequest(unsigned int pathID) const {
	const entity ext = entity(pathID);
	return twoRegistries && externalRegistry.valid(ext) && externalRegistry.all_of(ext, Registry::C_PathIsTemp);
}

entity PathManager::CreateExternalEntity() {
	const entity e = externalRegistry.create();
	Grow(pendingRequests, Idx(e)); Grow(internalOf, Idx(e));
	return e;
}

// GetSearchPath
IPath* PathManager::GetSearchPath(entity e) {
	if (!registry.valid(e)) return nullptr;
	if (!registry.all_of(e, Registry::C_SearchModeIPath)) return nullptr;
	return searchPaths[Idx(e)].get();
}

// GetSearch
PathSearch* PathManager::GetSearch(entity e) {
	if (!registry.valid(e)) return nullptr;
	if (!registry.all_of(e, Registry::C_PathSearch)) return nullptr;
	return searches[Idx(e)].get();
}

bool PathManager::PathIsTemp(unsigned int pathID) const {
	if (IsPendingRequest(pathID)) return true;
	const entity e = ResolveInternal(pathID);
	return registry.valid(e) && registry.all_of(e, Registry::C_PathIsTemp);
}
bool PathManager::PathIsDirty(unsigned int pathID) const {
	const entity e = ResolveInternal(pathID);
	return registry.valid(e) && registry.all_of(e, Registry::C_PathIsDirty);
}
bool PathManager::PathIsDelayedDelete(unsigned int pathID) const {
	const entity e = ResolveInternal(pathID);
	return registry.valid(e) && registry.all_of(e, Registry::C_PathDelayedDelete);
}
bool PathManager::PathHasSearch(unsigned int pathID) const {
	const entity e = ResolveInternal(pathID);
	return registry.valid(e) && registry.all_of(e, Registry::C_PathSearchRef);
}

entity PathManager::CreateEntity() {
	const entity e = registry.create();
	const size_t i = Idx(e);
	Grow(paths, i); Grow(searchPaths, i); Grow(searches, i);
	Grow(pathSearchRef, i); Grow(pathRequeueSearch, i); Grow(pathDelayedDelete, i);
	Grow(sharedChain, i); Grow(partialSharedChain, i);
	Grow(externalOf, i); externalOf[i] = NULL_ENTITY;   // (no ExternalPathEntityId yet)
	return e;
}

// Utils/DestroyEntityUtils.h
void PathManager::DestroyPathEntity(entity pathEntity) {
	registry.destroy(pathEntity);
	paths[Idx(pathEntity)].reset();
	searchPaths[Idx(pathEntity)].reset();
}

void PathManager::DestroyPathSearchEntity(entity pathSearchEntity) {
	registry.destroy(pathSearchEntity);
	searches[Idx(pathSearchEntity)].reset();
}

// ecs_dll::DoubleLinkList::InsertChain
void PathManager::InsertChain(Registry::Component c, entity head, entity newLink) {
	std::vector<Chain>& store = ChainStore(c);
	Chain& nextChain = store[Idx(head)];
	Chain& prevChain = store[Idx(nextChain.prev)];

	registry.emplace_or_replace(newLink, c);
	store[Idx(newLink)].prev = nextChain.prev;
	store[Idx(newLink)].next = prevChain.next;
	prevChain.next = newLink;
	nextChain.prev = newLink;
}

// ecs_dll::DoubleLinkList::RemoveChain
void PathManager::RemoveChain(Registry::Component c, entity removeLink) {
	std::vector<Chain>& store = ChainStore(c);
	Chain& curChain = store[Idx(removeLink)];

	Chain& nextChain = store[Idx(curChain.next)];
	Chain& prevChain = store[Idx(curChain.prev)];

	prevChain.next = curChain.next;
	nextChain.prev = curChain.prev;

	registry.remove(removeLink, c);
}

bool PathManager::OwnerUsable(const PathOwner* owner) const {
	if (owner == nullptr) return true;
	OwnerInfo info;
	if (owners == nullptr || !owners->GetOwnerInfo(owner->id, info)) return false;
	return info.objectUsable;
}

// QTPFS::PathManager::PathManager + Load
void PathManager::Init(
	NodeLayers* layers,
	const Map* map,
	const DefTable* defs,
	const GameRules* rules,
	const PathFinder* blocking,
	PathOwnerSource* ownerSource
) {
	nodeLayers = layers;
	owners = ownerSource;

	searchContext = SearchContext();
	searchContext.map = map;
	searchContext.defs = defs;
	searchContext.rules = rules;
	searchContext.blocking = blocking;

	registry.clear();
	paths.clear(); searchPaths.clear(); searches.clear();
	pathSearchRef.clear(); pathRequeueSearch.clear(); pathDelayedDelete.clear();
	sharedChain.clear(); partialSharedChain.clear();
	sharedPaths.clear();
	partialSharedPaths.clear();

	// reserve entity 0 so it can't be used picked up by a path by accident.
	externalRegistry.clear();
	pendingRequests.clear(); internalOf.clear(); externalOf.clear();
	extReserveEntity = CreateExternalEntity();
	systemEntity = CreateEntity();

	// NOTE: offset *must* start at a non-zero value
	searchStateOffset = NODE_STATE_OFFSET;
	numPathRequests = 0;

	refreshDirtyPathRateFrame = QTPFS_LAST_FRAME;
	updateDirtyPathRate = 0;
	updateDirtyPathRemainder = 0;

	removeDeadPathsRefreshRate = 15;
	removeDeadPathsRefreshOffset = 1;

	const int numMoveDefs = (layers != nullptr) ? layers->GetNumLayers() : 0;
	pathCache.Init(numMoveDefs);

	searchThreadData.clear();
	searchThreadData.resize(1);

	frameNum = 0;
	isFinalized = (layers != nullptr) && layers->Valid();
	if (groupPaths != nullptr) SetGroupPaths(true);
}

// ---------------------------------------------------------------------------
// Paths for groups (group_path.h): not Recoil's
// ---------------------------------------------------------------------------
void PathManager::SetGroupPaths(bool on) {
	groupPaths.reset();
	groupWaits.clear();
	if (!on) return;
	groupPaths = std::make_unique<GroupPaths>();
	if (nodeLayers != nullptr && searchContext.map != nullptr) groupPaths->Init(searchContext.map, nodeLayers);
}

std::uint64_t PathManager::GroupPathDigest() const {
	if (groupPaths == nullptr) return 0;
	std::uint64_t h = groupPaths->Digest();
	for (size_t i = 0; i < groupWaits.size(); ++i) {
		if (groupWaits[i] != 0) h = (h ^ ((std::uint64_t(i) << 8) | groupWaits[i])) * 0x9E3779B97F4A7C15ull;
	}
	return h;
}

// The straight lines of a group are looked up in the leaves.
void PathManager::PlanGroupStraight() {
	const Registry::Pool& pool = registry.pool(Registry::C_PathSearch);
	groupRequests.clear();
	groupSearches.clear();
	for (size_t i = registry.group_size(); i > 0; --i) {
		PathSearch* search = searches[Idx(pool.packed[i - 1])].get();
		if (!search->rawPathCheck) continue;
		const IPath* path = GetSearchPath(entity(search->GetID()));
		if (path == nullptr || path->GetOwner() == nullptr) continue;
		GroupPaths::Request r;
		r.layer = search->GetPathType();
		r.source = path->GetSourcePoint();
		r.goal = path->GetGoalPosition();
		groupRequests.push_back(r);
		groupSearches.push_back(search);
	}
	groupPaths->PlanStraight(groupRequests, groupStraight);
	for (size_t i = 0; i < groupSearches.size(); ++i) groupSearches[i]->groupRaw = (groupStraight[i] != 0);
}

// Which of the queued searches are a group's: those that follow a straight line
// that was not free. Repairs and what had to search again keep their own.
void PathManager::PlanGroupPaths() {
	groupRequests.clear();
	groupRequestOf.assign(queuedSearches.size(), -1);
	groupWaits.resize(paths.size(), 0);
	for (size_t i = 0; i < queuedSearches.size(); ++i) {
		const PathSearch& search = *queuedSearches[i].search;
		if (!search.allowPartialSearch || search.tryPathRepair) continue;
		const IPath* path = GetSearchPath(entity(search.GetID()));
		if (path == nullptr || path->GetOwner() == nullptr || !OwnerUsable(path->GetOwner())) continue;
		const size_t index = Idx(entity(search.GetID()));
		if (groupWaits[index] >= GroupPaths::LONGEST_WAIT) { groupWaits[index] = 0; queuedSearches[i].search->allowPartialSearch = false; continue; }
		groupRequestOf[i] = int(groupRequests.size());
		GroupPaths::Request r;
		r.layer = int(queuedSearches[i].pathType);
		r.source = path->GetSourcePoint();
		r.goal = path->GetGoalPosition();
		groupRequests.push_back(r);
	}
	groupPaths->Plan(frameNum, groupRequests, workers);
}

// True when the search is done with for this frame (its route is made, or it waits).
bool PathManager::ExecuteGroupRoute(size_t queued, int worker) {
	const int at = groupRequestOf[queued];
	if (at < 0) return false;
	const GroupPaths::Request& r = groupRequests[size_t(at)];
	PathSearch* search = queuedSearches[queued].search;
	std::uint8_t& waits = groupWaits[Idx(entity(search->GetID()))];
	if (r.answer != GroupPaths::Answer::Wait) waits = 0;
	if (r.answer == GroupPaths::Answer::Own) return false;
	if (r.answer == GroupPaths::Answer::Wait) {
		++waits;
		search->pathRequestWaiting = true;
		return true;
	}
	GroupPaths::Scratch& scratch = groupScratch[size_t(worker)];
	if (!groupPaths->Walk(r, scratch)) return false;
	std::vector<uint32_t>& nodes = groupNodes[size_t(worker)];
	std::vector<float2>& entered = groupEntered[size_t(worker)];
	nodes.clear();
	entered.clear();
	for (const GroupPaths::Scratch::Step& step : scratch.route) { nodes.push_back(step.node); entered.push_back(step.enter); }
	IPath* path = GetSearchPath(entity(search->GetID()));
	search->doPartialSearch = false;
	search->InitializeThread(&searchThreadData[size_t(worker)], path);
	if (!search->ExecuteRoute(nodes.data(), entered.data(), nodes.size())) return false;
	search->pathRequestWaiting = false;
	search->Finalize(path);
	return true;
}

// QTPFS::PathManager::Update
void PathManager::Update(int frame) {
	frameNum = frame;

	if (!IsFinalized())
		return;

	{
		// systemUtils.NotifyUpdate(): the systems' Update functions in the
		// order PathManager::Load connected them (SyncUpdatedPaths,
		// RemoveDeadPaths, PathSpeedModInfo, RequeuePaths).
		// PathSpeedModInfoSystem::Update is the first thing NodeLayers::Update
		// does below; it reads and writes node-layer data only and the path
		// systems read none of that, so running it after RequeuePaths instead
		// of before changes nothing.
		SyncUpdatedPathsSystemUpdate();
		RemoveDeadPathsSystemUpdate();
		RequeuePathsSystemUpdate();
		// 8eb1a8f50 (present in 2026.09.03): last of the systems
		if (twoRegistries) RequestPathInternalSystemUpdate();
	}
	{
		// PathSpeedModInfoSystem::Update, RequestMaxSpeedModRefreshForLayer(0)
		// and the UpdateNodeLayer loop. Recoil calls MarkDeadPaths from inside
		// UpdateNodeLayer right after each quad is re-tesselated; it reads the
		// quad, the layer's (fixed) root nodes and the paths, and only appends
		// to the layer's own dirty list, so doing it for the same quads in the
		// same order afterwards gives the same lists.
		nodeLayers->Update(frame);
		if (!nodeLayers->GetUpdatedRects().empty()) NoteMarkable();
		for (const NodeLayers::UpdatedRect& ur : nodeLayers->GetUpdatedRects())
			MarkDeadPaths(ur.rect, nodeLayers->GetLayer(ur.layerNum));
		if (groupPaths != nullptr) groupPaths->Invalidate(nodeLayers->GetUpdatedRects());

		// Mark all dirty paths so that they can be recalculated
		int pathsMarkedDirty = 0;
		for (auto& layerDirtyPaths : pathCache.dirtyPaths) {
			// by value and by index: DeletePathEntity never appends here
			for (size_t n = 0; n < layerDirtyPaths.size(); n++) {
				const PathCache::DirtyPathDetail dirtyPathDetail = layerDirtyPaths[n];
				entity pathEntity = dirtyPathDetail.pathEntity;

				// May have already been deleted.
				if (!registry.valid(pathEntity)) { continue; }

				// If the path was going to be deleted anyway, then remove it instead of marking for rebuild.
				if (registry.all_of(pathEntity, Registry::C_PathDelayedDelete)) {
					DeletePathEntity(pathEntity);
					continue;
				}

				if ( !registry.all_of(pathEntity, Registry::C_PathIsDirty) ) {
					if (dirtyPathDetail.clearPath) {
						registry.emplace(pathEntity, Registry::C_PathIsDirty);
						pathsMarkedDirty++;
					}
					RemovePathFromShared(pathEntity);
					RemovePathFromPartialShared(pathEntity);
				}

				// The path may still be fine for owner, even if it can't be shared any more.
				IPath& path = *paths[Idx(pathEntity)];

				if (dirtyPathDetail.autoRepathTrigger > 0) {
					// Rather than repath immediately we can defer the repath until the unit
					// gets closer to the damaged area.
					const unsigned int currRepathTrigger = path.GetRepathTriggerIndex();
					if (currRepathTrigger == 0 || currRepathTrigger > (unsigned int)dirtyPathDetail.autoRepathTrigger) {
						path.SetRepathTriggerIndex(dirtyPathDetail.autoRepathTrigger);
						path.SetBoundingBox();
					}
				}

				// Ensure the last clean node is always taken in case multiple nodes were processed this frame.
				const int curCleanNodeId = path.GetFirstNodeIdOfCleanPath();
				const int nextCleanNodeId = dirtyPathDetail.nodesAreCleanFromNodeId;
				path.SetFirstNodeIdOfCleanPath(std::max(curCleanNodeId, nextCleanNodeId));
				path.SetBoundingBox();
			}
			layerDirtyPaths.clear();
		}
		if (refreshDirtyPathRateFrame == QTPFS_LAST_FRAME && pathsMarkedDirty > 0)
			refreshDirtyPathRateFrame = frameNum + GAME_SPEED;
	}
	{
		ThreadUpdate();
	}
}

// QTPFS::PathManager::ThreadUpdate
void PathManager::ThreadUpdate() {
	QueueDeadPathSearches();
	ExecuteQueuedSearches();
}

// QTPFS::PathManager::InitializeSearch
bool PathManager::InitializeSearch(entity searchEntity) {
	PathSearch* search = GetSearch(searchEntity);

	if (search->initialized)
		return true;

	int pathType = search->GetPathType();

	NodeLayer& nodeLayer = nodeLayers->GetLayer(pathType);

	entity pathEntity = (entity)search->GetID();
	if (registry.valid(pathEntity) && !registry.all_of(pathEntity, Registry::C_PathDelayedDelete)) {
		IPath* path = GetPath(pathEntity);

		// 615d257c1 (2026.09.03): the dead-owner catch moved here from ExecuteSearch,
		// so such a search never joins a shared-path chain
		if (ownerCheckAtInit && path->GetOwner() != nullptr && OwnerUsable(path->GetOwner()) == false)
			return false;

		search->Initialize(&searchContext, &nodeLayer, path->GetSourcePoint(), path->GetGoalPosition(), path->GetOwner());
		path->SetHash(search->GetHash());
		path->SetVirtualHash(search->GetPartialSearchHash());

		if (path->GetOwner() != nullptr) {
			if (search->GetHash() != BAD_HASH) {
				SharedPathMap::iterator sharedPathsIt = sharedPaths.find(path->GetHash());
				if (sharedPathsIt == sharedPaths.end()) {
					registry.emplace(pathEntity, Registry::C_SharedPathChain);
					sharedChain[Idx(pathEntity)].prev = pathEntity;
					sharedChain[Idx(pathEntity)].next = pathEntity;
					sharedPaths[path->GetHash()] = pathEntity;
					search->fullSharedPathHead = std::uint32_t(pathEntity);
				} else {
					search->fullSharedPathHead = std::uint32_t(sharedPathsIt->second);
					InsertChain(Registry::C_SharedPathChain, sharedPaths[path->GetHash()], pathEntity);
				}
			}
			if (search->GetPartialSearchHash() != BAD_HASH) {
				SharedPathMap::iterator partialSharedPathsIt = partialSharedPaths.find(path->GetVirtualHash());
				if (partialSharedPathsIt == partialSharedPaths.end()) {
					registry.emplace(pathEntity, Registry::C_PartialSharedPathChain);
					partialSharedChain[Idx(pathEntity)].prev = pathEntity;
					partialSharedChain[Idx(pathEntity)].next = pathEntity;
					partialSharedPaths[path->GetVirtualHash()] = pathEntity;
					search->partSharedPathHead = std::uint32_t(pathEntity);
				} else {
					search->partSharedPathHead = std::uint32_t(partialSharedPathsIt->second);
					InsertChain(Registry::C_PartialSharedPathChain, partialSharedPaths[path->GetVirtualHash()], pathEntity);
				}
			}
		}

		// We don't want to work on the live path in the background tasks because it can be changed and that would
		// potentially cause a desync.
		IPath* searchPath = GetSearchPath(pathEntity);
		(*searchPath) = (*path);

		search->initialized = true;
	} else // If the underlying path is missing for some reason, then this search is invalid.
		return false;

	return search->initialized;
}

// QTPFS::PathManager::ReadyQueuedSearches
void PathManager::ReadyQueuedSearches() {
	{
		// Only synced searches get queued for batch processing.
		const Registry::Pool& pathView = registry.pool(Registry::C_PathSearch);

		// Go through in reverse order to minimize reshuffling EnTT will do with the grouping.
		// (view.rbegin() .. rend(): the pool front to back, up to the size it
		// had when the view's iterators were made)
		const size_t count = pathView.size();
		for (size_t i = 0; i < count; i++) {
			const entity e = pathView.packed[i];
			if (!registry.all_of(e, Registry::C_ProcessPath)) {
				if (InitializeSearch(e))
					registry.emplace(e, Registry::C_ProcessPath);
			}
		}
	}
	{
		const Registry::Pool& pathView = registry.pool(Registry::C_PathSearch);

		// Any requests that cannot be processed should be removed. We can't do that with the r*
		// iterators because that will break them.
		// (view.begin() .. end(): back to front)
		for (size_t offset = pathView.size(); offset > 0; offset--) {
			if (offset > pathView.size()) continue;   // entt would read a popped slot here; cannot happen with one search per path
			const entity e = pathView.packed[offset - 1];
			if (!registry.all_of(e, Registry::C_ProcessPath)) {
				// Get the search PathSearch and then the path it is connected to a remove the search.
				// find the path that is connected to this search
				PathSearch& pathSearch = *searches[Idx(e)];
				entity pathEntity = (entity)pathSearch.GetID();
				RemovePathSearch(pathEntity);

				// Just in case there isn't a back reference on the path then clear remove this search.
				if (registry.valid(e))
					DestroyPathSearchEntity(e);
			}
		}
	}
}

// QTPFS::PathManager::ExecuteQueuedSearches
void PathManager::ExecuteQueuedSearches() {
	ReadyQueuedSearches();

	{
		const Registry::Pool& pathSearchView = registry.pool(Registry::C_PathSearch);
		bool rawPathsProcessed = false;

		// Process the path searches that have been marked as raw search. These searches are dependent on map data and as
		// such cannot be safely processed in the background without risking desyncs.
		if (groupPaths != nullptr) PlanGroupStraight();
		{
			// (the workers share them out: nothing changes the map meanwhile, except for an owner
			// that is on it itself; those come after)
			const size_t count = registry.group_size();
			const Registry::Pool& pool = registry.pool(Registry::C_PathSearch);
			queuedSearches.clear();
			rawAlone.clear();
			for (size_t i = 0; i < count; i++) {
				PathSearch* search = searches[Idx(pool.packed[count - 1 - i])].get();
				if (!search->rawPathCheck) continue;
				const entity pathEntity = entity(search->GetID());
				const IPath* path = registry.valid(pathEntity) ? GetSearchPath(pathEntity) : nullptr;
				const PathOwner* owner = (path != nullptr) ? path->GetOwner() : nullptr;
				const bool alone = (owner != nullptr) && (owners != nullptr) && owners->OwnerRawSearchChangesMap(owner->id);
				(alone ? rawAlone : queuedSearches).push_back({search, (unsigned int)(search->GetPathType())});
			}
			const auto execute = [this](const std::vector<QueuedSearch>& list, int worker, size_t begin, size_t end) {
				for (size_t i = begin; i < end; ++i) ExecuteSearch(list[i].search, nodeLayers->GetLayer(int(list[i].pathType)), list[i].pathType, false, worker);
			};
			if (workers == nullptr) {
				execute(queuedSearches, 0, 0, queuedSearches.size());
			} else {
				if (searchThreadData.size() < size_t(workers->Threads())) searchThreadData.resize(size_t(workers->Threads()));
				workers->Run(queuedSearches.size(), 4, 16, [&](int worker, size_t begin, size_t end) { execute(queuedSearches, worker, begin, end); });
			}
			execute(rawAlone, 0, 0, rawAlone.size());
		}

		// Clean up raw path searches and queue any new regular path searches needed, which can be processed in the
		// background.
		// (for (auto e : group): from the group's last entry down to the pool's
		// first; destroying the current entry swaps an already visited one in)
		for (size_t offset = registry.group_size(); offset > 0; offset--) {
			const entity pathSearchEntity = pathSearchView.packed[offset - 1];

			PathSearch* search = searches[Idx(pathSearchEntity)].get();
			if (search->rawPathCheck) {
				FinishPathSearch(search);

				if (registry.valid(pathSearchEntity))
					DestroyPathSearchEntity(pathSearchEntity);

				rawPathsProcessed = true;
			}
		}

		// Raw path searches may have failed and now we need to use a regular path search. We do this now to avoid any
		// additional frame delays in resolving the path requests.
		if (rawPathsProcessed)
			ReadyQueuedSearches();
	}
	{
		// Execute pending searches collected via RequestPath and QueueDeadPathSearches in the background. This allows
		// other systems to run while the path searches are being processed, which can be a significant time saving if
		// there are many path searches to process.
		//
		// Native: no background. The searches run here, one after another in
		// index order; their results stay in the search-mode copies of the
		// paths until SyncUpdatedPathsSystem::Update applies them at the
		// start of the next Update, which is when Recoil joins its task.
		// Workers share them out, as Recoil's task does: a search reads the node
		// layers and the live paths, which nothing changes meanwhile, and writes
		// its own search-mode path.
		const size_t count = registry.group_size();
		const Registry::Pool& pool = registry.pool(Registry::C_PathSearch);
		queuedSearches.clear();
		for (size_t i = 0; i < count; i++) {
			PathSearch* search = searches[Idx(pool.packed[count - 1 - i])].get();
			if (!search->rawPathCheck) queuedSearches.push_back({search, (unsigned int)(search->GetPathType())});
		}
		const bool groups = (groupPaths != nullptr);
		if (groups) {
			const size_t threads = (workers == nullptr) ? 1 : size_t(workers->Threads());
			if (groupScratch.size() < threads) { groupScratch.resize(threads); groupNodes.resize(threads); groupEntered.resize(threads); }
			PlanGroupPaths();
		}
		const auto execute = [this, groups](int worker, size_t begin, size_t end) {
			for (size_t i = begin; i < end; ++i) {
				if (groups && ExecuteGroupRoute(i, worker)) continue;
				const QueuedSearch& q = queuedSearches[i];
				ExecuteSearch(q.search, nodeLayers->GetLayer(int(q.pathType)), q.pathType, false, worker);
			}
		};
		if (workers == nullptr) {
			execute(0, 0, queuedSearches.size());
		} else {
			if (searchThreadData.size() < size_t(workers->Threads())) searchThreadData.resize(size_t(workers->Threads()));
			workers->Run(queuedSearches.size(), 1, 2, execute);
		}
	}
}

// QTPFS::PathManager::ExecuteSearch
bool PathManager::ExecuteSearch(
	PathSearch* search,
	NodeLayer& nodeLayer,
	unsigned int pathType,
	bool immediateSearch,
	int worker
) {
	(void)nodeLayer; (void)pathType;

	entity pathEntity = (entity)search->GetID();
	if (!registry.valid(pathEntity))
		return false;

	// Initialize independent path data to avoid impacting the rest of simulation. This will be moved back at a
	// suitable sync-safe time later. Immediate path requests work directly on the live path because there is no
	// delay.
	IPath* path = immediateSearch ? GetPath(pathEntity) : GetSearchPath(pathEntity);

	// temp-path might have been removed already via
	// DeletePath before we got a chance to process it
	if (path == nullptr)
		return false;

	// Somehow units can get wiped without triggering a delete. This is a catch for that until the
	// cause can be found and resolved.
	const PathOwner* owner = path->GetOwner();
	if (!ownerCheckAtInit && owner != nullptr) {
		if (OwnerUsable(owner) == false)
			return false;
	}

	bool forceFullPath = false;
	entity chainHeadEntity = NULL_ENTITY;
	entity partialChainHeadEntity = NULL_ENTITY;

	if (path->GetOwner() != nullptr)
	{
		// Always clear incase the situation has changed since the last frame, if a partial search
		// was intended, but not carried out. For example, a full-path share wait.
		search->doPartialSearch = false;

		if (search->allowPartialSearch)
		{
			if (entity(search->partSharedPathHead) != NULL_ENTITY && registry.valid(entity(search->partSharedPathHead))) {
				partialChainHeadEntity = entity(search->partSharedPathHead);
				if (partialChainHeadEntity != pathEntity) {
					bool pathIsCopyable = !registry.all_of(partialChainHeadEntity, Registry::C_PathSearchRef);
					if (!pathIsCopyable) {
						search->pathRequestWaiting = true;
						return false;
					}

					// proceed with the search.
					search->pathRequestWaiting = false;
					search->doPartialSearch = true;
				}
			}
		}
		{
			if (entity(search->fullSharedPathHead) != NULL_ENTITY && registry.valid(entity(search->fullSharedPathHead))) {
				chainHeadEntity = entity(search->fullSharedPathHead);
				if (chainHeadEntity != pathEntity){
					bool pathIsCopyable = !registry.all_of(chainHeadEntity, Registry::C_PathSearchRef);
					if (pathIsCopyable) {
						IPath& headChainPath = *paths[Idx(chainHeadEntity)];
						search->SharedFinalize(&headChainPath, path);
						search->pathRequestWaiting = false;
					}
					else {
						if (entity(search->partSharedPathHead) != NULL_ENTITY && registry.valid(entity(search->partSharedPathHead))) {
							partialChainHeadEntity = entity(search->partSharedPathHead);

							// If this path is the head of a partial path, we need to make sure it isn't blocking the head
							// of the full path copy (which would cause a deadlock.)
							if (partialChainHeadEntity == pathEntity) {
								IPath& fullCopyHeadChainPath = *paths[Idx(chainHeadEntity)];
								if (fullCopyHeadChainPath.GetVirtualHash() == path->GetVirtualHash()) {
									// we have deadlock, so force this path to be processed now.
									forceFullPath = true;
									search->pathRequestWaiting = false;
								}
							}
						}

						if (!forceFullPath) {
							search->pathRequestWaiting = true;
						}
					}
					if (!forceFullPath)
						return false;
				}
			}
		}
	}

	// Only the head of a partial path share is allowed to attempt a path repair. It doesn't make sense for a
	// subordinate sharing path to attempt a repair, because the repair should be done already.
	bool isHeadOfPathSharing = !search->doPartialSearch;
	search->tryPathRepair &= isHeadOfPathSharing;

	search->InitializeThread(&searchThreadData[size_t(worker)], path);

	if (search->doPartialSearch) {
		IPath* sharedPath = paths[Idx(partialChainHeadEntity)].get();
		search->LoadPartialPath(sharedPath);
	} else if (search->doPathRepair) {
		search->LoadRepairPath(path);
	}

	// DoRawSearch(owner, ...): the owner is the collider and does not block itself
	const bool ownerRawSearch = search->rawPathCheck && (owner != nullptr) && (owners != nullptr);
	if (ownerRawSearch) owners->BeginOwnerRawSearch(owner->id);

	if (search->Execute(searchStateOffset)) {
		search->Finalize(path);
	}

	if (ownerRawSearch) owners->EndOwnerRawSearch(owner->id);

	return true;
}

// QTPFS::PathManager::QueueDeadPathSearches
void PathManager::QueueDeadPathSearches() {
	// Only owned can be marked as dead.
	// registry.view<IPath, PathIsToBeUpdated>(): iterates the smaller pool
	// (the first one on a tie), chosen when the view is made
	const Registry::Pool& ipathPool = registry.pool(Registry::C_IPath);
	const Registry::Pool& toBeUpdatedPool = registry.pool(Registry::C_PathIsToBeUpdated);
	const Registry::Pool& pathUpdatesView = (toBeUpdatedPool.size() < ipathPool.size()) ? toBeUpdatedPool : ipathPool;

	if (pathUpdatesView.size() == 0 && frameNum >= refreshDirtyPathRateFrame) {
		const Registry::Pool& dirtyView = registry.pool(Registry::C_PathIsDirty);
		const int pathsToUpdate = int(dirtyView.size());
		if (pathsToUpdate > 0) {
			for (size_t offset = dirtyView.size(); offset > 0; offset--) {
				registry.emplace(dirtyView.packed[offset - 1], Registry::C_PathIsToBeUpdated);
			}
			updateDirtyPathRate = pathsToUpdate / GAME_SPEED;
			updateDirtyPathRemainder = pathsToUpdate % GAME_SPEED;
		}
		refreshDirtyPathRateFrame = QTPFS_LAST_FRAME;
	}

	if (pathUpdatesView.size() > 0) {
		int rate = std::min(updateDirtyPathRate + (updateDirtyPathRemainder-- > 0), (int)pathUpdatesView.size());
		updateDirtyPathRemainder += (updateDirtyPathRemainder < 0);

		// std::for_each_n(pathUpdatesView.begin(), rate, ...): back to front
		// over the driving pool, skipping entities missing the other component
		size_t offset = pathUpdatesView.size();
		auto skipInvalid = [&]() {
			while (offset > 0) {
				if (offset <= pathUpdatesView.size()) {
					const entity e = pathUpdatesView.packed[offset - 1];
					if (ipathPool.contains(e) && toBeUpdatedPool.contains(e)) break;
				}
				offset--;
			}
		};
		skipInvalid();
		for (int n = 0; n < rate && offset > 0; n++) {
			const entity e = pathUpdatesView.packed[offset - 1];
			IPath* path = paths[Idx(e)].get();

			registry.remove(e, Registry::C_PathIsToBeUpdated);
			registry.emplace_or_replace(e, Registry::C_PathUpdatedCounterIncrease);

			RequeueSearch(path, true, false, true);

			offset--;
			skipInvalid();
		}
	}
}

// QTPFS::PathManager::QueueSearch
unsigned int PathManager::QueueSearch(
	const PathOwner* object,
	int pathType,
	const Vec3& sourcePoint,
	const Vec3& targetPoint,
	const float radius,
	const bool synced,
	const bool externalRequest,
	const bool allowRawSearch
) {
	// NOTE:
	//     all paths get deleted by the cache they are in;
	//     all searches get deleted by subsequent Update's
	entity pathEntity = CreateEntity();

	registry.emplace(pathEntity, Registry::C_IPath);
	paths[Idx(pathEntity)] = std::make_unique<IPath>();
	IPath* newPath = paths[Idx(pathEntity)].get();

	// Requeue demands get changed in a multi-threaded section, so we can't add them on demand.
	// (synced && !externalRequest always holds here)
	(void)externalRequest;
	{
		registry.emplace(pathEntity, Registry::C_PathRequeueSearch);
		pathRequeueSearch[Idx(pathEntity)] = false;
		registry.emplace(pathEntity, Registry::C_SearchModeIPath);
		searchPaths[Idx(pathEntity)] = std::make_unique<IPath>();
	}

	entity searchEntity = CreateEntity();
	searches[Idx(searchEntity)] = std::make_unique<PathSearch>(PATH_SEARCH_ASTAR);
	registry.emplace(searchEntity, Registry::C_PathSearch);
	PathSearch* newSearch = searches[Idx(searchEntity)].get();

	// NOTE:
	//     the unclamped end-points are temporary
	//     zero is a reserved ID, so pre-increment
	if (Idx(pathEntity) < groupWaits.size()) groupWaits[Idx(pathEntity)] = 0;
	newPath->SetID((unsigned int)pathEntity);
	newPath->SetRadius(radius);
	newPath->SetSynced(synced);
	newPath->AllocPoints(2);
	newPath->AllocNodes(0);
	if (object != nullptr) newPath->SetOwner(*object); else newPath->ClearOwner();
	newPath->SetSourcePoint(cClampInBounds(sourcePoint, *searchContext.map));
	newPath->SetTargetPoint(cClampInBounds(targetPoint, *searchContext.map));
	newPath->SetGoalPosition(newPath->GetTargetPoint());
	newPath->SetPathType(pathType);

	registry.emplace(pathEntity, Registry::C_PathIsTemp);
	registry.emplace(pathEntity, Registry::C_PathSearchRef);
	pathSearchRef[Idx(pathEntity)] = searchEntity;

	OwnerInfo info;
	const bool haveOwner = (object != nullptr) && (owners != nullptr) && owners->GetOwnerInfo(object->id, info);

	newSearch->SetID(newPath->GetID());
	// teamHandler.ActiveTeams() for an ownerless search; the team is never read
	newSearch->SetTeam(haveOwner ? (unsigned int)info.team : 0u);
	newSearch->SetPathType(newPath->GetPathType());
	newSearch->SetGoalDistance(newPath->GetRadius());
	newSearch->rawPathCheck = allowRawSearch;
	newSearch->allowPartialSearch = !allowRawSearch;
	newSearch->initialized = false;
	newSearch->synced = synced;

	return (newPath->GetID());
}

// QTPFS::PathManager::RequeueSearch
unsigned int PathManager::RequeueSearch(
	IPath* oldPath, const bool allowRawSearch, const bool allowPartialSearch, const bool allowRepair
) {
	entity pathEntity = entity(oldPath->GetID());

	if (registry.all_of(pathEntity, Registry::C_PathDelayedDelete)){
		RemovePathFromShared(pathEntity);
		RemovePathFromPartialShared(pathEntity);
		return (oldPath->GetID());
	}

	// If a path request is already in progress then don't create another one.
	if (registry.all_of(pathEntity, Registry::C_PathSearchRef))
		return (oldPath->GetID());

	const PathOwner* object = oldPath->GetOwner();
	OwnerInfo info;
	const bool haveOwner = (object != nullptr) && (owners != nullptr) && owners->GetOwnerInfo(object->id, info);
	if (object != nullptr && (!haveOwner || info.objectUsable == false)) {
		DeletePathEntity(pathEntity);
		return 0;
	}

	// Always create the search object first to ensure pathEntity can never be 0 (which is
	// considered a non-path)
	entity searchEntity = CreateEntity();
	searches[Idx(searchEntity)] = std::make_unique<PathSearch>(PATH_SEARCH_ASTAR);
	registry.emplace(searchEntity, Registry::C_PathSearch);
	PathSearch* newSearch = searches[Idx(searchEntity)].get();

	const Vec3 pos = (object != nullptr)? info.pos: oldPath->GetSourcePoint();

	RemovePathFromShared(pathEntity);
	RemovePathFromPartialShared(pathEntity);

	oldPath->SetHash(BAD_HASH);

	// start re-request from the current point
	// along the path, not the original source
	oldPath->SetSourcePoint(pos);

	newSearch->SetID(oldPath->GetID());
	newSearch->SetTeam((object != nullptr)? (unsigned int)info.team: 0u);
	newSearch->SetPathType(oldPath->GetPathType());
	newSearch->SetGoalDistance(oldPath->GetRadius());
	newSearch->rawPathCheck = allowRawSearch;
	newSearch->initialized = false;
	newSearch->allowPartialSearch = allowPartialSearch;
	newSearch->synced = oldPath->IsSynced();

	newSearch->tryPathRepair = allowRepair;

	registry.emplace_or_replace(pathEntity, Registry::C_PathSearchRef);
	pathSearchRef[Idx(pathEntity)] = searchEntity;

	return (oldPath->GetID());
}

// QTPFS::PathManager::DeletePath
void PathManager::DeletePath(unsigned int pathID, bool force) {
	// 8eb1a8f50: a request not yet scheduled goes at once; else its internal twin
	if (IsPendingRequest(pathID)) {
		externalRegistry.destroy(entity(pathID));
		return;
	}
	entity pathEntity = ResolveInternal(pathID);

	if (pathEntity == NULL_ENTITY || !registry.valid(pathEntity)) return;

	bool pathMarkedForSharing = registry.all_of(pathEntity, Registry::C_SharedPathChain);
	bool pathIsBeingProcessed = registry.all_of(pathEntity, Registry::C_PathIsDirty) || registry.all_of(pathEntity, Registry::C_PathSearchRef);

	if (!registry.all_of(pathEntity, Registry::C_PathDelayedDelete)) {
		// We either hold a potentially useful valid path for a short while so that it can be shared with other path
		// requests, or it is a path we can throw away at the first safe opportunity: this function could be called
		// while background path requests are underway, which could run the risk of a desync.
		int delayFrames = (pathMarkedForSharing && !pathIsBeingProcessed && !force) ? GAME_SPEED : 0;
		registry.emplace(pathEntity, Registry::C_PathDelayedDelete);
		pathDelayedDelete[Idx(pathEntity)] = frameNum + delayFrames;
	}
}

// QTPFS::PathManager::DeletePathEntity
void PathManager::DeletePathEntity(entity pathEntity) {
	RemovePathFromShared(pathEntity);
	RemovePathFromPartialShared(pathEntity);

	RemovePathSearch(pathEntity);

	// 8eb1a8f50: the external twin goes with it
	const entity ext = (twoRegistries && Idx(pathEntity) < externalOf.size()) ? externalOf[Idx(pathEntity)] : NULL_ENTITY;

	DestroyPathEntity(pathEntity);

	if (ext != NULL_ENTITY && externalRegistry.valid(ext)) externalRegistry.destroy(ext);
}

// RequestPathInternalSystem::Update (8eb1a8f50): every pending request (the
// view walks the pool back to front) becomes an internal path and search
void PathManager::RequestPathInternalSystemUpdate() {
	const Registry::Pool& pending = externalRegistry.pool(Registry::C_PathIsTemp);
	for (size_t n = pending.size(); n > 0; --n) {
		const entity ext = pending.packed[n - 1];
		const PendingRequest& r = pendingRequests[Idx(ext)];
		const entity in = entity(QueueSearch(r.haveOwner ? &r.owner : nullptr, r.pathType, r.startPos, r.endPos, r.radius, true, false, r.allowRawSearch));
		internalOf[Idx(ext)] = in;
		externalRegistry.emplace_or_replace(ext, Registry::C_PathSearchRef);
		externalOf[Idx(in)] = ext;
	}
	// externalRegistry.clear<PendingPathRequestDetails>()
	while (pending.size() > 0) externalRegistry.remove(pending.packed.back(), Registry::C_PathIsTemp);
}

// QTPFS::PathManager::RemovePathFromShared
void PathManager::RemovePathFromShared(entity e) {
	if (!registry.all_of(e, Registry::C_SharedPathChain)) return;

	IPath* path = paths[Idx(e)].get();
	auto iter = sharedPaths.find(path->GetHash());

	// case: when entity is at the head of the chain.
	if (iter != sharedPaths.end() && iter->second == e) {
		const Chain& chain = sharedChain[Idx(e)];
		if (chain.next == e) {
			sharedPaths.erase(path->GetHash());
		} else {
			sharedPaths[path->GetHash()] = chain.next;
		}
	}

	RemoveChain(Registry::C_SharedPathChain, e);
}

// QTPFS::PathManager::RemovePathFromPartialShared
void PathManager::RemovePathFromPartialShared(entity e) {
	if (!registry.all_of(e, Registry::C_PartialSharedPathChain)) return;

	IPath* path = paths[Idx(e)].get();
	auto iter = partialSharedPaths.find(path->GetVirtualHash());

	// case: when entity is at the head of the chain.
	if (iter != partialSharedPaths.end() && iter->second == e) {
		const Chain& chain = partialSharedChain[Idx(e)];
		if (chain.next == e) {
			partialSharedPaths.erase(path->GetVirtualHash());
		} else {
			partialSharedPaths[path->GetVirtualHash()] = chain.next;
		}
	}

	RemoveChain(Registry::C_PartialSharedPathChain, e);
}

// QTPFS::PathManager::RemovePathSearch
void PathManager::RemovePathSearch(entity pathEntity) {
	// registry.try_get<PathSearchRef>(pathEntity)
	if (registry.all_of(pathEntity, Registry::C_PathSearchRef)) {
		entity searchId = pathSearchRef[Idx(pathEntity)];
		if (registry.valid(searchId))
			DestroyPathSearchEntity(searchId);

		registry.remove(pathEntity, Registry::C_PathSearchRef);
	}
}

// QTPFS::PathManager::RequestPath
unsigned int PathManager::RequestPath(
	const PathOwner* object,
	int pathType,
	Vec3 sourcePoint,
	Vec3 targetPoint,
	float radius,
	bool synced,
	bool immediateResult
) {
	unsigned int returnPathId = 0;

	if (!IsFinalized())
		return returnPathId;

	// unsynced / externally managed (immediate) requests: see ExecuteImmediate
	if (!synced || immediateResult)
		return returnPathId;

	if (object != nullptr && object->id < 0)
		object = nullptr;

	if (twoRegistries) {
		// 8eb1a8f50: QueueSearch(externalRegistry, ...) of a unit's request
		// stages it (PendingPathRequestDetails) and returns the external id
		const entity ext = CreateExternalEntity();
		externalRegistry.emplace(ext, Registry::C_PathIsTemp);
		PendingRequest& r = pendingRequests[Idx(ext)];
		r = PendingRequest();
		if (object != nullptr) { r.owner = *object; r.haveOwner = true; }
		r.pathType = pathType;
		r.startPos = sourcePoint;
		r.endPos = targetPoint;
		r.radius = radius;
		r.allowRawSearch = (synced && object != nullptr);
		return (unsigned int)ext;
	}

	returnPathId = QueueSearch(object, pathType, sourcePoint, targetPoint, radius, synced, immediateResult, (synced && object != nullptr));

	return returnPathId;
}

// QTPFS::PathManager::PathUpdated
bool PathManager::PathUpdated(unsigned int pathID) {
	entity pathEntity = ResolveInternal(pathID);
	if (!registry.valid(pathEntity)) { return false; }
	IPath* livePath = GetPath(pathEntity);

	if (livePath == nullptr)
		return false;

	return (livePath->GetNumPathUpdates() > 0);
}

// QTPFS::PathManager::ClearPathUpdated
void PathManager::ClearPathUpdated(unsigned int pathID) {
	entity pathEntity = ResolveInternal(pathID);
	if (!registry.valid(pathEntity)) { return; }
	IPath* livePath = GetPath(pathEntity);

	if (livePath == nullptr)
		return;

	livePath->SetNumPathUpdates(0);
}

// QTPFS::PathManager::NextWayPoint
Vec3 PathManager::NextWayPoint(
	const PathOwner* owner,
	unsigned int pathID,
	unsigned int, // numRetries
	Vec3 point,
	float, // radius,
	bool synced
) {
	(void)owner;
	const Vec3 noPathPoint(-1.0f, 0.0f, -1.0f);   // -XZVector

	if (!IsFinalized())
		return noPathPoint;

	// 8eb1a8f50: a request still pending sets off toward its target (the
	// temporary waypoint below, from the requested end point)
	if (IsPendingRequest(pathID)) {
		const Vec3 targetDirec = (pendingRequests[Idx(entity(pathID))].endPos - point).Normalized() * float(SQUARE_SIZE);
		return Vec3(point.x + targetDirec.x, -1.0f, point.z + targetDirec.z);
	}

	entity pathEntity = ResolveInternal(pathID);
	IPath* livePath = (pathEntity == NULL_ENTITY) ? nullptr : GetPath(pathEntity);
	if (livePath == nullptr)
		return noPathPoint;

	// Do not permit unsynced code/data to potentially impact synced code/data.
	if (livePath->IsSynced() != synced)
		return noPathPoint;

	if (registry.all_of(pathEntity, Registry::C_PathIsTemp)) {
		// path-request has not yet been processed (so ID still maps to
		// a temporary path); just set the unit off toward its target to
		// hide latency
		//
		// <curPoint> is initially the position of the unit requesting a
		// path, but later changes to the subsequent values returned here
		//
		// NOTE:
		//     if the returned point P is too far away, then a unit U will
		//     never switch to its live-path even after it becomes available
		//     (because NextWayPoint is not called again until U gets close
		//     to P), so always keep it a fixed small distance in front
		//
		//     make the y-coordinate -1 to indicate these are temporary
		//     waypoints to GMT and should not be followed religiously
		const Vec3& sourcePoint = point;
		const Vec3& targetPoint = livePath->GetTargetPoint();
		const Vec3  targetDirec = (targetPoint - sourcePoint).Normalized() * float(SQUARE_SIZE);
		return Vec3(sourcePoint.x + targetDirec.x, -1.0f, sourcePoint.z + targetDirec.z);
	}

	unsigned int nextPointIndex = livePath->GetNextPointIndex() + 1;
	unsigned int lastPointIndex = livePath->NumPoints() - 1;

	// If this is the first call then we may need to jump a bit further in the path if the unit
	// managed to travel past the first point in the time it took to make the route.
	if (nextPointIndex == 1) {
		constexpr float invSin45deg = 1.42f; // to account for a square's diagonal being longer.
		constexpr float squareRadius = SQUARE_SIZE*SQUARE_SIZE*invSin45deg;
		for (unsigned int i = (livePath->GetNextPointIndex()); i < lastPointIndex; i++) {
			// find waypoints <p0> and <p1> such that <point> is
			// "in front" of p0 and "behind" p1 (ie. in between)
			const Vec3& p0 = livePath->GetPoint(i    ); const Vec3 v0 = Vec3(p0.x - point.x, 0.0f, p0.z - point.z);
			const Vec3& p1 = livePath->GetPoint(i + 1); const Vec3 v1 = Vec3(p1.x - point.x, 0.0f, p1.z - point.z);

			// NOTE:
			//     either v0 or v1 can be a zero-vector (p0 == point or p1 == point)
			//     in those two cases the dot-product is meaningless so we skip them
			//     vectors are NOT normalized, so it can happen that NO case matches
			//     and we must fall back to assuming waypoint 1 is best.
			if (v0.SqLength() < squareRadius) { nextPointIndex = i + 1; break; }
			if (v1.SqLength() < squareRadius) { nextPointIndex = i + 2; break; }
			if (v0.Dot(v1) <= -0.f)           { nextPointIndex = i + 1; break; }
		}
	}

	if (nextPointIndex > lastPointIndex) {
		nextPointIndex = lastPointIndex;
	} else {
		livePath->SetNextPointIndex(nextPointIndex);
	}

	if (livePath->GetRepathTriggerIndex() > 0
			&& nextPointIndex >= livePath->GetRepathTriggerIndex()
			&& !livePath->IsRepathTriggered()) {
		// Request an update to the path.
		pathRequeueSearch[Idx(pathEntity)] = true;
		livePath->SetRepathTriggered(true);
	}

	return livePath->GetPoint(nextPointIndex);
}

// QTPFS::PathManager::CurrentWaypointIsUnreachable
bool PathManager::CurrentWaypointIsUnreachable(unsigned int pathID) {
	entity pathEntity = ResolveInternal(pathID);
	if (!registry.valid(pathEntity))
		return true;

	IPath* livePath = GetPath(pathEntity);
	if (livePath == nullptr)
		return true;

	return ( livePath->GetNextPointIndex() == livePath->NumPoints() - 1 ) && ( !livePath->IsFullPath() );
}

// QTPFS::PathManager::NextWayPointIsUnreachable
bool PathManager::NextWayPointIsUnreachable(unsigned int pathID) {
	entity pathEntity = ResolveInternal(pathID);
	if (!registry.valid(pathEntity))
		return true;

	IPath* livePath = GetPath(pathEntity);
	if (livePath == nullptr)
		return true;

	unsigned int lastWaypoint = livePath->NumPoints() - 1;
	unsigned int nextWaypoint = livePath->GetNextPointIndex() + 1;

	return ( nextWaypoint >= lastWaypoint ) && ( !livePath->IsFullPath() );
}

// QTPFS::PathManager::GetPathWayPoints
void PathManager::GetPathWayPoints(
	unsigned int pathID,
	std::vector<Vec3>& points,
	std::vector<int>& starts
) const {
	if (!IsFinalized() && !twoRegistries)   // (8eb1a8f50 drops the check)
		return;

	const IPath* path = FindPath(pathID);
	if (path == nullptr)
		return;

	// maintain compatibility with the tri-layer legacy PFS
	points.resize(path->NumPoints());
	starts.resize(3, 0);

	for (unsigned int n = 0; n < path->NumPoints(); n++) {
		points[n] = path->GetPoint(n);
	}
}

// QTPFS::PathManager::GetNumQueuedUpdates
int2 PathManager::GetNumQueuedUpdates() const {
	int2 data;
	data.x = updateDirtyPathRate;
	data.y = updateDirtyPathRemainder;
	return data;
}

// ---------------------------------------------------------------------------
// Utils/SyncUpdatedPathsSystemUtils.h: FinishPathSearch
// ---------------------------------------------------------------------------
void PathManager::FinishPathSearch(PathSearch* search) {
	auto completePath = [this](entity pathEntity, IPath* path){
		// (*path) = std::move(registry.get<SearchModeIPath>(pathEntity));
		(*path) = std::move(*searchPaths[Idx(pathEntity)]);

		if (registry.all_of(pathEntity, Registry::C_PathUpdatedCounterIncrease)) {
			path->SetNumPathUpdates(path->GetNumPathUpdates() + 1);
			path->SetNextPointIndex(0);
			registry.remove(pathEntity, Registry::C_PathUpdatedCounterIncrease);
		}
		registry.remove(pathEntity, Registry::C_PathIsTemp);
		registry.remove(pathEntity, Registry::C_PathIsDirty);
		registry.remove(pathEntity, Registry::C_PathSearchRef);

		if (!path->IsBoundingBoxOverriden() || path->GetNodeList().size() == 0) {
			RemovePathFromShared(pathEntity);
			RemovePathFromPartialShared(pathEntity);
		}
	};

	entity pathEntity = (entity)search->GetID();
	if (registry.valid(pathEntity)) {
		IPath* path = GetPath(pathEntity);
		if (path != nullptr) {
			if (search->PathWasFound()) {
				completePath(pathEntity, path);
			} else {
				if (search->rawPathCheck) {
					registry.remove(pathEntity, Registry::C_PathSearchRef);
					registry.remove(pathEntity, Registry::C_PathIsDirty);

					// adding a new search doesn't break this loop because new paths do not
					// have the tag ProcessPath and so don't impact this group view.
					RequeueSearch(path, false, true, search->tryPathRepair);
				} else if (search->pathRequestWaiting) {
					// nothing to do - it will be reprocessed next frame
					registry.remove(pathEntity, Registry::C_PathSearchRef);
					RequeueSearch(path, false, search->allowPartialSearch, false);
				} else if (search->rejectPartialSearch) {
					registry.remove(pathEntity, Registry::C_PathSearchRef);
					RequeueSearch(path, false, false, false);
				}
				else {
					// Don't invalid the path, now, give the unit the chance to escape from
					// being stuck inside something.
					path->SetBoundingBox();
					completePath(pathEntity, path);
				}
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Systems/SyncUpdatedPathsSystem.cpp: Update
// ---------------------------------------------------------------------------
void PathManager::SyncUpdatedPathsSystemUpdate() {
	// (comp.backgroundTask: the searches already ran, see ExecuteQueuedSearches)
	const Registry::Pool& pathSearchView = registry.pool(Registry::C_PathSearch);

	for (size_t offset = registry.group_size(); offset > 0; offset--) {
		const entity pathSearchEntity = pathSearchView.packed[offset - 1];

		PathSearch* search = searches[Idx(pathSearchEntity)].get();
		FinishPathSearch(search);

		if (registry.valid(pathSearchEntity))
			DestroyPathSearchEntity(pathSearchEntity);
	}
}

// ---------------------------------------------------------------------------
// Systems/RemoveDeadPathsSystem.cpp: Update
// ---------------------------------------------------------------------------
void PathManager::RemoveDeadPathsSystemUpdate() {
	if (frameNum % removeDeadPathsRefreshRate != removeDeadPathsRefreshOffset) return;

	const Registry::Pool& view = registry.pool(Registry::C_PathDelayedDelete);
	for (size_t offset = view.size(); offset > 0; offset--) {
		const entity pathEntity = view.packed[offset - 1];
		const int deleteOnFrame = pathDelayedDelete[Idx(pathEntity)];
		if (frameNum > deleteOnFrame) {
			DeletePathEntity(pathEntity);
		}
	}
}

// ---------------------------------------------------------------------------
// Systems/RequeuePathsSystem.cpp: Update
// ---------------------------------------------------------------------------
void PathManager::RequeuePathsSystemUpdate() {
	const Registry::Pool& view = registry.pool(Registry::C_PathRequeueSearch);
	for (size_t offset = view.size(); offset > 0; offset--) {
		const entity pathEntity = view.packed[offset - 1];
		if (pathRequeueSearch[Idx(pathEntity)]) {
			pathRequeueSearch[Idx(pathEntity)] = false;

			bool dirtyPath = registry.all_of(pathEntity, Registry::C_PathIsDirty) || registry.all_of(pathEntity, Registry::C_PathDelayedDelete);
			if (dirtyPath) { continue; }

			const unsigned int requeued = RequeueSearch(paths[Idx(pathEntity)].get(), true, false, true);
			// (RequeueSearch deletes the path of an owner that is gone; Recoil
			// would then emplace on a dead entity)
			if (requeued != 0)
				registry.emplace_or_replace(pathEntity, Registry::C_PathUpdatedCounterIncrease);
		}
	}
}

// ---------------------------------------------------------------------------
// PathCache.cpp
// ---------------------------------------------------------------------------

// GetRectangleCollisionVolume: only the half scales reach IntersectBox
// (CollisionVolume::InitShape clamps the scales to >= 1 first).
static void GetRectangleCollisionVolume(const SRectangle& r, Vec3& hs, Vec3& rm) {
	Vec3 vScales;

	// rectangle dimensions (WS)
	vScales.x = float((r.x2 - r.x1) * SQUARE_SIZE);
	vScales.z = float((r.z2 - r.z1) * SQUARE_SIZE);
	vScales.y = 1.0f;

	// rectangle mid-point (WS)
	rm.x = float(((r.x1 + r.x2) * SQUARE_SIZE) >> 1);
	rm.z = float(((r.z1 + r.z2) * SQUARE_SIZE) >> 1);
	rm.y = 0.0f;

	hs.x = std::max(vScales.x, 1.0f) * 0.5f;
	hs.y = std::max(vScales.y, 1.0f) * 0.5f;
	hs.z = std::max(vScales.z, 1.0f) * 0.5f;
}

// What MarkDeadPaths asks of every path, once for all the rectangles of a frame: it
// changes none of it.
void PathManager::NoteMarkable() {
	markable.resize(pathCache.dirtyPaths.size());
	for (std::vector<Markable>& list : markable) list.clear();
	const Registry::Pool& pathView = registry.pool(Registry::C_IPath);
	for (size_t offset = pathView.size(); offset > 0; offset--) {
		const entity e = pathView.packed[offset - 1];
		if (registry.all_of(e, Registry::C_PathIsTemp)) { continue; }
		const IPath* path = paths[Idx(e)].get();
		if (path->GetOwner() == nullptr) { continue; }
		const Vec3& mins = path->GetBoundingBoxMins();
		const Vec3& maxs = path->GetBoundingBoxMaxs();
		if (size_t(path->GetPathType()) < markable.size()) markable[size_t(path->GetPathType())].push_back({mins.x, mins.z, maxs.x, maxs.z, e});
	}
}

// QTPFS::PathCache::MarkDeadPaths
bool PathManager::MarkDeadPaths(const SRectangle& r, const NodeLayer& nodeLayer) {
	const Registry::Pool& pathView = registry.pool(Registry::C_IPath);
	if (pathView.size() == 0)
		return false;

	// NOTE: terrain might have been raised or lowered
	Vec3 rv;
	Vec3 rm;
	GetRectangleCollisionVolume(r, rv, rm);

	int pathType = nodeLayer.GetNodelayer();

	const INode* rootNode = nodeLayer.GetRootNode(r.x1, r.z1);

	uint32_t damageDepth = 0;
	const int damageWidth = r.GetWidth();
	const uint32_t damagedNodeNumber = PathSearch::GenerateVirtualNodeNumber(nodeLayer, rootNode, damageWidth, r.x1, r.z1, &damageDepth);
	const uint32_t damageDepthShift = (INode::MaxDepth(nodeLayer.GetRootMask()) - damageDepth) * QTPFS_NODE_NUMBER_SHIFT_STEP;
	const uint32_t damageDepthMask = (-1U) << (damageDepthShift);

	auto testNodeDamage = [damagedNodeNumber, damageDepthMask, damageWidth]
			( const IPath::PathNodeData& node ) {
		int nodeWidth = node.xmax - node.xmin;
		if (nodeWidth <= damageWidth) {
			bool nodesOverlap = ( damagedNodeNumber == (node.nodeNumber & damageDepthMask) );
			return nodesOverlap;
		} else {
			return false;
		}
	};

	// "mark": the path is added to the layer's dirty list
	// (registry.view<IPath>: back to front; those of this type, NoteMarkable)
	for (const Markable& m : markable[size_t(pathType)]) {
		// if rectangle does not overlap bounding-box, skip this path
		if ((r.x2 * SQUARE_SIZE) < m.minX) { continue; }
		if ((r.z2 * SQUARE_SIZE) < m.minZ) { continue; }
		if ((r.x1 * SQUARE_SIZE) > m.maxX) { continue; }
		if ((r.z1 * SQUARE_SIZE) > m.maxZ) { continue; }

		const entity e = m.path;
		IPath* path = paths[Idx(e)].get();

		auto& pathNodeList = path->GetNodeList();
		bool intersectsQuads = false;
		bool intersectsPath = false;
		int autoRefreshOnNode = 0;
		const unsigned int minIdx = std::max(path->GetNextPointIndex(), 2U) - 2;
		unsigned int pathGoodFromNodeId = path->GetFirstNodeIdOfCleanPath();

		if (path->IsRawPath() || pathNodeList.size() == 0) {
			const Vec3& p0 = path->GetPoint(0);
			const Vec3& p1 = path->GetPoint(1);

			const bool p0InRect =
				((p0.x >= (r.x1 * SQUARE_SIZE) && p0.x < (r.x2 * SQUARE_SIZE)) &&
				(p0.z >= (r.z1 * SQUARE_SIZE) && p0.z < (r.z2 * SQUARE_SIZE)));
			const bool p1InRect =
				((p1.x >= (r.x1 * SQUARE_SIZE) && p1.x < (r.x2 * SQUARE_SIZE)) &&
				(p1.z >= (r.z1 * SQUARE_SIZE) && p1.z < (r.z2 * SQUARE_SIZE)));
			const bool havePointInRect = (p0InRect || p1InRect);

			// NOTE:
			//     box-volume tests in its own space, but points are
			//     in world-space so we must inv-transform them first
			//     (p0 --> p0 - rm, p1 --> p1 - rm)
			const bool
				xRangeInRect = (p0.x >= (r.x1 * SQUARE_SIZE) && p1.x <  (r.x2 * SQUARE_SIZE)),
				xRangeExRect = (p0.x <  (r.x1 * SQUARE_SIZE) && p1.x >= (r.x2 * SQUARE_SIZE)),
				zRangeInRect = (p0.z >= (r.z1 * SQUARE_SIZE) && p1.z <  (r.z2 * SQUARE_SIZE)),
				zRangeExRect = (p0.z <  (r.z1 * SQUARE_SIZE) && p1.z >= (r.z2 * SQUARE_SIZE));
			const bool edgeCrossesRect =
				(xRangeExRect && zRangeInRect) ||
				(xRangeInRect && zRangeExRect) ||
				IntersectBoxSegment(rv, p0 - rm, p1 - rm);

			intersectsPath = (havePointInRect || edgeCrossesRect);
		}
		else
		{
			const bool pathWasClean = path->IsBoundingBoxOverriden();

			// A dirty path is already bad, we only need to check the path that it still clean for whether it has been damaged.
			const uint32_t pathNodeStart = (pathWasClean) ? uint32_t(pathNodeList.size()) : path->GetGoodNodeCount();

			// (int i against unsigned pathGoodFromNodeId: compared unsigned, as in Recoil)
			for (int i = int(pathNodeStart); (unsigned int)i > pathGoodFromNodeId; --i) {
				const IPath::PathNodeData& node = pathNodeList[size_t(i-1)];

				if (node.IsNodeBad()) {
					if (!intersectsQuads) {
						if (testNodeDamage(node))
							intersectsQuads = true;
					}
					continue;
				}

				if (!testNodeDamage(node)) { continue; }

				pathGoodFromNodeId = (unsigned int)i;
				intersectsQuads = true;
				break;
			}

			if (pathGoodFromNodeId > 0) {
				const unsigned int triggerIndex = path->GetRepathTriggerIndex();
				const unsigned int maxIdx = (triggerIndex > 0) ? triggerIndex : (unsigned int)pathNodeList.size();
				const unsigned int rPathBadAtNodeId = pathGoodFromNodeId - 1;

				for (unsigned int i = minIdx; i < maxIdx; i++) {
					const IPath::PathNodeData& node = pathNodeList[i];

					if (node.IsNodeBad()) { break; }

					intersectsPath = (i >= rPathBadAtNodeId) || testNodeDamage(node);

					if (intersectsPath) {
						bool triggerImmediateRepath = ( i <= (minIdx + 1) );
						if (!triggerImmediateRepath)
							autoRefreshOnNode = int(i + 1); // trigger happens when waypoints are requested, which always grabs one ahead.
						break;
					}
				}
			}
		}

		if (intersectsQuads || intersectsPath) {
			bool remainingPathIsDirty = (pathGoodFromNodeId > minIdx) || path->IsRawPath();

			PathCache::DirtyPathDetail dirtyPathDetail;
			dirtyPathDetail.pathEntity = e;
			dirtyPathDetail.clearSharing = true;
			dirtyPathDetail.clearPath = intersectsPath && (autoRefreshOnNode == 0) && remainingPathIsDirty;
			dirtyPathDetail.autoRepathTrigger = autoRefreshOnNode;

			dirtyPathDetail.nodesAreCleanFromNodeId = int(std::max(pathGoodFromNodeId, minIdx));

			pathCache.dirtyPaths[size_t(pathType)].emplace_back(dirtyPathDetail);
		}
	}

	return true;
}

}  // namespace qtpfs
}  // namespace barsim
