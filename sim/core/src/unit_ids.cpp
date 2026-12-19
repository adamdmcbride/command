// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Which id a new unit gets: Recoil's SimObjectIDPool and the generator it
// shuffles with (PCG32 of System/GlobalRNG.h, spring::random_shuffle).
//
// Recoil keeps its free ids in a hash map keyed by pool index and takes
// "the first" one. Its hash of an integer is the integer and the table has
// more buckets than there are ids, so the first entry is always the lowest
// free index; an ordered map gives the same order.
#include "barsim/build.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "barsim/synced_rng.h"

namespace barsim {

void PCG32::seed(uint64_t initval, uint64_t initseq) {
	val = 0u;
	seq = (initseq << 1u) | 1u;

	next();
	val += initval;
	next();
}

uint32_t PCG32::next() {
	const uint64_t oldval = val;

	// advance internal state
	val = oldval * 6364136223846793005ull + seq;

	// calculate output function (XSH RR), uses old state for max ILP
	const uint32_t xsh = uint32_t(((oldval >> 18u) ^ oldval) >> 27u);
	const uint32_t rot = uint32_t(oldval >> 59u);
	return ((xsh >> rot) | (xsh << ((0u - rot) & 31u)));
}

uint32_t PCG32::bnext(uint32_t bound) {
	const uint32_t threshold = (0u - bound) % bound;
	uint32_t r = 0;

	// generate a uniformly distributed number, r, where 0 <= r < bound
	for (r = next(); r < threshold; r = next()) {}

	return (r % bound);
}

void SimObjectIDPool::Clear() {
	poolIDs_.clear();
	freeIDs_.clear();
	tempIDs_.clear();
}

void SimObjectIDPool::Expand(uint32_t numIDs, PCG32& rng) {
	std::vector<uint32_t> newIDs(numIDs);

	// allocate new batch of (randomly shuffled) id's
	std::iota(newIDs.begin(), newIDs.end(), 0u);

	// randomize so that Lua widgets can not easily determine counts
	// (spring::random_shuffle, twice)
	for (int pass = 0; pass < 2; ++pass) {
		for (uint32_t i = numIDs - 1; i > 0; --i) {
			std::swap(newIDs[i], newIDs[rng.bnext(i + 1)]);
		}
	}

	poolIDs_.assign(numIDs, 0);
	for (uint32_t offsetID = 0; offsetID < numIDs; offsetID++) {
		freeIDs_.emplace(offsetID, newIDs[offsetID]);
		poolIDs_[newIDs[offsetID]] = offsetID;
	}
}

uint32_t SimObjectIDPool::ExtractID() {
	// extract the next ID from the pool. An empty pool (every id in use, none
	// waiting) has none: Recoil reads past its map there (undefined); here it is
	// kNoID and the pool stays as it is. Callers test IsEmpty() first.
	if (freeIDs_.empty()) return kNoID;
	const auto it = freeIDs_.begin();
	const uint32_t uid = it->second;

	freeIDs_.erase(it);

	if (IsEmpty()) RecycleIDs();

	return uid;
}

void SimObjectIDPool::ReserveID(uint32_t uid) {
	// reserve a chosen ID from the pool
	freeIDs_.erase(poolIDs_[uid]);

	if (!IsEmpty()) return;

	RecycleIDs();
}

void SimObjectIDPool::FreeID(uint32_t uid, bool delayed) {
	// put an ID back into the pool either immediately
	// or after all remaining free ID's run out (which
	// is better iff the object count never gets close
	// to the maximum)
	if (delayed) {
		tempIDs_.emplace(poolIDs_[uid], uid);
	} else {
		freeIDs_.emplace(poolIDs_[uid], uid);
	}

	// handle the corner case of maximum allocation
	if (IsEmpty()) RecycleIDs();
}

void SimObjectIDPool::RecycleIDs() {
	// throw each ID recycled up until now back into the pool
	freeIDs_.insert(tempIDs_.begin(), tempIDs_.end());
	tempIDs_.clear();
}

bool SimObjectIDPool::HasID(uint32_t uid) const {
	if (uid >= poolIDs_.size()) return false;
	// check if given ID is available (to be assigned) in this pool
	return (freeIDs_.find(poolIDs_[uid]) != freeIDs_.end());
}

uint64_t SimObjectIDPool::Hash() const {
	// the permutation is fixed once drawn; what changes is which ids are out
	uint64_t h = 1469598103934665603ull;
	auto mix = [&h](uint32_t v) { h = (h ^ v) * 1099511628211ull; };
	mix(uint32_t(poolIDs_.size()));
	mix(uint32_t(freeIDs_.size()));
	if (!freeIDs_.empty()) mix(freeIDs_.begin()->second);
	mix(uint32_t(tempIDs_.size()));
	for (const auto& kv : tempIDs_) mix(kv.second);
	return h;
}

Vec3 WindStartFromSeed(uint64_t seed, uint32_t skip, float minStrength, float maxStrength) {
	SyncedRNG rng;
	rng.SetSeed(seed);
	rng.Skip(skip);
	// the unit id pool and the feature id pool (Expand: shuffled twice each)
	for (int pass = 0; pass < 4; ++pass) {
		for (uint32_t i = 32000 - 1; i > 0; --i) rng.NextInt(i + 1);
	}
	// EnvResourceHandler::LoadWind
	Vec3 dir;
	float strength = 0.0f;
	do {
		dir.x = rng.NextFloat();
		dir.z = rng.NextFloat();
		strength = std::sqrt(dir.x * dir.x + dir.z * dir.z);
	} while (strength == 0.0f);
	dir.x *= (1.0f / strength);
	dir.z *= (1.0f / strength);
	const float average = (std::min(minStrength, maxStrength) + std::max(minStrength, maxStrength)) * 0.5f;
	return Vec3(dir.x * average, 0.0f, dir.z * average);
}

}  // namespace barsim
