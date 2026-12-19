// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Damage to units: CUnit::DoDamage, ApplyDamage, GetFlankingDamageBonus,
// ApplyImpulse, AddExperience, SetLastAttacker, the per-frame part of
// CUnit::Update that damage reads (recentDamage, restTime), and auto-heal
// from CUnit::SlowUpdate. Sim/Units/Unit.cpp, function for function.
#include "barsim/sim.h"

#include <algorithm>
#include <cmath>

namespace barsim {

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
	// 7966048bf (2026.11.06): UnitDef normalises flankingBonusDir
	cs.flankingBonusDir = EngineAtLeast(kEngine2026_11_06) ? cu->flankingBonusDir.Normalized() : cu->flankingBonusDir;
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
	SYNC_F3(u.cs.midPos, u.id);
	SYNC_F3(u.cs.aimPos, u.id);
}

// CSolidObject::Move(dv, true): the position and both points go by dv
void Sim::UnitMove(Unit& u, const Vec3& dv) {
	// (a position someone changed without telling: start over from it)
	if (!u.pos.Same(u.cs.midAimSyncPos)) UpdateMidAndAimPos(u);
	u.pos += dv;
	u.cs.midPos += dv;
	u.cs.aimPos += dv;
	u.cs.midAimSyncPos = u.pos;
	SYNC_F3(u.cs.midPos, u.id);
	SYNC_F3(u.cs.aimPos, u.id);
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

std::vector<Sim::ScriptFx> Sim::TakeScriptFx() {
	std::vector<ScriptFx> out;
	out.swap(scriptFx_);
	return out;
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
		const float heal = cu->idleAutoHeal * float(u.cs.restTime > cu->idleTime);
		if (heal != 0.0f || cu->autoHeal != 0.0f) SettleTargeting(false);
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
	SettleTargeting(false);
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
		if (u.dc.active) baseDamage *= DIRECT_DAMAGE_TAKEN;   // (Command's armour for a driven unit, direct_control.cpp)
		u.cs.restTime = 0; // bleeding != resting
	}

	if (gameHooks_ != nullptr) gameHooks_->UnitPreDamaged(*this, u, attacker, weaponDefID, projectileID, &baseDamage);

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

// CUnit::StartSelfD (UPSTREAM-SYNC e66036579, 2026.11.06)
void Sim::StartSelfD(Unit& u, float seconds) {
	const int frames = ToInt(std::ceil(seconds * float(GAME_SPEED)));
	// 0 means inactive, which only frame 0 could produce
	u.cs.selfDTargetFrame = std::max(1, frame_ + frames);
	PushCombatEvent(CombatEvent::SelfDestruct, u.id, u.cs.selfDTargetFrame, 0, 0, 0.0f, 0.0f, u.pos);
	if (listener_ != nullptr) listener_->UnitSelfDestructStarted(u.id, float(frames) * (1.0f / float(GAME_SPEED)));
}

// CUnit::CancelSelfD
void Sim::CancelSelfD(Unit& u) {
	if (u.cs.selfDTargetFrame <= 0) return;
	const float secondsLeft = SelfDSecondsLeft(u.id);
	u.cs.selfDTargetFrame = 0;
	PushCombatEvent(CombatEvent::SelfDestruct, u.id, 0, 0, 0, 0.0f, 0.0f, u.pos);
	if (listener_ != nullptr) listener_->UnitSelfDestructCancelled(u.id, secondsLeft);
}

// CUnit::FinishSelfD: avoid unfinished buildings making an explosion
void Sim::FinishSelfD(Unit& u) {
	if (!u.crashing || u.beingBuilt) KillUnitInternal(u, nullptr, !u.beingBuilt, u.beingBuilt, -DAMAGE_SELFD_EXPIRED);
}

float Sim::SelfDSecondsLeft(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || u->cs.selfDTargetFrame <= 0) return -1.0f;
	return float(std::max(0, u->cs.selfDTargetFrame - frame_)) * (1.0f / float(GAME_SPEED));
}

bool Sim::StartSelfDById(int unitId, float seconds) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	StartSelfD(*u, seconds);
	return true;
}

bool Sim::CancelSelfDById(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	CancelSelfD(*u);
	return true;
}

bool Sim::FinishSelfDById(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (u->stunned) return false;
	FinishSelfD(*u);
	return true;
}

void Sim::HashCombat(StateSink& sink, HashSections& parts) const {
	for (const int id : active_) {
		const Unit& u = units_[size_t(id)];
		const UnitCombatState& cs = u.cs;
		if (EngineAtLeast(kEngine2026_11_06)) sink.Put(cs.selfDTargetFrame);
		sink.Put(u.maxHealth, cs.recentDamage, cs.restTime, cs.selfDCountdown, cs.delayedWreckLevel,
		         cs.lastAttackerId, cs.lastAttackFrame, cs.flankingBonusMobility, cs.flankingBonusDir,
		         cs.experience, cs.power, int(cs.armoredState), int(u.isDead), int(u.deathScriptFinished),
		         int(cs.skidding) | (int(cs.flying) << 1) | (int(cs.useHeading) << 2),
		         cs.skidRotSpeed, cs.skidRotAccel, cs.skidRotVector,
		         u.frontdir, u.updir);
		// what projectiles and rays meet: the hit volume, the midpoint and aim
		// point, the collidable bits, neutrality, piece volumes a host has set
		// (the default ones are a function of the model and filled on demand)
		sink.Put(cs.colVol.volumeType | (cs.colVol.volumeAxes[0] << 4) | (int(cs.colVol.ignoreHits) << 8) |
		    (int(cs.colVol.defaultToPieceTree) << 9) | (int(cs.colVol.useContHitTest) << 10));
		sink.Put(u.radius, cs.height,
		         cs.colVol.fullAxisScales, cs.colVol.axisOffsets, cs.relMidPos, cs.relAimPos,
		         int(cs.modelBoundsSet));
		if (cs.modelBoundsSet) { sink.Put(cs.modelBounds.fullAxisScales, cs.modelBounds.axisOffsets); }
		sink.Put(int(cs.projCollidable) | (int(cs.rayCollidable) << 1) | (int(cs.neutral) << 2) | (int(cs.pieceVolsSet) << 3));
		if (cs.pieceVolsSet) {
			for (const CollisionVolume& pv : cs.pieceVols) {
				sink.Put(pv.volumeType | (pv.volumeAxes[0] << 4) | (int(pv.ignoreHits) << 8),
				         pv.fullAxisScales, pv.axisOffsets);
			}
		}
	}
	for (const Feature& f : features_) {
		sink.Put(f.id, f.health, f.cs.speedX, f.cs.speedZ, f.speedY, f.pos,
		         f.cs.udef != nullptr ? f.cs.udef->id : -1, f.cs.smokeTime, f.cs.fireTime);
		if (f.cs.resurrectProgress != 0.0f) sink.Put(f.cs.resurrectProgress);
		sink.Put(f.team,
		         int(f.cs.projCollidable) | (int(f.cs.rayCollidable) << 1), f.cs.relMidPos);
		// its axes (they follow the ground when it moves) and the carried mid position
		sink.Put(f.cs.frontdir, f.cs.updir, f.cs.rightdir, f.cs.midPos, f.cs.midSyncPos);
	}
	for (const auto& bucket : waitingDamages_) {
		sink.Put(int(bucket.size()));
		for (const WaitingDamage& wd : bucket) {
			sink.Put(wd.targetId, wd.attackerId, wd.weaponId, wd.damage.damages[0], wd.impulse);
		}
	}
	sink.Put(int(explosionUpdateQueue_.size()), int(explUpdateQueueIdx_));
	for (const MapDamageExplo& e : explosionUpdateQueue_) { sink.Put(e.ttl, e.pos, e.strength, e.radius); }
	sink.End(HashSection::Combat, parts);
	sink.Put(int(projectiles_.size()));
	for (const Projectile& p : projectiles_) {
		sink.Put(p.id, int(p.type), p.ownerId, p.pos, p.speed, p.age, p.explFlags,
		         int(p.checkCol) | (int(p.deleteMe) << 1), p.spinVec, p.spinSpeed, p.spinAngle,
		         int(p.weapon), int(p.collisionFlags), p.targetUnitId);
		if (p.weapon) {
			// a weapon's projectile (weapon_projectile.cpp, weapon_missile.cpp)
			sink.Put(p.weaponDef, p.weaponDefIndex, p.weaponNum, p.ttl, p.bounces,
			         p.teamId,
			         int(p.hitscan) | (int(p.luaMoveCtrl) << 1) | (int(p.isDancing) << 2) | (int(p.isWobbling) << 3) | (int(p.collided) << 4) | (int(p.ignoreWater) << 5),
			         p.dir, p.startPos, p.targetPos, p.myRange, p.myGravity, p.radius, p.speedLen,
			         p.invTtl, p.curTime, p.maxSpeed, p.extraHeight, p.extraHeightDecay,
			         p.age2, p.numParts, p.extraHeightTime, p.danceTime, p.wobbleTime,
			         p.danceMove, p.danceCenter, p.wobbleDir, p.wobbleDif,
			         p.speedf, p.maxLength, p.curLength, p.intensity, p.intensityFalloff, p.stayTime,
			         p.aimError, p.tracking, p.maxGoodDif, p.distanceToTravel, p.uptime, int(p.turnToTarget));
			sink.Put(int(p.targeted), p.interceptTargetId,
			         p.spread, p.physLife, p.nextBubble,
			         int(p.bounced), p.bounceHitPos, p.bounceSpeed, p.bounceFraction,
			         p.numSparks);
			for (int k = 0; k < p.numSparks; ++k) sink.Put(p.sparkTtl[k]);
			// a missile a flare took, or one told to ignore its tracking error (SIM-WEAP)
			if (p.decoyFlareId >= 0 || p.ignoreTrackingError) sink.Put(p.decoyFlareId, int(p.ignoreTrackingError));
		}
		// CFlareProjectile (SIM-WEAP)
		if (p.type == ProjectileType::Flare) {
			sink.Put(p.flareActivateFrame, p.flareDeathFrame, p.flareNumSubProjs, p.flareMaxSubProjs, p.flareLastSubProj, p.myGravity, p.speedLen);
		}
	}
	if (gameHooks_ != nullptr) gameHooks_->HashProjectileState(sink); else sink.Put(0, 0, 0);
	HashInterceptState(sink);
	sink.Put(int(projectileFreeKeys_.size()));
	const uint64_t fp = featureIdPool_.Hash();
	sink.U64(fp);
}

}  // namespace barsim
