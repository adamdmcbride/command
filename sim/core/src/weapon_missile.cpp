// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CLaserCannon and CMissileLauncher with their projectiles
// (Sim/Weapons/LaserCannon.cpp, MissileLauncher.cpp,
// Sim/Projectiles/WeaponProjectiles/LaserProjectile.cpp, MissileProjectile.cpp).
//
// A missile with trajectoryHeight tests its line of fire along the pursuit
// curve it will fly (CMissileLauncher::HaveFreeLineOfFire). Ground bounces are
// in weapon_torpedo.cpp, repulsors in weapon_shield.cpp, flares in
// weapon_flare.cpp (SIM-WEAP) and interception in intercept_handler.cpp.
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

namespace {
const Vec3 UpVector(0.0f, 1.0f, 0.0f);
}  // namespace

// ---- CLaserCannon -------------------------------------------------------------

// CLaserCannon::UpdateRange
void Sim::LaserCannonUpdateRange(Weapon& w, float val) {
	// round range *DOWN* to integer multiple of projectile speed
	//
	// (val / speed) is the total number of frames the projectile
	// is allowed to do damage to objects, ttl decreases from N-1
	// to 0 and collisions are checked at 0 inclusive
	w.range = std::max(1.0f, std::floor(val / w.projectileSpeed)) * w.projectileSpeed;
}

// CLaserCannon::FireImpl
void Sim::LaserCannonFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	Vec3 dir = w.currentTargetPos - w.weaponMuzzlePos;

	// float3::LengthNormalize
	const float dist = dir.Length();
	if (dist > 1e-12f) dir = dir * (1.0f / dist);
	const int ttlreq = ToInt(std::ceil(dist / w.projectileSpeed));
	const int ttlmax = int32_t(uint32_t(ToInt(std::floor(w.range / w.projectileSpeed))) - 1u);

	// [?] StrafeAirMovetype cannot align itself properly, change back when that is fixed
	if (w.onlyForward && u.def->IsStrafingAirUnit()) dir = u.frontdir;

	dir += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	dir = dir.Normalized();

	Projectile p;
	p.type = ProjectileType::Laser;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.speed = dir * w.projectileSpeed;
	// mix(max, min, selfExplode)
	p.ttl = ToInt(Mix(float(std::max(ttlreq, ttlmax)), float(std::min(ttlreq, ttlmax)), float(weaponDef.selfExplode)));

	// CLaserProjectile::CLaserProjectile
	p.speedf = p.speed.Length();
	p.radius = weaponDef.collisionSize;
	p.maxLength = weaponDef.duration * (p.speedf * float(GAME_SPEED));
	p.intensity = weaponDef.intensity;
	p.intensityFalloff = p.intensity * weaponDef.falloffRate;

	PushWeaponFiredEvent(u, w, dir, w.currentTargetPos);
	LoadWeaponProjectile(&u, &w, p);
}

// CLaserProjectile::Update
void Sim::UpdateLaserProjectile(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	const Vec3 oldSpeed = p.speed;

	// UpdateIntensity
	if (p.ttl > 0) {
		// (the trail's explosion generator is not synced)
	} else if (weaponDef.laserHardStop) {
		// bolt reached its max-range but wasn't fully extended yet
		if (p.curLength < p.maxLength && !p.speed.Equals(Vec3())) p.stayTime = 1 + ToInt((p.maxLength - p.curLength) / p.speedf);

		p.speed = Vec3();
		p.speedLen = 0.0f;
	} else {
		// fade out over the next 5 frames at most
		p.intensity -= std::max(p.intensityFalloff * 0.2f, 0.2f);
		p.intensity = std::max(p.intensity, 0.0f);
	}

	// UpdateLength
	if (!p.speed.Equals(Vec3())) {
		// expand bolt to maximum length if not
		// stopped / collided OR after hardstop
		p.curLength = std::min(p.curLength + p.speedf, p.maxLength);
	} else {
		// contract bolt to zero length after stayTime
		// expires (can be immediately if not hardstop)
		p.curLength = std::max(p.curLength - p.speedf * float(p.stayTime == 0), 0.0f);
	}

	p.stayTime = std::max(p.stayTime - 1, 0);

	// (UpdateInterception: not ported)

	// UpdatePos
	if (!p.luaMoveCtrl) {
		p.pos = p.pos + p.speed;
		// note: this can change pos *and* speed
		WeaponProjectileUpdateGroundBounce(p);
		(void)oldSpeed;
	}

	// pre-decrement ttl: if projectile has to live for N frames
	// we want to check for collisions only N (not N + 1) times!
	p.ttl -= 1;
	p.checkCol = p.checkCol && (p.ttl >= 0);
	p.deleteMe = p.deleteMe || ((p.curLength <= 0.01f) && (weaponDef.laserHardStop));
	p.deleteMe = p.deleteMe || ((p.intensity <= 0.01f) && (!weaponDef.laserHardStop));
}

// CLaserProjectile::CollisionCommon, after CWeaponProjectile::Collision(...)
void Sim::LaserProjectileCollisionCommon(int projectileId, const Vec3& oldPos) {
	for (Projectile& p : projectiles_) {
		if (p.id != projectileId) continue;
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];

		// we will fade out over some time
		p.deleteMe = false;

		if (weaponDef.noExplode) return;

		p.checkCol = false;
		p.pos = oldPos;
		p.speed = Vec3();
		p.speedLen = 0.0f;

		if (p.curLength < p.maxLength) p.stayTime = 1 + ToInt((p.maxLength - p.curLength) / p.speedf);
		return;
	}
}

// ---- CMissileLauncher -----------------------------------------------------------

// CMissileLauncher::HaveFreeLineOfFire for a missile with trajectoryHeight:
// the pursuit curve it will fly, in eight straight pieces (Heun's method),
// tested against the ground and against allies, neutrals and features.
bool Sim::MissileHaveFreeLineOfFire(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	Vec3 targetVec = (tgtPos - srcPos).Flat();
	// float3::LengthNormalize
	const float xzTargetDist = targetVec.Length();
	if (xzTargetDist > 1e-12f) targetVec = targetVec * (1.0f / xzTargetDist);

	if (xzTargetDist == 0.0f) return true;

	float mdist[9] = {};    // distance radially the missile has travelled
	float mheight[9] = {};  // distance vertically the missile has travelled
	// put the startpoint and endpoints in the arrays
	mdist[8] = xzTargetDist;
	mheight[8] = (tgtPos.y - srcPos.y);

	// set up constants and temp variables
	const float maxSpeed = weaponDef.projectileSpeed;
	const float pSpeed = weaponDef.startVelocity;
	const float pAcc = weaponDef.weaponAcceleration;
	float curspeed = weaponDef.startVelocity;
	float dist = (srcPos - tgtPos).Length();
	const float rt = (tgtPos - srcPos).Length2D();
	const float yt = (tgtPos.y - srcPos.y);
	const float eH = (dist * weaponDef.trajectoryHeight);
	const float eHT = std::trunc(dist / maxSpeed);
	const float hstep = eHT / 8.0f;

	// For close targets, impact within 8 frames, just use a TestTrajectoryCone check
	if (hstep < 1.0f) return WeaponHaveFreeLineOfFireBase(owner, w, srcPos, tgtPos, trg);

	float t = 0.0f;
	// perform the Heun's method (math::pow(x, 2) is x * x)
	for (int i = 1; i < 8; i++) {
		dist = Sqrt(Square(rt - mdist[i - 1]) + Square(yt + eH * (1 - t / eHT) - mheight[i - 1]));
		curspeed = std::min((pSpeed + pAcc * t), maxSpeed);
		const float drdt = curspeed * (rt - mdist[i - 1]) / dist;
		const float dydt = curspeed * (yt + eH * (1 - t / eHT) - mheight[i - 1]) / dist;
		const float rt_est = mdist[i - 1] + hstep * drdt;
		const float yt_est = mheight[i - 1] + hstep * dydt;
		t = t + hstep;
		dist = Sqrt(Square(rt - rt_est) + Square(yt + eH * (1 - t / eHT) - yt_est));
		curspeed = std::min((pSpeed + pAcc * t), maxSpeed);
		const float drdt_est = curspeed * (rt - rt_est) / dist;
		const float dydt_est = curspeed * (yt + eH * (1 - t / eHT) - yt_est) / dist;
		mdist[i] = mdist[i - 1] + (hstep * 0.5f) * (drdt + drdt_est);
		mheight[i] = mheight[i - 1] + (hstep * 0.5f) * (dydt + dydt_est);
	}

	// check for ground collision
	if ((w.avoidFlags & COLLISION_NOGROUND) == 0) {
		int ii = 1;
		float delta1 = mdist[ii] - mdist[ii - 1];
		// do not check last bit of trajectory, sized by damageAreaOfEffect
		// to avoid false positive values at very end of trajectory
		for (float dd = 0; dd < xzTargetDist - weaponDef.damageAreaOfEffect; dd += SQUARE_SIZE) {
			// make sure we are using correct part of the trajectory
			while (ii < 8 && dd > mdist[ii]) {
				ii = ii + 1;
				delta1 = mdist[ii] - mdist[ii - 1];
			}
			const float delta2 = dd - mdist[ii - 1];
			const float ratio = delta2 / delta1;
			const float hitheight = mheight[ii - 1] + ratio * (mheight[ii] - mheight[ii - 1]);
			const Vec3 at = srcPos + targetVec * dd;
			if (GetApproximateHeight(at.x, at.z) > (srcPos.y + hitheight)) return false;
		}
	}

	// check for object collision
	ScratchList quadList(*this);
	std::vector<int>& quads = quadList.list;
	GetQuadsOnRay(srcPos, targetVec, xzTargetDist, quads);

	if (quads.empty()) return true;

	const bool scanForAllies   = ((w.avoidFlags & COLLISION_NOFRIENDLIES) == 0);
	const bool scanForNeutrals = ((w.avoidFlags & COLLISION_NONEUTRALS  ) == 0);
	const bool scanForFeatures = ((w.avoidFlags & COLLISION_NOFEATURES  ) == 0);

	// chord check: true when the object is in the way
	const auto inTheWay = [&](const Unit* u, const Feature* f) {
		const CollisionVolume& cv = (u != nullptr) ? u->cs.colVol : f->cs.colVol;
		const Vec3& o = cv.axisOffsets;
		const Vec3 cvWorldPos = (u != nullptr)
			? (UnitMidPos(*u) + ((u->frontdir * o.z) + (u->rightdir * o.x) + (u->updir * o.y)))
			: (FeatureMidPos(*f) + ((f->cs.frontdir * o.z) + (f->cs.rightdir * o.x) + (f->cs.updir * o.y)));
		const Vec3 cvRelVec = cvWorldPos - srcPos;
		const float cvRelDst = std::clamp(cvRelVec.Dot(targetVec), 0.0f, xzTargetDist);
		const Mat44 objTransform = (u != nullptr) ? UnitTransformMatrix(*u) : FeatureTransformMatrix(*f);
		CollisionQuery cq;
		for (int i = 1; i < 9; i++) {
			if (!(cvRelDst < mdist[i])) continue;
			// find the relevant linear segment, interpolate the location
			const float delta1 = mdist[i] - mdist[i - 1];
			const float delta2 = cvRelDst - mdist[i - 1];
			const float ratio = delta2 / delta1;
			const float hitheight = mheight[i - 1] + ratio * (mheight[i] - mheight[i - 1]);
			const Vec3 hitPos = srcPos + targetVec * cvRelDst + UpVector * hitheight;
			// chord check backwards while it rises, forwards while it falls
			const bool rises = (mheight[i] > mheight[i - 1]);
			const Vec3& a = rises ? srcPos : hitPos;
			const Vec3& b = rises ? hitPos : tgtPos;
			return (u != nullptr) ? DetectHitUnit(*u, objTransform, a, b, &cq, true) : DetectHitFeature(*f, objTransform, a, b, &cq, true);
		}
		return false;
	};

	for (const int quadIdx : quads) {
		const std::vector<int>& cell = quadUnits_[size_t(quadIdx)];
		if (scanForAllies) {
			for (const int id : cell) {
				const Unit* u = GetUnit(id);
				if (u == nullptr || u->allyTeam != owner.allyTeam || u == &owner || !u->cs.rayCollidable) continue;
				if (inTheWay(u, nullptr)) return false;
			}
		}
		if (scanForNeutrals) {
			for (const int id : cell) {
				const Unit* u = GetUnit(id);
				if (u == nullptr || !u->cs.neutral || u == &owner || !u->cs.rayCollidable) continue;
				if (inTheWay(u, nullptr)) return false;
			}
		}
		if (scanForFeatures) {
			for (const int id : quadFeatures_[size_t(quadIdx)]) {
				const Feature* f = FindFeature(id);
				if (f == nullptr || !f->cs.rayCollidable) continue;
				if (inTheWay(nullptr, f)) return false;
			}
		}
	}

	return true;
}

// CMissileProjectile::CMissileProjectile
void Sim::MissileProjectileInit(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	p.maxSpeed = weaponDef.projectileSpeed;
	p.isDancing = (weaponDef.dance > 0);
	p.isWobbling = (weaponDef.wobble > 0);
	p.danceTime = 1;
	p.wobbleTime = 1;

	if (weaponDef.trajectoryHeight > 0.0f) {
		const float dist = (p.pos - p.targetPos).Length();

		p.extraHeight = (dist * weaponDef.trajectoryHeight);
		p.extraHeightTime = ToInt(std::max(dist, p.maxSpeed) / p.maxSpeed);
		p.extraHeightDecay = p.extraHeight / float(p.extraHeightTime);
	}
}

// CMissileLauncher::FireImpl
void Sim::MissileFireImpl(Unit& u, Weapon& w, bool scriptCall) {
	(void)scriptCall;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

	Vec3 targetVec = w.currentTargetPos - w.weaponMuzzlePos;
	// float3::LengthNormalize
	const float targetDist = targetVec.Length();
	if (targetDist > 1e-12f) targetVec = targetVec * (1.0f / targetDist);

	if (w.onlyForward) {
		targetVec = u.frontdir;
	} else if (weaponDef.fixedLauncher) {
		targetVec = w.weaponDir;
	} else if (weaponDef.trajectoryHeight > 0.0f) {
		targetVec = (targetVec + UpVector * weaponDef.trajectoryHeight).Normalized();
	}

	targetVec += (rng_.NextVector() * WeaponSprayAngleExperience(u, w) + WeaponSalvoErrorExperience(u, w));
	targetVec = targetVec.Normalized();

	Vec3 startSpeed = targetVec * weaponDef.startVelocity;

	// NOTE: why only for SAMT units?
	if (w.onlyForward && u.def->IsStrafingAirUnit()) startSpeed += u.speed;

	Projectile p;
	p.type = ProjectileType::Missile;
	p.weaponDefIndex = w.def;
	p.targetUnitId = (w.currentTarget.type == WeaponTarget::Unit) ? w.currentTarget.unitId : -1;
	p.pos = w.weaponMuzzlePos;
	p.targetPos = w.currentTargetPos;
	p.speed = startSpeed;
	p.ttl = (w.ttl == 0) ? ToInt(std::ceil(std::max(targetDist, w.range) / w.projectileSpeed + float(25 * int(weaponDef.selfExplode)))) : w.ttl;
	p.myGravity = -weaponDef.myGravity;   // params.gravity

	MissileProjectileInit(p);

	PushWeaponFiredEvent(u, w, targetVec, w.currentTargetPos);
	const int targetUnitId = p.targetUnitId;
	const int pid = LoadWeaponProjectile(&u, &w, p);
	// the constructor's u->IncomingMissile(this), when the target is a unit (flares)
	if (targetUnitId >= 0) {
		if (Unit* t = Find(targetUnitId)) UnitIncomingMissile(*t, pid);
	}
}

// CMissileProjectile::Update
void Sim::UpdateMissileProjectile(Projectile& p) {
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(p.weaponDefIndex)];
	const Unit* own = GetUnit(p.ownerId);

	if (--p.ttl > 0) {
		if (!p.luaMoveCtrl) {
			p.speedLen += (weaponDef.weaponAcceleration * float(p.speedLen < p.maxSpeed));

			// UpdateTargeting
			Vec3 targetVel;
			if (weaponDef.tracks && p.targetUnitId >= 0) {
				if (const Unit* so = GetUnit(p.targetUnitId)) {
					// track aim- or error-position for SolidObject's
					p.targetPos = UnitAimPos(*so);
					targetVel = so->speed;

					if (p.allyTeam != -1 && !p.ignoreTrackingError) p.targetPos = UnitErrorPos(*so, p.allyTeam, true);

					p.targetPos.y = std::max(p.targetPos.y, p.targetPos.y * float(weaponDef.waterWeapon));
				}
			} else if (weaponDef.tracks && p.decoyFlareId >= 0) {
				// track regular target base-position (a flare: no speed of a weapon projectile)
				if (const Projectile* flare = FindProjectile(p.decoyFlareId)) p.targetPos = flare->pos;
			}

			// UpdateWobble
			if (p.isWobbling) {
				if ((--p.wobbleTime) <= 0) {
					p.wobbleDif = (rng_.NextVector() - p.wobbleDir) * (1.0f / 16);
					p.wobbleTime = 16;
				}

				float wobbleFact = weaponDef.wobble;

				if (own != nullptr) wobbleFact *= std::max(0.0f, 1.0f - (own->limExperience * weaponDef.ownerExpAccWeight));

				p.wobbleDir += p.wobbleDif;
				p.dir = (p.dir + p.wobbleDir * wobbleFact).Normalized();
			}

			// UpdateDance
			if (p.isDancing) {
				if ((--p.danceTime) <= 0) {
					p.danceMove = rng_.NextVector() * weaponDef.dance - p.danceCenter;
					p.danceCenter += p.danceMove;
					p.danceTime = 8;
				}

				p.pos = p.pos + p.danceMove;
			}

			const Vec3 orgTargPos = p.targetPos;
			const Vec3 targetDir = (p.targetPos - p.pos).Normalized();
			const float targetDist = (p.pos - p.targetPos).Length() + 0.1f;

			if (p.extraHeightTime > 0) {
				p.extraHeight -= p.extraHeightDecay;
				--p.extraHeightTime;

				p.targetPos.y += p.extraHeight;

				if (p.dir.y <= 0.0f) {
					// missile has reached apex, smoothly transition
					// to targetDir (can still overshoot when target
					// is too close or height difference too large)
					const float horDiff = (p.targetPos - p.pos).Length2D() + 0.01f;
					const float verDiff = (p.targetPos.y - p.pos.y) + 0.01f;
					const float dirDiff = Fabs(targetDir.y - p.dir.y);
					const float ratio = Fabs(verDiff / horDiff);

					if (((targetDir.y - p.dir.y) > 0.0f) && ((p.targetPos.y - p.extraHeight - p.pos.y) > 0.0f)) {
						p.dir.y += (dirDiff * ratio);
					} else {
						p.dir.y -= (dirDiff * ratio);
					}
				} else {
					// missile is still ascending
					if (((targetDir.y - p.dir.y) > 0.0f) && ((p.targetPos.y - p.extraHeight - p.pos.y) > 0.0f)) {
						p.dir.y += (p.extraHeightDecay / targetDist);
					} else {
						p.dir.y -= (p.extraHeightDecay / targetDist);
					}
				}
			}

			const Vec3 targetLeadVec = targetVel * (targetDist / p.maxSpeed) * 0.7f;
			const Vec3 targetLeadDir = (p.targetPos + targetLeadVec - p.pos).Normalized();

			Vec3 targetDirDif = targetLeadDir - p.dir;

			if (targetDirDif.SqLength() < Square(weaponDef.turnRate)) {
				p.dir = targetLeadDir;
			} else {
				targetDirDif = (targetDirDif - (p.dir * (targetDirDif.Dot(p.dir)))).Normalized();
				p.dir = (p.dir + (targetDirDif * weaponDef.turnRate)).Normalized();
			}

			p.targetPos = orgTargPos;

			// dir and speed.w have changed, keep speed-vector in sync
			// SetDirectionAndSpeed(dir, speed.w)
			p.speed = p.dir * p.speedLen;
		}
		// (the trail's explosion generator is not synced)
	} else {
		if (weaponDef.selfExplode) {
			// Collision(): CWeaponProjectile::Collision()
			const int pid = p.id;
			WeaponProjectileGroundCollision(p);
			// (it may have moved the table)
			for (Projectile& q : projectiles_) {
				if (q.id != pid) continue;
				if (!q.luaMoveCtrl) q.pos = q.pos + q.speed;
				q.age2++;
				q.numParts++;
				break;
			}
			return;
		} else {
			// only when TTL <= 0 do we (missiles)
			// get influenced by gravity and drag
			if (!p.luaMoveCtrl) {
				p.speed = (p.speed * 0.98f) + (UpVector * p.myGravity);
				p.speedLen = p.speed.Length();
				if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
			}
		}
	}

	if (!p.luaMoveCtrl) p.pos = p.pos + p.speed;

	p.age2++;
	p.numParts++;

	// (smoke trails are not synced; UpdateInterception: UpdateWeaponProjectile)
	WeaponProjectileUpdateGroundBounce(p);
}

}  // namespace barsim
