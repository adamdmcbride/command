// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What a builder does each frame and what build power does to its target:
// Recoil's CBuilder (PreInit, Update, UpdateBuild, UpdateReclaim, StartBuild,
// StopBuild, SetRepairTarget, SetReclaimTarget, ScriptStartBuilding,
// DependentDied), CUnit::AddBuildPower / AllowedReclaim / the construction
// decay in SlowUpdate, CStaticMoveType::SlowUpdate and CFeature::AddBuildPower.
// Terraforming is in terraform.cpp, the order logic in builder_cai.cpp.
//
// Not ported: resurrect and capture, restoring terrain (CMD_RESTORE), nano
// particles and sounds, cloak handling, the unit-limit per team (only the
// definition's own limit is checked), and every Lua callin a Command gadget could
// veto a step through (AllowUnitBuildStep, AllowFeatureBuildStep,
// AllowUnitCreation, TerraformComplete): AllowUnitBuildStep and
// AllowFeatureBuildStep go to Sim::ConstructionCallins, the others answer
// "allowed".
#include "commandsim/sim.h"

#include <algorithm>
#include <cmath>

#include "commandsim/cob.h"

namespace commandsim {

namespace {

constexpr float INV_GAME_SPEED = 1.0f / float(GAME_SPEED);

// SpringMath's GetHeadingFromVectorF: a rational approximation of atan2
float GetHeadingFromVectorF(const float dx, const float dz) {
	float h = 0.0f;

	if (dz != 0.0f) {
		// ensure a minimum distance between dz and 0 such that
		// sqr(dx/dz) never exceeds abs(num_limits<float>::max)
		const float sz = dz * 2.0f - 1.0f;
		const float d  = dx / (dz + 0.000001f * sz);
		const float dd = d * d;

		if (Fabs(d) > 1.0f) {
			h = ((d < 0.0f) ? -1.0f : 1.0f) * HALFPI - d / (dd + 0.28f);
		} else {
			h = d / (1.0f + 0.28f * dd);
		}

		// add PI (if dx > 0) or -PI (if dx < 0) when dz < 0
		h += ((PI * (float(dx > 0.0f) * 2.0f - 1.0f)) * float(dz < 0.0f));
	} else {
		h = HALFPI * (float(dx > 0.0f) * 2.0f - 1.0f);
	}

	return h;
}

float ClampRadPi(float f) {
	// first wrap to [0, 2pi)
	f = f - TWOPI * BuildFloor(f / TWOPI);

	// now shift to [-pi, pi)
	if (f >= PI) f -= TWOPI;

	// Precaution: turn -0.0f into +0.0f
	f += 0.0f;
	return f;
}

// unit_script.cpp's ClampRad: an angle in [0, 2*pi), as the engine's
// animations keep it
constexpr float THREEPI = PI * 3.0f;
float ClampRad(float f) {
	f += 0.0f;   // turns -0 into +0
	f = f - TWOPI * std::floor(f / TWOPI);
	return f;
}

// Lua's math.rad on a 32-bit number
float LuaRad(float degrees) {
	return float(double(degrees) * (3.14159265358979323846 / 180.0));
}

bool IsLuaScript(const UnitDef& ud) {
	const std::string& s = ud.scriptName;
	return s.size() >= 4 && (s.compare(s.size() - 4, 4, ".lua") == 0 || s.compare(s.size() - 4, 4, ".LUA") == 0);
}

}  // namespace

// CUnit::UpdateWind: tells a wind generator's script the wind, relative to
// the way the unit faces (CCobInstance::WindChanged: SetSpeed, SetDirection).
void Sim::UpdateWind(Unit& u, float x, float z, float strength) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr) return;
	const float windHeading = ClampRadPi(GetHeadingFromVectorF(-x, -z) - float(u.heading) * TAANG2RAD);
	const float windStrength = std::min(strength, u.def->windGenerator.energy);

	script->WindChanged(windHeading, windStrength);
}

// ---- CBuilder ---------------------------------------------------------------

// CBuilder::PreInit
void Sim::InitBuilder(Unit& u) {
	BuilderState& b = u.builder;
	const UnitDef& ud = *u.def;
	b.range3D = ud.buildRange3D;
	b.buildDistance = ud.buildDistance;

	b.buildSpeed     = INV_GAME_SPEED * ud.buildSpeed;
	b.repairSpeed    = INV_GAME_SPEED * ud.repairSpeed;
	b.reclaimSpeed   = INV_GAME_SPEED * ud.reclaimSpeed;
	b.resurrectSpeed = INV_GAME_SPEED * ud.resurrectSpeed;
	b.captureSpeed   = INV_GAME_SPEED * ud.captureSpeed;
	b.terraformSpeed = INV_GAME_SPEED * ud.terraformSpeed;
	b.luaStandIn = IsLuaScript(ud);
}

bool Sim::CanAssistUnit(const Unit& builder, const Unit& u, const UnitDef* def) const {
	if (!builder.def->canAssist) return false;

	return ((def == nullptr || u.def == def) && u.beingBuilt && (u.buildProgress < 1.0f) && (u.soloBuilder == -1 || u.soloBuilder == builder.id));
}

// The script's INBUILDSTANCE. A sim without a script library has no scripts
// at all and nothing to wait for: its builders always count as in stance.
bool Sim::InBuildStance(const Unit& u) const {
	const CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr) return true;
	return script->InBuildStance();
}

// CBuilder::ScriptStartBuilding
bool Sim::ScriptStartBuilding(Unit& u, const Vec3& pos, bool silent) {
	(void)silent;       // only decides whether the build sound plays
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr) return true;

	// (CSolidObject::midPos: the carried one, and where Lua put it: Command's
	// SetUnitMidAndAimPos moves a commander's)
	const Vec3 midPos = UnitMidPos(u);
	const Vec3 wantedDir = (pos - midPos).Normalized();
	const float h = GetHeadingFromVectorF(wantedDir.x, wantedDir.z);
	const float p = LibmAsin(wantedDir.Dot(u.updir));
	const float pitch = LibmAsin(u.frontdir.Dot(u.updir));
	const float relHeading = ClampRadPi(h - float(u.heading) * TAANG2RAD);
	const float relPitch = p - pitch;

	if (script->HasStartBuilding()) {
		// clamping p - pitch not needed, range of asin is -PI/2..PI/2,
		// so max difference between two asin calls is PI.
		script->StartBuilding(relHeading, relPitch);
	} else if (u.builder.luaStandIn && u.builder.lua.created) {
		// NOT RECOIL: ARMCOM_lus.lua, script.StartBuilding(heading, pitch):
		// Signal(SIG_AIM) (ends a Restore that sleeps), Turn(ruparm, 1,
		// rad(-55) - pitch, rad(390)), WaitForTurn(ruparm, 1), then
		// INBUILDSTANCE. The thread waits for whatever turn of that arm
		// finishes next (see "Lua commander" below).
		BuilderState::LuaArmScript& lua = u.builder.lua;
		std::erase_if(lua.sleepers, [](const BuilderState::LuaSleeper& sl) { return sl.kind == 2; });
		if (!lua.armMoving) lua.armWaited = false;       // a new animation has nobody waiting
		lua.armDest = ClampRad(LuaRad(-55.0f) - relPitch);
		lua.armSpeed = LuaRad(390.0f);
		lua.armMoving = true;
		lua.armWaited = true;
	}

	return script->InBuildStance();
}

void Sim::ScriptStopBuilding(Unit& u) {
	CUnitScript* script = scripts_.GetScript(u.id);
	if (script == nullptr) return;
	if (u.builder.luaStandIn && !script->IsCob()) {
		// NOT RECOIL: ARMCOM_lus.lua, script.StopBuilding: INBUILDSTANCE off at
		// once, Signal(SIG_AIM), StartThread(Restore): Sleep(3000), then the
		// arm back to 0 at 95 degrees per second. A StartBuilding thread that
		// still waits for the arm is not ended by that signal: when the arm's
		// turn finishes it sets INBUILDSTANCE all the same.
		script->SetInBuildStance(false);
		if (u.builder.lua.created) {
			std::erase_if(u.builder.lua.sleepers, [](const BuilderState::LuaSleeper& sl) { return sl.kind == 2; });
			LuaArmSleep(u, 3000.0f, 2, 0);
		}
		return;
	}
	script->StopBuilding();
}

// ---- Lua commander -------------------------------------------------------------
// NOT RECOIL: a model of the threads of Command's scripts/Units/ARMCOM_lus.lua
// (test-30013) that turn the right upper arm (ruparm) about x, under the rules
// of Command's Lua script framework (luarules/gadgets/unit_script.lua):
//   - Sleep(ms) is floor(ms * 0.03030303) frames, one at least; sleepers wake
//     in the gadget's GameFrame, before the units are updated, the one that
//     went to sleep last first.
//   - StartThread runs the function at once, up to its first Sleep or wait.
//   - Turn(piece, axis, angle, speed) is an engine animation: one step per
//     script tick (after the units), re-aimed if one is under way; a thread in
//     WaitForTurn runs on in the tick in which the animation finishes.
//   - Lua numbers are 32-bit floats in Recoil.
// What the script does with the arm:
//   script.Create         StartThread(UnitSpeed); StartThread(StopWalking)
//   UnitSpeed             every Sleep(131): animSpeed = clamp(4 * 1.125 * top
//                         speed / current speed, 2, 8) (8 while it stands)
//   StopWalking           turn(ruparm, 1, 24.693159, 39.648544)
//   script.StartMoving    bMoving = true; StartThread(walk)
//   walk                  13 keyframes; each turns the arm to that keyframe's
//                         angle at its speed / animSpeed, then
//                         Sleep(33 * animSpeed - 1); it runs round keyframes
//                         2..13 while bMoving and ends at the first wake after
//                         bMoving went false. (Its Signal(SIG_WALK) is never
//                         armed: a walk thread still asleep when the unit
//                         starts again carries on beside the new one.)
//   script.StopMoving     bMoving = false; StartThread(StopWalking)
//   script.StartBuilding, script.StopBuilding, Restore: see ScriptStartBuilding
// So INBUILDSTANCE comes when a turn of the arm finishes while a StartBuilding
// thread waits: the build turn itself (390 degrees per second), or the
// StopWalking turn (39.6 degrees per second) that replaced it because the
// unit came to rest after StartBuilding was called, or a walk keyframe's.
// Not modelled: the weapon threads (AimWeapon also turns this arm; the sim
// has no weapons), the dance, and every other piece.
namespace {

struct LuaWalkKey { float angle, speed; };
// ruparm, axis 1, of the walk's keyframes ("Frame:4" .. "Frame:52")
constexpr LuaWalkKey kLuaWalk[13] = {
	{21.424041f, 98.073542f}, {16.696394f, 141.829407f}, {12.622570f, 122.214735f}, {12.782766f, 4.805883f},
	{13.904138f, 33.641183f}, {16.947865f, 91.311783f}, {22.234335f, 158.594124f}, {27.520808f, 158.594175f},
	{29.923749f, 72.088224f}, {28.884286f, 31.183878f}, {26.384334f, 74.998551f}, {23.351554f, 90.983396f},
	{21.424041f, 57.825406f},
};

}  // namespace

// turn(ruparm, 1, goal, speed): Turn(piece, axis, rad(goal), rad(speed))
void Sim::LuaArmTurn(Unit& u, float degrees, float degreesPerSecond) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	if (!lua.armMoving) lua.armWaited = false;       // a new animation has nobody waiting
	lua.armDest = ClampRad(LuaRad(degrees));
	lua.armSpeed = LuaRad(degreesPerSecond);
	lua.armMoving = true;
}

void Sim::LuaArmSleep(Unit& u, float milliseconds, uint8_t kind, uint8_t stage) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	int n = ToInt(milliseconds * 0.03030303f);         // floor: the argument is never negative here
	if (n <= 0) n = 1;
	BuilderState::LuaSleeper sl;
	sl.wake = lua.clock + n;
	sl.seq = lua.seq++;
	sl.kind = kind;
	sl.stage = stage;
	lua.sleepers.push_back(sl);
}

// UnitSpeed's loop body up to its Sleep
void Sim::LuaArmUnitSpeed(Unit& u) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	float maxSpeed = u.def->speed;
	maxSpeed = maxSpeed + (maxSpeed / 8.0f);         // "add fudge": animFramesPerKeyframe is 4
	// Spring.GetUnitVelocity's fourth value: the length of the speed vector
	const float currentSpeed = u.speed.Length() * 30.0f;
	float animSpeed = currentSpeed;
	if (animSpeed < 1.0f) animSpeed = 1.0f;
	animSpeed = (maxSpeed * 4.0f) / animSpeed;
	if (animSpeed < 2.0f) animSpeed = 2.0f;
	if (animSpeed > 8.0f) animSpeed = 8.0f;
	lua.animSpeed = animSpeed;
	LuaArmSleep(u, 131.0f, 0, 0);
}

// script.Create
void Sim::LuaArmCreate(Unit& u) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	lua = BuilderState::LuaArmScript();
	lua.created = true;
	LuaArmUnitSpeed(u);
	LuaArmTurn(u, 24.693159f, 39.648544f);           // StopWalking
}

// script.StartMoving
void Sim::LuaArmStartMoving(Unit& u) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	if (!lua.created) return;
	lua.bMoving = true;
	// walk(): the first keyframe, then asleep
	LuaArmTurn(u, kLuaWalk[0].angle, kLuaWalk[0].speed / lua.animSpeed);
	LuaArmSleep(u, (33.0f * lua.animSpeed) - 1.0f, 1, 1);
}

// script.StopMoving
void Sim::LuaArmStopMoving(Unit& u) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	if (!lua.created) return;
	lua.bMoving = false;
	LuaArmTurn(u, 24.693159f, 39.648544f);           // StopWalking
}

// The gadget's GameFrame for this unit: its sleepers that are due, last first.
void Sim::LuaArmGameFrame(Unit& u) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	if (!lua.created) return;
	++lua.clock;
	for (;;) {
		int best = -1;
		for (size_t i = 0; i < lua.sleepers.size(); ++i) {
			if (lua.sleepers[i].wake != lua.clock) continue;
			if (best < 0 || lua.sleepers[i].seq > lua.sleepers[size_t(best)].seq) best = int(i);
		}
		if (best < 0) break;
		const BuilderState::LuaSleeper sl = lua.sleepers[size_t(best)];
		lua.sleepers.erase(lua.sleepers.begin() + best);
		switch (sl.kind) {
			case 0: LuaArmUnitSpeed(u); break;
			case 1: {
				// walk: the next keyframe if the unit still moves, else the thread is over
				if (!lua.bMoving) break;
				LuaArmTurn(u, kLuaWalk[sl.stage].angle, kLuaWalk[sl.stage].speed / lua.animSpeed);
				LuaArmSleep(u, (33.0f * lua.animSpeed) - 1.0f, 1, uint8_t(sl.stage == 12 ? 1 : sl.stage + 1));
			} break;
			default: {
				// Restore, after its Sleep(3000): turn(ruparm, 1, 0, 95)
				LuaArmTurn(u, 0.0f, 95.0f);
			} break;
		}
	}
}

// The script tick for this unit: the arm's animation takes a step
// (CUnitScript::TickTurnAnim); a StartBuilding thread waiting for it runs on.
void Sim::LuaArmTick(Unit& u) {
	BuilderState::LuaArmScript& lua = u.builder.lua;
	if (!lua.created || !lua.armMoving) return;
	lua.armCur = ClampRad(lua.armCur);
	const float speed = lua.armSpeed / float(GAME_SPEED);
	const float delta = std::fmod(lua.armDest - lua.armCur + THREEPI, TWOPI) - PI;
	if (Fabs(delta) <= speed) {
		lua.armCur = lua.armDest;
		lua.armMoving = false;
		if (lua.armWaited) {
			lua.armWaited = false;
			if (CUnitScript* script = scripts_.GetScript(u.id)) script->SetInBuildStance(true);
		}
		return;
	}
	lua.armCur = ClampRad(lua.armCur + ((delta > 0.0f) ? speed : -speed));
}

// CBuilder::Update, up to CUnit::Update
void Sim::UpdateBuilder(Unit& u) {
	static const Command stopCommand = Command::Stop();
	const Command& fCommand = (!u.queue.empty()) ? u.queue.front() : stopCommand;

	bool updated = false;

	if (!u.beingBuilt) {
		updated = updated || UpdateTerraform(u);
		updated = updated || AssistTerraform(u);
		updated = updated || UpdateBuild(u, fCommand);
		updated = updated || UpdateReclaim(u, fCommand);
		updated = updated || UpdateResurrect(u, fCommand);
		updated = updated || UpdateCapture(u, fCommand);
	}
}

bool Sim::UpdateBuild(Unit& u, const Command& fCommand) {
	BuilderState& b = u.builder;
	Unit* curBuildee = Find(b.curBuild);

	if (curBuildee == nullptr || !IsInBuildRange(u, curBuildee->pos, curBuildee->buildeeRadius)) return false;

	if (fCommand.id == CMD_WAIT) {
		if (curBuildee->buildProgress < 1.0f) {
			// prevent buildee from decaying (we cannot call StopBuild here)
			UnitAddBuildPower(*curBuildee, u, 0.0f);
		} else {
			StopBuild(u);
		}

		return true;
	}

	if (curBuildee->soloBuilder != -1 && (curBuildee->soloBuilder != u.id)) {
		StopBuild(u);
		return true;
	}

	// NOTE: technically this should be guarded by inBuildStance, but Recoil
	// deliberately does not (see CBuilder::UpdateBuild)

	ScriptDecloak(u, curBuildee->id, -1);

	// adjusted build-speed: use repair-speed on units with
	// progress >= 1 rather than raw build-speed on buildees
	// with progress < 1
	float adjBuildSpeed = b.buildSpeed;

	if (curBuildee->buildProgress >= 1.0f)
		adjBuildSpeed = std::min(b.repairSpeed, u.def->maxRepairSpeed * 0.5f - curBuildee->repairAmount); // repair

	if (adjBuildSpeed > 0.0f && UnitAddBuildPower(*curBuildee, u, adjBuildSpeed)) {
		CreateNanoParticle(u);
		return true;
	}

	// check if buildee finished construction
	if (curBuildee->beingBuilt || curBuildee->health < curBuildee->maxHealth) return true;

	StopBuild(u);
	return true;
}

bool Sim::UpdateReclaim(Unit& u, const Command& fCommand) {
	BuilderState& b = u.builder;
	// AddBuildPower can invoke StopBuild indirectly even if returns true
	Unit* reclaimeeUnit = b.reclaimingUnit ? Find(b.curReclaimUnit) : nullptr;
	Feature* reclaimeeFeature = b.reclaimingUnit ? nullptr : FindFeature(b.curReclaimFeature);

	if (reclaimeeUnit == nullptr && reclaimeeFeature == nullptr) return false;

	const Vec3 objPos = (reclaimeeUnit != nullptr) ? reclaimeeUnit->pos : reclaimeeFeature->pos;
	// (a feature's buildee radius is its model radius)
	const float objRadius = (reclaimeeUnit != nullptr) ? reclaimeeUnit->buildeeRadius : reclaimeeFeature->radius;

	if (f3SqDist(u, objPos, u.pos) >= Square(b.buildDistance + objRadius) || !InBuildStance(u)) return false;

	if (fCommand.id == CMD_WAIT) {
		StopBuild(u);
		return true;
	}

	ScriptDecloak(u, (reclaimeeUnit != nullptr) ? reclaimeeUnit->id : reclaimeeFeature->id, -1);
	// (the call-in may have moved the feature list)
	if (reclaimeeUnit == nullptr && (reclaimeeFeature = FindFeature(b.curReclaimFeature)) == nullptr) return true;

	if (reclaimeeUnit != nullptr) {
		if (!UnitAddBuildPower(*reclaimeeUnit, u, -b.reclaimSpeed)) return true;
	} else {
		if (!FeatureAddBuildPower(*reclaimeeFeature, u, -b.reclaimSpeed)) return true;
	}
	CreateNanoParticle(u);
	return true;
}

void Sim::SetRepairTarget(Unit& u, Unit& target) {
	BuilderState& b = u.builder;
	if (target.id == b.curBuild) return;

	StopBuild(u, false);
	TempHoldFire(u, CMD_REPAIR);

	b.curBuild = target.id;

	if (!target.groundLevelled) {
		// resume levelling the ground
		b.tx1 = ToInt(std::max(0.0f, (target.pos.x - (float(target.xsize) * 0.5f * float(SQUARE_SIZE))) / float(SQUARE_SIZE)));
		b.tz1 = ToInt(std::max(0.0f, (target.pos.z - (float(target.zsize) * 0.5f * float(SQUARE_SIZE))) / float(SQUARE_SIZE)));
		b.tx2 = std::min(map_.mapx, b.tx1 + target.xsize);
		b.tz2 = std::min(map_.mapy, b.tz1 + target.zsize);

		b.terraformCenter = target.pos;
		b.terraformRadius = float((b.tx1 - b.tx2) * SQUARE_SIZE);
		b.terraforming = true;
	}

	ScriptStartBuilding(u, target.pos, false);
}

void Sim::SetReclaimTargetUnit(Unit& u, Unit& target) {
	BuilderState& b = u.builder;
	if (!target.def->reclaimable) return;
	if ((b.reclaimingUnit && b.curReclaimUnit == target.id) || u.id == target.id) return;

	StopBuild(u, false);
	TempHoldFire(u, CMD_RECLAIM);

	b.reclaimingUnit = true;
	b.curReclaimUnit = target.id;
	b.curReclaimFeature = -1;

	ScriptStartBuilding(u, target.pos, false);
}

void Sim::SetReclaimTargetFeature(Unit& u, Feature& target) {
	BuilderState& b = u.builder;
	if (!target.def->reclaimable) return;
	if (!b.reclaimingUnit && b.curReclaimFeature == target.id) return;

	StopBuild(u, false);
	TempHoldFire(u, CMD_RECLAIM);

	b.reclaimingUnit = false;
	b.curReclaimFeature = target.id;
	b.curReclaimUnit = -1;

	ScriptStartBuilding(u, target.pos, false);
}

void Sim::StopBuild(Unit& u, bool callScript) {
	BuilderState& b = u.builder;

	b.curBuild = -1;
	b.curReclaimUnit = -1;
	b.curReclaimFeature = -1;
	b.helpTerraform = -1;
	b.curResurrect = -1;
	b.curCapture = -1;
	b.restoring = false;

	if (b.terraforming) {
		constexpr int tsr = TERRA_SMOOTHING_RADIUS;
		RecalcArea(b.tx1 - tsr, b.tx2 + tsr, b.tz1 - tsr, b.tz2 + tsr);
	}

	b.terraforming = false;

	if (callScript) ScriptStopBuilding(u);

	u.onTempHoldFire = false;           // SetHoldFire(false)
}

int Sim::NumUnitsByTeamAndDef(int team, int defId) const {
	int n = 0;
	for (const int id : active_) {
		const Unit& o = units_[size_t(id)];
		if (o.team == team && o.def->id == defId) ++n;
	}
	return n;
}

// CTeam::AtUnitLimit: units count from their creation (as a build frame) to
// their deletion.
bool Sim::TeamAtUnitLimit(int team) const {
	if (team < 0 || size_t(team) >= teams_.size()) return false;
	int numUnits = 0;
	for (const int id : active_) {
		if (units_[size_t(id)].team == team) ++numUnits;
	}
	return (numUnits >= teams_[size_t(team)].maxUnits);
}

bool Sim::CanBuildUnit(int defId, int team) const {
	const UnitDef* ud = defs_.Find(defId);
	return ud != nullptr && !TeamAtUnitLimit(team) && NumUnitsByTeamAndDef(team, defId) < ud->maxThisUnit;
}

bool Sim::StartBuild(Unit& u, BuildInfo& buildInfo, int& featureId, bool& inWaitStance, bool& limitReached) {
	BuilderState& b = u.builder;
	const int prvBuild = b.curBuild;

	StopBuild(u, false);
	TempHoldFire(u, -1);

	buildInfo.pos = Pos2BuildPos(buildInfo);

	// Units that cannot be underwater need their build checks kept above water
	const bool buildeeFloating = (buildInfo.def->moveDef >= 0)
		? defs_.moveDefs[size_t(buildInfo.def->moveDef)].FloatOnWater()
		: buildInfo.def->floatOnWater;
	if (buildeeFloating) buildInfo.pos.y = (buildInfo.pos.y < 0.0f) ? 0.0f : buildInfo.pos.y;

	// Pass -1 as allyteam to behave like we have maphack.
	const BuildSquareStatus tbs = TestUnitBuildSquare(buildInfo, featureId, -1);

	switch (tbs) {
		case BUILDSQUARE_OPEN:
			break;

		case BUILDSQUARE_BLOCKED:
		case BUILDSQUARE_OCCUPIED: {
			const Unit* found = nullptr;

			int minsX, minsZ;
			GetMapPosStatic(buildInfo.pos, buildInfo.GetXSize(), buildInfo.GetZSize(), minsX, minsZ);
			const int maxsX = minsX + buildInfo.GetXSize(), maxsZ = minsZ + buildInfo.GetZSize();

			std::vector<int>& cell = buildScratch_;
			for (int z = minsZ; z < maxsZ && found == nullptr; ++z) {
				for (int x = minsX; x < maxsX && found == nullptr; ++x) {
					GroundBlockedObject(x, z, -1, &cell);

					// look for any blocking assistable buildee at build.pos
					for (const int ref : cell) {
						if (ref >= RECOIL_MAX_UNITS) continue;
						const Unit& cu = units_[size_t(ref)];

						if (u.allyTeam != cu.allyTeam) return false; // Enemy units that block always block the cell
						if (!CanAssistUnit(u, cu, buildInfo.def)) continue;

						found = &cu;
						break;
					}
				}
			}

			// <pos> might map to a non-blocking portion
			// of the buildee's yardmap, fallback check
			if (found == nullptr) {
				const int closest = GetClosestFriendlyUnit(buildInfo.pos, b.buildDistance, u.allyTeam);
				if (closest >= 0) found = &units_[size_t(closest)];
			}

			if (found != nullptr) {
				if (CanAssistUnit(u, *found, buildInfo.def)) {
					// StopBuild sets this to false, fix it here if picking up the same buildee again
					b.terraforming = (found->id == prvBuild && found->terraformLeft > 0.0f);

					b.curBuild = found->id;
					ScriptStartBuilding(u, found->pos, false);
					return true;
				}

				// let BuggerOff handle this case
			}
		} return false;

		case BUILDSQUARE_RECLAIMABLE:
			// caller should handle this
			return false;
	}

	// at this point we know the builder is going to create a new unit, bail if at the limit
	// (CUnitHandler::CanBuildUnit: the team's limit, then the definition's)
	if ((limitReached = (TeamAtUnitLimit(u.team) || NumUnitsByTeamAndDef(u.team, buildInfo.def->id) >= buildInfo.def->maxThisUnit))) return false;

	if ((inWaitStance = !ScriptStartBuilding(u, buildInfo.pos, true))) return false;

	const UnitDef* buildeeDef = buildInfo.def;
	const int buildeeId = CreateNanoframe(buildeeDef->id, u.team, buildInfo.pos, buildInfo.buildFacing, u.id);
	if (buildeeId < 0) return false;
	// creating a unit may have moved the unit table
	Unit& builder = *Find(u.id);
	Unit& buildee = *Find(buildeeId);
	BuilderState& bs = builder.builder;

	// floating structures don't terraform the seabed
	const bool buildeeOnWater = (buildeeDef->floatOnWater && buildee.pos.y <= 0.0f);
	const bool allowTerraform = buildeeDef->levelGround;
	const bool  skipTerraform = (buildeeOnWater || !buildeeDef->isImmobile);

	if (!allowTerraform || skipTerraform) {
		// skip the terraforming job
		buildee.terraformLeft = 0.0f;
		buildee.groundLevelled = true;
	} else {
		bs.tx1 = ToInt(std::max(0.0f, (buildee.pos.x - (float(buildee.xsize) * 0.5f * float(SQUARE_SIZE))) / float(SQUARE_SIZE)));
		bs.tz1 = ToInt(std::max(0.0f, (buildee.pos.z - (float(buildee.zsize) * 0.5f * float(SQUARE_SIZE))) / float(SQUARE_SIZE)));
		bs.tx2 = std::min(map_.mapx, bs.tx1 + buildee.xsize);
		bs.tz2 = std::min(map_.mapy, bs.tz1 + buildee.zsize);

		buildee.terraformLeft = CalculateBuildTerraformCost(builder, buildInfo);
		buildee.groundLevelled = false;

		bs.terraforming    = true;
		bs.terraformRadius = float((bs.tx2 - bs.tx1) * SQUARE_SIZE);
		bs.terraformCenter = buildee.pos;
	}

	// pass the *builder*'s udef for checking canBeAssisted; if buildee
	// happens to be a non-assistable factory then it would also become
	// impossible to *construct* with multiple builders
	if (!builder.def->canBeAssisted) buildee.soloBuilder = builder.id;
	bs.curBuild = buildee.id;

	// if the ground is not going to be terraformed the buildee would
	// 'pop' to the correct height over the (un-flattened) terrain on
	// completion, so put it there to begin with
	StaticMoveTypeSlowUpdate(buildee);
	return true;
}

// CBuilder::DependentDied (and CUnit::DependentDied for the solo builder):
// something a builder was working on is gone.
void Sim::BuilderDependentDied(int unitId, int featureId) {
	// (iterating ids: StopBuild can change nothing in active_)
	for (size_t i = 0; i < active_.size(); ++i) {
		Unit& o = units_[size_t(active_[i])];
		if (unitId >= 0 && o.soloBuilder == unitId) o.soloBuilder = -1;
		if (!o.def->isBuilder) continue;
		BuilderState& b = o.builder;
		if (unitId >= 0 && b.curBuild == unitId) {
			b.curBuild = -1;
			StopBuild(o);
		}
		if (unitId >= 0 && b.reclaimingUnit && b.curReclaimUnit == unitId) {
			b.curReclaimUnit = -1;
			StopBuild(o);
		}
		if (featureId >= 0 && !b.reclaimingUnit && b.curReclaimFeature == featureId) {
			b.curReclaimFeature = -1;
			StopBuild(o);
		}
		if (featureId >= 0 && b.curResurrect == featureId) {
			b.curResurrect = -1;
			StopBuild(o);
		}
		if (unitId >= 0 && b.curCapture == unitId) {
			b.curCapture = -1;
			StopBuild(o);
		}
		if (unitId >= 0 && b.helpTerraform == unitId) {
			b.helpTerraform = -1;
			StopBuild(o);
		}
	}
}

// ---- CUnit ------------------------------------------------------------------

int Sim::CreateNanoframe(int unitDefId, int team, const Vec3& pos, int facing, int builderId, std::string* error) {
	const UnitDef* ud = defs_.Find(unitDefId);
	if (ud == nullptr) { if (error) *error = "unknown unit definition"; return -1; }
	facing = (facing < 0 ? -facing : facing) % NUM_FACINGS;
	// GetHeadingFromFacing
	static constexpr int16_t facingHeading[NUM_FACINGS] = {0, 16384, 32767, -16384};   // north is 32767 in Recoil, not 32768
	return CreateUnitInternal(ud, team, pos, false, facingHeading[facing], facing, error, -1, true, builderId);
}

bool Sim::AllowedReclaim(const Unit& u, const Unit& builder) const {
	// Don't allow the reclaim if the unit is finished and we arent allowed to reclaim it
	if (!u.beingBuilt) {
		if (u.allyTeam == builder.allyTeam) {
			if ((u.team != builder.team) && (!rules_.reclaimAllowAllies)) return false;
		} else {
			if (!rules_.reclaimAllowEnemies) return false;
		}
	}

	return true;
}

// CUnit::AddBuildPower
bool Sim::UnitAddBuildPower(Unit& u, Unit& builder, float amount) {
	if (u.isDead || u.crashing) return false;

	// stop decaying on building AND reclaim
	u.lastNanoAdd = frame_;

	Team& builderTeam = TeamRef(builder.team);
	const SResourcePack cost{u.def->metalCost, u.def->energyCost};
	const float buildTime = u.def->buildTime;

	if (amount >= 0.0f) {
		// build or repair
		if (!u.beingBuilt && (u.health >= u.maxHealth)) return false;

		if (u.beingBuilt) {
			// build
			const float step = std::min(amount / buildTime, 1.0f - u.buildProgress);
			const SResourcePack resourceUse = cost * step;

			if (!builderTeam.HaveResources(resourceUse)) {
				builderTeam.resPull += resourceUse;
				return false;
			}

			if (callins_.allowUnitBuildStep && !callins_.allowUnitBuildStep(builder.id, u.id, step)) return false;

			if (UseResources(builder, resourceUse)) {
				u.health += (u.maxHealth * step);
				u.health = std::min(u.health, u.maxHealth);

				u.buildProgress += step;
				if (u.buildProgress >= 1.0f) {
					FinishedBuilding(u, false);
				}
			}

			return true;
		}
		else if (u.health < u.maxHealth) {
			// repair
			const float step = std::min(amount / buildTime, 1.0f - (u.health / u.maxHealth));
			const SResourcePack resourceUse = cost * step * SResourcePack{0.0f, rules_.repairEnergyCostFactor};

			if (!builderTeam.HaveResources(resourceUse)) {
				builderTeam.resPull += resourceUse;
				return false;
			}

			if (callins_.allowUnitBuildStep && !callins_.allowUnitBuildStep(builder.id, u.id, step)) return false;

			if (!UseResources(builder, resourceUse)) return false;

			u.repairAmount += amount;
			u.health += (u.maxHealth * step);
			u.health = std::min(u.health, u.maxHealth);

			return true;
		}
	} else {
		// reclaim
		if (!AllowedReclaim(u, builder)) {
			BuilderState& b = builder.builder;
			if (b.reclaimingUnit && b.curReclaimUnit == u.id) {
				b.curReclaimUnit = -1;
				StopBuild(builder);
			}
			return false;
		}

		const float step = std::max(amount / buildTime, -u.buildProgress);
		const SResourcePack costFraction = cost * -step;
		// modInfo.reclaimUnitEfficiency is a resource pack: the mod rule sets its
		// metal part, the energy part stays 0, so reclaiming a unit never
		// returns energy
		const SResourcePack reclaimUnitEfficiency{rules_.reclaimUnitEfficiency, 0.0f};
		const SResourcePack refund{costFraction.metal * reclaimUnitEfficiency.metal, costFraction.energy * reclaimUnitEfficiency.energy};
		const SResourcePack useCost = costFraction * SResourcePack{0.0f, rules_.reclaimUnitEnergyCostFactor};
		const float healthStep        = rules_.reclaimUnitDrainHealth ? u.maxHealth * step : 0.0f;
		const float buildProgressStep = float(int(rules_.reclaimUnitMethod == 0)) * step;
		const float postHealth        = u.health + healthStep;
		const float postBuildProgress = u.buildProgress + buildProgressStep;

		if (callins_.allowUnitBuildStep && !callins_.allowUnitBuildStep(builder.id, u.id, step)) return false;

		u.cs.restTime = 0;

		bool killMe = false;

		SResourceOrder order;
		order.quantum    = false;
		order.overflow   = true;
		order.use = useCost;
		order.useIncomeMultiplier = false; // Dont apply income bonus to reclaimed units

		if (rules_.reclaimUnitMethod == 0) {
			// gradual reclamation of invested resources
			order.add = refund;
		} else {
			// lump reclamation of invested resources
			if (postHealth <= 0.0f || postBuildProgress <= 0.0f) {
				const SResourcePack invested = cost * u.buildProgress;
				order.add = SResourcePack{invested.metal * reclaimUnitEfficiency.metal, invested.energy * reclaimUnitEfficiency.energy};
				killMe = true; // to make 100% sure the unit gets killed, and so no resources are reclaimed twice!
			}
		}

		if (!IssueResourceOrder(builder, &order)) return false;

		// turn reclaimee into nanoframe (even living units)
		if (rules_.reclaimUnitMethod == 0) TurnIntoNanoframe(u.id);

		// reduce health & resources
		u.health = postHealth;
		u.buildProgress = postBuildProgress;

		// reclaim finished?
		if (killMe || u.buildProgress <= 0.0f || u.health <= 0.0f) {
			u.health = 0.0f;
			u.buildProgress = 0.0f;
			// KillUnit(builder, false, true, -CSolidObject::DAMAGE_RECLAIMED)
			ForcedKillUnit(u, false, true, builder.id, true);
			return false;
		}

		return true;
	}

	return false;
}

bool Sim::AddBuildPower(int unitId, int builderId, float amount) {
	Unit* u = Find(unitId);
	Unit* builder = Find(builderId);
	if (u == nullptr || builder == nullptr || !(amount == amount)) return false;
	return UnitAddBuildPower(*u, *builder, amount);
}

int Sim::GetUnitIsBuilding(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || !u->def->isBuilder) return -1;
	if (u->def->isFactory) return u->factory.curBuild;
	return u->builder.curBuild;
}

// The part of CUnit::SlowUpdate a unit under construction gets: decay when
// no build power has reached it for a while.
void Sim::ConstructionDecay(Unit& u) {
	const int framesSinceLastNanoAdd = frame_ - u.lastNanoAdd;
	if (rules_.constructionDecay && (rules_.constructionDecayTime < framesSinceLastNanoAdd)) {
		float buildDecay = u.def->buildTime * rules_.constructionDecaySpeed;

		buildDecay = 1.0f / std::max(0.001f, buildDecay);
		buildDecay = std::min(u.buildProgress, buildDecay);

		u.health         = std::max(0.0f, u.health - u.maxHealth * buildDecay);
		u.buildProgress -= buildDecay;

		AddResources(u, {u.def->metalCost * buildDecay, 0.0f}, false);

		if (u.health <= 0.0f || u.buildProgress <= 0.0f) ForcedKillUnit(u, false, true, -1, false, -DAMAGE_CONSTRUCTION_DECAY);
	}
}

// CStaticMoveType::SlowUpdate: a structure follows the ground under it.
void Sim::StaticMoveTypeSlowUpdate(Unit& u) {
	// buildings and pseudo-static units can be transported
	if (u.tr.transporterId >= 0) return;
	if (u.moveDef != nullptr) return;
	const float gh = map_.HeightReal(u.pos.x, u.pos.z);
	// owner->Move(UpVector * (h - owner->pos.y), true)
	const float h = (u.def->floatOnWater && u.pos.y <= 0.0f) ? -u.def->waterline : gh;
	UnitMove(u, Vec3(0.0f, 1.0f, 0.0f) * (h - u.pos.y));
	u.pos.y = h;
	u.cs.midAimSyncPos = u.pos;
}

// ---- CFeature ---------------------------------------------------------------

// CFeature::AddBuildPower, the reclaim half (amount < 0). Putting resources
// back into a wreck before resurrecting it is not ported.
bool Sim::FeatureAddBuildPower(Feature& f, Unit& builder, float amount) {
	const float oldReclaimLeft = f.reclaimLeft;

	if (amount > 0.0f) return false;

	// Reclaiming
	// avoid multisuck when reclaim has already completed during this frame
	if (f.reclaimLeft <= 0.0f) return false;

	// make sure several units cant reclaim at once on a single feature
	if ((rules_.multiReclaim == 0) && (f.lastReclaimFrame == frame_)) return true;

	const float step = -amount / f.ReclaimTime();
	const SResourcePack defResources = f.DefResources();

	if (callins_.allowFeatureBuildStep && !callins_.allowFeatureBuildStep(builder.id, f.id, -step)) return false;

	// stop the last bit giving too much resource
	const float reclaimLeftTemp = std::max(0.0f, f.reclaimLeft - step);
	const float fractionReclaimed = oldReclaimLeft - reclaimLeftTemp;
	const SResourcePack resourceFraction = (defResources * fractionReclaimed).cap_at(f.resources);
	const SResourcePack resourceCost = SResourcePack{resourceFraction.metal, resourceFraction.metal} * SResourcePack{0.0f, rules_.reclaimFeatureEnergyCostFactor};

	SResourceOrder order;
	order.quantum    = false;
	order.overflow   = builder.eco.harvestStorage.empty();
	order.separate   = true;
	order.use = resourceCost;
	order.useIncomeMultiplier = false; // Dont apply income multiplier to reclaim

	if (reclaimLeftTemp == 0.0f) {
		// always give remaining resources at the end
		order.add = f.resources;
	}
	else if (rules_.reclaimMethod == 0) {
		// Gradual reclaim
		order.add = resourceFraction;
	}
	else if (rules_.reclaimMethod == 1) {
		// All-at-end method
		// see `reclaimLeftTemp == 0.0f` case
	}
	else {
		// Chunky reclaiming, work out how many chunk boundaries we crossed
		const float chunkSize = 1.0f / float(rules_.reclaimMethod);
		// CFeature::ChunkNumber
		const auto ChunkNumber = [&](float v) { return ToInt(-BuildFloor(-(v * float(rules_.reclaimMethod)))); };

		const int oldChunk  = ChunkNumber(oldReclaimLeft);
		const int newChunk  = ChunkNumber(f.reclaimLeft);
		const int numChunks = oldChunk - newChunk;

		if (numChunks != 0) {
			order.add = defResources * (float(numChunks) * chunkSize);
			order.add.cap_at(f.resources);
		}
	}

	if (!IssueResourceOrder(builder, &order)) return false;

	f.resources  -= order.add;
	f.reclaimLeft = reclaimLeftTemp;
	f.lastReclaimFrame = frame_;

	// Has the reclaim finished?
	if (f.reclaimLeft <= 0.0f) {
		// featureHandler.DeleteFeature: gone in this frame's feature update
		f.deleteMe = true;
		SetFeatureUpdateable(f);
		return false;
	}

	return true;
}

bool Sim::SetFeatureReclaim(int featureId, float reclaimLeft) {
	Feature* f = FindFeature(featureId);
	if (f == nullptr || !(reclaimLeft == reclaimLeft)) return false;
	f->reclaimLeft = reclaimLeft;
	return true;
}

}  // namespace commandsim
