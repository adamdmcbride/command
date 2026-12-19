// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A ground unit against a feature that is moving (the second half of
// CGroundMoveType::HandleFeatureCollisions): both are pushed apart by their
// masses, the feature counting ten thousand times its own; and what becomes of
// the feature afterwards (GroundMoveSystem's FeatureMoveEvents).
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

void Sim::HandleMovingFeatureCollision(Unit& collider, const Feature& collidee, float colliderSpeed, float colliderRadius, float collideeRadius,
                                       const Vec3& separationVect, CollisionScratch& scratch) {
	const float  sepDistance    = separationVect.Length() + 0.1f;
	const float  penDistance    = std::max((colliderRadius + collideeRadius) - sepDistance, 1.0f);
	const float  sepResponse    = std::min(float(SQUARE_SIZE) * 2.0f, penDistance * 0.5f);

	const Vec3 sepDirection   = separationVect / sepDistance;
	const Vec3 colResponseVec = sepDirection.Flat() * sepResponse;

	// multiply the collidee's mass by a large constant (so that heavy
	// features do not bounce light units away like jittering pinballs)
	const float
		m1 = collider.mass,
		m2 = collidee.mass * 10000.0f,
		v1 = std::max(1.0f, colliderSpeed),
		v2 = 1.0f,
		c1 = (1.0f - Fabs( collider.frontdir.Dot(-sepDirection))) * 5.0f,
		c2 = (1.0f - Fabs((-collider.frontdir).Dot( sepDirection))) * 5.0f,
		s1 = m1 * v1 * c1,
		s2 = m2 * v2 * c2,
		r1 = s1 / (s1 + s2 + 1.0f),
		r2 = s2 / (s1 + s2 + 1.0f);

	const float colliderMassScale = std::clamp(1.0f - r1, 0.01f, 0.99f);
	const float collideeMassScale = std::clamp(1.0f - r2, 0.01f, 0.99f);

	collider.mover.forceFromMovingCollidees += colResponseVec * colliderMassScale;

	scratch.moves.push_back({scratch.order, {collider.id, collidee.id, -colResponseVec * collideeMassScale}});
}

void Sim::ProcessFeatureMoveEvents() {
	if (featureMoveEvents_.empty()) return;
	// issue_events walks the units newest first, each unit's events as found
	std::vector<FeatureMoveEvent> events;
	events.swap(featureMoveEvents_);
	for (size_t i = groundMoveOrder_.size(); i-- > 0;) {
		for (const FeatureMoveEvent& ev : events) {
			if (ev.unitId != groundMoveOrder_[i]) continue;
			Feature* f = FindFeature(ev.featureId);
			if (f == nullptr) continue;
			RemoveFeatureFromQuads(*f);
			// Move(moveImpulse, true): midPos goes along
			const Vec3 before = FeatureMidPos(*f);
			SYNC_ONLY(SyncFeatureMove(*f, ev.moveImpulse);)
			f->pos += ev.moveImpulse;
			f->cs.midPos = before + ev.moveImpulse;
			f->cs.midSyncPos = f->pos;
			AddFeatureToQuads(*f);
		}
	}
}

}  // namespace barsim
