// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The Sim's side of unit scripts: creating a unit's script, answering what
// scripts ask about units and terrain, and hashing script state. The script
// engine itself (unit_script.cpp, cob.cpp) does not know the Sim.
#include "barsim/sim.h"

#include <algorithm>

#include "barsim/cob.h"

namespace barsim {

void Sim::SetScriptLibrary(std::shared_ptr<ScriptLibrary> library) {
	scripts_.SetLibrary(std::move(library));
}

// CUnit::PreInit creates the script, CUnit::PostInit runs Create (and, for
// COB, SetMaxReloadTime) once the weapons are known.
void Sim::CreateUnitScript(Unit& u) {
	// CUnit::PostInit: CWeaponLoader::InitWeapons comes between the script's
	// creation and its Create (it asks the script for each weapon's pieces)
	if (!scripts_.HasLibrary()) { InitWeapons(u); return; }
	CUnitScript* script = scripts_.CreateScript(u.id, u.def->scriptName, u.def->modelName);
	if (script == nullptr) { InitWeapons(u); return; }
	// CWeaponLoader: reloadTime = max(1, int(reload * GAME_SPEED))
	if (u.def->maxWeaponReload > 0.0f) script->maxReloadFrames = std::max(1, ToInt(u.def->maxWeaponReload * float(GAME_SPEED)));
	UpdateModelBounds(u);
	InitWeapons(u);
	script->Create();
}

bool Sim::GetUnitPieceWorldPos(int unitId, int scriptPiece, Vec3& out) {
	CUnitScript* script = scripts_.GetScript(unitId);
	ScriptUnitInfo info;
	if (script == nullptr || !script->PieceExists(scriptPiece) || !scriptHost_.GetUnitInfo(unitId, info)) return false;
	out = script->GetPieceWorldPos(scriptPiece, info);
	return true;
}

void Sim::AdvanceScripts(int frames) {
	if (!scripts_.HasLibrary()) return;
	for (int i = 0; i < frames; ++i) {
		// (stand-in for Lua-scripted builders: a frame of their script, too)
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.arm) LuaArmGameFrame(u);
		}
		scripts_.Tick(1000 / GAME_SPEED);
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.arm) LuaArmTick(u);
		}
	}
}

void Sim::HashScripts(StateSink& sink) const {
	scripts_.HashState(sink);
}

// CCobThread::LuaCall -> luaRules->Cob2Lua: a unit script's call goes to BAR's
// Lua (XP-5: the advanced solar collector's lua_solarpoint, which turns it to
// the sun); without Lua it is answered with failure.
bool Sim::ScriptHost::LuaCall(const std::string& name, int unitId, int argCount, int* args) {
	if (sim->listener_ == nullptr) return false;
	return sim->listener_->Cob2Lua(name, unitId, argCount, args);
}

// CUnitScript::GetUnitVal's WEAPON_RELOADSTATE, WEAPON_RELOADTIME, WEAPON_ACCURACY,
// WEAPON_SPRAY, WEAPON_RANGE and WEAPON_PROJECTILE_SPEED: weapon p1's value
// (counted from 1), or with p1 < 0 weapon -p1's set to p2 and the old one
// answered; -1 for a weapon the unit does not have (XP-8). The scavenger boss's
// AimWeapon3 returns at once while `get WEAPON_RELOADSTATE(3)` is ahead of the
// frame; answered -1 it went on aiming after each shot and turned its arm back
// over the shot's recoil animation (pve_scavengers_x, frame 2,393).
bool Sim::ScriptHost::WeaponValue(int unitId, int val, int p1, int p2, int& result) {
	Unit* u = sim->Find(unitId);
	if (u == nullptr) return false;
	const size_t numWeapons = u->weapons.size();
	result = -1;
	if (p1 > 0 && size_t(p1) <= numWeapons) {
		const Weapon& w = u->weapons[size_t(p1 - 1)];
		switch (val) {
			case cobval::WEAPON_RELOADSTATE: result = w.reloadStatus; break;
			case cobval::WEAPON_RELOADTIME: result = w.reloadTime; break;
			case cobval::WEAPON_ACCURACY: result = int(w.accuracyError * float(COBSCALE)); break;
			case cobval::WEAPON_SPRAY: result = int(w.sprayAngle * float(COBSCALE)); break;
			case cobval::WEAPON_RANGE: result = int(w.range * float(COBSCALE)); break;
			case cobval::WEAPON_PROJECTILE_SPEED: result = int(w.projectileSpeed * float(COBSCALE)); break;
			default: return false;
		}
		return true;
	}
	if (p1 < 0 && size_t(-p1) <= numWeapons) {
		Weapon& w = u->weapons[size_t(-p1 - 1)];
		switch (val) {
			case cobval::WEAPON_RELOADSTATE: result = w.reloadStatus; w.reloadStatus = p2; break;
			case cobval::WEAPON_RELOADTIME: result = w.reloadTime; w.reloadTime = p2; break;
			case cobval::WEAPON_ACCURACY: result = int(w.accuracyError * float(COBSCALE)); w.accuracyError = float(p2) / float(COBSCALE); break;
			case cobval::WEAPON_SPRAY: result = int(w.sprayAngle * float(COBSCALE)); w.sprayAngle = float(p2) / float(COBSCALE); break;
			case cobval::WEAPON_RANGE: {
				result = int(w.range * float(COBSCALE));
				const float range = float(p2) / float(COBSCALE);
				if (w.def >= 0) sim->WeaponUpdateRange(w, range); else w.range = range;
			} break;
			case cobval::WEAPON_PROJECTILE_SPEED: {
				// (as Spring.SetUnitWeaponState's "projectileSpeed": CLaserCannon's
				// own UpdateProjectileSpeed, which also rounds the range, is not ported)
				result = int(w.projectileSpeed * float(COBSCALE));
				w.projectileSpeed = float(p2) / float(COBSCALE);
			} break;
			default: return false;
		}
		return true;
	}
	return true;
}

bool Sim::ScriptHost::GetUnitInfo(int unitId, ScriptUnitInfo& out) const {
	const Unit* u = sim->GetUnit(unitId);
	if (u == nullptr) return false;
	out.pos = u->pos;
	out.frontdir = u->frontdir;
	out.rightdir = u->rightdir;
	out.updir = u->updir;
	out.heading = u->heading;
	out.health = u->health;
	out.maxHealth = u->maxHealth;
	out.buildProgress = u->buildProgress;
	out.radius = u->radius;
	out.speedLen = u->speedLen;
	out.maxSpeed = u->mover.maxSpeed;
	out.team = u->team;
	out.allyTeam = u->allyTeam;
	out.cobID = -1;                     // BAR defines none
	out.reversing = u->mover.reversing;
	out.upright = u->def->upright;
	// CSolidObject::IsInWater: the in-water state bit, set while the unit's
	// position is at or below the water surface
	out.inWater = (u->pos.y <= 0.0f);
	out.crashing = u->crashing;
	out.transporterId = u->tr.transporterId;
	return true;
}

float Sim::ScriptHost::GetGroundHeightReal(float x, float z) const {
	return sim->map_.HeightReal(x, z);
}

int Sim::ScriptHost::GetGameFrame() const { return sim->frame_; }
int Sim::ScriptHost::GetMaxUnits() const { return MAX_UNITS; }

bool Sim::ScriptHost::AreAllied(int allyTeamA, int allyTeamB) const { return allyTeamA == allyTeamB; }

// The synced random numbers COB scripts draw (the RAND opcode,
// CobThread.cpp: gsRNG.NextInt(r2 - r1 + 1) + r1): the sim's one stream.
uint32_t Sim::ScriptHost::RandInt(uint32_t n) {
	return n == 0 ? 0 : sim->rng_.NextInt(n);
}

}  // namespace barsim
