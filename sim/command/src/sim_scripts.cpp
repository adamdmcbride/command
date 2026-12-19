// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The Sim's side of unit scripts: creating a unit's script, answering what
// scripts ask about units and terrain, and hashing script state. The script
// engine itself (unit_script.cpp, cob.cpp) does not know the Sim.
#include "commandsim/sim.h"

#include <algorithm>

#include "commandsim/cob.h"

namespace commandsim {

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
			if (u.builder.luaStandIn) LuaArmGameFrame(u);
		}
		scripts_.Tick(1000 / GAME_SPEED);
		for (int id : active_) {
			Unit& u = units_[size_t(id)];
			if (u.builder.luaStandIn) LuaArmTick(u);
		}
	}
}

void Sim::HashScripts(const std::function<void(const void*, size_t)>& sink) const {
	scripts_.HashState(sink);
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
	out.cobID = -1;                     // Command defines none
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

}  // namespace commandsim
