// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// ILosType (Sim/Misc/LosHandler.cpp): the instances units share, their
// reference counts, the queue of instances to add, remove or redo, the 1.5
// seconds a dead unit's sight lingers, the 2 seconds before sight is redone
// after the terrain changed, and the cache of instances nobody uses. Recoil
// runs the seven types on worker threads; each only touches its own state, so
// one after the other gives the same maps.
#include "barsim/los_handler.h"

#include <algorithm>
#include <cstddef>
#include <cassert>

namespace barsim {

namespace {
constexpr int GAME_SPEED_ = 30;
}

void ILosType::Init(int mipLevel_, LosType type_, int mapx_, int mapy_, int numAllyTeams, const std::vector<float>* ctrHeightMap_,
                    const std::vector<float>* mipHeightMap_) {
	mipLevel = mipLevel_;
	mipDiv = SQUARE_SIZE * (1 << mipLevel);
	invDiv = 1.0f / float(mipDiv);
	mapx = mapx_;
	mapy = mapy_;
	sizeX = std::max(1, mapx >> mipLevel);
	sizeY = std::max(1, mapy >> mipLevel);

	type = type_;
	algoType = ((type == LOS_TYPE_LOS || type == LOS_TYPE_RADAR) ? LOS_ALGO_RAYCAST : LOS_ALGO_CIRCLE);

	ctrHeightMap = ctrHeightMap_;
	mipHeightMap = mipHeightMap_;

	instanceHashes.clear();
	instances.clear();
	freeIDs.clear();
	delayedDeleteQue.clear();
	delayedTerraQue.clear();
	losUpdate.clear();
	losCache.clear();
	losMaps.clear();
	mapRevision.clear();
	for (int i = 0; i < numAllyTeams; ++i) AddAllyTeam();
}

void ILosType::AddAllyTeam() {
	losMaps.emplace_back();
	losMaps.back().Init(sizeX, sizeY, mapx, mapy, ctrHeightMap, mipHeightMap);
	mapRevision.push_back(0);
}

void ILosType::UpdateUnit(int& uli, int hashAllyteam, int allyteam, int radius, float height, int baseX, int baseY) {
	if (radius <= 0) {
		if (uli >= 0) {
			const int old = uli;
			uli = -1;
			UnrefInstance(old);
		}
		return;
	}

	const auto CanRefInstance = [&](int id) -> bool {
		if (id < 0) return false;
		const SLosInstance& li = instances[size_t(id)];
		return (li.basePosX == baseX && li.basePosY == baseY && li.baseHeight == height && li.radius == radius && li.allyteam == allyteam);
	};

	// unchanged?
	if (CanRefInstance(uli)) return;

	if (uli >= 0) {
		const int old = uli;
		uli = -1;
		UnrefInstance(old);
	}

	const Key hash{hashAllyteam, baseX, baseY, radius};

	// Cache - search if there is already an instance with same properties
	const auto vit = instanceHashes.find(hash);

	if (vit != instanceHashes.end()) {
		for (const int id : vit->second) {
			if (CanRefInstance(id)) {
				uli = id;
				RefInstance(id);
				return;
			}
		}
	}

	// New - create a new one
	const int id = CreateInstance();
	SLosInstance& li = instances[size_t(id)];
	li.allyteam = allyteam;
	li.radius = radius;
	li.basePosX = baseX;
	li.basePosY = baseY;
	li.baseHeight = height;
	li.refCount = 0;
	li.hashAllyteam = hashAllyteam;
	li.status = SLosInstance::NONE;
	li.isCached = false;
	li.isQueuedForUpdate = false;
	li.isQueuedForTerraform = false;
	li.refCount++;
	uli = id;
	instanceHashes[hash].push_back(id);
	UpdateInstanceStatus(id, SLosInstance::NEW, frameNum_);
}

void ILosType::RemoveUnit(int& uli, bool delayed, int frameNum) {
	if (uli < 0) return;

	if (delayed) {
		// DelayedUnrefInstance
		DelayedInstance di;
		di.instance = uli;
		di.timeoutTime = (frameNum + (GAME_SPEED_ + (GAME_SPEED_ >> 1)));
		delayedDeleteQue.push_back(di);
	} else {
		UnrefInstance(uli);
	}
	uli = -1;
}

void ILosType::LosAdd(SLosInstance& li) {
	if (li.allyteam < 0 || size_t(li.allyteam) >= losMaps.size()) return;
	if (algoType == LOS_ALGO_RAYCAST) {
		losMaps[size_t(li.allyteam)].AddRaycast(li, 1);
	} else {
		losMaps[size_t(li.allyteam)].AddCircle(li, 1);
	}
	mapRevision[size_t(li.allyteam)]++;
}

void ILosType::LosRemove(SLosInstance& li) {
	if (li.allyteam < 0 || size_t(li.allyteam) >= losMaps.size()) return;
	if (algoType == LOS_ALGO_RAYCAST) {
		losMaps[size_t(li.allyteam)].AddRaycast(li, -1);
	} else {
		losMaps[size_t(li.allyteam)].AddCircle(li, -1);
	}
	mapRevision[size_t(li.allyteam)]++;
}

void ILosType::RefInstance(int id) {
	SLosInstance& li = instances[size_t(id)];
	if ((++li.refCount) != 1) return;

	if (li.isCached) {
		// reactivate cached instance
		const auto it = std::find(losCache.begin(), losCache.end(), id);
		li.isCached = false;
		if (it != losCache.end()) losCache.erase(it);
	}

	UpdateInstanceStatus(id, SLosInstance::REACTIVATE, frameNum_);
}

void ILosType::UnrefInstance(int id) {
	SLosInstance& li = instances[size_t(id)];
	assert(li.refCount > 0);

	if ((--li.refCount) > 0) return;

	UpdateInstanceStatus(id, SLosInstance::REMOVE, frameNum_);
}

void ILosType::AddInstanceToCache(int id) {
	SLosInstance& li = instances[size_t(id)];
	if (li.status & SLosInstance::RECALC) {
		DeleteInstance(id);
		return;
	}

	li.isCached = true;
	losCache.push_back(id);
}

int ILosType::CreateInstance() {
	if (!freeIDs.empty()) {
		const int id = freeIDs.back();
		freeIDs.pop_back();
		return id;
	}

	instances.emplace_back();
	instances.back().id = int(instances.size()) - 1;
	return instances.back().id;
}

void ILosType::DeleteInstance(int id) {
	SLosInstance& li = instances[size_t(id)];
	assert(li.refCount == 0);

	const auto pit = instanceHashes.find(Key{li.hashAllyteam, li.basePosX, li.basePosY, li.radius});
	if (pit != instanceHashes.end()) {
		auto& vec = pit->second;
		const auto vit = std::find(vec.begin(), vec.end(), id);
		if (vit != vec.end()) {
			*vit = vec.back();
			vec.pop_back();
		}
		if (vec.empty()) instanceHashes.erase(pit);
	}

	if (li.isQueuedForTerraform) {
		const auto pred = [&](const DelayedInstance& inst) { return (inst.instance == id); };
		const auto iter = std::find_if(delayedTerraQue.begin(), delayedTerraQue.end(), pred);

		if (iter != delayedTerraQue.end()) delayedTerraQue.erase(iter);

		li.isQueuedForTerraform = false;
	}

	li.squares.clear();
	freeIDs.push_back(li.id);
}

void ILosType::UpdateInstanceStatus(int id, SLosInstance::TLosStatus status, int frameNum) {
	SLosInstance& li = instances[size_t(id)];
	// queue for update
	if (status == SLosInstance::RECALC) {
		if (!li.isQueuedForTerraform && !li.isQueuedForUpdate) {
			li.isQueuedForTerraform = true;

			DelayedInstance di;
			di.instance = id;
			di.timeoutTime = (frameNum + 2 * GAME_SPEED_);
			delayedTerraQue.push_back(di);
		}
	} else {
		if (!li.isQueuedForUpdate) {
			li.isQueuedForUpdate = true;
			losUpdate.push_back(id);
		}
	}

	// mark the type of update needed
	li.status |= status;
}

SLosInstance::TLosStatus ILosType::OptimizeInstanceUpdate(SLosInstance& li) {
	constexpr int a = SLosInstance::REACTIVATE | SLosInstance::REMOVE;
	if ((li.status & a) == a) li.status &= ~a;

	if (li.status & SLosInstance::NEW) return SLosInstance::NEW;
	if (li.status & SLosInstance::REMOVE) return SLosInstance::REMOVE;
	if (li.status & SLosInstance::REACTIVATE) return SLosInstance::REACTIVATE;
	if (li.status & SLosInstance::RECALC) return SLosInstance::RECALC;
	return SLosInstance::NONE;
}

void ILosType::Update(int frameNum) {
	frameNum_ = frameNum;
	// delayed delete
	while (!delayedDeleteQue.empty() && delayedDeleteQue.front().timeoutTime < frameNum) {
		UnrefInstance(delayedDeleteQue.front().instance);
		delayedDeleteQue.pop_front();
	}

	// relos after terraform is delayed
	while (!delayedTerraQue.empty() && delayedTerraQue.front().timeoutTime < frameNum) {
		const int id = delayedTerraQue.front().instance;
		SLosInstance& li = instances[size_t(id)];
		li.isQueuedForTerraform = false;
		if (!li.isQueuedForUpdate) losUpdate.push_back(id);

		delayedTerraQue.pop_front();
	}

	// no updates? -> early exit
	if (losUpdate.empty()) return;

	losRemove.clear();
	losAdd.clear();
	losDeleted.clear();
	if (algoType == LOS_ALGO_RAYCAST) losRecalc.clear();

	// filter the updates into their subparts
	for (const int id : losUpdate) {
		SLosInstance& li = instances[size_t(id)];
		const auto status = OptimizeInstanceUpdate(li);
		li.isQueuedForUpdate = false;

		switch (status) {
			case SLosInstance::NEW: {
				if (algoType == LOS_ALGO_RAYCAST) losRecalc.push_back(id);
				losAdd.push_back(id);
			} break;
			case SLosInstance::REACTIVATE: {
				losAdd.push_back(id);
			} break;
			case SLosInstance::RECALC: {
				losRemove.push_back(id);
				if (algoType == LOS_ALGO_RAYCAST) losRecalc.push_back(id);
				losAdd.push_back(id);
			} break;
			case SLosInstance::REMOVE: {
				losRemove.push_back(id);
				losDeleted.push_back(id);
			} break;
			case SLosInstance::NONE: {
			} break;
		}

		if (status == SLosInstance::REMOVE) {
			// clear all bits except recalc
			// so the instance gets deleted right away in AddInstanceToCache()
			li.status &= SLosInstance::RECALC;
		} else {
			li.status = SLosInstance::NONE;
		}
	}

	// remove sight
	for (const int id : losRemove) LosRemove(instances[size_t(id)]);

	// raycast terrain
	if (algoType == LOS_ALGO_RAYCAST) {
		for (const int id : losRecalc) {
			SLosInstance& li = instances[size_t(id)];
			li.squares.clear();
			if (li.allyteam >= 0 && size_t(li.allyteam) < losMaps.size()) losMaps[size_t(li.allyteam)].PrepareRaycast(li);
		}
	}

	// add sight
	for (const int id : losAdd) LosAdd(instances[size_t(id)]);

	// delete / move to cache unused instances
	if (algoType == LOS_ALGO_RAYCAST) {
		while (!losCache.empty() && ((losCache.size() + losDeleted.size()) > size_t(CACHE_SIZE))) {
			const int id = losCache.front();
			losCache.pop_front();
			instances[size_t(id)].isCached = false;
			DeleteInstance(id);
		}

		for (const int id : losDeleted) AddInstanceToCache(id);
	} else {
		for (const int id : losDeleted) DeleteInstance(id);
	}

	losUpdate.clear();
}

void ILosType::UpdateHeightMapSynced(int x1, int z1, int x2, int z2, int frameNum) {
	if (algoType == LOS_ALGO_CIRCLE) return;

	const auto CheckOverlap = [&](const SLosInstance& li) -> bool {
		const int posx = li.basePosX * mipDiv;
		const int posy = li.basePosY * mipDiv;
		const int radius = li.radius * mipDiv;

		const int hw = (x2 - x1) * (SQUARE_SIZE / 2);
		const int hh = (z2 - z1) * (SQUARE_SIZE / 2);

		// (SRectangle's y1 is its z1)
		const int circleDistanceX = std::abs(posx - x1 * SQUARE_SIZE) - hw;
		const int circleDistanceY = std::abs(posy - z1 * SQUARE_SIZE) - hh;

		if (circleDistanceX > radius) return false;
		if (circleDistanceY > radius) return false;
		if (circleDistanceX <= 0) return true;
		if (circleDistanceY <= 0) return true;

		return (circleDistanceX * circleDistanceX + circleDistanceY * circleDistanceY) <= radius * radius;
	};

	// delete unused instances that overlap with the changed rectangle
	for (auto it = losCache.begin(); it != losCache.end();) {
		const int id = *it;
		SLosInstance& li = instances[size_t(id)];
		if (li.refCount > 0 || !CheckOverlap(li)) {
			++it;
			continue;
		}

		it = losCache.erase(it);
		li.isCached = false;
		DeleteInstance(id);
	}

	// relos used instances (DeleteInstance above may have emptied buckets;
	// nothing below changes the table)
	for (auto& p : instanceHashes) {
		for (const int id : p.second) {
			SLosInstance& li = instances[size_t(id)];
			if (li.status & SLosInstance::RECALC) continue;
			if (!CheckOverlap(li)) continue;

			UpdateInstanceStatus(id, SLosInstance::RECALC, frameNum);
		}
	}
}

void ILosType::Hash(StateSink& part) const {
	part.Mix(uint32_t(type));
	for (const CLosMap& m : losMaps) {
		part.MixShorts(m.GetLosMap().data(), m.GetLosMap().size());
	}
	part.Mix(uint32_t(instances.size()));
	for (const SLosInstance& li : instances) {
		part.Mix(uint32_t(li.allyteam), uint32_t(li.radius), uint32_t(li.basePosX), uint32_t(li.basePosY), HashBits(li.baseHeight), uint32_t(li.refCount), uint32_t(li.status), uint32_t(li.isCached) | (uint32_t(li.isQueuedForUpdate) << 1) | (uint32_t(li.isQueuedForTerraform) << 2), uint32_t(li.squares.size()));
		if (part.Old()) {
			for (const SLosInstance::RLE& rle : li.squares) part.Mix(uint32_t(rle.start), rle.length);
		} else if (!li.squares.empty()) {               // (an int and an unsigned each: words as they lie)
			static_assert(sizeof(SLosInstance::RLE) == 8 && offsetof(SLosInstance::RLE, length) == 4);
			part.Ids(&li.squares[0].start, li.squares.size() * 2);
		}
	}
	part.Mix(uint32_t(freeIDs.size()));
	for (const int id : freeIDs) part.Mix(uint32_t(id));
	part.Mix(uint32_t(delayedDeleteQue.size()));
	for (const DelayedInstance& di : delayedDeleteQue) { part.Mix(uint32_t(di.instance)); part.Mix(uint32_t(di.timeoutTime)); }
	part.Mix(uint32_t(delayedTerraQue.size()));
	for (const DelayedInstance& di : delayedTerraQue) { part.Mix(uint32_t(di.instance)); part.Mix(uint32_t(di.timeoutTime)); }
	part.Mix(uint32_t(losUpdate.size()));
	for (const int id : losUpdate) part.Mix(uint32_t(id));
	part.Mix(uint32_t(losCache.size()));
	for (const int id : losCache) part.Mix(uint32_t(id));
}

}  // namespace barsim
