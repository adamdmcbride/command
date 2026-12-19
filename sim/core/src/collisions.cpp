// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Units meeting units: the spatial grid they are found through (Recoil's quad
// field), steering around moving units (CGroundMoveType::GetObstacleAvoidanceDir)
// and collisions (HandleObjectCollisions and what it calls). Function names
// match the originals.
//
// Order matters here. Recoil sums pushes in the order its quad field returns
// units, and float addition is not associative, so the grid keeps the same
// cell layout, insertion order and swap-with-last removal as the engine.
//
// Not ported yet:
//   - features that move (wrecks sliding, trees pushed while falling)
//   - crushing units (BAR leaves units uncrushable unless a gadget says so)
//   - the separating-axis test (off in BAR's mod rules)
//   - water: a unit's height is taken from its definition, not its move class
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {

constexpr float DEG_TO_RAD = 0.017453292519943295f;

// Recoil's Sign(): zero counts as negative.
float SignPM(float v) { return (v > 0.0f) ? 1.0f : -1.0f; }

bool IsAtGoalPos(const GroundMover& m, const Vec3& pos, float radius) {
	return pos.SqDistance2D(m.goalPos) < (radius * radius);
}

// footprint of an immobile object, as CSolidObject::CalcFootPrintMaxInteriorRadius
float UnitFootprintMaxInteriorRadius(const Unit& u) {
	return float(std::max(u.def->xsize, u.def->zsize)) * 0.5f * float(SQUARE_SIZE);
}

}  // namespace

// ---- spatial grid --------------------------------------------------------

void Sim::InitQuadField() {
	numQuadsX_ = std::max(1, (map_.mapx * SQUARE_SIZE) / quadSize_);
	numQuadsZ_ = std::max(1, (map_.mapy * SQUARE_SIZE) / quadSize_);
	quadUnits_.assign(size_t(numQuadsX_) * size_t(numQuadsZ_), {});
	quadAllies_.assign(quadUnits_.size(), QuadAllies());
	quadRowWords_ = (numQuadsX_ + 63) / 64;
	for (std::vector<uint64_t>& bits : quadBits_) bits.assign(size_t(quadRowWords_) * size_t(numQuadsZ_), 0);
	quadFeatures_.assign(size_t(numQuadsX_) * size_t(numQuadsZ_), {});
	queryStamp_ = 0;
}

// CQuadField::GetQuads: the square of cells around a circle
bool Sim::QuadSpan(Vec3& pos, float radius, int& minX, int& minZ, int& maxX, int& maxZ, float& maxSqLength) const {
	pos.x = Clamp(pos.x, 0.0f, map_.MaxX());
	pos.z = Clamp(pos.z, 0.0f, map_.MaxZ());

	const float qs = float(quadSize_);
	minX = std::clamp(ToInt((pos.x - radius) / qs), 0, numQuadsX_ - 1);
	minZ = std::clamp(ToInt((pos.z - radius) / qs), 0, numQuadsZ_ - 1);
	maxX = std::clamp(ToInt((pos.x + radius) / qs), 0, numQuadsX_ - 1);
	maxZ = std::clamp(ToInt((pos.z + radius) / qs), 0, numQuadsZ_ - 1);
	maxSqLength = (radius + qs * 0.72f) * (radius + qs * 0.72f);
	return maxZ >= minZ && maxX >= minX;
}

// The cells a circle reaches, row by row
template <typename Cell>
inline void Sim::ForQuads(Vec3 pos, float radius, Cell&& cell) const {
	float maxSqLength;
	int minX, minZ, maxX, maxZ;
	if (!QuadSpan(pos, radius, minX, minZ, maxX, maxZ, maxSqLength)) return;
	const float qs = float(quadSize_);
	for (int z = minZ; z <= maxZ; ++z) {
		const float dz = pos.z - (float(z * quadSize_) + qs * 0.5f);
		const float dzSq = dz * dz;
		for (int x = minX; x <= maxX; ++x) {
			const float dx = pos.x - (float(x * quadSize_) + qs * 0.5f);
			if (dx * dx + dzSq < maxSqLength) cell(z * numQuadsX_ + x);
		}
	}
}

void Sim::GetQuads(Vec3 pos, float radius, std::vector<int>& out) const {
	out.clear();
	ForQuads(pos, radius, [&out](int qi) { out.push_back(qi); });
}

void Sim::RemoveUnitFromQuads(Unit& u) {
	SettleTargeting();
	for (const int qi : u.quads) QuadDrop(qi, u);
	u.quads.clear();
	u.quadCount = 0;
}

void Sim::QuadAdd(int qi, Unit& u) {
	SettleTargeting();
	if (u.quads.empty()) u.quadAlly = uint8_t(u.allyTeam & 7);
	quadUnits_[size_t(qi)].push_back(u.id);
	if (quadAllies_[size_t(qi)].n[u.quadAlly]++ == 0) QuadBit(u.quadAlly, qi, true);
	QuadBit(QUAD_ANY, qi, true);
}

void Sim::QuadDrop(int qi, Unit& u) {
	SettleTargeting();
	std::vector<int>& cell = quadUnits_[size_t(qi)];
	const auto it = std::find(cell.begin(), cell.end(), u.id);
	if (it == cell.end()) return;
	*it = cell.back();
	cell.pop_back();
	if (--quadAllies_[size_t(qi)].n[u.quadAlly] == 0) QuadBit(u.quadAlly, qi, false);
	if (cell.empty()) QuadBit(QUAD_ANY, qi, false);
}

void Sim::MovedUnit(Unit& u) {
	SettleTargeting();
	ScratchList quads(*this);
	GetQuads(u.pos, u.radius, quads.list);
	if (quads.list == u.quads) return;

	RemoveUnitFromQuads(u);
	for (const int qi : quads.list) QuadAdd(qi, u);
	u.quads = quads.list;
	u.quadCount = uint8_t(std::min<size_t>(u.quads.size(), 255));
}

void Sim::UpdateCollisionMap(Unit& u) {
	// each unit refreshes its cells only every few frames
	if (((frame_ + u.id) % rules_.unitQuadPositionUpdateRate) != 0) return;
	if (!u.pos.Equals(u.oldCollisionUpdatePos)) {
		u.oldCollisionUpdatePos = u.pos;
		MovedUnit(u);
	}
}

namespace {

// A feature that stands in several cells is found once: in the first of them that is
// among the query's. (Both lists are row by row, and the feature is in the cells of
// its own.)
inline bool FoundAlready(const Feature& o, int qi, const std::vector<int>& quads) {
	for (const int earlier : o.quads) {
		if (earlier >= qi) return false;
		if (std::binary_search(quads.begin(), quads.end(), earlier)) return true;
	}
	return false;
}

}  // namespace

// Has this query found it already? Only who stands in several cells can be met
// twice, and the mark is the asker's, not on the unit: any thread may ask.
inline bool Sim::FoundBefore(const Unit& o, CollisionScratch& scratch) const {
	if (o.quadCount <= 1) return false;
	uint32_t& mark = scratch.stamps[size_t(o.id)];
	if (mark == scratch.stamp) return true;
	mark = scratch.stamp;
	return false;
}

void Sim::SnapshotQuads(bool collisions) {
	const size_t cells = quadUnits_.size();
	quadStarts_.resize(cells + 1);
	quadEntries_.clear();
	uint32_t i = 0;
	size_t next = 0;                // the first cell whose start is not written yet
	for (int z = 0; z < numQuadsZ_; ++z) {
		for (int word = 0; word < quadRowWords_; ++word) {
			for (uint64_t bits = quadBits_[QUAD_ANY][size_t(z * quadRowWords_ + word)]; bits != 0; bits &= bits - 1) {
				const size_t qi = size_t(z) * size_t(numQuadsX_) + size_t(word * 64 + std::countr_zero(bits));
				// (the empty ones before it begin where it does)
				for (; next <= qi; ++next) quadStarts_[next] = i;
				const std::vector<int>& cell = quadUnits_[qi];
				quadEntries_.resize(size_t(i) + cell.size());
				if (collisions) {
					quadX_.resize(quadEntries_.size());
					quadZ_.resize(quadEntries_.size());
					quadReach_.resize(quadEntries_.size());
					quadSep_.resize(quadEntries_.size());
				}
				for (const int id : cell) {
					const Unit& u = units_[size_t(id)];
					QuadEntry& e = quadEntries_[i];
					e.pos = u.pos;
					e.radius = u.radius;
					e.id = id;
					e.cells = u.quadCount;
					if (collisions) {
						const MoveDef* md = u.moveDef;
						e.mobile = uint16_t(md != nullptr);
						e.collRadius = (md != nullptr) ? md->FootprintMaxInteriorRadius() : UnitFootprintMaxInteriorRadius(u);
						e.separation = u.def->separationDistance;
						quadX_[i] = e.pos.x;
						quadZ_[i] = e.pos.z;
						quadReach_[i] = e.collRadius;
						quadSep_[i] = e.separation;
					}
					++i;
				}
			}
		}
	}
	for (; next <= cells; ++next) quadStarts_[next] = i;
}

// Every unit `hit` (a test of an entry) takes, in the order of the quad field.
template <typename Hit>
void Sim::QuerySnapshot(const Vec3& pos, float radius, CollisionScratch& scratch, Hit&& hit) const {
	if (scratch.stamps.size() < units_.size()) scratch.stamps.resize(units_.size(), 0);
	if (++scratch.stamp == 0) { std::fill(scratch.stamps.begin(), scratch.stamps.end(), 0u); scratch.stamp = 1; }
	scratch.units.clear();
	ForQuads(pos, radius, [&](int qi) {
		for (uint32_t i = quadStarts_[size_t(qi)], end = quadStarts_[size_t(qi) + 1]; i < end; ++i) {
			const QuadEntry& e = quadEntries_[i];
			if (!hit(e)) continue;
			if (e.cells > 1) {
				uint32_t& mark = scratch.stamps[size_t(e.id)];
				if (mark == scratch.stamp) continue;
				mark = scratch.stamp;
			}
			scratch.units.push_back(e.id);
		}
	});
}

template <typename Near, typename Hit>
void Sim::QuerySnapshotNear(const Vec3& pos, float radius, CollisionScratch& scratch, Near&& near, Hit&& hit) const {
	constexpr uint32_t ROW = 32;
	if (scratch.stamps.size() < units_.size()) scratch.stamps.resize(units_.size(), 0);
	if (++scratch.stamp == 0) { std::fill(scratch.stamps.begin(), scratch.stamps.end(), 0u); scratch.stamp = 1; }
	scratch.units.clear();
	ForQuads(pos, radius, [&](int qi) {
		for (uint32_t first = quadStarts_[size_t(qi)], end = quadStarts_[size_t(qi) + 1]; first < end; first += ROW) {
			const uint32_t count = std::min(end - first, ROW);
			uint8_t flags[ROW];
			near(first, count, flags);
			for (uint32_t k = 0; k < count; ++k) {
				if (flags[k] == 0) continue;
				const QuadEntry& e = quadEntries_[first + k];
				if (!hit(e)) continue;
				if (e.cells > 1) {
					uint32_t& mark = scratch.stamps[size_t(e.id)];
					if (mark == scratch.stamp) continue;
					mark = scratch.stamp;
				}
				scratch.units.push_back(e.id);
			}
		}
	});
}

void Sim::QuadUnitsExact(const Vec3& pos, float radius, CollisionScratch& scratch, std::vector<int>& out) const {
	out.clear();
	if (scratch.stamps.size() < units_.size()) scratch.stamps.resize(units_.size(), 0);
	if (++scratch.stamp == 0) { std::fill(scratch.stamps.begin(), scratch.stamps.end(), 0u); scratch.stamp = 1; }
	GetQuads(pos, radius, scratch.quads);
	for (const int qi : scratch.quads) {
		for (const int id : quadUnits_[size_t(qi)]) {
			const Unit& o = units_[size_t(id)];
			const float totRad = radius + o.radius;
			if (pos.SqDistance2D(o.pos) >= totRad * totRad) continue;
			if (FoundBefore(o, scratch)) continue;
			out.push_back(id);
		}
	}
}

void Sim::QuadSolidsExact(const Vec3& pos, float radius, CollisionScratch& scratch, std::vector<int>& out) const {
	out.clear();
	if (scratch.stamps.size() < units_.size()) scratch.stamps.resize(units_.size(), 0);
	if (++scratch.stamp == 0) { std::fill(scratch.stamps.begin(), scratch.stamps.end(), 0u); scratch.stamp = 1; }
	GetQuads(pos, radius, scratch.quads);
	for (const int qi : scratch.quads) {
		for (const int id : quadUnits_[size_t(qi)]) {
			const Unit& o = units_[size_t(id)];
			if ((pos - o.pos).SqLength() >= Square(radius + o.radius)) continue;
			if (FoundBefore(o, scratch)) continue;
			out.push_back(id);
		}
	}
}

void Sim::QuadFeaturesExact(const Vec3& pos, float radius, std::vector<int>& quads, std::vector<int>& out, bool spherical) const {
	out.clear();
	GetQuads(pos, radius, quads);
	for (const int qi : quads) {
		for (const int id : quadFeatures_[size_t(qi)]) {
			const Feature& o = features_[size_t(featureIndex_[size_t(id)])];
			const float totRad = radius + o.radius;
			if ((spherical ? (pos - o.pos).SqLength() : pos.SqDistance2D(o.pos)) >= totRad * totRad) continue;
			if (FoundAlready(o, qi, quads)) continue;
			out.push_back(id);
		}
	}
}

// ---- what blocks what ------------------------------------------------------

bool Sim::IsNonBlocking(const Unit& collidee, const Unit& collider, bool heightChecks) const {
	if (&collider == &collidee) return true;
	const Vec3& p = collidee.pos;
	if (p.x < 0.0f || p.x > map_.MaxX() || p.z < 0.0f || p.z > map_.MaxZ()) return true;
	// same if obstacle is not currently marked on blocking-map (a mobile unit
	// taken off it: Spring.SetUnitBlocking, see Sim::SetFactoryUnblocking)
	if (!collidee.solidObjects) return true;
	if (collidee.IsMobile() ? !collidee.groundBlocking : !collidee.blocksAsStructure) return true;

	const bool collideeUnderWater = collidee.underWater;
	const bool collideeIsSub = (collidee.moveDef != nullptr) && collidee.moveDef->isSubmarine;

	if (!heightChecks) {
		if (collider.moveDef->isSubmarine) return (!collideeUnderWater && !collideeIsSub);
		// no height to go by, so everything above and below water blocks a
		// unit that follows the ground
		if (collider.moveDef->followGround) return false;
		return (collideeUnderWater || collideeIsSub);
	}

	// with heights known, things in water at clearly different depths pass
	if (collider.pos.y <= 0.0f && collidee.pos.y <= 0.0f) {
		// (a mobile unit's is its move class's, which goes by the footprint)
		if ((collider.pos.y + collider.moveDef->height) < collidee.pos.y) return true;
		const float collideeHeight = (collidee.moveDef != nullptr) ? collidee.moveDef->height : Fabs(collidee.def->height);
		if ((collidee.pos.y + collideeHeight) < collider.pos.y) return true;
	}
	return false;
}

bool Sim::StructureAt(int sx, int sz, const Unit& ignore) const {
	// squares off the map count as blocked (the engine's BLOCK_IMPASSABLE)
	if (!map_.SquareInMap(sx, sz)) return true;
	int count = path_.BlockCount(*ignore.moveDef, sx, sz);
	if (ignore.blocksAsStructure
	    && sx >= ignore.blockSx && sx < ignore.blockSx + ignore.def->xsize
	    && sz >= ignore.blockSz && sz < ignore.blockSz + ignore.def->zsize) {
		--count;                           // a unit never blocks itself
	}
	if (count > 0) return true;
	// a feature this unit cannot crush blocks like a structure
	return path_.FeatureBlocks(*ignore.moveDef, sx, sz);
}

bool Sim::TestMoveSquare(const Unit& u, const Vec3& pos, const Vec3& dir, bool testTerrain, bool testObjects, bool centerOnly) const {
	const MoveDef& md = *u.moveDef;
	const int xmid = ToSquare(pos.x / float(SQUARE_SIZE));
	const int zmid = ToSquare(pos.z / float(SQUARE_SIZE));
	const int spread = centerOnly ? 0 : 1;
	const int xmin = xmid - md.xsizeh * spread, xmax = xmid + md.xsizeh * spread;
	const int zmin = zmid - md.zsizeh * spread, zmax = zmid + md.zsizeh * spread;

	bool ok = true;
	if (testTerrain) {
		for (int z = zmin; ok && z <= zmax; ++z) {
			for (int x = xmin; ok && x <= xmax; ++x) {
				ok = (SquareSpeedMod(md, map_, rules_, x, z, dir) > 0.0f);
			}
		}
	}
	if (testObjects && ok) {
		for (int z = zmin; ok && z <= zmax; ++z) {
			for (int x = xmin; ok && x <= xmax; ++x) {
				if (map_.SquareInMap(x, z) && StructureAt(x, z, u)) ok = false;
			}
		}
	}
	return ok;
}

// ---- steering around other units ------------------------------------------

void Sim::UpdateObstacleAvoidance(Unit& u, CollisionScratch& scratch) {
	GroundMover& m = u.mover;
	const MoveDef& md = *u.moveDef;

	const bool wantReverse = WantReverse(u, m.waypointDir, m.flatFrontDir);
	const Vec3 rawWantedDir = m.waypointDir * (wantReverse ? -1.0f : 1.0f);
	// at the goal, keep facing forward instead of chasing the waypoint
	const Vec3 desiredDir = Mix(m.flatFrontDir, rawWantedDir, m.atGoal ? 0.0f : 1.0f);

	// only a unit that wants to move steers
	if (m.pathID == 0) {               // WantToStop()
		m.lastAvoidanceDir = m.flatFrontDir;
		return;
	}

	// the full check runs every few frames, staggered per unit
	if (((frame_ + u.id) % rules_.groundUnitCollisionAvoidanceUpdateRate) != 0) {
		if (!m.avoidingUnits) m.lastAvoidanceDir = desiredDir;
		return;
	}

	Vec3 avoidanceVec;
	Vec3 avoidanceDir = desiredDir;
	m.avoidingUnits = false;
	m.lastAvoidanceDir = desiredDir;

	// facing away from where it wants to go: steering around things would
	// fight the turn toward the waypoint
	if (u.frontdir.Dot(desiredDir) < 0.0f) return;

	constexpr float AVOIDER_DIR_WEIGHT = 1.0f;
	constexpr float DESIRED_DIR_WEIGHT = 0.5f;
	constexpr float LAST_DIR_MIX_ALPHA = 0.7f;
	const float MAX_AVOIDEE_COSINE = Cos(120.0f * DEG_TO_RAD);

	const float avoidanceRadius = std::max(m.currentSpeed, 1.0f) * (u.radius * 2.0f);
	const float avoiderRadius = md.FootprintMinExteriorRadius();

	// (QuadSolidsExact)
	QuerySnapshot(u.pos, avoidanceRadius, scratch, [&u, avoidanceRadius](const QuadEntry& e) {
		return !((u.pos - e.pos).SqLength() >= Square(avoidanceRadius + e.radius));
	});
	for (const int id : scratch.units) {
		const Unit& avoidee = units_[size_t(id)];
		if (&avoidee == &u) continue;
		// statics are the pathfinder's business
		if (avoidee.moveDef == nullptr) continue;
		// nothing off the ground: aircraft, and ground units thrown up or
		// skidding off a blast (IsInAir, IsFlying)
		if (avoidee.inAir || avoidee.cs.flying) continue;
		const Vec3 avoideeVector = (u.pos + u.speed) - (avoidee.pos + avoidee.speed);

		const float avoideeRadius = avoidee.moveDef->FootprintMinExteriorRadius();
		const float avoidanceRadiusSum = avoiderRadius + avoideeRadius;
		const float avoideeDistSq = avoideeVector.SqLength();
		const float avoideeDist = Sqrt(avoideeDistSq) + 0.01f;

		// (in the order of what it costs to find out; each only reads)
		if (avoideeDistSq >= Square(std::max(m.currentSpeed, 1.0f) * float(GAME_SPEED) + avoidanceRadiusSum)) continue;
		if (avoideeDistSq >= u.pos.SqDistance2D(m.goalPos)) continue;
		// ignore units more than 120 degrees off the nose
		if (u.frontdir.Dot(-(avoideeVector / avoideeDist)) < MAX_AVOIDEE_COSINE) continue;

		if (IsNonBlocking(avoidee, u, true)) continue;
		// (units are never crushable here, so nothing is skipped as crushable)
		// idle allied units get pushed aside by the collision code instead
		const bool avoideeMovable = !avoidee.mover.pushResistant;
		if (avoideeMovable) {
			if (!md.avoidMobilesOnPath || (!avoidee.moving && avoidee.allyTeam == u.allyTeam)) continue;
		}

		const float avoidanceMassSum = u.mass + avoidee.mass;
		const float avoideeMassScale = avoidee.mass / avoidanceMassSum;

		float avoiderTurnSign = -SignPM(avoidee.pos.Dot(u.rightdir) - u.pos.Dot(u.rightdir));
		const float avoideeTurnSign = -SignPM(u.pos.Dot(avoidee.rightdir) - avoidee.pos.Dot(avoidee.rightdir));

		// strongest when the two face each other
		const float avoidanceCosAngle = Clamp(u.frontdir.Dot(avoidee.frontdir), -1.0f, 1.0f);
		const float avoidanceResponse = (1.0f - avoidanceCosAngle * 1.0f) + 0.1f;
		const float avoidanceFallOff = (1.0f - std::min(1.0f, avoideeDist / (5.0f * avoidanceRadiusSum)));

		// head-on, both should turn the same way
		if (avoidanceCosAngle < 0.0f) avoiderTurnSign = std::max(avoiderTurnSign, avoideeTurnSign);

		avoidanceDir = u.rightdir * AVOIDER_DIR_WEIGHT * avoiderTurnSign;
		avoidanceVec += (avoidanceDir * avoidanceResponse * avoidanceFallOff * avoideeMassScale);
		m.avoidingUnits = true;
	}

	// blend the wanted and the avoiding direction, then smooth with the last
	avoidanceDir = Mix(desiredDir, avoidanceVec, DESIRED_DIR_WEIGHT).Normalized();
	avoidanceDir = Mix(avoidanceDir, m.lastAvoidanceDir, LAST_DIR_MIX_ALPHA).Normalized();
	m.lastAvoidanceDir = avoidanceDir;
}

// ---- collisions -------------------------------------------------------------

// Every unit works out its pushes from where all stand; nothing is moved yet, and
// what one unit's look at (positions, waypoints of the frame before) none of the
// others' writes. So the units are shared out among the workers; the features met
// are reported in the units' order afterwards.
void Sim::HandleAllObjectCollisions() {
	featureCrushEvents_.clear();
	featureMoveEvents_.clear();
	collisionScratch_.resize(size_t(workers_.Threads()));
	SnapshotQuads(true);
	workers_.Run(active_.size(), 16, 64, [this](int worker, size_t begin, size_t end) {
		CollisionScratch& scratch = collisionScratch_[size_t(worker)];
		for (size_t i = begin; i < end; ++i) {
			Unit& u = units_[size_t(active_[i])];
			if (u.moveDef == nullptr) continue;
			scratch.order = i;
			HandleObjectCollisions(u, scratch);
		}
	});
	CommitCollisionEvents();
}

void Sim::CommitCollisionEvents() {
	std::vector<std::pair<size_t, std::pair<int, int>>> crush;
	std::vector<std::pair<size_t, FeatureMoveEvent>> moves;
	for (CollisionScratch& s : collisionScratch_) {
		crush.insert(crush.end(), s.crush.begin(), s.crush.end());
		moves.insert(moves.end(), s.moves.begin(), s.moves.end());
		s.crush.clear();
		s.moves.clear();
	}
	const auto byOrder = [](const auto& a, const auto& b) { return a.first < b.first; };
	std::stable_sort(crush.begin(), crush.end(), byOrder);      // (a unit's own stay in the order found: one worker had it)
	std::stable_sort(moves.begin(), moves.end(), byOrder);
	for (const auto& e : crush) featureCrushEvents_.push_back(e.second);
	for (const auto& e : moves) featureMoveEvents_.push_back(e.second);
	if (collisionCallins_) {
		// (lane L)
		std::vector<std::pair<size_t, std::pair<int, int>>> unitHits, featureHits;
		for (CollisionScratch& s : collisionScratch_) {
			unitHits.insert(unitHits.end(), s.unitHits.begin(), s.unitHits.end());
			featureHits.insert(featureHits.end(), s.featureHits.begin(), s.featureHits.end());
			s.unitHits.clear();
			s.featureHits.clear();
		}
		std::stable_sort(unitHits.begin(), unitHits.end(), byOrder);
		std::stable_sort(featureHits.begin(), featureHits.end(), byOrder);
		for (const auto& e : unitHits) unitCollisionEvents_.push_back(e.second);
		for (const auto& e : featureHits) featureCollisionEvents_.push_back(e.second);
	}
}

void Sim::HandleObjectCollisions(Unit& u, CollisionScratch& scratch) {
	if (u.scriptMoveCtrl) return;
	GroundMover& m = u.mover;
	const MoveDef& md = *u.moveDef;

	m.resultantForces = Vec3();
	if (u.beingBuilt) return;
	// CGroundMoveType::UpdateCollisionDetections
	if (u.tr.transporterId >= 0) return;
	if (u.cs.skidding) return;
	if (u.tr.falling) return;

	m.forceFromMovingCollidees = Vec3();
	m.forceFromStaticCollidees = Vec3();

	// the collider's move-class footprint, since it is always mobile
	const float colliderFootPrintRadius = md.FootprintMaxInteriorRadius();
	const float colliderAxisStretchFact = md.FootprintAxisStretchFactor();

	HandleUnitCollisions(u, u.speedLen, colliderFootPrintRadius, colliderAxisStretchFact, scratch);
	HandleFeatureCollisions(u, u.speedLen, colliderFootPrintRadius, scratch);

	if (m.forceStaticObjectCheck) {
		m.positionStuck |= !TestMoveSquare(u, u.pos, u.speed, true, false, true);
		m.positionStuck |= !TestMoveSquare(u, u.pos, u.speed, false, true, false);
		m.forceStaticObjectCheck = false;
	}

	// Apply every push, unless that would put the unit into something static;
	// then only the pushes that come from static things. Keeps units from
	// shoving each other into buildings.
	Vec3 tryForce = m.forceFromStaticCollidees + m.forceFromMovingCollidees;
	const float maxPushForceSq = m.maxSpeed * m.maxSpeed * rules_.maxCollisionPushMultiplier;
	if (tryForce.SqLength() > maxPushForceSq) tryForce = tryForce.Normalized() * m.maxSpeed;

	UpdatePos(u, tryForce, m.resultantForces);

	if (m.resultantForces.Same(Vec3()) && m.positionStuck) {
		m.resultantForces = m.forceFromStaticCollidees;
		if (m.resultantForces.SqLength() > maxPushForceSq) m.resultantForces = m.resultantForces.Normalized() * m.maxSpeed;
	}
}

void Sim::HandleUnitCollisionsAux(Unit& collider, const Unit& collidee) {
	GroundMover& gc = collider.mover;
	const GroundMover& ge = collidee.mover;
	if (!collider.moving || gc.progress != MoveProgress::Active) return;

	auto triggerSkipWayPoint = [&]() { gc.earlyCurrWayPoint.y = -2.0f; };
	auto triggerCallArrived = [&]() {
		gc.atEndOfPath = true;
		gc.atGoal = true;
		gc.pathingArrived = true;
	};
	const float separationDist = std::max(collider.def->separationDistance, collidee.def->separationDistance);

	switch (ge.progress) {
		case MoveProgress::Done: {
			// an idle unit sits on the goal: call it arrived rather than push forever
			if (collidee.moving || !collidee.queue.empty()) return;

			if (IsAtGoalPos(gc, collidee.pos, ge.ownerRadius + separationDist)) {
				triggerCallArrived();
			} else if (gc.currWayPoint.SqDistance2D(collidee.pos) <= Square(ge.ownerRadius + separationDist)) {
				// it sits on the current waypoint: go for the next one
				triggerSkipWayPoint();
				return;
			}
		} break;

		case MoveProgress::Active: {
			// both under way toward the same waypoint (a traffic jam)
			if (ge.currWayPoint.Equals(gc.nextWayPoint)) {
				triggerSkipWayPoint();
				return;
			}
			// several large units around one waypoint can keep each other from
			// touching it; allow a little extra for the diagonal
			constexpr float adjustForDiagonal = 1.45f;
			const bool triggerArrived = IsAtGoalPos(gc, collider.pos, (gc.ownerRadius + separationDist) * adjustForDiagonal)
			                         || IsAtGoalPos(gc, collidee.pos, (ge.ownerRadius + separationDist) * adjustForDiagonal);
			if (triggerArrived) {
				triggerCallArrived();
			} else if (gc.currWayPoint.SqDistance2D(collidee.pos) <= Square((ge.ownerRadius + separationDist) * adjustForDiagonal)) {
				triggerSkipWayPoint();
				return;
			}
		} break;

		default: break;
	}
}

void Sim::HandleUnitCollisions(Unit& collider, float colliderSpeed, float colliderRadius, float colliderStretch, CollisionScratch& scratch) {
	GroundMover& m = collider.mover;
	const MoveDef& colliderMD = *collider.moveDef;
	(void)colliderStretch;                 // only the separating-axis test uses it

	const bool allowPEU = rules_.allowPushingEnemyUnits;

	// a stopped push-resistant unit must not hold others off near narrow ways
	const float colliderSeparationDist = (m.pushResistant && m.pushResistanceBlockActive) ? 0.0f : collider.def->separationDistance;

	// reach far enough for units larger than this one
	const float maxCollisionRadius = colliderRadius + float(defs_.largestFootprintSizeH);
	const float searchRadius = colliderSpeed + maxCollisionRadius + colliderSeparationDist;

	// (QuadSolidsExact: in space; and what is neither touching nor within the
	// separation distance is passed over here, see below: most of what is near)
	const int unloadingTransport = collider.tr.unloadingTransportId;
	// (in the plane and with room to spare: `hit` decides)
	const auto near = [&](uint32_t first, uint32_t count, uint8_t* flags) {
		if (unloadingTransport >= 0) { std::fill(flags, flags + count, uint8_t(1)); return; }
		const float* const qx = quadX_.data() + first;
		const float* const qz = quadZ_.data() + first;
		const float* const reach = quadReach_.data() + first;
		const float* const gap = quadSep_.data() + first;
		const float px = collider.pos.x, pz = collider.pos.z, own = colliderRadius, sep = colliderSeparationDist;
		for (uint32_t k = 0; k < count; ++k) {
			const float dx = px - qx[k], dz = pz - qz[k], r = own + reach[k] + ((sep < gap[k]) ? gap[k] : sep);
			flags[k] = uint8_t(dx * dx + dz * dz <= r * r * 1.001f + 1.0f);
		}
	};
	QuerySnapshotNear(collider.pos, searchRadius, scratch, near, [&](const QuadEntry& e) {
		const Vec3 apartVect = collider.pos - e.pos;
		const float sq = apartVect.SqLength();
		if (sq >= Square(searchRadius + e.radius)) return false;
		if ((sq - Square(colliderRadius + e.collRadius)) <= 0.01f) return true;
		if (e.mobile != 0) {
			const float separation = colliderRadius + e.collRadius + std::max(colliderSeparationDist, e.separation);
			if (apartVect.SqLength2D() <= Square(separation)) return true;
		}
		return unloadingTransport == e.id;
	});

	for (const int id : scratch.units) {
		const Unit& collidee = units_[size_t(id)];
		if (&collidee == &collider) continue;

		const MoveDef* collideeMD = collidee.moveDef;
		const bool collideeMobile = (collideeMD != nullptr);

		const float collDist = collideeMobile ? collideeMD->FootprintMaxInteriorRadius() : UnitFootprintMaxInteriorRadius(collidee);
		const Vec3 separationVect = collider.pos - collidee.pos;
		const float separationSq = Square(colliderRadius + collDist);

		const bool isCollision = ((separationVect.SqLength() - separationSq) <= 0.01f);

		// not touching, but mobile units also keep a separation distance
		float separationDist = 0.0f;
		bool apart = false;
		if (!isCollision && collideeMobile) {
			separationDist = std::max(colliderSeparationDist, collidee.def->separationDistance);
			const float separation = colliderRadius + collDist + separationDist;
			apart = !(separationVect.SqLength2D() <= Square(separation));
		} else if (!isCollision) {
			apart = true;
		}
		// (Recoil's order is the conditions below first. They only read, all but
		// the one about the unit's own transport; most of what was found is apart,
		// and this is the part of it that was looked at already)
		if (apart && collider.tr.unloadingTransportId != collidee.id) continue;

		if (!collidee.solidObjects) continue;
		if (collidee.cs.skidding) continue;
		// (IsFlying)
		if (collidee.cs.flying) continue;

		const bool unloadingCollidee = (collidee.tr.unloadingTransportId == collider.id);
		const bool unloadingCollider = (collider.tr.unloadingTransportId == collidee.id);

		if (unloadingCollider) collider.tr.requestRemoveUnloadTransportId = true;

		if (IsNonBlocking(collidee, collider, colliderMD.overrideUnitWaterline)) continue;

		// disable collisions between collider and collidee
		// if collidee is currently inside any transporter,
		// or if collider is being transported by collidee
		if (collider.tr.transporterId == collidee.id) continue;
		if (collidee.tr.transporterId >= 0) continue;
		// also disable collisions if either party currently
		// has an order to load units
		if (collider.tr.loadingTransportId == collidee.id) continue;
		if (collidee.tr.loadingTransportId == collider.id) continue;

		const float collideeSpeed = collidee.speedLen;
		if (apart) continue;

		if (unloadingCollider) {
			collider.tr.requestRemoveUnloadTransportId = false;
			continue;
		}
		if (unloadingCollidee) continue;

		bool pushCollider = true;
		bool pushCollidee = collideeMobile;
		const bool alliedCollision = (collider.allyTeam == collidee.allyTeam);

		// (lane L) UnitCollisionEvents: only once for each colliding pair of units
		if (collisionCallins_ && isCollision && collider.id < collidee.id) scratch.unitHits.push_back({scratch.order, {collider.id, collidee.id}});

		if (collideeMobile) HandleUnitCollisionsAux(collider, collidee);

		// Enemies do not push each other: each treats the other as a
		// semi-static obstacle. Same when both are push-resistant.
		pushCollider = pushCollider && (alliedCollision || allowPEU);
		pushCollidee = pushCollidee && (alliedCollision || allowPEU);
		pushCollider = pushCollider && (!collider.beingBuilt && !m.pushResistant);
		pushCollidee = pushCollidee && (!collidee.beingBuilt && !collidee.mover.pushResistant);

		const bool isStatic = !collideeMobile || (!pushCollider && !pushCollidee);
		if (isCollision && isStatic) {
			// a building (axis-aligned footprint) or a unit to treat like one
			const bool allowNewPath = (!m.atEndOfPath && !m.atGoal);
			const bool checkYardMap = ((pushCollider || pushCollidee) || collidee.def->isFactory);

			if (HandleStaticObjectCollision(collider, collidee.pos, colliderRadius, collDist, separationVect, allowNewPath, checkYardMap, false)) {
				ReRequestPath(collider, false);
			}
			continue;
		}

		const bool moveCollider = (pushCollider || !pushCollidee);
		if (moveCollider) {
			if (isCollision) {
				m.forceFromMovingCollidees += CalculatePushVector(colliderSpeed, colliderRadius, collideeSpeed, collDist, separationVect, collider, collidee);
			} else {
				// apart, but closer than the separation distance: ease away
				m.forceFromMovingCollidees += CalculatePushVector(colliderSpeed, colliderRadius + separationDist * 0.5f,
				                                                   collideeSpeed, collDist + separationDist * 0.5f, separationVect, collider, collidee);
			}
		}
	}
}

Vec3 Sim::CalculatePushVector(float colliderSpeed, float colliderRadius, float collideeSpeed, float collideeRadius,
                              const Vec3& separationVect, const Unit& collider, const Unit& collidee) const {
	const bool allowUCO = rules_.allowUnitCollisionOverlap;
	const float colliderRelRadius = colliderRadius / (colliderRadius + collideeRadius);
	const float collideeRelRadius = collideeRadius / (colliderRadius + collideeRadius);
	const float collisionRadiusSum = allowUCO ? (colliderRadius * colliderRelRadius + collideeRadius * collideeRelRadius)
	                                          : (colliderRadius + collideeRadius);

	const float sepDistance = separationVect.Length() + 0.1f;
	const float penDistance = std::max(collisionRadiusSum - sepDistance, 1.0f);
	const float sepResponse = std::min(float(SQUARE_SIZE) * 2.0f, penDistance * 0.5f);

	const Vec3 sepDirection = separationVect / sepDistance;
	const Vec3 colResponseVec = Vec3(sepDirection.x * 1.0f, sepDirection.y * 0.0f, sepDirection.z * 1.0f) * sepResponse;

	const float m1 = collider.mass;
	const float m2 = collidee.mass;
	const float v1 = std::max(1.0f, colliderSpeed);
	const float v2 = std::max(1.0f, collideeSpeed);
	// a unit hit side-on gives way more than one hit along its axis
	const float c1 = 1.0f + (1.0f - Fabs(collider.frontdir.Dot(-sepDirection))) * 5.0f;
	const float c2 = 1.0f + (1.0f - Fabs(collidee.frontdir.Dot(sepDirection))) * 5.0f;
	// weighted, then relative momenta
	const float s1 = m1 * v1 * c1;
	const float s2 = m2 * v2 * c2;
	const float r1 = s1 / (s1 + s2 + 1.0f);
	const float r2 = s2 / (s1 + s2 + 1.0f);

	const float colliderMassScale = Clamp(1.0f - r1, 0.01f, 0.99f) * (allowUCO ? (1.0f / colliderRelRadius) : 1.0f);
	const float colliderSlideSign = SignPM(separationVect.Dot(collider.rightdir));

	const Vec3 colliderPushVec = colResponseVec * colliderMassScale;
	const Vec3 colliderSlideVec = collider.rightdir * colliderSlideSign * (1.0f / penDistance) * r2;
	return colliderPushVec + colliderSlideVec;
}

// Units meeting features (CGroundMoveType::HandleFeatureCollisions). A feature
// the unit can crush is reported for crushing and otherwise ignored; one it
// cannot is slid around square by square, like a building.
void Sim::HandleFeatureCollisions(Unit& collider, float colliderSpeed, float colliderRadius) {
	collisionScratch_.resize(size_t(workers_.Threads()));
	HandleFeatureCollisions(collider, colliderSpeed, colliderRadius, collisionScratch_[0]);
	CommitCollisionEvents();
}

void Sim::HandleFeatureCollisions(Unit& collider, float colliderSpeed, float colliderRadius, CollisionScratch& scratch) {
	GroundMover& m = collider.mover;
	const MoveDef& colliderMD = *collider.moveDef;

	QuadFeaturesExact(collider.pos, colliderSpeed + (colliderRadius * 2.0f), scratch.quads, scratch.features, true);

	for (const int fid : scratch.features) {
		const Feature& collidee = features_[size_t(featureIndex_[size_t(fid)])];

		// the feature's own footprint as radius
		const float collideeRadius = float(std::max(collidee.xsize, collidee.zsize)) * 0.5f * float(SQUARE_SIZE);
		const Vec3 separationVect = collider.pos - collidee.pos;
		if ((separationVect.SqLength() - Square(colliderRadius + collideeRadius)) > 0.01f) continue;

		if (FeatureIsNonBlocking(collidee, collider, colliderMD.overrideUnitWaterline)) continue;

		if (!FeatureCrushResistant(colliderMD, collidee)) scratch.crush.push_back({scratch.order, {collider.id, collidee.id}});
		// (lane L) FeatureCollisionEvents
		if (collisionCallins_) scratch.featureHits.push_back({scratch.order, {collider.id, collidee.id}});

		// a wreck that is moving (it sinks to the ground where it fell, or was
		// thrown: PSTATE_BIT_MOVING) is pushed aside
		if (Vec3(collidee.cs.speedX, collidee.speedY, collidee.cs.speedZ).Length() != 0.0f) {
			HandleMovingFeatureCollision(collider, collidee, colliderSpeed, colliderRadius, collideeRadius, separationVect, scratch);
			continue;
		}

		if (HandleStaticObjectCollision(collider, collidee.pos, colliderRadius, collideeRadius, separationVect,
		                                (!m.atEndOfPath && !m.atGoal), true, false)) {
			ReRequestPath(collider, false);
		}
	}
}

bool Sim::HandleStaticObjectCollision(Unit& collider, const Vec3& collideePos, float colliderRadius, float collideeRadius,
                                      const Vec3& separationVector, bool canRequestPath, bool checkYardMap, bool checkTerrain) {
	GroundMover& m = collider.mover;
	const MoveDef& colliderMD = *collider.moveDef;

	if (checkTerrain && !collider.moving) return false;

	const Vec3& pos = collider.pos;
	const Vec3& vel = collider.speed;
	const Vec3& rgt = collider.rightdir;

	// radius of a square: sqrt(2 * (SQUARE_SIZE / 2)^2)
	constexpr float squareRadius = 5.656854249492381f;

	Vec3 strafeVec, bounceVec, summedVec;

	if (checkYardMap || checkTerrain) {
		Vec3 sqrSumPosition;               // y stays 0
		float sqrPenDistanceSum = 0.0f, sqrPenDistanceCount = 0.0f;

		float intersectDistance = 0.0f;
		float intersectSqrCount = 0.0f;
		Vec3 intersectSqrSumPosition;

		const Vec3 rightDir2D = rgt.Flat().Normalized();

		const int xmid = ToSquare((pos.x + vel.x) / float(SQUARE_SIZE));
		const int zmid = ToSquare((pos.z + vel.z) / float(SQUARE_SIZE));
		const int xsquare = ToSquare(pos.x / float(SQUARE_SIZE));
		const int zsquare = ToSquare(pos.z / float(SQUARE_SIZE));

		const int realMinX = xsquare + (-colliderMD.xsizeh);
		const int realMinZ = zsquare + (-colliderMD.zsizeh);
		const int realMaxX = xsquare + colliderMD.xsizeh;
		const int realMaxZ = zsquare + colliderMD.zsizeh;

		// terrain is only bounced off under the center square unless the move
		// class asks for more; structures always use the whole footprint
		const int wide = (checkYardMap || (checkTerrain && colliderMD.allowTerrainCollisions)) ? 1 : 0;
		const int xsh = colliderMD.xsizeh * wide;
		const int zsh = colliderMD.zsizeh * wide;
		const int intersectSize = colliderMD.xsize;

		const int xmin = std::min(-1, -xsh), xmax = std::max(1, xsh);
		const int zmin = std::min(-1, -zsh), zmax = std::max(1, zsh);

		// treat each blocked square under the footprint as something to
		// separate from, and sum the responses
		for (int z = zmin; z <= zmax; z++) {
			for (int x = xmin; x <= xmax; x++) {
				const int xabs = xmid + x;
				const int zabs = zmid + z;

				if (checkTerrain && (SquareSpeedMod(colliderMD, map_, rules_, xabs, zabs) > 0.0f)) continue;
				if (checkYardMap && !StructureAt(xabs, zabs, collider)) continue;

				const Vec3 squarePos(float(xabs * SQUARE_SIZE + (SQUARE_SIZE >> 1)), pos.y, float(zabs * SQUARE_SIZE + (SQUARE_SIZE >> 1)));
				const Vec3 squareVec = pos - squarePos;

				const float squareColRadiusSum = colliderRadius + squareRadius;
				const float squareSepDistance = squareVec.Length2D() + 0.1f;
				const float squarePenDistance = std::min(squareSepDistance - squareColRadiusSum, 0.0f);

				// (compares the loop offset with absolute squares, as the engine does)
				if (x >= realMinX && x <= realMaxX && z >= realMinZ && z <= realMaxZ) {
					if (intersectSize > 1) {
						intersectDistance = std::min(intersectDistance, squarePenDistance);
						intersectSqrSumPosition += squarePos.Flat();
						intersectSqrCount += 1.0f;
					}
					if (checkYardMap && !m.positionStuck) m.positionStuck = true;
				}

				// squares behind the direction of travel do not count
				if (squareVec.Dot(vel) > 0.0f) continue;

				bounceVec += (rightDir2D * (rightDir2D.Dot(squareVec / squareSepDistance)));

				sqrPenDistanceSum += squarePenDistance;
				sqrPenDistanceCount += 1.0f;
				sqrSumPosition += squarePos.Flat();
			}
		}

		// straight out of the static object, so the two do not intersect
		if (intersectSqrCount > 0.0f) {
			intersectSqrSumPosition *= (1.0f / intersectSqrCount);
			const float pushSpeed = std::min(-intersectDistance, m.maxSpeed);
			const Vec3 pushOutVec = (pos - intersectSqrSumPosition).Flat().Normalized() * pushSpeed;
			m.forceFromStaticCollidees += pushOutVec;
		}

		// and sideways, to go left or right around it
		if (sqrPenDistanceCount > 0.0f) {
			sqrSumPosition *= (1.0f / sqrPenDistanceCount);
			sqrPenDistanceSum *= (1.0f / sqrPenDistanceCount);

			const float strafeSign = -SignPM(sqrSumPosition.Dot(rightDir2D) - pos.Dot(rightDir2D));
			const float bounceSign = SignPM(rightDir2D.Dot(bounceVec));
			const float strafeScale = std::min(std::max(m.currentSpeed * 0.0f, m.maxSpeedDef), std::max(0.1f, -sqrPenDistanceSum * 0.5f));
			const float bounceScale = std::min(std::max(m.currentSpeed * 0.0f, m.maxSpeedDef), std::max(0.1f, -sqrPenDistanceSum * 0.5f));

			// in FPS mode, normalize {strafe,bounce}Scale and multiply by maxSpeedDef
			// (otherwise it would be possible to slide along map edges at above-normal speeds)
			const float fps = collider.dc.active ? 1.0f : 0.0f;
			const float fpsStrafeScale = (strafeScale / (strafeScale + bounceScale)) * m.maxSpeedDef;
			const float fpsBounceScale = (bounceScale / (strafeScale + bounceScale)) * m.maxSpeedDef;
			strafeVec = (rightDir2D * strafeSign) * Mix(strafeScale, fpsStrafeScale, fps);
			bounceVec = (rightDir2D * bounceSign) * Mix(bounceScale, fpsBounceScale, fps);
			summedVec = strafeVec + bounceVec;
			m.forceFromStaticCollidees += summedVec;
			m.limitSpeedForTurning = 2;
		}

		return (canRequestPath && !summedVec.Equals(Vec3()));
	}

	{
		const float colRadiusSum = colliderRadius + collideeRadius;
		const float sepDistance = separationVector.Length() + 0.1f;
		const float penDistance = std::min(sepDistance - colRadiusSum, 0.0f);
		const float colSlideSign = -SignPM(collideePos.Dot(rgt) - pos.Dot(rgt));

		const float strafeScale = std::min(m.currentSpeed, std::max(0.0f, -penDistance * 0.5f)) * 1.0f;
		const float bounceScale = std::min(m.currentSpeed, std::max(0.0f, -penDistance)) * 1.0f;

		strafeVec = (rgt * colSlideSign) * strafeScale;
		bounceVec = (separationVector / sepDistance) * bounceScale;
		summedVec = strafeVec + bounceVec;
		m.forceFromStaticCollidees += summedVec;
		m.limitSpeedForTurning = 2;

		return (canRequestPath && (penDistance < 0.0f));
	}
}

}  // namespace barsim
