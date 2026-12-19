// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A ground unit thrown by an impulse: CGroundMoveType::CanApplyImpulse,
// UpdateSkid, CheckCollisionSkid, CalcSkidRot, OnSlope and
// CSolidObject::GetDragAccelerationVec (Sim/MoveTypes/GroundMoveType.cpp).
// While it skids or flies a unit is off its mover's usual phases: it keeps
// its velocity, loses it to friction, and hurts what it runs into.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// LuaSyncedCtrl::SetUnitVelocity
bool Sim::SetUnitVelocity(int unitId, const Vec3& velocity) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	SetUnitVelocityAndSpeed(*u, velocity);
	return true;
}

namespace {

constexpr float COLLISION_DAMAGE_MULT = 0.02f;
constexpr float MAX_UNIT_SPEED = 1e3f;
constexpr float SQ_SKID_SPEED_MULT = 0.95f;

float SignedSquare(float x) { return x * Fabs(x); }

bool StartSkidding(const Vec3& vel, const Vec3& dir) { return ((SignedSquare(vel.Dot(dir)) + 0.01f) < (vel.SqLength() * SQ_SKID_SPEED_MULT)); }
bool StopSkidding(const Vec3& vel, const Vec3& dir) { return ((SignedSquare(vel.Dot(dir)) + 0.01f) >= (vel.SqLength() * SQ_SKID_SPEED_MULT)); }
bool StartFlying(const Vec3& vel, const Vec3& dir) { return (vel.Dot(dir) > 0.2f); }

}  // namespace

// CSolidObject::GetDragAccelerationVec
Vec3 Sim::GetDragAccelerationVec(const Unit& u, float dragCoeff, float frictionCoeff) const {
	constexpr float STOPPING_SPEED = 0.5f;
	const Vec3& speed = u.speed;

	// prevent eternal crawling, also exit early for static objects
	if (const float perSecSpeed = u.speedLen * float(GAME_SPEED); perSecSpeed < STOPPING_SPEED) return Vec3(-speed.x, -speed.y, -speed.z);

	// kg / m3
	constexpr float MATERIAL_DENSITY = 8000.0f;
	const float mass = u.mass;
	const float assumedRadius = Cbrt((3.0f * mass) / (4.0f * PI * MATERIAL_DENSITY));
	const float assumedSectionArea = PI * assumedRadius * assumedRadius;

	auto sign = [](float v) { return float((v > 0.0f) * 2 - 1); };
	const Vec3 speedSignVec(sign(speed.x), sign(speed.y), sign(speed.z));
	const Vec3 dragScaleVec(
		float(u.inAir || u.onGround) * u.dragScales.x * (0.5f * rules_.atmosphereDensity * dragCoeff * assumedSectionArea), // air
		float(u.inWater)             * u.dragScales.y * (0.5f * rules_.waterDensity * dragCoeff * assumedSectionArea), // water
		float(u.onGround)            * u.dragScales.z * (frictionCoeff * mass)  // ground
	);

	Vec3 dragAccelVec;

	dragAccelVec.x += (speed.x * speed.x * dragScaleVec.x * -speedSignVec.x);
	dragAccelVec.y += (speed.y * speed.y * dragScaleVec.x * -speedSignVec.y);
	dragAccelVec.z += (speed.z * speed.z * dragScaleVec.x * -speedSignVec.z);

	dragAccelVec.x += (speed.x * speed.x * dragScaleVec.y * -speedSignVec.x);
	dragAccelVec.y += (speed.y * speed.y * dragScaleVec.y * -speedSignVec.y);
	dragAccelVec.z += (speed.z * speed.z * dragScaleVec.y * -speedSignVec.z);

	dragAccelVec.x += (Fabs(speed.x) * dragScaleVec.z * -speedSignVec.x);
	dragAccelVec.y += (Fabs(speed.y) * dragScaleVec.z * -speedSignVec.y);
	dragAccelVec.z += (Fabs(speed.z) * dragScaleVec.z * -speedSignVec.z);

	// convert from force
	dragAccelVec = dragAccelVec / mass;

	// limit the acceleration
	dragAccelVec.x = std::clamp(dragAccelVec.x, -Fabs(speed.x), Fabs(speed.x));
	dragAccelVec.y = std::clamp(dragAccelVec.y, -Fabs(speed.y), Fabs(speed.y));
	dragAccelVec.z = std::clamp(dragAccelVec.z, -Fabs(speed.z), Fabs(speed.z));

	return dragAccelVec;
}

bool Sim::OnSlope(const Unit& u, float minSlideTolerance) const {
	// UnitDef::slideTolerance: 0, "disabled", unless the definition sets it
	const float slideTolerance = u.def->slideTolerance;
	if (slideTolerance < minSlideTolerance) return false;
	if (u.moveDef->FloatOnWater() && u.inWater) return false;
	if (!(u.pos.x >= 0.0f && u.pos.x <= map_.MaxX() + 1.0f && u.pos.z >= 0.0f && u.pos.z <= map_.MaxZ() + 1.0f)) return false;

	// if minSlideTolerance is LEQ 0, do not multiply maxSlope by ud->slideTolerance
	// (otherwise the unit could stop on an invalid path location, and be teleported
	// back)
	const float slopeMul = Mix(slideTolerance, 1.0f, (minSlideTolerance <= 0.0f) ? 1.0f : 0.0f);
	// CGround::GetSlope
	const int hx = std::clamp(ToInt(u.pos.x) / (SQUARE_SIZE * 2), 0, map_.hmapx - 1);
	const int hz = std::clamp(ToInt(u.pos.z) / (SQUARE_SIZE * 2), 0, map_.hmapy - 1);
	const float curSlope = map_.slope[size_t(hz * map_.hmapx + hx)];
	const float maxSlope = u.moveDef->maxSlope * slopeMul;

	return (curSlope > maxSlope);
}

bool Sim::CanApplyImpulse(Unit& u, const Vec3& impulse) {
	// (AMoveType::CanApplyImpulse: only ground movers take impulse)
	if (u.isAir) return true;   // AAirMoveType::CanApplyImpulse
	if (u.moveDef == nullptr) return false;
	// NOTE: ships must be able to receive impulse too (for collision handling)
	if (u.beingBuilt) return false;
	// will be applied to transporter instead
	if (u.tr.transporterId >= 0) return false;
	if (impulse.SqLength() <= 0.01f) return false;

	UnitCombatState& cs = u.cs;
	cs.useHeading = false;

	cs.skidRotSpeed = 0.0f;
	cs.skidRotAccel = 0.0f;

	Vec3 newSpeed = u.speed + impulse;
	Vec3 skidDir = Mix(u.frontdir, u.frontdir * -1.0f, u.mover.reversing ? 1.0f : 0.0f);

	// NOTE:
	//   we no longer delay the skidding-state until owner has "accumulated" an
	//   arbitrary hardcoded amount of impulse (possibly across several frames),
	//   but enter it on any vector that causes speed to become misaligned with
	//   frontdir
	const int sx = std::clamp(ToSquare(u.pos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
	const int sz = std::clamp(ToSquare(u.pos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
	const bool startSkidding = StartSkidding(newSpeed, skidDir);
	const bool startFlying = StartFlying(newSpeed, map_.normal[size_t(sz * map_.mapx + sx)]);

	// (owner->script->StartSkidding: Lua unit scripts only)

	if (newSpeed.SqLength2D() >= 0.01f) skidDir = newSpeed.Normalized2D();

	cs.skidRotVector = skidDir.Cross(Vec3(0.0f, 1.0f, 0.0f)) * float(startSkidding);
	cs.skidRotAccel = ((rng_.NextFloat() - 0.5f) * 0.04f) * float(startFlying);

	// SetPhysicalStateBit(bit * cond): sets, never clears
	if (startSkidding || startFlying) cs.skidding = true;
	if (startFlying) cs.flying = true;

	// indicate we want to react to the impulse
	return true;
}

void Sim::CalcSkidRot(Unit& u) {
	UnitCombatState& cs = u.cs;
	cs.skidRotSpeed += cs.skidRotAccel;
	cs.skidRotSpeed *= 0.999f;
	cs.skidRotAccel *= 0.95f;

	const float angle = (cs.skidRotSpeed / float(GAME_SPEED)) * TWOPI;
	const float cosp = Cos(angle);
	const float sinp = Sin(angle);

	const Vec3& srv = cs.skidRotVector;
	Vec3 f1 = srv * srv.Dot(u.frontdir);
	Vec3 f2 = u.frontdir - f1;

	Vec3 r1 = srv * srv.Dot(u.rightdir);
	Vec3 r2 = u.rightdir - r1;

	Vec3 u1 = srv * srv.Dot(u.updir);
	Vec3 u2 = u.updir - u1;

	f2 = f2 * cosp + f2.Cross(srv) * sinp;
	r2 = r2 * cosp + r2.Cross(srv) * sinp;
	u2 = u2 * cosp + u2.Cross(srv) * sinp;

	u.frontdir = f1 + f2;
	u.rightdir = r1 + r2;
	u.updir    = u1 + u2;
	SYNC_DIRS(u, u.id);

	// owner->UpdateMidAndAimPos()
	UpdateMidAndAimPos(u);
}

void Sim::UpdateSkid(Unit& u) {
	UnitCombatState& cs = u.cs;
	GroundMover& m = u.mover;
	const CombatUnitDef* cu = cs.def;
	Vec3& spd = u.speed;
	const Vec3 up(0.0f, 1.0f, 0.0f);
	const float gravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);

	const float minCollSpeed = (cu != nullptr) ? cu->minCollisionSpeed : 1.0f;
	const float groundHeight = GroundHeight(u, u.pos);
	const float negAltitude = groundHeight - u.pos.y;

	auto groundNormalAt = [&](const Vec3& p) -> const Vec3& {
		const int sx = std::clamp(ToSquare(p.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
		const int sz = std::clamp(ToSquare(p.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
		return map_.normal[size_t(sz * map_.mapx + sx)];
	};
	auto inBounds = [&](const Vec3& p) {
		return p.x >= 0.0f && p.x <= map_.MaxX() + 1.0f && p.z >= 0.0f && p.z <= map_.MaxZ() + 1.0f;
	};

	// UnitDef::groundFrictionCoefficient (Recoil's default 0.01 for every BAR unit)
	spd = spd + GetDragAccelerationVec(u, u.def->atmosphericDragCoefficient, u.def->groundFrictionCoefficient);

	if (cs.flying) {
		const float collImpactSpeed = inBounds(u.pos) ? -spd.Dot(groundNormalAt(u.pos)) : -spd.Dot(up);
		const float impactDamageMul = collImpactSpeed * u.mass * COLLISION_DAMAGE_MULT;

		if (negAltitude > 0.0f) {
			// ground impact, stop flying
			cs.flying = false;
			UnitMove(u, up * negAltitude);

			// deal ground impact damage
			if (combatRules_.allowUnitCollisionDamage && collImpactSpeed > minCollSpeed && minCollSpeed >= 0.0f)
				DoDamage(u, DamageArray(impactDamageMul), Vec3(), nullptr, -DAMAGE_COLLISION_GROUND, -1);

			cs.skidRotSpeed = 0.0f;
		} else {
			spd = spd + (up * gravity);
		}
	} else {
		// *assume* this means the unit is still on the ground
		// (Lua gadgetry can interfere with our "physics" logic)
		float skidRotSpd = 0.0f;

		const bool onSlope = OnSlope(u, 0.0f);
		const bool stopSkid = StopSkidding(spd, u.frontdir);

		if (!onSlope && stopSkid) {
			skidRotSpd = float(ToInt(std::floor(cs.skidRotSpeed + cs.skidRotAccel + 0.5f)));
			cs.skidRotAccel = (skidRotSpd - cs.skidRotSpeed) * 0.5f;
			cs.skidRotAccel *= (PI / 180.0f);

			cs.skidding = false;
			cs.useHeading = true;
			// update wanted-heading after coming to a stop
			ChangeHeading(u, u.heading);
		} else {
			constexpr float speedReduction = 0.35f;

			// number of frames until rotational speed would drop to 0
			const float speedScale = (u.speedLen = spd.Length());
			const float rotRemTime = std::max(1.0f, speedScale / speedReduction);

			if (onSlope) {
				const Vec3& normalVector = groundNormalAt(u.pos);
				const Vec3 normalForce = normalVector * normalVector.Dot(up * gravity);
				const Vec3 newForce = up * gravity - normalForce;

				spd = spd + newForce;
				spd = spd * (1.0f - (0.1f * normalVector.y));
			} else {
				// RHS is clamped to 0..1
				spd = spd * (1.0f - std::min(1.0f, speedReduction / speedScale));
			}

			skidRotSpd = float(ToInt(std::floor(cs.skidRotSpeed + cs.skidRotAccel * (rotRemTime - 1.0f) + 0.5f)));
			cs.skidRotAccel = (skidRotSpd - cs.skidRotSpeed) / rotRemTime;
			cs.skidRotAccel *= (PI / 180.0f);

			if (std::floor(cs.skidRotSpeed) != std::floor(cs.skidRotSpeed + cs.skidRotAccel)) {
				cs.skidRotSpeed = 0.0f;
				cs.skidRotAccel = 0.0f;
			}
		}

		if (negAltitude < (spd.y + gravity)) {
			spd = spd + (up * gravity);

			// flying requires skidding and relies on CalcSkidRot
			cs.flying = true;
			cs.skidding = true;

			cs.useHeading = false;
		} else if (negAltitude > spd.y) {
			// LHS is always negative, so this becomes true when the
			// unit is falling back down and will impact the ground
			// in one frame
			const Vec3& gndNormal = inBounds(u.pos) ? groundNormalAt(u.pos) : up;
			const float projSpeed = spd.Dot(gndNormal);

			if (projSpeed > 0.0f) {
				// not possible without lateral movement
				spd = spd * 0.95f;
			} else {
				spd = spd + (gndNormal * (Fabs(projSpeed) + 0.1f));
				spd = spd * 0.8f;
			}
		}
	}

	// (UPSTREAM-SYNC a2d9eb76d, 2026.09.03: <oldPos> is the position before the Move below)
	const bool oldPosBeforeMove = EngineAtLeast(kEngine2026_09_03);
	if (oldPosBeforeMove) m.oldPos = u.pos;

	// finally update speed.w
	u.speedLen = spd.Length();
	// translate before rotate, match terrain normal if not in air
	UnitMove(u, spd);
	// UpdateDirVectors(!upright && IsOnGround(), IsInAir(), upDirSmoothing): the
	// physical-state bits are those of the unit's last Update
	{
		const bool useGroundNormal = !u.def->upright && u.onGround;
		const Vec3 groundUp = map_.SmoothNormal(u.pos.x, u.pos.z);
		const Vec3 objectUp = Mix(up, u.updir, u.inAir ? 1.0f : 0.0f);
		const Vec3 targetUp = Mix(objectUp, groundUp, useGroundNormal ? 1.0f : 0.0f);
		const Vec3 uDir = Mix(targetUp, u.updir, u.def->upDirSmoothing).Normalized();

		const Vec3 fDir = VectorFromHeading(u.heading);
		const Vec3 rDir(-fDir.z, 0.0f, fDir.x);
		Vec3 q(uDir.z, 0.0f, -uDir.x);
		float r = 1.0f + uDir.y;
		const float sqn = q.x * q.x + q.y * q.y + q.z * q.z + r * r;
		if (!(sqn < 1e-12f)) {
			const float inv = ISqrt(sqn);
			q = q * inv;
			r *= inv;
		}
		auto rotate = [&](const Vec3& v) {
			return q * (2.0f * q.Dot(v)) + v * (r * r - q.Dot(q)) + q.Cross(v) * (2.0f * r);
		};
		u.frontdir = rotate(fDir);
		u.rightdir = rotate(rDir);
		u.updir = uDir;
		SYNC_DIRS(u, u.id);
	}

	if (cs.skidding) {
		CalcSkidRot(u);
		CheckCollisionSkid(u);
	}

	// AdjustPosToWaterLine
	if (!cs.flying) UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * (GroundHeight(u, u.pos) - u.pos.y));

	// always update <oldPos> here so that <speed> does not make
	// extreme jumps when the unit transitions from skidding back
	// to non-skidding
	if (!oldPosBeforeMove) m.oldPos = u.pos;
}

void Sim::CheckCollisionSkid(Unit& collider) {
	// NOTE:
	//   the QuadField::Get* functions check o->midPos,
	//   but the quad(s) that objects are stored in are
	//   derived from o->pos (!)
	const int colliderId = collider.id;
	const Vec3& pos = collider.pos;
	const float colliderMinCollSpeed = (collider.cs.def != nullptr) ? collider.cs.def->minCollisionSpeed : 1.0f;
	      float collideeMinCollSpeed = 0.0f;

	// copy on purpose, since the below can call Lua
	std::vector<int> unitIds, featureIds;
	QuadSolidsExact(pos, collider.radius, unitIds);
	QuadFeaturesExact(pos, collider.radius, featureIds, true);

	for (const int collideeId : unitIds) {
		Unit* collideePtr = Find(collideeId);
		if (collideePtr == nullptr) continue;
		Unit& collidee = *collideePtr;
		// (CSTATE_BIT_SOLIDOBJECTS: every unit unless a script says otherwise)

		const float sqDist = (pos - collidee.pos).SqLength();
		const float totRad = collider.radius + collidee.radius;

		if ((sqDist >= totRad * totRad) || (sqDist <= 0.01f)) continue;

		const Vec3 collSeparationDir = (pos - collidee.pos).Normalized();

		if (collidee.moveDef == nullptr) {
			const float collImpactSpeed = -collider.speed.Dot(collSeparationDir);
			const float impactDamageMul = std::min(collImpactSpeed * collider.mass * COLLISION_DAMAGE_MULT, MAX_UNIT_SPEED);

			if (collImpactSpeed <= 0.0f) continue;

			// damage the collider, no added impulse
			if (combatRules_.allowUnitCollisionDamage && collImpactSpeed > colliderMinCollSpeed && colliderMinCollSpeed >= 0.0f)
				DoDamage(collider, DamageArray(impactDamageMul), Vec3(), &collidee, -DAMAGE_COLLISION_OBJECT, -1);

			// damage the (static) collidee based on collider's mass, no added impulse
			collideeMinCollSpeed = (collidee.cs.def != nullptr) ? collidee.cs.def->minCollisionSpeed : 1.0f;
			if (combatRules_.allowUnitCollisionDamage && collImpactSpeed > collideeMinCollSpeed && collideeMinCollSpeed >= 0.0f)
				DoDamage(collidee, DamageArray(impactDamageMul), Vec3(), &collider, -DAMAGE_COLLISION_OBJECT, -1);

			UnitMove(collider, collSeparationDir * collImpactSpeed);
			collider.speed = collider.speed + ((collSeparationDir * collImpactSpeed) * 1.8f);
		} else {
			// don't conserve momentum (impact speed is halved, so impulses are too)
			// --> collisions are neither truly elastic nor truly inelastic to prevent
			// the simulation from blowing up from impulses applied to tight groups of
			// units
			const float collImpactSpeed = (collidee.speed - collider.speed).Dot(collSeparationDir) * 0.5f;
			const float colliderRelMass = (collider.mass / (collider.mass + collidee.mass));
			const float colliderRelImpactSpeed = collImpactSpeed * (1.0f - colliderRelMass);
			const float collideeRelImpactSpeed = collImpactSpeed * (       colliderRelMass);

			const float  colliderImpactDmgMult = std::min(colliderRelImpactSpeed * collider.mass * COLLISION_DAMAGE_MULT, MAX_UNIT_SPEED);
			const float  collideeImpactDmgMult = std::min(collideeRelImpactSpeed * collider.mass * COLLISION_DAMAGE_MULT, MAX_UNIT_SPEED);
			const Vec3 colliderImpactImpulse = collSeparationDir * colliderRelImpactSpeed;
			const Vec3 collideeImpactImpulse = collSeparationDir * collideeRelImpactSpeed;

			if (collImpactSpeed <= 0.0f) continue;

			// damage the collider
			if (combatRules_.allowUnitCollisionDamage && collImpactSpeed > colliderMinCollSpeed && colliderMinCollSpeed >= 0.0f)
				DoDamage(collider, DamageArray(colliderImpactDmgMult), collSeparationDir * colliderImpactDmgMult, &collidee, -DAMAGE_COLLISION_OBJECT, -1);

			// damage the collidee
			collideeMinCollSpeed = (collidee.cs.def != nullptr) ? collidee.cs.def->minCollisionSpeed : 1.0f;
			if (combatRules_.allowUnitCollisionDamage && collImpactSpeed > collideeMinCollSpeed && collideeMinCollSpeed >= 0.0f)
				DoDamage(collidee, DamageArray(collideeImpactDmgMult), collSeparationDir * -collideeImpactDmgMult, &collider, -DAMAGE_COLLISION_OBJECT, -1);

			UnitMove(collider, colliderImpactImpulse);
			UnitMove(collidee, collideeImpactImpulse * -1.0f);

			collider.speed = collider.speed + colliderImpactImpulse;
			SetUnitVelocityAndSpeed(collidee, collidee.speed - collideeImpactImpulse);
		}
		if (collider.id != colliderId) return;
	}

	for (const int collideeId : featureIds) {
		Feature* collidee = FindFeature(collideeId);
		if (collidee == nullptr) continue;
		if (!collidee->collidable) continue;

		const float sqDist = (pos - collidee->pos).SqLength();
		const float totRad = collider.radius + collidee->radius;

		if ((sqDist >= totRad * totRad) || (sqDist <= 0.01f)) continue;

		const Vec3 collSeparationDir = (pos - collidee->pos).Normalized();
		const float collImpactSpeed = -collider.speed.Dot(collSeparationDir);
		const float impactDamageMul = std::min(collImpactSpeed * collider.mass * COLLISION_DAMAGE_MULT, MAX_UNIT_SPEED);
		const Vec3 impactImpulse = collSeparationDir * collImpactSpeed;

		if (collImpactSpeed <= 0.0f) continue;

		// damage the collider, no added impulse (!)
		// the collidee feature can not be passed along to the collider as attacker
		// yet, keep symmetry and do not pass collider along to the collidee either
		if (combatRules_.allowUnitCollisionDamage && collImpactSpeed > colliderMinCollSpeed && colliderMinCollSpeed >= 0.0f)
			DoDamage(collider, DamageArray(impactDamageMul), Vec3(), nullptr, -DAMAGE_COLLISION_OBJECT, -1);

		// damage the collidee feature based on collider's mass
		FeatureDoDamage(collideeId, DamageArray(impactDamageMul), impactImpulse * -1.0f, nullptr, -DAMAGE_COLLISION_OBJECT, -1);

		UnitMove(collider, impactImpulse);
		collider.speed = collider.speed + (impactImpulse * 1.8f);
	}

	// finally update speed.w
	collider.speedLen = collider.speed.Length();
}

}  // namespace barsim
