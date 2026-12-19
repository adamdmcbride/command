// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Per-piece hit volumes: the box each model piece gets from its geometry
// (S3OParser: CollisionVolume('b', 'z', maxs - mins, (maxs + mins) / 2)), the
// model's bounding box they are tried behind (LocalModel::
// UpdateBoundingVolume), and Spring.SetUnitPieceCollisionVolumeData.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// When the engine does it: as the model is made, and on the unit's slow updates
// (CUnitHandler::SlowUpdateUnits, after every slow update of the frame). In
// between the box is where the pieces were.
void Sim::UpdateModelBounds(Unit& u) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr || script->localModel.pieces.empty()) return;
	u.cs.modelBounds = LocalModelBoundingVolume(u, script->localModel);
	u.cs.modelBoundsSet = true;
	u.rayReach = -1.0f;
}

// LocalModel::UpdateBoundingVolume: the box around every piece's own box in
// model space, as the pieces stand now
CollisionVolume Sim::LocalModelBoundingVolume(const Unit& u, LocalModel& lm) {
	(void)u;
	Vec3 bbMins(1e9f, 1e9f, 1e9f);      // DEF_MIN_SIZE / DEF_MAX_SIZE
	Vec3 bbMaxs(-1e9f, -1e9f, -1e9f);

	for (size_t n = 0; n < lm.pieces.size(); n++) {
		const ModelPieceDef& piece = lm.def->pieces[n];
		const Transform& tra = lm.GetModelSpaceTransform(int(n));

		// skip empty pieces or bounds will not be sensible
		if (!piece.HasGeometryData()) continue;

		// transform only the corners of the piece's bounding-box
		const Vec3 pMins = piece.mins;
		const Vec3 pMaxs = piece.maxs;
		const Vec3 verts[8] = {
			// bottom
			Vec3(pMins.x, pMins.y, pMins.z),
			Vec3(pMaxs.x, pMins.y, pMins.z),
			Vec3(pMaxs.x, pMins.y, pMaxs.z),
			Vec3(pMins.x, pMins.y, pMaxs.z),
			// top
			Vec3(pMins.x, pMaxs.y, pMins.z),
			Vec3(pMaxs.x, pMaxs.y, pMins.z),
			Vec3(pMaxs.x, pMaxs.y, pMaxs.z),
			Vec3(pMins.x, pMaxs.y, pMaxs.z),
		};

		for (const Vec3& v : verts) {
			const Vec3 vertex = tra * v;

			bbMins = Vec3(std::min(bbMins.x, vertex.x), std::min(bbMins.y, vertex.y), std::min(bbMins.z, vertex.z));
			bbMaxs = Vec3(std::max(bbMaxs.x, vertex.x), std::max(bbMaxs.y, vertex.y), std::max(bbMaxs.z, vertex.z));
		}
	}

	// note: offset is relative to object->pos
	CollisionVolume bv;
	bv.InitBox(bbMaxs - bbMins, (bbMaxs + bbMins) * 0.5f);
	return bv;
}

// LocalModelPiece::colvol as the model gives it: a box around the piece's
// geometry (S3OParser.cpp). Filled the first time anything asks.
void Sim::EnsurePieceVolumes(const Unit& u, const LocalModel& lm) const {
	if (u.cs.pieceVols.size() == lm.pieces.size() || lm.def == nullptr) return;
	u.cs.pieceVols.assign(lm.pieces.size(), CollisionVolume());
	for (size_t n = 0; n < lm.pieces.size(); n++) {
		const ModelPieceDef& piece = lm.def->pieces[n];
		// CollisionVolume('b', 'z', maxs - mins, (maxs + mins) * 0.5f)
		u.cs.pieceVols[n].InitShape(piece.maxs - piece.mins, (piece.maxs + piece.mins) * 0.5f, CollisionVolume::TYPE_BOX, 1,
		                            CollisionVolume::AXIS_Z);
	}
}

int Sim::UnitModelPieceCount(int unitId) {
	CUnitScript* script = scripts_.GetScript(unitId);
	return (script == nullptr) ? 0 : int(script->localModel.pieces.size());
}

// Spring.SetUnitPieceCollisionVolumeData (SetSolidObjectPieceCollisionVolumeData):
// `modelPiece` counts the model's pieces from 0 (Lua's piece number - 1)
bool Sim::SetUnitPieceCollisionVolumeData(int unitId, int modelPiece, bool enable, const Vec3& scales, const Vec3& offsets, int vType,
                                          int pAxis) {
	Unit* u = Find(unitId);
	CUnitScript* script = scripts_.GetScript(unitId);
	if (u == nullptr || script == nullptr || !script->localModel.HasPiece(modelPiece)) return false;
	EnsurePieceVolumes(*u, script->localModel);
	CollisionVolume& vol = u->cs.pieceVols[size_t(modelPiece)];
	if (vType < 0) vType = vol.volumeType;
	if (pAxis < 0) pAxis = vol.volumeAxes[0];
	// piece volumes are not allowed to use discrete hit-testing
	vol.InitShape(scales, offsets, vType, 1, pAxis);
	vol.ignoreHits = !enable;
	u->cs.pieceVolsSet = true;
	return true;
}

// Spring.SetUnitRadiusAndHeight
bool Sim::SetUnitRadiusAndHeight(int unitId, float radius, float height) {
	Unit* u = Find(unitId);
	if (u == nullptr || !(radius == radius) || !(height == height)) return false;
	const float newRadius = std::max(1.0f, radius);
	const bool updateQuads = (newRadius != u->radius);
	if (updateQuads) RemoveUnitFromQuads(*u);
	u->radius = newRadius;
	u->cs.height = std::max(1.0f, height);
	if (updateQuads) MovedUnit(*u);
	return true;
}

// Spring.SetUnitMidAndAimPos(..., relative = true)
bool Sim::SetUnitMidAndAimPos(int unitId, const Vec3& relMidPos, const Vec3& relAimPos, bool updateQuads) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	// (Recoil takes the unit out of the quad field and puts it back, so it
	// goes to the end of its cells: the order every query sees)
	if (updateQuads) RemoveUnitFromQuads(*u);
	u->cs.relMidPos = relMidPos;
	u->rayReach = -1.0f;
	u->cs.relAimPos = relAimPos;
	// CSolidObject::SetMidAndAimPos(mp, ap, relative = true)
	{
		SYNC_ONLY(const sync_writes::Mute mute;)
		UpdateMidAndAimPos(*u);
	}
	SYNC_F3(relMidPos, unitId);
	SYNC_F3(u->cs.midPos, unitId);
	SYNC_F3(relAimPos, unitId);
	SYNC_F3(u->cs.aimPos, unitId);
	if (updateQuads) MovedUnit(*u);
	return true;
}

// Spring.SetUnitBlocking's 4th and 5th arguments: whether projectiles and
// rays meet the unit
bool Sim::SetUnitCollidable(int unitId, bool projectiles, bool rays) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->cs.projCollidable = projectiles;
	u->cs.rayCollidable = rays;
	return true;
}

// Spring.SetUnitNeutral, CUnit::SetNeutral
bool Sim::SetUnitNeutral(int unitId, bool neutral) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->cs.neutral = neutral;
	// only intervene for units *becoming* neutral: stop any units targeting
	// us manually or automatically
	if (neutral) StopAttackersOf(unitId);
	return true;
}

bool Sim::SetFeatureCollidable(int featureId, bool projectiles, bool rays) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr) return false;
	f->cs.projCollidable = projectiles;
	f->cs.rayCollidable = rays;
	return true;
}

}  // namespace barsim
