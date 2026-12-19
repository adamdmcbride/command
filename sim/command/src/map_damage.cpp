// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Craters: CBasicMapDamage (Map/BasicMapDamage.cpp). An explosion works out
// how much every corner in its square of ground sinks, and the ground then
// sinks by that much on each of the next ten frames; what is derived from
// heights (normals, slopes, the pathfinder) catches up when the last share
// is in (RecalcArea). Squares under a structure do not change; the structure
// and its ground move as one.
#include "commandsim/sim.h"

#include <algorithm>
#include <limits>

namespace commandsim {

void Sim::SetMapHardness(float mapHardness, const std::vector<float>& terrainTypeHardness) {
	mapHardness_ = mapHardness;
	for (size_t i = 0; i < map_.terrainTypes.size(); ++i) {
		map_.terrainTypes[i].hardness = (i < terrainTypeHardness.size()) ? terrainTypeHardness[i] : 1.0f;
	}
	mapDamageReady_ = false;
}

// CBasicMapDamage::Init
void Sim::MapDamageInit() {
	for (int a = 0; a <= CRATER_TABLE_SIZE; ++a) {
		const float r  = float(a) / float(CRATER_TABLE_SIZE);
		const float c1 = Cos((r - 0.1f) * (PI + 0.3f));
		const float c2 = Cos(std::max(0.0f, r * 3.0f - 2.0f) * PI);

		// faked Sombrero hat, cut in half
		craterTable_[size_t(a)] = c1 * (1.0f - r) * (0.5f + 0.5f * c2);
	}

	// TerrainTypeHardnessChanged
	for (size_t a = 0; a < map_.terrainTypes.size(); ++a) {
		// table should contain only positive or only negative values, never both
		rawHardness_[a] = mapHardness_ * std::max(0.001f, map_.terrainTypes[a].hardness);
		invHardness_[a] = 1.0f / rawHardness_[a];
	}
	mapDamageReady_ = true;
}

void Sim::MapDamageExplosion(const Vec3& pos, float strength, float radius, float& maxHeightDiff) {
	// pos.IsInMap()
	if (!(pos.x >= 0.0f && pos.x <= float(map_.mapx * SQUARE_SIZE) && pos.z >= 0.0f && pos.z <= float(map_.mapy * SQUARE_SIZE))) return;
	if (strength < 10.0f || radius < 8.0f) return;
	if (!mapDamageReady_) MapDamageInit();

	// 3x3 smoothing kernel
	static constexpr float weightTable[9] = {
		1.0f / 16.0f, 2.0f / 16.0f, 1.0f / 16.0f,
		2.0f / 16.0f, 4.0f / 16.0f, 2.0f / 16.0f,
		1.0f / 16.0f, 2.0f / 16.0f, 1.0f / 16.0f,
	};

	explosionUpdateQueue_.emplace_back();
	MapDamageExplo& e = explosionUpdateQueue_.back();

	const int mapxm1 = map_.mapx - 1, mapym1 = map_.mapy - 1;
	const int mapxp1 = map_.mapx + 1;

	e.pos = pos;
	e.strength = strength;
	e.radius = radius;
	e.ttl = EXPLOSION_LIFETIME;
	e.x1 = std::clamp<int>(ToSquare((pos.x - radius) / float(SQUARE_SIZE)), 1, mapxm1);
	e.x2 = std::clamp<int>(ToSquare((pos.x + radius) / float(SQUARE_SIZE)), 1, mapxm1);
	e.y1 = std::clamp<int>(ToSquare((pos.z - radius) / float(SQUARE_SIZE)), 1, mapym1);
	e.y2 = std::clamp<int>(ToSquare((pos.z + radius) / float(SQUARE_SIZE)), 1, mapym1);

	const std::vector<float>& curHeightMap = map_.corner;
	const std::vector<float>& orgHeightMap = map_.originalCorner.empty() ? map_.corner : map_.originalCorner;
	const std::vector<uint8_t>& typeMap = map_.typeMap;

	const float baseStrength = -LibmPow(strength, 0.6f) * 3.0f;
	const float invRadius = 1.0f / radius;

	float minDif = std::numeric_limits<float>::max();
	float maxDif = std::numeric_limits<float>::lowest();

	auto typeAt = [&](int tmx, int tmz) -> int {
		const size_t idx = size_t(tmz * map_.hmapx + tmx);
		return (idx < typeMap.size()) ? int(typeMap[idx]) : 0;
	};

	// figure out how much height to add to each square
	for (int y = e.y1; y <= e.y2; ++y) {
		for (int x = e.x1; x <= e.x2; ++x) {
			// do not change squares with buildings on them here
			// (groundBlockingObjectMap.GroundBlockedUnsafe: the first object on the square)
			const auto cell = blockingCells_.find(y * map_.mapx + x);
			if (cell != blockingCells_.end() && !cell->second.empty()) {
				const int ref = cell->second.front();
				const Unit* so = (ref < RECOIL_MAX_UNITS) ? GetUnit(ref) : nullptr;
				if (so != nullptr && so->cs.blockHeightChanges) {
					e.squares.push_back(0.0f);
					continue;
				}
			}

			// calculate the distance and normalize it
			const float expDist = pos.Distance2D(Vec3(float(x * SQUARE_SIZE), 0.0f, float(y * SQUARE_SIZE)));
			const float relDist = std::min(1.0f, expDist * invRadius);
			const unsigned int tableIdx = unsigned(relDist * float(CRATER_TABLE_SIZE));

			// prevent formation of spikes from isolated "soft spots"
			// (one or two random squares with extremely low hardness
			// surrounded by high-strength terrain)
			float sumRawHardness = 0.0f;
			float avgInvHardness = 0.0f;

			for (int j = -1; j <= 1; j++) {
				for (int i = -1; i <= 1; i++) {
					const int tmz = std::clamp((y >> 1) + j, 0, map_.hmapy - 1);
					const int tmx = std::clamp((x >> 1) + i, 0, map_.hmapx - 1);
					const int tti = typeAt(tmx, tmz);

					sumRawHardness += (rawHardness_[size_t(tti)] * weightTable[(j + 1) * 3 + (i + 1)]);
				}
			}

			avgInvHardness = 1.0f / sumRawHardness;

			// FIXME: compensate for flattened ground under dead buildings
			const float prevDif = curHeightMap[size_t(y * mapxp1 + x)] - orgHeightMap[size_t(y * mapxp1 + x)];
			      float explDif = baseStrength;

			explDif *= craterTable_[tableIdx];
			explDif *= avgInvHardness;

			if ((prevDif * explDif) > 0.0f) explDif /= ((Fabs(prevDif) / float(EXPLOSION_LIFETIME)) + 1);

			minDif = std::min(minDif, explDif);
			maxDif = std::max(maxDif, explDif);

			e.squares.push_back(explDif);
		}
	}

	maxHeightDiff = (maxDif - minDif) * float(e.ttl);

	PushCombatEvent(CombatEvent::Crater, -1, -1, 0, 0, radius, strength, pos);

	// calculate how much to raise or lower buildings in the explosion radius
	// (while still keeping the ground below them flat)
	std::vector<int> unitsInReach;
	QuadSolidsExact(pos, radius, unitsInReach);
	// (take the list first: e may move when a nested explosion queues another)
	for (const int unitId : unitsInReach) {
		const Unit& unit = units_[size_t(unitId)];
		if (!unit.cs.blockHeightChanges) continue;
		if (!unit.blocksAsStructure) continue;

		float totalDif = 0.0f;

		for (int z = unit.blockSz; z < unit.blockSz + unit.zsize; z++) {
			for (int x = unit.blockSx; x < unit.blockSx + unit.xsize; x++) {
				// calculate the distance and normalize it
				const float expDist = pos.Distance2D(Vec3(float(x * SQUARE_SIZE), 0.0f, float(z * SQUARE_SIZE)));
				const float relDist = std::min(1.0f, expDist * invRadius);

				const unsigned int tableIdx = unsigned(relDist * float(CRATER_TABLE_SIZE));
				const unsigned int ttypeIdx = unsigned(typeAt(x >> 1, z >> 1));

				const float prevDif = curHeightMap[size_t(z * mapxp1 + x)] - orgHeightMap[size_t(z * mapxp1 + x)];
				      float explDif = baseStrength;

				explDif *= craterTable_[tableIdx];
				explDif *= invHardness_[ttypeIdx];

				if ((prevDif * explDif) > 0.0f) explDif /= ((Fabs(prevDif) / float(EXPLOSION_LIFETIME)) + 1);

				totalDif += explDif;
			}
		}

		if (totalDif != 0.0f) {
			MapDamageExplo::Building eb;
			eb.id = unit.id;
			eb.dif = totalDif / float(unit.xsize * unit.zsize);
			eb.tx1 = unit.blockSx;
			eb.tx2 = unit.blockSx + unit.xsize;
			eb.tz1 = unit.blockSz;
			eb.tz2 = unit.blockSz + unit.zsize;
			explosionUpdateQueue_.back().buildings.push_back(eb);
		}
	}
}

// CBasicMapDamage::Update
void Sim::MapDamageUpdate() {
	const int mapxp1 = map_.mapx + 1;

	for (size_t i = explUpdateQueueIdx_, n = explosionUpdateQueue_.size(); i < n; i++) {
		MapDamageExplo& e = explosionUpdateQueue_[i];

		if ((e.ttl--) <= 0) continue;

		size_t squareIdx = 0;

		for (int y = e.y1; y <= e.y2; ++y) {
			for (int x = e.x1; x <= e.x2; ++x) {
				AddHeight(y * mapxp1 + x, e.squares[squareIdx++]);
			}
		}

		for (const MapDamageExplo::Building& b : e.buildings) {
			Unit* unit = Find(b.id);

			if (unit == nullptr) continue;

			// only change ground level if building is still here
			for (int z = b.tz1; z < b.tz2; z++) {
				for (int x = b.tx1; x < b.tx2; x++) {
					AddHeight(z * mapxp1 + x, b.dif);
				}
			}

			// unit->Move(UpVector * dif, true)
			UnitMove(*unit, Vec3(0.0f, 1.0f, 0.0f) * b.dif);
		}

		if (e.ttl != 0) continue;

		RecalcArea(e.x1 - 1, e.x2 + 1, e.y1 - 1, e.y2 + 1);
	}

	// pop explosions that are no longer being processed
	while (explUpdateQueueIdx_ < explosionUpdateQueue_.size()) {
		if (explosionUpdateQueue_[explUpdateQueueIdx_].ttl > 0) return;

		explUpdateQueueIdx_ += 1;
	}

	// no more explosions left to process, clear queue for real
	explosionUpdateQueue_.clear();
	explUpdateQueueIdx_ = 0;
}

}  // namespace commandsim
