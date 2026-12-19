// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Damage to units: CUnit::DoDamage, ApplyDamage, GetFlankingDamageBonus,
// ApplyImpulse, AddExperience, SetLastAttacker, the per-frame part of
// CUnit::Update that damage reads (recentDamage, restTime), and auto-heal
// from CUnit::SlowUpdate. Sim/Units/Unit.cpp, function for function.
#include "commandsim/sim.h"

#include <algorithm>

namespace commandsim {

// CUnit::PreInit / PostInit: what a unit starts with for combat.
void Sim::InitUnitCombat(Unit& u) {
	UnitCombatState& cs = u.cs;
	const CombatUnitDef* cu = defs_.CombatOf(*u.def);
	cs.def = cu;
	cs.height = u.def->height;
	// structures keep the ground under them from being dug up
	// (CUnit::PreInit: blockHeightChanges = unitDef->levelGround, set through
	// CBuilding; a mobile unit never blocks height changes)
	cs.blockHeightChanges = !u.IsMobile() && u.def->levelGround;

	// S3DModel::relMidPos, radius and height
	const ScriptLibrary* library = scripts_.Library();
	const ModelDef* model = (library != nullptr) ? library->FindModel(u.def->modelName) : nullptr;
	if (model != nullptr) {
		cs.relMidPos = model->mid;
	} else if (cu != nullptr && cu->model.present) {
		cs.relMidPos = cu->model.mid;
	}
	// CSolidObject::SetMidAndAimPos(model->relMidPos, model->relMidPos, true)
	cs.relAimPos = cs.relMidPos;

	if (cu == nullptr) {
		cs.colVol.InitSphere(u.radius);
		return;
	}

	cs.armorType = cu->armorType;
	cs.armoredMultiple = cu->armoredMultiple;
	if (cu->power > 0.0f) cs.power = cu->power;

	cs.flankingBonusMode = cu->flankingBonusMode;
	cs.flankingBonusDir = cu->flankingBonusDir;
	cs.flankingBonusMobility = cu->flankingBonusMobilityAdd * 1000;
	cs.flankingBonusMobilityAdd = cu->flankingBonusMobilityAdd;
	cs.flankingBonusAvgDamage = (cu->flankingBonusMax + cu->flankingBonusMin) * 0.5f;
	cs.flankingBonusDifDamage = (cu->flankingBonusMax - cu->flankingBonusMin) * 0.5f;

	cs.featureDef = cu->corpse.empty() ? -1 : defs_.FindFeatureDef(cu->corpse);

	// CUnit::PreInit: collisionVolume = unitDef->collisionVolume, then
	// InitDefault(model radius, model height, footprint)
	u.rayReach = -1.0f;
	cs.colVol.InitFromDef(cu->collisionVolume);
	cs.colVol.defaultToPieceTree = cu->usePieceCollisionVolumes || cu->collisionVolume.defaultToPieceTree;
	cs.colVol.InitDefault(u.radius, cs.height, float(u.xsize * SQUARE_SIZE), float(u.zsize * SQUARE_SIZE));
	// CUnit::PreInit: SetMidAndAimPos(...), UpdateMidAndAimPos()
	UpdateMidAndAimPos(u);
}

// CSolidObject::midPos (see UnitCombatState::midPos)
Vec3 Sim::UnitMidPos(const Unit& u) const {
	if (u.pos.Same(u.cs.midAimSyncPos)) return u.cs.midPos;
	const Vec3& r = u.cs.relMidPos;
	// CSolidObject::GetObjectSpacePos
	return u.pos + (u.frontdir * r.z) + (u.rightdir * r.x) + (u.updir * r.y);
}

// CSolidObject::UpdateMidAndAimPos: midPos = GetMidPos(), aimPos = GetAimPos()
void Sim::UpdateMidAndAimPos(Unit& u) {
	const Vec3& rm = u.cs.relMidPos;
	const Vec3& ra = u.cs.relAimPos;
	u.cs.midPos = u.pos + (u.frontdir * rm.z) + (u.rightdir * rm.x) + (u.updir * rm.y);
	u.cs.aimPos = u.pos + (u.frontdir * ra.z) + (u.rightdir * ra.x) + (u.updir * ra.y);
	u.cs.midAimSyncPos = u.pos;
}

// CSolidObject::Move(dv, true): the position and both points go by dv
void Sim::UnitMove(Unit& u, const Vec3& dv) {
	// (a position someone changed without telling: start over from it)
	if (!u.pos.Same(u.cs.midAimSyncPos)) UpdateMidAndAimPos(u);
	u.pos += dv;
	u.cs.midPos += dv;
	u.cs.aimPos += dv;
	u.cs.midAimSyncPos = u.pos;
}

// CSolidObject::ComposeMatrix(pos)
Mat44 Sim::UnitTransformMatrix(const Unit& u) const {
	return Mat44(u.pos, -u.rightdir, u.updir, u.frontdir);
}

void Sim::SetUnitVelocityAndSpeed(Unit& u, const Vec3& v) {
	u.speed = v;
	u.speedLen = v.Length();
}

void Sim::PushCombatEvent(CombatEvent::Type type, int a, int b, int c, int weaponDef, float f, float g, const Vec3& pos) {
	CombatEvent ev;
	ev.type = type;
	ev.frame = frame_;
	ev.a = a; ev.b = b; ev.c = c;
	ev.weaponDef = weaponDef;
	ev.f = f; ev.g = g;
	ev.pos = pos;
	combatEvents_.push_back(ev);
}

std::vector<CombatEvent> Sim::TakeCombatEvents() {
	std::vector<CombatEvent> out;
	out.swap(combatEvents_);
	return out;
}

// CUnit::Update, after the physical state and the position error
void Sim::UpdateUnitCombat(Unit& u) {
	if (u.beingBuilt) return;
	if (u.isDead) return;

	u.cs.recentDamage *= 0.9f;
	u.cs.flankingBonusMobility += u.cs.flankingBonusMobilityAdd;

	if (u.stunned) {
		// paralyzed weapons shouldn't reload
		for (Weapon& w : u.weapons) ++(w.reloadStatus);
		return;
	}

	u.cs.restTime += 1;
}

// CUnit::SlowUpdate: a unit below full health mends by itself
void Sim::AutoHeal(Unit& u) {
	const CombatUnitDef* cu = u.cs.def;
	if (cu == nullptr) return;
	if (u.health < u.maxHealth) {
		u.health += (cu->idleAutoHeal * float(u.cs.restTime > cu->idleTime));
		u.health += cu->autoHeal;
		u.health = std::min(u.health, u.maxHealth);
	}
}

float Sim::GetFlankingDamageBonus(Unit& u, const Vec3& attackDir) {
	UnitCombatState& cs = u.cs;
	float flankingBonus = 1.0f;

	if (cs.flankingBonusMode <= 0) return flankingBonus;

	if (cs.flankingBonusMode == 1) {
		// mode 1 = global coordinates, mobile
		cs.flankingBonusDir += (attackDir * cs.flankingBonusMobility);
		cs.flankingBonusDir = cs.flankingBonusDir.Normalized();
		cs.flankingBonusMobility = 0.0f;
		flankingBonus = (cs.flankingBonusAvgDamage - attackDir.Dot(cs.flankingBonusDir) * cs.flankingBonusDifDamage);
	} else {
		Vec3 adirRelative;
		adirRelative.x = attackDir.Dot(u.rightdir);
		adirRelative.y = attackDir.Dot(u.updir);
		adirRelative.z = attackDir.Dot(u.frontdir);

		if (cs.flankingBonusMode == 2) {
			// mode 2 = unit coordinates, mobile
			cs.flankingBonusDir += (adirRelative * cs.flankingBonusMobility);
			cs.flankingBonusDir = cs.flankingBonusDir.Normalized();
			cs.flankingBonusMobility = 0.0f;
		}

		// modes 2 and 3 both use this; 3 is unit coordinates, immobile
		flankingBonus = (cs.flankingBonusAvgDamage - adirRelative.Dot(cs.flankingBonusDir) * cs.flankingBonusDifDamage);
	}

	return flankingBonus;
}

void Sim::SetLastAttacker(Unit& u, const Unit& attacker) {
	if (AllyTeamOf(u.team) == AllyTeamOf(attacker.team)) return;

	u.cs.lastAttackFrame = frame_;
	u.cs.lastAttackerId = attacker.id;
}

void Sim::AddExperience(Unit& u, float exp) {
	if (exp == 0.0f) return;

	const float oldMaxHealth = u.maxHealth;
	const float oldExperience = u.cs.experience;

	u.cs.experience += exp;
	u.limExperience = u.cs.experience / (u.cs.experience + 1.0f);

	NoteExperienceGrade(u.id, oldExperience, u.cs.experience);

	if (combatRules_.expPowerScale > 0.0f) {
		const float defPower = (u.cs.def != nullptr && u.cs.def->power > 0.0f) ? u.cs.def->power : 100.0f;
		u.cs.power = defPower * (1.0f + (u.limExperience * combatRules_.expPowerScale));
	}

	if (combatRules_.expReloadScale > 0.0f) u.ws.reloadSpeed = (1.0f + (u.limExperience * combatRules_.expReloadScale));

	if (combatRules_.expHealthScale > 0.0f) {
		u.maxHealth = std::max(0.1f, u.def->health * (1.0f + (u.limExperience * combatRules_.expHealthScale)));
		u.health *= (u.maxHealth / oldMaxHealth);
	}
}

void Sim::ApplyDamage(Unit& u, Unit* attacker, const DamageArray& damages, float& baseDamage, float& experienceMod) {
	if (damages.paralyzeDamageTime == 0) {
		// real damage
		if (baseDamage > 0.0f) {
			// AddUnitDamageStats: what the unit had lost so far, up to this hit
			// (the engine's own arithmetic)
			const float counted = std::clamp(u.maxHealth - u.health, 0.0f, baseDamage);
			if (attacker != nullptr) TeamRef(attacker->team).CurrentStats().damageDealt += counted;
			TeamRef(u.team).CurrentStats().damageReceived += counted;

			u.health -= baseDamage;
		} else {
			// healing
			u.health -= baseDamage;
			u.health = std::min(u.health, u.maxHealth);

			if (u.health > u.paralyzeDamage && !rules_.paralyzeOnMaxHealth) SetStunned(u, false);
		}
	} else {
		// paralyzation damage (adds reduced experience for the attacker)
		experienceMod *= 0.1f;

		// paralyzeDamage may not get higher than baseHealth * (paralyzeTime + 1),
		// which means the unit will be destunned after <paralyzeTime> seconds.
		// (maximum paralyzeTime of all paralyzer weapons which recently hit it ofc)
		//
		// rate of paralysis-damage reduction is lower if the unit has less than
		// maximum health to ensure stun-time is always equal to <paralyzeTime>
		const float empDeclineRate = 1.0f / rules_.paralyzeDeclineRate;
		const float baseHealth = (rules_.paralyzeOnMaxHealth ? u.maxHealth : u.health);
		const float paralysisDecayRate = baseHealth * empDeclineRate;
		const float sumParalysisDamage = paralysisDecayRate * float(damages.paralyzeDamageTime);
		const float maxParalysisDamage = std::max(baseHealth + sumParalysisDamage - u.paralyzeDamage, 0.0f);

		if (baseDamage > 0.0f) {
			// clamp the dealt paralysis-damage to [0, maxParalysisDamage]
			baseDamage = std::clamp(baseDamage, 0.0f, maxParalysisDamage);

			// no attacker gains experience from a stunned target
			experienceMod *= float(1 - int(u.stunned));
			// increase the current level of paralysis-damage
			u.paralyzeDamage += baseDamage;

			if (u.paralyzeDamage >= baseHealth) SetStunned(u, true);
		} else {
			// no experience from healing a non-stunned target
			experienceMod *= float(u.paralyzeDamage > 0.0f);
			// decrease ("heal") the current level of paralysis-damage
			u.paralyzeDamage += baseDamage;
			u.paralyzeDamage = std::max(u.paralyzeDamage, 0.0f);

			if (u.paralyzeDamage <= baseHealth) SetStunned(u, false);
		}
	}

	u.cs.recentDamage += baseDamage;
}

void Sim::DoDamage(Unit& u, const DamageArray& damages, const Vec3& impulse, Unit* attacker, int weaponDefID, int projectileID) {
	if (u.isDead || u.crashing) return;
	if (u.tr.inVoid) return;

	const int unitId = u.id;
	const int attackerId = (attacker != nullptr) ? attacker->id : -1;

	float baseDamage = damages.Get(u.cs.armorType);
	float experienceMod = combatRules_.expMultiplier;
	float impulseMult = 1.0f;

	const bool isCollision = (weaponDefID == -DAMAGE_COLLISION_OBJECT || weaponDefID == -DAMAGE_COLLISION_GROUND);
	const bool isParalyzer = (damages.paralyzeDamageTime != 0);

	if (!isCollision && baseDamage > 0.0f) {
		if (attacker != nullptr) {
			SetLastAttacker(u, *attacker);

			// FIXME -- not the impulse direction?
			baseDamage *= GetFlankingDamageBonus(u, (attacker->pos - u.pos).Normalized());
		}

		// (SET ARMORED and Spring.SetUnitArmored keep curArmorMultiple)
		baseDamage *= u.cs.curArmorMultiple;
		u.cs.restTime = 0; // bleeding != resting
	}

	// (stand-in for Command's unit_dgun_behaviour: gadget:UnitPreDamaged)
	if (barDgun_ && CommandDgunActive()) CommandDgunUnitPreDamaged(u, attacker, weaponDefID, projectileID, &baseDamage);

	if (combatCallins_.unitPreDamaged &&
	    combatCallins_.unitPreDamaged(unitId, attackerId, baseDamage, weaponDefID, projectileID, isParalyzer, &baseDamage, &impulseMult))
		return;

	// (a callin may have created units: the table does not move, see SetListener)
	if (CUnitScript* script = scripts_.GetScript(unitId)) {
		// CCobInstance::WorldHitByWeapon: HitByWeapon(unit->GetObjectSpaceVec(hitDir) * 500, ...)
		const Vec3 hitDir = -((impulse * impulseMult).Normalized2D());
		const Vec3 objDir = (u.frontdir * hitDir.z) + (u.rightdir * hitDir.x) + (u.updir * hitDir.y);
		script->HitByWeapon(objDir * 500.0f, weaponDefID, baseDamage);
	}
	UnitApplyImpulse(u, (impulse * impulseMult) / u.mass);
	ApplyDamage(u, attacker, damages, baseDamage, experienceMod);

	{
		PushCombatEvent(CombatEvent::UnitDamaged, unitId, attackerId, int(isParalyzer), weaponDefID, baseDamage, u.health, u.pos);
		if (combatCallins_.unitDamaged) combatCallins_.unitDamaged(unitId, attackerId, baseDamage, weaponDefID, projectileID, isParalyzer);

		// unit might have been killed via Lua from within UnitDamaged (e.g.
		// through a recursive DoDamage call from AddUnitDamage or directly
		// via DestroyUnit); can skip the rest
		if (u.id != unitId || u.isDead) return;
	}

	if (!isCollision && baseDamage > 0.0f) {
		if ((attacker != nullptr) && AllyTeamOf(u.team) != AllyTeamOf(attacker->team)) {
			const float scaledExpMod = 0.1f * experienceMod * (u.cs.power / attacker->cs.power);
			const float scaledDamage = std::max(0.0f, (baseDamage + std::min(0.0f, u.health))) / u.maxHealth;

			AddExperience(*attacker, scaledExpMod * scaledDamage);
		}
	}

	if (u.health > 0.0f) return;

	// CUnit::KillUnit: a crashing aircraft dies when it hits the ground
	if (u.crashing && !u.beingBuilt) return;

	const bool beingBuilt = u.beingBuilt;
	const int allyTeam = AllyTeamOf(u.team);
	KillUnitInternal(u, attacker, false, false, weaponDefID);

	if (!u.isDead || beingBuilt || attacker == nullptr) return;
	if (allyTeam == AllyTeamOf(attacker->team)) return;
	TeamRef(attacker->team).CurrentStats().unitsKilled += (1 - int(isCollision));
}

void Sim::UnitApplyImpulse(Unit& u, const Vec3& impulse) {
	if (Unit* transporter = Find(u.tr.transporterId)) {
		// transfer impulse to unit transporting us, scaled by its mass
		UnitApplyImpulse(*transporter, (impulse * u.mass) / transporter->mass);
		return;
	}
	const int sx = std::clamp(ToSquare(u.pos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
	const int sz = std::clamp(ToSquare(u.pos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
	// CGround::GetNormal
	const Vec3& groundNormal = map_.normal[size_t(sz * map_.mapx + sx)];
	const Vec3 scaledNormal = groundNormal * std::min(0.0f, impulse.Dot(groundNormal)) * float(u.onGround);
	const Vec3 modImpulse = impulse - scaledNormal;

	if (!CanApplyImpulse(u, modImpulse)) return;

	// CSolidObject::ApplyImpulse
	SetUnitVelocityAndSpeed(u, u.speed + modImpulse);
}

bool Sim::AddUnitDamage(int unitId, float damage, int paralyzeTime, int attackerId, int weaponDefId, const Vec3& impulse) {
	Unit* u = Find(unitId);
	if (u == nullptr || !(damage == damage)) return false;
	DamageArray damages(damage);
	damages.paralyzeDamageTime = std::max(0, paralyzeTime);
	DoDamage(*u, damages, impulse, Find(attackerId), weaponDefId, -1);
	return true;
}

bool Sim::SetUnitCollisionVolumeData(int unitId, const Vec3& scales, const Vec3& offsets, int vType, int tType, int axis) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->cs.colVol.InitShape(scales, offsets, vType, tType, axis);
	u->rayReach = -1.0f;
	return true;
}

bool Sim::SetUnitMidPos(int unitId, const Vec3& relMidPos) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->cs.relMidPos = relMidPos;
	u->rayReach = -1.0f;
	// CSolidObject::SetMidPos(mp, relative): midPos = GetMidPos()
	{
		const Vec3 aim = UnitAimPos(*u);
		UpdateMidAndAimPos(*u);
		u->cs.aimPos = aim;
	}
	return true;
}

bool Sim::SetUnitBlockHeightChanges(int unitId, bool block) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->cs.blockHeightChanges = block;
	return true;
}

bool Sim::GetUnitArmored(int unitId) const {
	const Unit* u = GetUnit(unitId);
	return u != nullptr && u->cs.armoredState;
}

// LuaSyncedCtrl::SetUnitArmored
bool Sim::SetUnitArmored(int unitId, const bool* armored, const float* multiple) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (armored != nullptr) {
		u->cs.armoredState = *armored;
		// (GET ARMORED reads the script's copy)
		if (CUnitScript* script = scripts_.GetScript(unitId)) script->SetArmoredState(*armored);
	}
	if (multiple != nullptr) u->cs.armoredMultiple = *multiple;
	u->cs.curArmorMultiple = (armored != nullptr && *armored) ? u->cs.armoredMultiple : 1.0f;
	return true;
}

int Sim::SelfDCountdown(int unitId) const {
	const Unit* u = GetUnit(unitId);
	return (u != nullptr) ? u->cs.selfDCountdown : 0;
}

void Sim::HashCombat(const std::function<void(const void*, size_t)>& sink) const {
	auto f32 = [&](float v) { const uint32_t b = HashBits(v); sink(&b, sizeof b); };
	auto i32 = [&](int v) { sink(&v, sizeof v); };
	auto v3 = [&](const Vec3& v) { f32(v.x); f32(v.y); f32(v.z); };
	for (const int id : active_) {
		const Unit& u = units_[size_t(id)];
		const UnitCombatState& cs = u.cs;
		f32(u.maxHealth); f32(cs.recentDamage); i32(cs.restTime); i32(cs.selfDCountdown); i32(cs.delayedWreckLevel);
		i32(cs.lastAttackerId); i32(cs.lastAttackFrame); f32(cs.flankingBonusMobility); v3(cs.flankingBonusDir);
		f32(cs.experience); f32(cs.power); i32(int(cs.armoredState)); i32(int(u.isDead)); i32(int(u.deathScriptFinished));
		i32(int(cs.skidding) | (int(cs.flying) << 1) | (int(cs.useHeading) << 2));
		f32(cs.skidRotSpeed); f32(cs.skidRotAccel); v3(cs.skidRotVector);
		v3(u.frontdir); v3(u.updir);
		// what projectiles and rays meet: the hit volume, the midpoint and aim
		// point, the collidable bits, neutrality, piece volumes a host has set
		// (the default ones are a function of the model and filled on demand)
		i32(cs.colVol.volumeType | (cs.colVol.volumeAxes[0] << 4) | (int(cs.colVol.ignoreHits) << 8) |
		    (int(cs.colVol.defaultToPieceTree) << 9) | (int(cs.colVol.useContHitTest) << 10));
		f32(u.radius); f32(cs.height);
		v3(cs.colVol.fullAxisScales); v3(cs.colVol.axisOffsets); v3(cs.relMidPos); v3(cs.relAimPos);
		i32(int(cs.modelBoundsSet));
		if (cs.modelBoundsSet) { v3(cs.modelBounds.fullAxisScales); v3(cs.modelBounds.axisOffsets); }
		i32(int(cs.projCollidable) | (int(cs.rayCollidable) << 1) | (int(cs.neutral) << 2) | (int(cs.pieceVolsSet) << 3));
		if (cs.pieceVolsSet) {
			for (const CollisionVolume& pv : cs.pieceVols) {
				i32(pv.volumeType | (pv.volumeAxes[0] << 4) | (int(pv.ignoreHits) << 8));
				v3(pv.fullAxisScales); v3(pv.axisOffsets);
			}
		}
	}
	for (const Feature& f : features_) {
		i32(f.id); f32(f.health); f32(f.cs.speedX); f32(f.cs.speedZ); f32(f.speedY); v3(f.pos);
		i32(f.cs.udef != nullptr ? f.cs.udef->id : -1); i32(f.cs.smokeTime); i32(f.cs.fireTime);
		if (f.cs.resurrectProgress != 0.0f) f32(f.cs.resurrectProgress); i32(f.team);
		i32(int(f.cs.projCollidable) | (int(f.cs.rayCollidable) << 1)); v3(f.cs.relMidPos);
		// its axes (they follow the ground when it moves) and the carried mid position
		v3(f.cs.frontdir); v3(f.cs.updir); v3(f.cs.rightdir); v3(f.cs.midPos); v3(f.cs.midSyncPos);
	}
	for (const auto& bucket : waitingDamages_) {
		i32(int(bucket.size()));
		for (const WaitingDamage& wd : bucket) {
			i32(wd.targetId); i32(wd.attackerId); i32(wd.weaponId); f32(wd.damage.damages[0]); v3(wd.impulse);
		}
	}
	i32(int(explosionUpdateQueue_.size())); i32(int(explUpdateQueueIdx_));
	for (const MapDamageExplo& e : explosionUpdateQueue_) { i32(e.ttl); v3(e.pos); f32(e.strength); f32(e.radius); }
	i32(int(projectiles_.size()));
	for (const Projectile& p : projectiles_) {
		i32(p.id); i32(int(p.type)); i32(p.ownerId); v3(p.pos); v3(p.speed); i32(p.age); i32(p.explFlags);
		i32(int(p.checkCol) | (int(p.deleteMe) << 1)); v3(p.spinVec); f32(p.spinSpeed); f32(p.spinAngle);
		i32(int(p.weapon)); i32(int(p.collisionFlags)); i32(p.targetUnitId);
		if (p.weapon) {
			// a weapon's projectile (weapon_projectile.cpp, weapon_missile.cpp)
			i32(p.weaponDef); i32(p.weaponDefIndex); i32(p.weaponNum); i32(p.ttl); i32(p.bounces);
			i32(p.teamId);
			i32(int(p.hitscan) | (int(p.luaMoveCtrl) << 1) | (int(p.isDancing) << 2) | (int(p.isWobbling) << 3) | (int(p.collided) << 4) | (int(p.ignoreWater) << 5));
			v3(p.dir); v3(p.startPos); v3(p.targetPos); f32(p.myRange); f32(p.myGravity); f32(p.radius); f32(p.speedLen);
			f32(p.invTtl); f32(p.curTime); f32(p.maxSpeed); f32(p.extraHeight); f32(p.extraHeightDecay);
			i32(p.age2); i32(p.numParts); i32(p.extraHeightTime); i32(p.danceTime); i32(p.wobbleTime);
			v3(p.danceMove); v3(p.danceCenter); v3(p.wobbleDir); v3(p.wobbleDif);
			f32(p.speedf); f32(p.maxLength); f32(p.curLength); f32(p.intensity); f32(p.intensityFalloff); i32(p.stayTime);
			v3(p.aimError); f32(p.tracking); f32(p.maxGoodDif); f32(p.distanceToTravel); i32(p.uptime); i32(int(p.turnToTarget));
			i32(int(p.targeted)); i32(p.interceptTargetId);
			v3(p.spread); f32(p.physLife); i32(p.nextBubble);
			i32(int(p.bounced)); v3(p.bounceHitPos); f32(p.bounceSpeed); f32(p.bounceFraction);
			i32(p.numSparks);
			for (int k = 0; k < p.numSparks; ++k) i32(p.sparkTtl[k]);
		}
	}
	// the two Command weapon gadgets' stand-ins (command_weapon_gadgets.cpp)
	i32(int(barPreaim_) | (int(barContinuousAim_) << 1) | (int(barDgun_) << 2)); i32(int(barSpamCount_.size()));
	i32(int(barDgunRows_.size()));
	for (const auto& [key, row] : barDgunRows_) { i32(key); i32(row.ownerId); i32(row.weaponDefIndex); f32(row.timeout); i32(int(row.flying)); }
	for (const auto& [key, value] : barSpamCount_) { i32(key.first); i32(key.second); i32(value.first); i32(value.second); }
	HashInterceptState(sink);
	i32(int(projectileFreeKeys_.size()));
	const uint64_t fp = featureIdPool_.Hash();
	sink(&fp, sizeof fp);
}

}  // namespace commandsim
