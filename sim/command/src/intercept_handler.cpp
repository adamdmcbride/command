// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Interception: CInterceptHandler (Sim/Misc/InterceptHandler.cpp: which
// interceptor weapon hears of which projectile on its way into its coverage),
// CWeapon::UpdateInterceptTarget (the closest of them becomes the target) and
// CWeaponProjectile::UpdateInterception (an interceptor that comes within its
// area of effect of what it flies at explodes both).
#include "commandsim/sim.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace commandsim {

namespace {

// CWeaponProjectile::CanBeInterceptedBy
bool CanBeInterceptedBy(const DefTable& defs, const Projectile& p, const WeaponDef& wd) {
	return ((defs.combat.weaponDefs[size_t(p.weaponDefIndex)].targetable & wd.interceptor) != 0);
}

}  // namespace

// CInterceptHandler::Update
void Sim::InterceptHandlerUpdate(bool forced) {
	if (((frame_ % UNIT_SLOWUPDATE_RATE) != 0) && !forced) return;
	if (interceptorWeapons_.empty() || interceptables_.empty()) return;

	// (copies of the two lists and lookups by id: a gadget asked below may
	// remove a unit or a projectile)
	const std::vector<std::pair<int, int>> interceptors = interceptorWeapons_;
	const std::vector<int> interceptables = interceptables_;

	for (const auto& [unitId, weaponNum] : interceptors) {
		for (const int projectileId : interceptables) {
			Unit* wOwner = Find(unitId);
			if (wOwner == nullptr || size_t(weaponNum) >= wOwner->weapons.size()) break;
			Weapon* w = &wOwner->weapons[size_t(weaponNum)];
			const WeaponDef& wDef = defs_.combat.weaponDefs[size_t(w->def)];
			const Projectile* p = FindProjectile(projectileId);
			if (p == nullptr) continue;

			if (!CanBeInterceptedBy(defs_, *p, wDef)) continue;
			if (std::find(w->incomingProjectileIDs.begin(), w->incomingProjectileIDs.end(), projectileId) != w->incomingProjectileIDs.end()) continue;

			if (p->allyTeam >= 0 && AlliedAllyTeams(wOwner->allyTeam, p->allyTeam)) continue;

			// note: will be called every Update so long as gadget does not return true
			if (listener_ != nullptr) {
				if (!listener_->AllowWeaponInterceptTarget(unitId, weaponNum, EngineWeaponDefId(w->def), projectileId)) continue;
				wOwner = Find(unitId);
				p = FindProjectile(projectileId);
				if (wOwner == nullptr || p == nullptr) continue;
				w = &wOwner->weapons[size_t(weaponNum)];
			}

			// there are four cases when an interceptor <w> should fire at a projectile <p>:
			//     1. p's target position inside w's interception circle (w's owner can move!)
			//     2. p's current position inside w's interception circle
			//     3. p's projected impact position inside w's interception circle
			//     4. p's trajectory intersects w's interception circle
			const float coverageSq = Square(wDef.coverageRange);
			const float weaponDist = (p->pos - w->aimFromPos).Length();
			const float impactDist = LineGroundCol(p->pos, p->pos + p->dir * weaponDist);

			const Vec3 pImpactPos = p->pos + p->dir * impactDist;
			const Vec3 pTargetPos = p->targetPos;
			const Vec3 pWeaponVec = p->pos - w->aimFromPos;

			if (w->aimFromPos.SqDistance2D(pTargetPos) < coverageSq) {
				w->incomingProjectileIDs.push_back(projectileId);
				continue; // 1
			}

			if (pWeaponVec.SqLength2D() < coverageSq) {
				w->incomingProjectileIDs.push_back(projectileId);
				continue; // 2
			}

			if (w->aimFromPos.SqDistance2D(pImpactPos) < coverageSq) {
				const Vec3 pTargetDir = (pTargetPos - p->pos).Normalized();
				const Vec3 pImpactDir = (pImpactPos - p->pos).Normalized();

				// the projected impact position can briefly shift into the covered
				// area during transition from vertical to horizontal flight, so we
				// perform an extra test (NOTE: assumes non-parabolic trajectory)
				if (pTargetDir.Dot(pImpactDir) >= 0.999f) {
					w->incomingProjectileIDs.push_back(projectileId);
					continue; // 3
				}
			}

			// (std::clamp(sep, 0, impactDist): impactDist may be -1, "no impact")
			float sepDist = -(pWeaponVec.Dot(p->dir));
			sepDist = (sepDist < 0.0f) ? 0.0f : ((impactDist < sepDist) ? impactDist : sepDist);
			const Vec3 pMinSepPos = p->pos + p->dir * sepDist;
			const Vec3 pMinSepVec = w->aimFromPos - pMinSepPos;

			if (pMinSepVec.SqLength() < coverageSq) {
				w->incomingProjectileIDs.push_back(projectileId);
				continue; // 4
			}
		}
	}
}

// CInterceptHandler::AddInterceptTarget
void Sim::AddInterceptTarget(int projectileId) {
	// keep track of all interceptable projectiles
	interceptables_.push_back(projectileId);
	InterceptHandlerUpdate(true);
}

// ~CWeapon: CInterceptHandler::RemoveInterceptorWeapon
void Sim::RemoveInterceptorWeapons(int unitId) {
	interceptorWeapons_.erase(std::remove_if(interceptorWeapons_.begin(), interceptorWeapons_.end(),
		[unitId](const std::pair<int, int>& e) { return e.first == unitId; }), interceptorWeapons_.end());
}

// CWeapon::UpdateInterceptTarget
void Sim::WeaponUpdateInterceptTarget(Unit& u, Weapon& w) {
	(void)u;
	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
	int newTarget = -1;
	float minInterceptTargetDistSq = std::numeric_limits<float>::max();

	if (w.currentTarget.type == WeaponTarget::Intercept) {
		if (const Projectile* cur = FindProjectile(w.currentTarget.interceptId)) minInterceptTargetDistSq = (w.aimFromPos - cur->pos).SqLength();
	}

	for (const int projID : w.incomingProjectileIDs) {
		const Projectile* wp = FindProjectile(projID);
		if (wp == nullptr) continue;

		const float curInterceptTargetDistSq = (w.aimFromPos - wp->pos).SqLength();

		// set by CWeaponProjectile's ctor when the interceptor fires
		if (weaponDef.interceptSolo && wp->targeted) continue;

		if (curInterceptTargetDistSq >= minInterceptTargetDistSq) continue;

		minInterceptTargetDistSq = curInterceptTargetDistSq;

		// trigger us to auto-fire at this incoming projectile
		newTarget = projID;
	}

	if (newTarget >= 0) {
		WeaponDropCurrentTarget(w);
		WeaponTarget t;
		t.type = WeaponTarget::Intercept;
		t.interceptId = newTarget;
		w.currentTarget = t;
	}
}

// CWeaponProjectile::UpdateInterception
void Sim::WeaponProjectileUpdateInterception(int projectileId) {
	const Projectile* self = FindProjectile(projectileId);
	if (self == nullptr || self->interceptTargetId < 0) return;
	const int targetId = self->interceptTargetId;
	const Projectile* po = FindProjectile(targetId);
	if (po == nullptr) return;

	const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(self->weaponDefIndex)];
	const auto find = [this](int id) -> Projectile* {
		for (Projectile& q : projectiles_) if (q.id == id) return &q;
		return nullptr;
	};

	// we are the interceptor, point us toward the interceptee pos each frame
	// (normally not needed, subclasses handle it directly in their Update()'s
	// *until* our owner dies)
	if (GetUnit(self->ownerId) == nullptr) find(projectileId)->targetPos = po->pos + po->speed;

	// (hitscan interceptors: no Command weapon is one)
	if (self->hitscan) return;

	// FIXME: if (pos.SqDistance(po->pos) < Square(weaponDef->collisionSize)) {
	if ((self->pos - po->pos).SqLength() >= Square(weaponDef.damageAreaOfEffect)) return;

	{
		CombatEvent ev;
		ev.type = CombatEvent::ProjectileIntercepted;
		ev.frame = frame_;
		ev.a = targetId;
		ev.b = projectileId;
		ev.c = (GetUnit(self->ownerId) != nullptr) ? self->ownerId : -1;
		ev.weaponDef = po->weaponDef;
		ev.pos = po->pos;
		combatEvents_.push_back(ev);
	}

	// po->Collision(weapon), or po->Collision() when the weapon that fired it
	// is gone: for a projectile that is not hitscan the same explosion, but
	// only the latter is overridden by the subclasses
	const Unit* poOwner = GetUnit(po->ownerId);
	const bool poWeapon = (poOwner != nullptr && po->weaponNum >= 0 && size_t(po->weaponNum) < poOwner->weapons.size());
	if (poWeapon) {
		Projectile* q = find(targetId);
		WeaponProjectileExplode(*q, -1, -1, q->pos, q->speed);
	} else {
		WeaponProjectileGroundCollision(*find(targetId));
	}

	if (Projectile* q = find(projectileId)) WeaponProjectileGroundCollision(*q);
}

// CObject::~CObject of a projectile: whoever depended on it hears of it
// (CInterceptHandler, CWeapon and CWeaponProjectile::DependentDied)
void Sim::ProjectileDependentDied(int projectileId) {
	const auto it = std::find(interceptables_.begin(), interceptables_.end(), projectileId);
	if (it == interceptables_.end()) return;   // only an interceptable one is ever a target
	interceptables_.erase(it);

	for (const auto& [unitId, weaponNum] : interceptorWeapons_) {
		Unit* u = Find(unitId);
		if (u == nullptr || size_t(weaponNum) >= u->weapons.size()) continue;
		Weapon& w = u->weapons[size_t(weaponNum)];
		if (w.currentTarget.type == WeaponTarget::Intercept && w.currentTarget.interceptId == projectileId) WeaponDropCurrentTarget(w);
		// spring::VectorErase: the last takes its place
		const auto in = std::find(w.incomingProjectileIDs.begin(), w.incomingProjectileIDs.end(), projectileId);
		if (in != w.incomingProjectileIDs.end()) {
			*in = w.incomingProjectileIDs.back();
			w.incomingProjectileIDs.pop_back();
		}
	}
	for (Projectile& p : projectiles_) {
		if (p.interceptTargetId == projectileId) p.interceptTargetId = -1;
	}
}

void Sim::HashInterceptState(const std::function<void(const void*, size_t)>& sink) const {
	const auto i32 = [&sink](int v) { sink(&v, sizeof v); };
	if (!interceptorWeapons_.empty()) {
		i32(int(interceptorWeapons_.size()));
		for (const auto& [unitId, weaponNum] : interceptorWeapons_) {
			i32(unitId); i32(weaponNum);
			const Unit* u = GetUnit(unitId);
			if (u == nullptr || size_t(weaponNum) >= u->weapons.size()) continue;
			const Weapon& w = u->weapons[size_t(weaponNum)];
			i32(int(w.incomingProjectileIDs.size()));
			for (const int id : w.incomingProjectileIDs) i32(id);
		}
	}
	if (!interceptables_.empty()) {
		i32(int(interceptables_.size()));
		for (const int id : interceptables_) i32(id);
	}
	// (stand-in for unit_stockpile_limit)
	if (!barStockpileTarget_.empty()) {
		i32(int(barStockpile_));
		for (const auto& [id, target] : barStockpileTarget_) { i32(id); i32(target); }
	}
}

}  // namespace commandsim
