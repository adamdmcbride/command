// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Map features: trees, rocks, wrecks, geothermal vents (Recoil's CFeature and
// CFeatureHandler, plus the part of CMoveMath that decides what a feature
// does to a unit). What they do in this slice:
//
//   - a collidable feature marks its footprint on the blocking map. Whether
//     that stops a unit depends on the unit: a move class whose crushStrength
//     reaches the feature's crushResistance paths and drives straight through
//     it, every other one paths around it and slides off it like a building.
//   - a unit that touches a feature it can crush kills it. Most features
//     leave their death feature (if any) and are gone. Trees follow BAR's
//     tree feller gadget instead: they stop blocking at once, fall over and
//     are removed a few seconds later.
//
//   - a feature that is above the ground falls to it (CFeature::Update). BAR's
//     maps create their features 5 elmos up, so every one of them falls
//     during the first ten frames of a match, and on each of those frames it
//     is taken off the blocking map and put back, which queues its part of
//     the pathfinder's quad trees for an update again. That queue is worked
//     off slowly (QTPFS::PathManager::Update), so for the first 330 to 400
//     frames of a match the pathfinder learns late of anything built.
//
// Not ported yet: features that move sideways (wrecks keep the dead unit's
// speed in Recoil, falling trees can be pushed), resurrection, fire, and
// damage from weapons.
#include "barsim/sim.h"

#include <algorithm>
#include <limits>

namespace barsim {

namespace {

constexpr int MAX_FEATURES = 1 << 20;

// How long BAR's tree feller takes (luarules/gadgets/gfx_tree_feller.lua).
constexpr float TREE_FALL_FRAMES = 55.0f;
constexpr float TREE_SINK_DELAY_FRAMES = 100.0f;
constexpr float TREE_SINK_DEPTH = 48.0f;

float BlockValue(const Feature& f) {
	return f.crushable ? f.crushResistance : std::numeric_limits<float>::max();
}

}  // namespace

Feature* Sim::FindFeature(int featureId) {
	if (featureId < 0 || featureId >= int(featureIndex_.size())) return nullptr;
	const int index = featureIndex_[size_t(featureId)];
	return index >= 0 ? &features_[size_t(index)] : nullptr;
}

const Feature* Sim::GetFeature(int featureId) const {
	if (featureId < 0 || featureId >= int(featureIndex_.size())) return nullptr;
	const int index = featureIndex_[size_t(featureId)];
	return index >= 0 ? &features_[size_t(index)] : nullptr;
}

std::vector<int> Sim::FeatureIds() const {
	std::vector<int> ids;
	ids.reserve(features_.size());
	for (const Feature& f : features_) ids.push_back(f.id);
	std::sort(ids.begin(), ids.end());
	return ids;
}

int Sim::CreateFeature(int featureDefIndex, float x, float z, int16_t heading, std::string* error, int requestedId, int team) {
	return CreateFeatureAbove(featureDefIndex, x, z, 0.0f, heading, error, requestedId, team);
}

// Spring.CreateFeature(def, x, y, z, heading): at the height given
int Sim::CreateFeatureAt(int featureDefIndex, const Vec3& pos, int16_t heading, std::string* error, int requestedId, int team) {
	if (!(pos.y == pos.y)) { if (error) *error = "height is not a number"; return -1; }
	const float y = pos.y;
	createFeatureY_ = &y;
	const int id = CreateFeatureAbove(featureDefIndex, pos.x, pos.z, 0.0f, heading, error, requestedId, team);
	createFeatureY_ = nullptr;
	return id;
}

int Sim::CreateFeatureAbove(int featureDefIndex, float x, float z, float heightAboveGround, int16_t heading,
                            std::string* error, int requestedId, int team) {
	auto fail = [&](const char* why) { if (error) *error = why; return -1; };
	SettleTargeting();
	if (!ready_) return fail("sim not initialised");
	if (featureDefIndex < 0 || featureDefIndex >= int(defs_.featureDefs.size())) return fail("unknown feature definition");
	if (requestedId >= MAX_FEATURES) return fail("requested feature id is too large");
	if (requestedId >= 0 && GetFeature(requestedId) != nullptr) return fail("requested feature id is in use");

	const FeatureDef& fd = defs_.featureDefs[size_t(featureDefIndex)];
	// CFeatureHandler::AddFeature: idPool.AssignID. With the engine's shuffled
	// pool set up (SetUnitIdPool) a new feature gets the next id of it, and a
	// feature created with a recorded id takes that id out of it.
	if (featureIdPool_.Initialized()) {
		if (requestedId < 0) {
			// CFeatureHandler::CanAddFeature (Recoil 2026.11.06, fb7bc3dde): no
			// feature when every id is in use. Recoil before it read past its
			// empty pool and made duplicate ids; no version is copied in that.
			if (featureIdPool_.IsEmpty()) return fail("feature limit reached");
			requestedId = int(featureIdPool_.ExtractID());
		} else if (requestedId < 32000 && featureIdPool_.HasID(uint32_t(requestedId))) {
			featureIdPool_.ReserveID(uint32_t(requestedId));
		}
	}
	const int id = (requestedId >= 0) ? requestedId : nextFeatureId_;
	if (id >= MAX_FEATURES) return fail("feature limit reached");
	nextFeatureId_ = std::max(nextFeatureId_, id + 1);

	Feature f;
	f.id = id;
	f.defIndex = featureDefIndex;
	f.def = &fd;
	f.team = team;
	f.heading = heading;
	f.mass = fd.mass;
	f.health = fd.health;
	f.crushResistance = fd.crushResistance;
	f.xsize = fd.xsize;
	f.zsize = fd.zsize;
	f.radius = fd.radius;
	f.height = fd.height;
	f.collidable = fd.collidable;
	f.resources = {fd.metal, fd.energy};

	// on the map (CFeature::Initialize clamps the position); the height is
	// what the caller asks for, as with Spring.CreateFeature: on the ground, or
	// above it, from where the feature update lets it fall
	if (!(heightAboveGround == heightAboveGround)) return fail("height is not a number");
	f.pos.x = Clamp(x, 0.0f, map_.MaxX());
	f.pos.z = Clamp(z, 0.0f, map_.MaxZ());
	// (CreateFeatureAt: the height as given, as Spring.CreateFeature takes it)
	f.pos.y = (createFeatureY_ != nullptr) ? *createFeatureY_ : map_.HeightReal(f.pos.x, f.pos.z) + heightAboveGround;
	f.creationFrame = frame_;

	if (size_t(id) >= featureIndex_.size()) featureIndex_.resize(size_t(id) + 1, -1);
	featureIndex_[size_t(id)] = int(features_.size());
	features_.push_back(std::move(f));

	Feature& stored = features_.back();
	// CFeature::Initialize: UpdateTransformAndPhysState, then
	// featureHandler.AddFeature (which puts it in the update queue),
	// quadField.AddFeature, Block()
	// (midpoint, hit volume, direction vectors; a wreck's speed and owner. The
	// vectors come before the physical state, which starts as "on ground": a
	// feature made in the water or the air is tilted as the ground under it,
	// and keeps that)
	InitFeatureCombat(stored);
	UpdateFeaturePhysicalState(stored, 0.1f);
	SetFeatureUpdateable(stored);
	AddFeatureToQuads(stored);
	FeatureBlock(stored);
	++featureRevision_;
	// eventHandler.FeatureCreated
	RegisterUnitTrapCheck(RECOIL_MAX_UNITS + id);
	if (listener_ != nullptr) listener_->FeatureCreated(id);
	if (createFeatureParams_ != nullptr && combatCallins_.featureCreated) combatCallins_.featureCreated(id);
	return id;
}

bool Sim::DestroyFeature(int featureId) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	// eventHandler.FeatureDestroyed, while the feature can still be read
	if (listener_ != nullptr) {
		listener_->FeatureDestroyed(featureId);
		f = FindFeature(featureId);
		if (f == nullptr) return false;
	}
	BlockFeature(*f, false);
	RemoveFeatureFromQuads(*f);
	if (f->Dying()) --dyingFeatures_;

	// (while the feature update runs, the queue is its to tidy)
	if (f->inUpdateQue && !updatingFeatures_) {
		const auto it = std::find(updateFeatures_.begin(), updateFeatures_.end(), featureId);
		if (it != updateFeatures_.end()) updateFeatures_.erase(it);
	}

	const size_t index = size_t(featureIndex_[size_t(featureId)]);
	featureIndex_[size_t(featureId)] = -1;
	features_.erase(features_.begin() + std::ptrdiff_t(index));
	for (size_t i = index; i < features_.size(); ++i) featureIndex_[size_t(features_[i].id)] = int(i);
	// CFeatureHandler::TryFreeFeatureID: back to the pool, to be handed out
	// again only when every other id has been
	if (featureIdPool_.Initialized() && featureId < 32000) featureIdPool_.FreeID(uint32_t(featureId), true);
	++featureRevision_;
	// builders reclaiming it and orders naming it let go
	const std::vector<int> dependents = DependentsOf(-1, featureId);
	BuilderDependentDied(-1, featureId, dependents);
	CommandDependentDied(featureId + RECOIL_MAX_UNITS, dependents);
	return true;
}

bool Sim::DeleteFeatureLater(int featureId) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	DeleteFeature(*f);
	return true;
}

bool Sim::SetFeatureBlocking(int featureId, bool blocking, bool collidable) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	// off the map first, so the mark is cleared with the old state
	BlockFeature(*f, false);
	f->collidable = collidable;
	if (blocking) BlockFeature(*f, true);
	++featureRevision_;
	return true;
}

// ---- blocking map -----------------------------------------------------------

void Sim::BlockFeature(Feature& f, bool on) {
	if (on) {
		// only what units can collide with goes on the map (CSolidObject::Block)
		if (f.blocking || !f.collidable) return;
		if (f.xsize <= 0 || f.zsize <= 0) return;
		// top-left footprint square, clamped so the footprint stays on the map
		// (CSolidObject::GetMapPosStatic: the position is truncated, not rounded)
		const int sx = (ToInt(f.pos.x) / SQUARE_SIZE) - (f.xsize / 2);
		const int sz = (ToInt(f.pos.z) / SQUARE_SIZE) - (f.zsize / 2);
		f.blockSx = std::clamp(sx, 0, std::max(0, map_.mapx - f.xsize));
		f.blockSz = std::clamp(sz, 0, std::max(0, map_.mapy - f.zsize));
		f.blocking = true;
		f.groundBlockPos = f.pos;           // CSolidObject::SetMapPos
		const float value = BlockValue(f);
		for (int z = f.blockSz; z < f.blockSz + f.zsize; ++z) {
			for (int x = f.blockSx; x < f.blockSx + f.xsize; ++x) {
				if (value > path_.FeatureCrush(x, z)) path_.SetFeatureCrush(x, z, value);
				if (map_.SquareInMap(x, z)) CellInsertUnique(z * map_.mapx + x, RECOIL_MAX_UNITS + f.id);
			}
		}
		pathLayers_.TerrainChange(f.blockSx, f.blockSz, f.blockSx + f.xsize, f.blockSz + f.zsize);
		return;
	}

	if (!f.blocking) return;
	f.blocking = false;
	// each square falls back to the hardest feature still standing on it
	for (int z = f.blockSz; z < f.blockSz + f.zsize; ++z) {
		for (int x = f.blockSx; x < f.blockSx + f.xsize; ++x) {
			float value = PathFinder::NO_FEATURE;
			if (map_.SquareInMap(x, z)) {
				const int square = z * map_.mapx + x;
				CellErase(square, RECOIL_MAX_UNITS + f.id);
				// (the square's cell lists every object standing on it)
				const auto cell = blockingCells_.find(square);
				if (cell != blockingCells_.end()) {
					for (const int ref : cell->second) {
						if (ref < RECOIL_MAX_UNITS) continue;
						const Feature* o = GetFeature(ref - RECOIL_MAX_UNITS);
						if (o != nullptr && o->blocking) value = std::max(value, BlockValue(*o));
					}
				}
			}
			path_.SetFeatureCrush(x, z, value);
		}
	}
	pathLayers_.TerrainChange(f.blockSx, f.blockSz, f.blockSx + f.xsize, f.blockSz + f.zsize);
}

// ---- falling and settling ------------------------------------------------------

// CSolidObject::FootPrintOnGround: whether an object touches the ground and so
// may be put on the blocking map. Near enough by its radius, or within a
// square's size of the ground under any square of its footprint.
bool Sim::FootPrintOnGround(const Vec3& pos, float radius, int buildFacing, int xsize, int zsize) const {
	// CalcFootPrintMinExteriorRadius
	const float sdist = std::max(radius, Sqrt(float(xsize * xsize + zsize * zsize)) * 0.5f * float(SQUARE_SIZE));

	// CGround::GetHeightAboveWater
	if ((pos.y - sdist) <= std::max(0.0f, map_.HeightReal(pos.x, pos.z)))
		return true;

	// CGameHelper::BuildPosToRect (xsize and zsize are the object's own, which
	// already follow its facing; Recoil swaps them once more for facings 1 and 3)
	const int xs = ((buildFacing & 1) == 0) ? xsize : zsize;
	const int zs = ((buildFacing & 1) == 1) ? xsize : zsize;
	const float fprX = pos.x - float(xs * (SQUARE_SIZE >> 1));
	const float fprY = pos.z - float(zs * (SQUARE_SIZE >> 1));
	const float fprZ = pos.x + float(xs * (SQUARE_SIZE >> 1));
	const float fprW = pos.z + float(zs * (SQUARE_SIZE >> 1));
	// (Recoil clamps z1 against the map's width and x2 against its height;
	// the two only differ on a map that is not square)
	const int x1 = std::clamp(ToInt(fprX) / SQUARE_SIZE, 0, map_.mapx - 1);
	const int z1 = std::clamp(ToInt(fprY) / SQUARE_SIZE, 0, map_.mapx - 1);
	const int x2 = std::clamp(ToInt(fprZ) / SQUARE_SIZE, 0, map_.mapy - 1);
	const int z2 = std::clamp(ToInt(fprW) / SQUARE_SIZE, 0, map_.mapy - 1);

	for (int z = z1; z <= z2; ++z) {
		if (z >= map_.mapy) break;
		for (int x = x1; x <= x2; ++x) {
			if (x >= map_.mapx) break;
			// the square's centre height (CGround::GetApproximateHeightUnsafePtr)
			const float heightAboveWaterHere = std::max(map_.center[size_t(z) * size_t(map_.mapx) + size_t(x)], 0.0f);
			if ((pos.y - float(SQUARE_SIZE)) <= heightAboveWaterHere)
				return true;
		}
	}
	return false;
}

// CSolidObject::UpdatePhysicalState, the bits a feature's fall reads
void Sim::UpdateFeaturePhysicalState(Feature& f, float eps) {
	const float waterLevel = 0.0f;
	const float groundHeight = map_.HeightReal(f.pos.x, f.pos.z);
	const float topSurfaceHeight = std::max(groundHeight, waterLevel);
	f.onGround = (f.pos.y - groundHeight) <= eps;
	f.inWater = f.pos.y <= waterLevel;
	// (the model's midpoint height is not kept; a feature's relMidPos is above its position)
	const bool underWater = (f.pos.y + f.radius) < waterLevel;
	const bool underGround = (f.pos.y + f.radius) < groundHeight;
	f.inAir = ((f.pos.y - topSurfaceHeight) > eps) || !(f.onGround || f.inWater || underWater || underGround);
}

// CSolidObject::Block for a feature: nothing to do while it is on the map
// where it stands; otherwise off, and on again if it touches the ground.
void Sim::FeatureBlock(Feature& f) {
	if (!f.collidable) return;
	// BlockMapPosChanged compares with float3's tolerance (1e-4, relative)
	if (f.blocking && f.groundBlockPos.Equals(f.pos)) return;
	BlockFeature(f, false);
	if (FootPrintOnGround(f.pos, f.radius, 0, f.xsize, f.zsize)) BlockFeature(f, true);
}

// CFeatureHandler::SetFeatureUpdateable
void Sim::SetFeatureUpdateable(Feature& f) {
	if (f.inUpdateQue) return;
	f.inUpdateQue = true;
	updateFeatures_.push_back(f.id);
}

#ifdef BARSIM_SYNC_WRITES
// CSolidObject::Move(dv, true) of a feature
void Sim::SyncFeatureMove(Feature& f, const Vec3& dv) {
	f.cs.syncMid += dv;
	f.cs.syncAim += dv;
	SYNC_F3(f.cs.syncMid, SYNC_FEATURE(f));
	SYNC_F3(f.cs.syncAim, SYNC_FEATURE(f));
}
#endif

// CFeature::UpdatePosition with CFeature::UpdateVelocity and
// CSolidObject::GetDragAccelerationVec, for the one axis a feature that is
// not a wreck moves along (its movement and velocity masks are (0, 1, 0)).
// Returns whether the feature stays in the update queue.
bool Sim::UpdateFeaturePosition(Feature& f) {
	// a wreck that may move sideways, or anything an explosion gave sideways
	// speed: all three axes (feature_damage.cpp)
	if (f.cs.velXZ || f.cs.speedX != 0.0f || f.cs.speedZ != 0.0f) return UpdateFeaturePositionFull(f);
	const Vec3 oldPos = f.pos;

	// GetDragAccelerationVec(atmosphere density, water density, 1.0, 0.1)
	float dragAccel;
	{
		const float speedW = Fabs(f.speedY);
		if (speedW * float(GAME_SPEED) < 0.5f) {
			// prevent eternal crawling, also exit early for static objects
			dragAccel = -f.speedY;
		} else {
			constexpr float MATERIAL_DENSITY = 8000.0f;
			const float assumedRadius = Cbrt((3.0f * f.mass) / (4.0f * PI * MATERIAL_DENSITY));
			const float assumedSectionArea = PI * assumedRadius * assumedRadius;
			const float speedSign = float((f.speedY > 0.0f) * 2 - 1);          // Recoil's Sign(): -1 for zero
			const float airScale = float(f.inAir || f.onGround) * 1.0f * (0.5f * rules_.atmosphereDensity * 1.0f * assumedSectionArea);
			const float waterScale = float(f.inWater) * 1.0f * (0.5f * rules_.waterDensity * 1.0f * assumedSectionArea);
			const float groundScale = float(f.onGround) * 1.0f * (0.1f * f.mass);
			dragAccel = 0.0f;
			dragAccel += (f.speedY * f.speedY * airScale * -speedSign);
			dragAccel += (f.speedY * f.speedY * waterScale * -speedSign);
			dragAccel += (Fabs(f.speedY) * groundScale * -speedSign);
			dragAccel /= f.mass;
			dragAccel = Clamp(dragAccel, -Fabs(f.speedY), Fabs(f.speedY));
		}
	}
	const float gravAccel = -map_.gravity / float(GAME_SPEED * GAME_SPEED);

	// UpdateVelocity: drag first, then gravity
	f.speedY = f.speedY + dragAccel;
	if (!f.inWater) {
		// quadratic downward acceleration if not in water
		f.speedY = f.speedY + gravAccel;
	} else {
		// constant downward speed otherwise, unless floating
		f.speedY = gravAccel * float(1 - int(f.def->floating));
	}
	const float groundHeight = map_.HeightReal(f.pos.x, f.pos.z);
	// adjust vertical speed so we do not sink into the ground (the ground
	// under the old and the new position is the same: no sideways movement)
	if ((f.pos.y + f.speedY) <= groundHeight)
		f.speedY = std::min(groundHeight - f.pos.y, 0.0f);

	// vertical movement (Move(..., true): the mid position goes along)
	const Vec3 midBefore = FeatureMidPos(f);
	SYNC_ONLY(SyncFeatureMove(f, Vec3(0.0f, f.speedY, 0.0f));)
	f.pos.y += f.speedY;
	SYNC_ONLY(SyncFeatureMove(f, Vec3(0.0f, 1.0f, 0.0f) * (std::max(map_.HeightReal(f.pos.x, f.pos.z), f.pos.y) - f.pos.y));)
	// adjusting vertical speed won't help if the ground moved and buried us
	f.pos.y += (std::max(map_.HeightReal(f.pos.x, f.pos.z), f.pos.y) - f.pos.y);
	f.cs.midPos = midBefore;
	f.cs.midPos.y += (f.pos.y - oldPos.y);
	f.cs.midSyncPos = f.pos;

	// UpdateTransformAndPhysState: the axes follow the ground it stands on
	// (a wreck that sinks into a crater tilts with it), then the state bits
	FeatureUpdateDirVectors(f);
	UpdateFeaturePhysicalState(f, 0.1f);
	FeatureBlock(f);   // does the check if wanted itself

	// use an exact comparison for the y-component (gravity is small)
	if (f.pos.y != oldPos.y || frame_ == f.creationFrame) {
		++featureRevision_;
		return true;
	}

	// position updates should not stop before speed drops to zero, but the
	// epsilon-comparison can cause this to happen on level terrain
	f.speedY = 0.0f;
	return false;
}

// CFeatureHandler::Update: one pass over the queue, in its order. A feature
// that was reclaimed to nothing goes; any other is updated and leaves the
// queue once it is at rest (a geothermal vent never does: it smokes).
void Sim::UpdateFeatures() {
	updatingFeatures_ = true;
	// BAR's tree feller destroys a crushed tree and puts a copy in its place;
	// the sim keeps the tree, so the destruction other gadgets hear of
	// (eventHandler.FeatureDestroyed, in the feature update of that frame) is
	// passed on here
	if (!felledFeatures_.empty()) {
		const std::vector<int> felled = std::move(felledFeatures_);
		felledFeatures_.clear();
		for (const int id : felled) {
			if (callins_.featureDestroyed && FindFeature(id) != nullptr) callins_.featureDestroyed(id);
		}
	}
	size_t kept = 0;
	for (size_t i = 0; i < updateFeatures_.size(); ++i) {
		const int id = updateFeatures_[i];
		Feature* f = FindFeature(id);
		if (f == nullptr) continue;
		if (f->deleteMe) {
			// eventHandler.FeatureDestroyed, then the feature goes
			if (callins_.featureDestroyed) callins_.featureDestroyed(id);
			DestroyFeature(id);
			continue;
		}
		bool continueUpdating = UpdateFeaturePosition(*f);
		// a smoking wreck stays in the queue (and so follows the ground as it
		// sinks or rises, step by step)
		continueUpdating |= (f->cs.smokeTime != 0);
		continueUpdating |= (f->cs.fireTime != 0);
		continueUpdating |= f->def->geoThermal;
		if (f->cs.fireTime == 1) DeleteFeature(*f);
		f->cs.smokeTime = std::max(f->cs.smokeTime - 1, 0);
		f->cs.fireTime = std::max(f->cs.fireTime - 1, 0);
		if (!continueUpdating) { f->inUpdateQue = false; continue; }
		updateFeatures_[kept++] = id;
	}
	updateFeatures_.resize(kept);
	updatingFeatures_ = false;
}

// ---- spatial grid -----------------------------------------------------------

void Sim::AddFeatureToQuads(Feature& f) {
	GetQuads(f.pos, f.radius, f.quads);
	for (const int qi : f.quads) quadFeatures_[size_t(qi)].push_back(f.id);
}

void Sim::RemoveFeatureFromQuads(Feature& f) {
	for (const int qi : f.quads) {
		std::vector<int>& cell = quadFeatures_[size_t(qi)];
		const auto it = std::find(cell.begin(), cell.end(), f.id);
		if (it != cell.end()) {            // swap with the last, as the engine does
			*it = cell.back();
			cell.pop_back();
		}
	}
	f.quads.clear();
}

// ---- what a feature does to a unit -------------------------------------------

bool Sim::FeatureIsNonBlocking(const Feature& collidee, const Unit& collider, bool heightChecks) const {
	if (!collidee.collidable) return true;
	const Vec3& p = collidee.pos;
	if (p.x < 0.0f || p.x > map_.MaxX() || p.z < 0.0f || p.z > map_.MaxZ()) return true;
	// not on the blocking map, so it cannot block
	if (!collidee.blocking) return true;

	const bool collideeUnderWater = (FeatureMidPos(collidee).y + collidee.radius) < 0.0f;

	if (!heightChecks) {
		if (collider.moveDef->isSubmarine) return !collideeUnderWater;
		if (collider.moveDef->followGround) return false;
		return collideeUnderWater;
	}

	// with heights known, things in water at clearly different depths pass
	if (collider.pos.y <= 0.0f && collidee.pos.y <= 0.0f) {
		if ((collider.pos.y + collider.moveDef->height) < collidee.pos.y) return true;
		if ((collidee.pos.y + Fabs(collidee.height)) < collider.pos.y) return true;
	}
	return false;
}

bool Sim::FeatureCrushResistant(const MoveDef& colliderMD, const Feature& collidee) const {
	if (!collidee.collidable) return false;
	if (!collidee.crushable) return true;
	return collidee.crushResistance > colliderMD.crushStrength;
}

// ---- crushing ---------------------------------------------------------------

void Sim::ProcessFeatureCrushEvents() {
	const bool treeFellerRuns = !featureCrushEvents_.empty() && listener_ != nullptr && listener_->DecidesCrushes();
	if (treeFellerRuns && featureCrushEvents_.size() > 1) {
		// GroundMoveSystem's issue_events walks the units newest first (as the
		// other phases do: groundMoveOrder_), each unit's events as found
		std::vector<std::pair<int, int>> ordered;
		for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
			for (const auto& ev : featureCrushEvents_) {
				if (ev.first == groundMoveOrder_[i]) ordered.push_back(ev);
			}
		}
		featureCrushEvents_.swap(ordered);
	}
	// in the order the units found them; a feature two units crushed on the
	// same frame is only killed once
	for (const auto& [unitId, featureId] : featureCrushEvents_) {
		Feature* f = FindFeature(featureId);
		if (f == nullptr || f->Dying()) continue;
		if (treeFellerRuns) {
			// BAR's own tree feller decides what becomes of it (CSolidObject::Kill)
			Unit* crusher = Find(unitId);
			if (crusher == nullptr) continue;
			const Vec3 crushImpulse = crusher->speed * crusher->mass * (crusher->mover.reversing ? -1.0f : 1.0f);
			FeatureDoDamage(featureId, DamageArray(f->health + 1.0f), crushImpulse, crusher, -DAMAGE_EXTSOURCE_CRUSHED, -1);
			continue;
		}
		KillFeature(*f, GetUnit(unitId));
	}
	featureCrushEvents_.clear();
}

bool Sim::FellTree(int featureId, float damage) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || !f->def->IsTree() || f->Dying()) return false;
	fellTreeDamage_ = damage;
	KillFeature(*f, nullptr);
	fellTreeDamage_ = -1.0f;
	return true;
}

void Sim::KillFeature(Feature& f, const Unit* crusher) {
	if (f.def->IsTree()) {
		// BAR's tree feller: the tree no longer blocks or collides, takes
		// `fallFrames` to fall, lies there, then sinks 48 elmos into the
		// ground and is removed. A light crusher makes it fall more slowly.
		const float crusherMass = (crusher != nullptr) ? crusher->mass : (f.mass * 2.0f);
		// (FellTree: a weapon's damage instead of a crusher's mass)
		const float damage = std::max(1.0f, std::min(f.mass * 2.0f, (fellTreeDamage_ >= 0.0f) ? fellTreeDamage_ : crusherMass));
		const float strength = std::max(1.0f, std::max(1.0f, f.mass) / damage);
		// sink speed per frame: 3 * (0.15 + height / math.random(3700, 4700)),
		// the gadget's one draw from the synced stream per felled tree
		const float sinkSpeed = 0.15f + f.height / float(rng_.LuaRandom(3700, 4700));
		const int fallFrames = ToInt(TREE_FALL_FRAMES * strength + TREE_SINK_DELAY_FRAMES + 0.999f);
		const int sinkFrames = ToInt(TREE_SINK_DEPTH / (3.0f * sinkSpeed)) + 1;

		const int id = f.id;
		SetFeatureBlocking(id, false, false);
		Feature* tree = FindFeature(id);
		tree->health = 0.0f;
		tree->removeFrame = frame_ + fallFrames + sinkFrames;
		++dyingFeatures_;
		// (only a crushed tree is destroyed and replaced, which is what other
		// gadgets hear as FeatureDestroyed; one a weapon fells stays itself)
		if (fellTreeDamage_ < 0.0f) felledFeatures_.push_back(id);
		// (for a crushed tree the gadget destroys the tree and creates a copy,
		// which takes the next id of the engine's feature pool; the sim keeps
		// the tree and its id, and takes the id off the pool so later features
		// get theirs. A tree a weapon fells is not replaced.)
		if (featureIdPool_.Initialized() && fellTreeDamage_ < 0.0f) (void)featureIdPool_.ExtractID();
		return;
	}

	// everything else takes lethal damage the ordinary way (CFeature::DoDamage)
	f.health = std::min(f.health, 0.0f);
	if (!f.def->destructable) return;

	const int deathDef = f.def->deathFeature;
	const Vec3 pos = f.pos;
	const int16_t heading = f.heading;
	const int team = f.team;
	DestroyFeature(f.id);                  // `f` is gone from here on
	if (deathDef >= 0) CreateFeature(deathDef, pos.x, pos.z, heading, nullptr, -1, team);
}

void Sim::RemoveDyingFeatures() {
	if (dyingFeatures_ == 0) return;
	std::vector<int>& due = featureScratch_;
	due.clear();
	for (const Feature& f : features_) {
		if (f.Dying() && f.removeFrame <= frame_) due.push_back(f.id);
	}
	for (const int id : due) DestroyFeature(id);
}

}  // namespace barsim
