// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// How a unit dies: CUnit::KillUnit / ForcedKillUnit (the death or
// self-destruct explosion, then the script's Killed, which decides how much
// of a wreck is left and how long the unit stays for its death animation),
// CUnit::KilledScriptFinished, the wreck (CUnit::~CUnit: CreateWreck), the
// self-destruct countdown (CUnit::SlowUpdate, CCommandAI), and what a unit
// script may do to the world while it dies (CUnitScript::Explode).
#include "barsim/sim.h"
#include "barsim/cob.h"

#include <algorithm>

namespace barsim {

// CUnit::KillUnit (virtual), or with `forced` CUnit::ForcedKillUnit alone
void Sim::KillUnitInternal(Unit& u, Unit* attacker, bool selfDestruct, bool reclaimed, int weaponDefID, bool forced) {
	SettleTargeting(false);
	if (u.isDead) return;

	const int unitId = u.id;
	const int attackerId = (attacker != nullptr) ? attacker->id : -1;

	// CFactory::KillUnit: the unit under construction goes with the factory
	// (not through ForcedKillUnit: Spring.DestroyUnit leaves it to decay)
	if (!forced && u.def->isFactory && u.factory.curBuild >= 0) {
		if (Unit* curBuild = Find(u.factory.curBuild)) KillUnitInternal(*curBuild, nullptr, false, true, -DAMAGE_FACTORY_KILLED);
		u.factory.curBuild = -1;
	}

	u.isDead = true;
	u.cs.killerId = attackerId;
	u.cs.killerWeaponId = weaponDefID;

	// release attached units
	if (!u.tr.transported.empty()) {
		ReleaseTransportees(u, attacker, selfDestruct, reclaimed);
		attacker = Find(attackerId);
	}

	// pre-destruction event; unit may be kept around for its death sequence
	UnitEvent ev;
	ev.type = UnitEvent::Destroyed;
	ev.frame = frame_;
	ev.id = u.id;
	ev.defId = u.def->id;
	ev.team = u.team;
	ev.pos = u.pos;
	ev.facing = u.buildFacing;
	ev.attacker = attackerId;
	ev.reclaimed = (weaponDefID == -DAMAGE_RECLAIMED);
	ev.weaponDefId = weaponDefID;
	ev.atFrameStart = inFrameStart_;
	unitEvents_.push_back(ev);
	if (listener_ != nullptr) listener_->OnUnitEvent(ev);
	if (callins_.unitDestroyed) callins_.unitDestroyed(unitId, attackerId);

	if (!u.def->windGenerator.empty()) DelGenerator(u);

	u.cs.blockHeightChanges = false;
	u.deathScriptFinished = (reclaimed || u.beingBuilt);

	if (u.deathScriptFinished) return;

	const CombatUnitDef* cu = u.cs.def;
	const int wdIndex = (cu == nullptr) ? -1 : (selfDestruct ? cu->selfDExplosionDef : cu->deathExplosionDef);

	if (wdIndex >= 0) {
		const WeaponDef& wd = defs_.combat.weaponDefs[size_t(wdIndex)];
		const DamageArray da = u.expDamages.empty() ? DamageArray::FromWeaponDef(wd, int(defs_.combat.armorTypes.size())) : u.expDamages[selfDestruct ? 1 : 0];
		ExplosionParams params;
		params.pos = u.pos;
		params.dir = Vec3();
		params.damages = da;
		params.weaponDef = wdIndex;
		params.ownerId = unitId;
		params.craterAreaOfEffect = da.craterAreaOfEffect;
		params.damageAreaOfEffect = da.damageAreaOfEffect;
		params.edgeEffectiveness = da.edgeEffectiveness;
		params.explosionSpeed = da.explosionSpeed;
		params.gfxMod = (da.GetDefault() > 500.0f) ? 1.0f : 2.0f;
		params.maxGroundDeformation = 0.0f;
		params.impactOnly = false;
		params.ignoreOwner = false;
		params.damageGround = true;
		params.projectileId = -1;

		Explosion(params);
	}

	// (the explosion's callins may have moved things; the unit table does not move)
	u.cs.recentDamage += (u.maxHealth * 2.0f * float(selfDestruct));

	// start running the unit's kill-script
	if (CUnitScript* script = scripts_.GetScript(unitId)) {
		script->Killed(u.cs.recentDamage, u.maxHealth);
	} else {
		// NOT RECOIL: a sim without a script library has no Killed script to
		// ask. What nearly every BAR script answers: a wreck up to a quarter
		// of the unit's health in recent damage, a heap up to half, else
		// nothing; and the unit goes at once.
		const int severity = ToInt(u.cs.recentDamage / u.maxHealth * 100);
		u.cs.delayedWreckLevel = (severity <= 25) ? 1 : ((severity <= 50) ? 2 : 3);
		u.deathScriptFinished = true;
	}
}

bool Sim::KillUnitBy(int unitId, int attackerId, bool selfDestruct, bool reclaimed, int weaponDefId, bool forced) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	KillUnitInternal(*u, Find(attackerId), selfDestruct, reclaimed, weaponDefId, forced);
	return true;
}

// CUnit::SlowUpdate: the self-destruct countdown, a step per slow update.
// `killed` is set when the unit died of it (the slow update ends there).
void Sim::SlowUpdateSelfD(Unit& u, bool& killed) {
	killed = false;
	if (u.cs.selfDCountdown > 0) {
		if ((u.cs.selfDCountdown -= 1) == 0) {
			// avoid unfinished buildings making an explosion
			if (!u.crashing || u.beingBuilt) KillUnitInternal(u, nullptr, !u.beingBuilt, u.beingBuilt, -DAMAGE_SELFD_EXPIRED);
			killed = true;
			return;
		}
	}
}

// CUnit::CreateWreck(wreckLevel, smokeTime), from CUnit::~CUnit
void Sim::UnitCreateWreck(Unit& u, int wreckLevel, int smokeTime) {
	if (u.cs.featureDef < 0) return;
	FeatureLoadParams params;
	params.parentUnit = &u;
	params.unitDef = u.def;
	params.featureDef = u.cs.featureDef;
	params.team = u.team;
	params.allyTeam = -1;
	params.heading = u.heading;
	params.facing = u.buildFacing;
	params.wreckLevels = wreckLevel;
	params.smokeTime = smokeTime;
	const int unitId = u.id;
	const int featureId = CreateWreckage(params);
	if (featureId >= 0) PushCombatEvent(CombatEvent::FeatureCreated, featureId, unitId, 0, 0, 0.0f, 0.0f, u.pos);
}

// What a unit's script reports while it runs (UnitScriptHost::OnScriptEvent).
void Sim::ScriptHost::OnScriptEvent(const ScriptEvent& event) {
	Unit* u = sim->Find(event.unitId);
	if (u == nullptr) return;
	switch (event.type) {
		case ScriptEvent::KilledFinished: {
			// CUnit::KilledScriptFinished(wreckLevel)
			u->deathScriptFinished = true;
			u->cs.delayedWreckLevel = event.a;
		} break;
		case ScriptEvent::KillUnit: {
			// CUnitScript::GetUnitVal(KILL_UNIT): a crawling bomb going off
			const Unit* victim = (event.a > 0) ? sim->GetUnit(event.a) : u;
			if (victim == nullptr) return;
			// no explosions and no corpse for units under construction
			if (victim->beingBuilt) sim->KillUnitBy(victim->id, -1, false, true, -DAMAGE_UNIT_SCRIPT);
			else sim->KillUnitBy(victim->id, -1, event.b != 0, event.c != 0, -DAMAGE_UNIT_SCRIPT);
		} break;
		case ScriptEvent::Explode: {
			sim->ScriptExplode(*u, event.a, event.b);
		} break;
		case ScriptEvent::AimFinished: {
			// CWeapon::AimScriptFinished(retCode): the weapon's angleGood
			if (event.a >= 0 && size_t(event.a) < u->weapons.size()) u->weapons[size_t(event.a)].angleGood = (event.b != 0);
		} break;
		case ScriptEvent::AimShieldFinished: {
			// CCobInstance::ThreadCallback, CBAimShield: SetEnabled(retCode != 0)
			if (event.a >= 0 && size_t(event.a) < u->weapons.size()) u->weapons[size_t(event.a)].shieldEnabled = (event.b != 0);
		} break;
		case ScriptEvent::AttachUnit: {
			if (sim->Find(event.b) != nullptr && u->def->IsTransportUnit()) sim->AttachUnit(u->id, event.b, event.a, false);
		} break;
		case ScriptEvent::DropUnit: {
			const Unit* cargo = sim->GetUnit(event.a);
			if (cargo != nullptr && cargo->tr.transporterId == u->id && u->def->IsTransportUnit()) sim->DetachUnit(event.a);
		} break;
		case ScriptEvent::LuaCall: {
			// (FX-26) BAR's script lights and distortions, kept for a client (not synced; the
			// call also goes to BAR's Lua when it runs, as in Recoil)
			if (event.name != "UnitScriptLight" && event.name != "UnitScriptDistortion") break;
			if (sim->scriptFx_.size() >= 4096) sim->scriptFx_.erase(sim->scriptFx_.begin(), sim->scriptFx_.begin() + 2048);
			sim->scriptFx_.push_back({u->id, event.b, event.c, event.name == "UnitScriptDistortion"});
		} break;
		case ScriptEvent::EmitSfx: {
			// CUnitScript::EmitSfx: where and which way, in the world, for a client
			// to draw (CSolidObject::GetObjectSpacePos / GetObjectSpaceVec). Not synced.
			const Vec3 at = u->pos + (u->frontdir * event.pos.z) + (u->rightdir * event.pos.x) + (u->updir * event.pos.y);
			sim->PushCombatEvent(CombatEvent::ScriptSfx, u->id, event.b, event.a, 0, 0.0f, 0.0f, at);
			sim->combatEvents_.back().dir = (u->frontdir * event.dir.z) + (u->rightdir * event.dir.x) + (u->updir * event.dir.y);
			sim->ScriptEmitWeaponSfx(*u, event.a, at, event.dir.Normalized());
		} break;
		default: break;
	}
}

// CUnitScript::EmitAbsSFX: the two effects that are weapons. A script fires one
// of its unit's weapons from a piece (Legion's heat rays, the shotguns and
// stomps of the big walkers), or sets its explosion off there.
void Sim::ScriptEmitWeaponSfx(Unit& u, int sfxType, const Vec3& absPos, const Vec3& relDir) {
	// (explosion generators, 1024 + n and 16384 + n, are asked for first in the
	// engine; as weapons their numbers would be no weapon's)
	constexpr int SFX_FIRE_WEAPON = 2048, SFX_DETONATE_WEAPON = 4096;

	if ((sfxType & SFX_FIRE_WEAPON) != 0) {
		// make a weapon fire from the piece
		const unsigned int index = unsigned(sfxType) - unsigned(SFX_FIRE_WEAPON);
		if (index >= u.weapons.size()) return;   // ("invalid weapon index")
		const int unitId = u.id;
		if (u.weapons[index].def < 0) return;

		const Vec3 absDir = (u.frontdir * relDir.z) + (u.rightdir * relDir.x) + (u.updir * relDir.y);
		const WeaponTarget origTarget = u.weapons[index].currentTarget;
		// the target is one elmo in front of the emit position
		const WeaponTarget emitTarget = WeaponTarget::OfPos(absPos + absDir);
		const Vec3 origWeaponMuzzlePos = u.weapons[index].weaponMuzzlePos;

		WeaponSetAttackTarget(u, u.weapons[index], emitTarget);
		u.weapons[index].weaponMuzzlePos = absPos;
		u.weapons[index].vectorSource.model = 0;
		WeaponFire(u, u.weapons[index], true);

		Unit* self = Find(unitId);
		if (self == nullptr || index >= self->weapons.size()) return;
		Weapon& w = self->weapons[index];
		w.weaponMuzzlePos = origWeaponMuzzlePos;   // (Attack works it out anew)
		w.vectorSource.model = 0;

		// Fire might have killed the original target: then there is none
		if (!WeaponAttack(*self, w, origTarget)) WeaponDropCurrentTarget(w);
		return;
	}

	if ((sfxType & SFX_DETONATE_WEAPON) != 0) {
		// detonate weapon from piece
		const unsigned int index = unsigned(sfxType) - unsigned(SFX_DETONATE_WEAPON);
		if (index >= u.weapons.size() || u.weapons[index].def < 0) return;
		const Weapon& w = u.weapons[index];
		const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];

		ExplosionParams params;
		params.pos = absPos;
		params.dir = Vec3();
		params.damages = DamageArray::FromWeaponDef(weaponDef, int(defs_.combat.armorTypes.size()));
		params.weaponDef = w.def;
		params.ownerId = u.id;
		params.hitUnitId = -1;
		params.hitFeatureId = -1;
		params.craterAreaOfEffect = weaponDef.craterAreaOfEffect;
		params.damageAreaOfEffect = weaponDef.damageAreaOfEffect;
		params.edgeEffectiveness = weaponDef.edgeEffectiveness;
		params.explosionSpeed = weaponDef.explosionSpeed;
		params.gfxMod = 1.0f;
		params.maxGroundDeformation = 0.0f;
		params.impactOnly = weaponDef.impactOnly;
		params.ignoreOwner = weaponDef.noSelfDamage;
		params.damageGround = true;
		params.projectileId = -1;
		Explosion(params);
	}
}

// CUnitScript::Explode(piece, flags): a piece of the model flies off. The
// speed it leaves with, its spin and whether it bounces are drawn from the
// synced stream.
void Sim::ScriptExplode(Unit& u, int piece, int flags) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr) return;

	ScriptUnitInfo info;
	if (!scriptHost_.GetUnitInfo(u.id, info)) return;
	const Vec3 absPos = script->GetPieceWorldPos(piece, info);

	PushCombatEvent(CombatEvent::PieceExploded, u.id, piece, flags, 0, 0.0f, 0.0f, absPos);

	// (the heat cloud is not synced)

	// If this is true, no stuff should fly off
	if (flags & PF_NONE) return;

	// (shattering into flying triangles is not synced either)
	if (flags & PF_Shatter) return;

	// This means that we are going to do a full fledged piece explosion!
	Vec3 baseSpeed = u.speed;
	Vec3 explSpeed;
	explSpeed.x = (0.5f - rng_.NextFloat()) * 6.0f;
	explSpeed.y = 1.2f + (rng_.NextFloat() * 5.0f);
	explSpeed.z = (0.5f - rng_.NextFloat()) * 6.0f;

	// CGround::GetApproximateHeight: the centre height of the square
	const int sx = std::clamp(ToSquare(u.pos.x / float(SQUARE_SIZE)), 0, map_.mapx - 1);
	const int sz = std::clamp(ToSquare(u.pos.z / float(SQUARE_SIZE)), 0, map_.mapy - 1);
	const float approxHeight = map_.center[size_t(sz) * size_t(map_.mapx) + size_t(sx)];

	if (u.pos.y - approxHeight > 15) explSpeed.y = (0.5f - rng_.NextFloat()) * 6.0f;

	if (baseSpeed.SqLength() > 9.0f) {
		const float l  = baseSpeed.Length();
		const float l2 = 3.0f + Sqrt(l - 3.0f);
		baseSpeed *= (l2 / l);
	}

	// (smoke and fire trails depend on how many particles are on screen;
	// they change nothing synced, so the flags are passed on as asked)
	int newFlags = 0;
	newFlags |= (PF_Explode    * int((flags & PF_Explode   ) != 0));
	newFlags |= (PF_Smoke      * int((flags & PF_Smoke     ) != 0));
	newFlags |= (PF_Fire       * int((flags & PF_Fire      ) != 0));
	newFlags |= (PF_NoCEGTrail * int((flags & PF_NoCEGTrail) != 0));
	newFlags |= (PF_Recursive  * int((flags & PF_Recursive ) != 0));

	// CPieceProjectile(unit, piece, absPos, explSpeed + baseSpeed, newFlags, 0.5f)
	Projectile p;
	p.type = ProjectileType::Piece;
	p.ownerId = u.id;
	p.ownerDefId = u.def->id;
	p.allyTeam = AllyTeamOf(u.team);
	p.pos = absPos;
	p.prevPos = absPos;
	p.speed = explSpeed + baseSpeed;
	p.speedLen = p.speed.Length();
	if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	p.myGravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	p.explFlags = newFlags;
	p.piece = piece;
	p.age = 0;

	// neither spinVector nor spinParams technically need to be
	// synced, but since instances of this class are themselves
	// synced and have LuaSynced{Ctrl, Read} exposure we treat
	// them that way for consistency
	p.spinVec = rng_.NextVector();
	p.spinSpeed = rng_.NextFloat() * 20.0f;
	p.spinAngle = 0.0f;
	p.spinVec = p.spinVec.Normalized();

	p.radius = 0.5f;
	p.checkCol = false;

	AddProjectile(p);
}

int Sim::SpawnDebris(int ownerUnitId, const Vec3& pos, const Vec3& speed, int explFlags) {
	const Unit* u = GetUnit(ownerUnitId);
	if (u == nullptr) return -1;
	Projectile p;
	p.type = ProjectileType::Piece;
	p.ownerId = u->id;
	p.ownerDefId = u->def->id;
	p.allyTeam = AllyTeamOf(u->team);
	p.pos = pos;
	p.prevPos = pos;
	p.speed = speed;
	p.speedLen = p.speed.Length();
	if (p.speedLen > 0.0f) p.dir = p.speed / p.speedLen;
	p.myGravity = -map_.gravity / float(GAME_SPEED * GAME_SPEED);
	p.explFlags = explFlags;
	p.spinVec = rng_.NextVector();
	p.spinSpeed = rng_.NextFloat() * 20.0f;
	p.spinVec = p.spinVec.Normalized();
	p.radius = 0.5f;
	p.checkCol = false;
	return AddProjectile(p);
}

}  // namespace barsim
