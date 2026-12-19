// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Factories: Recoil's CFactory (PreInit, Update, StartBuild, UpdateBuild,
// FinishBuild, StopBuild, QueueBuild, KillUnit, DependentDied, CalcBuildPos,
// SendToEmptySpot, AssignBuildeeOrders), the circular CGameHelper::BuggerOff,
// CGroundBlockingObjectMap::CheckYard / CanOpenYard / CanCloseYard, the
// blocking-map side of mobile units (CSolidObject::Block / UnBlock,
// AMoveType::UpdateGroundBlockMap, GroundBlocked with an ignored object) and
// what a unit script's SET YARD_OPEN and SET BUGGER_OFF do. The order logic is
// in factory_cai.cpp.
//
// How it runs, in Recoil's order: a build order reaches the factory's queue
// (CFactoryCAI); on the factory's slow update, or at once when the order is
// given, QueueBuild accepts the front entry. CFactory::Update then runs every
// frame in the unit update: it tells units around the pad to move every 8th
// frame, opens the yard and calls the script's Activate, and once the script
// has set INBUILDSTANCE creates the unit at the script's build piece. From
// then on the buildee is put on that piece every frame and gets the factory's
// build power; when it is finished it gets its orders (the rally orders, or a
// move to an empty spot in front) and the queue entry is finished. A factory
// with nothing to do for 210 frames closes its yard and calls Deactivate.
//
// Not ported: nano particles and sounds, groups, stun, the team's unit limit,
// AllowUnitCreation, UnitFromFactory (nothing listens), aircraft and other
// buildees without a ground move class (their orders are skipped).
#include "barsim/sim.h"

#include <algorithm>

#include "barsim/cob.h"

namespace barsim {

namespace {

enum {
	FACTORY_SKIP_BUILD_ORDER = 0,
	FACTORY_KEEP_BUILD_ORDER = 1,
	FACTORY_NEXT_BUILD_ORDER = 2,
};

constexpr int SPRING_MAX_HEADING = 32768;

// GetHeadingFromFacing
constexpr int16_t facingHeading[NUM_FACINGS] = {0, 16384, 32767, -16384};   // north is 32767 in Recoil, not 32768

// float3::IsInBounds
bool IsInBounds(const Map& map, const Vec3& p) {
	return (p.x >= 0.0f && p.x <= map.MaxX()) && (p.z >= 0.0f && p.z <= map.MaxZ());
}

// NOT RECOIL: stand-in. BAR's unit_script gadget (luarules/gadgets/
// unit_script.lua, gadget:Initialize) runs scripts/Units/<name>.lua for a unit
// whose definition names <name>.cob when that .lua file exists; the sim runs
// the .cob twin. That applies to two factories, and their Lua scripts do not
// take as long to open as their COB scripts: corlab.lua 97 frames against 48,
// coralab.lua 52 against 95. For these the sim keeps the COB script for the
// animation and the build piece but takes the build stance from a model of
// the Lua script (FactoryState::luaInBuildStance), thread by thread:
//   script.Activate   -> Signal(SIG_ACTIVATE) ends a Deactivate that is
//                        waiting; open(): Signal(SIG_OPENCLOSE) ends an open()
//                        or close() under way, then the opening, then
//                        INBUILDSTANCE 1
//   script.Deactivate -> Sleep(5000), then close(): Signal(SIG_OPENCLOSE),
//                        INBUILDSTANCE 0 at once, then the closing
// Sleep(ms) is floor(ms * 0.03030303) frames from the frame it is called on
// (unit_script.lua, Spring.UnitScript.Sleep); a sleeper wakes in the gadget's
// GameFrame, before the units are updated. A Move is an engine animation: it
// takes its first step on the script tick of the frame it is given on, at
// least one tick even when the piece is there already, and the thread waiting
// for it runs on within the tick that finishes it (WaitForMove).
//   scripts/Units/coralab.lua (BAR test-30013): open() and close() only
//     sleep: Sleep(908) and Sleep(828), 27 + 25 = 52 frames, whatever state
//     the lab is in.
//   scripts/Units/corlab.lua: open() moves the doors to -17 at 10 per second
//     and waits, the cranes to 21 at 42 per second and waits, sleeps 1000 ms
//     (30 frames); close() moves the cranes to 2 at 20 per second and waits,
//     the doors to 0 at 17 per second and waits. The moves start from where
//     the pieces are, so opening takes 97 frames from closed for the first
//     time (52 + 16 ticks: the piece offsets -26 and -25.7 are part of the
//     float sums), 95 once the lab has closed before (the cranes rest at 2),
//     and less when a close() is cut short. While a unit is built the
//     cranes swing (script.StartBuilding: MoveCrane1, between 40 and 2 at 10
//     per second), and script.StopBuilding parks them at 20 (20 per second):
//     that is where close() finds them, and what an open() during a close()
//     has to make up. The piece recording fac_corlab_pieces shows all of it.
// Both are recorded: fac_corlab, fac_coralab (opening from closed),
// fac_corlab_gaps, fac_coralab_gaps (orders inside the wait, during the
// closing animation and after it).
constexpr int kLuaFactoryCloseDelay = 151;

// CBuilding::PreInit: buildings and factories carry their yardmap as a block map
bool HasBlockMap(const Unit& u) {
	return u.moveDef == nullptr && (u.def->isBuilding || u.def->isFactory) && !u.def->yardmapCells.empty();
}

}  // namespace

// ---- mobile units on the blocking map ---------------------------------------

// CSolidObject::UnBlock, for a mobile unit
void Sim::MobileUnBlock(Unit& u) {
	u.groundBlocking = false;
}

// CSolidObject::Block, for a mobile unit: it stands on the squares under its
// footprint where it is now, until the next call finds it has moved.
void Sim::MobileBlock(Unit& u) {
	if (!u.IsMobile()) return;
	// no point calling this if object is not collidable in principle
	if (!u.solidObjects) return;   // (what is in the void is not: UpdateVoidState)

	// (BlockMapPosChanged compares positions with float3's tolerance)
	if (u.groundBlocking && u.groundBlockPos.Equals(u.pos)) return;

	MobileUnBlock(u);

	// only block when `touching` the ground (CSolidObject::FootPrintOnGround:
	// near enough by the unit's radius, or within a square's size of the
	// ground under any square of its footprint)
	if (!FootPrintOnGround(u.pos, u.radius, u.buildFacing, u.xsize, u.zsize)) return;

	u.groundBlocking = true;
	u.groundBlockPos = u.pos;
	GetMapPosStatic(u.pos, u.xsize, u.zsize, u.groundBlockSx, u.groundBlockSz);
}

// AMoveType::UpdateGroundBlockMap: runs on the unit's slow update and before
// a build test near it.
void Sim::UpdateGroundBlockMap(Unit& u) {
	if (!u.IsMobile()) return;
	if (u.pos.Equals(u.oldSlowUpdatePos)) return;
	u.oldSlowUpdatePos = u.pos;

	// CGround::GetSquare
	const int x = std::clamp(ToInt(u.pos.x) / SQUARE_SIZE, 0, map_.mapx - 1);
	const int z = std::clamp(ToInt(u.pos.z) / SQUARE_SIZE, 0, map_.mapy - 1);
	const int newMapSquare = x + z * map_.mapx;

	if (newMapSquare == u.mapSquare) return;
	u.mapSquare = newMapSquare;

	// always (re-)add us to occupation map if we moved (since our last
	// SlowUpdate) and are on the ground (UnitDef::IsGroundUnit only)
	if (u.moveDef != nullptr && (u.onGround || u.inWater)) MobileBlock(u);
}

// CSolidObject::UpdatePhysicalState, the bits the sim reads (the water level is 0)
void Sim::UpdatePhysicalState(Unit& u, float eps, bool sendEvents) {
	const bool wasInAir = u.inAir, wasInWater = u.inWater, wasUnderWater = u.underWater;
	const float groundHeight = map_.HeightReal(u.pos.x, u.pos.z);
	// height of whichever surface is higher between ground and water
	const float topSurfaceHeight = std::max(groundHeight, 0.0f);

	u.onGround = ((u.pos.y - groundHeight) <= eps);
	u.inWater = (u.pos.y <= 0.0f);
	// (under water and under ground count as not in the air as well; both
	// imply one of the two above for a unit that follows the ground)
	u.inAir = ((u.pos.y - topSurfaceHeight) > eps) || !(u.onGround || u.inWater);
	u.underWater = ((UnitMidPos(u).y + u.radius) < 0.0f);
	u.underGround = ((UnitMidPos(u).y + u.radius) < groundHeight);   // (lane L: Spring.GetUnitPhysicalState)

	// CUnit::UpdatePhysicalState: the call-ins (not while it is being made); from 2026.11.06 the
	// unit loop sends them later, in unit order (sendEvents false; SysUnitsSplit)
	if (sendEvents) SendPhysicalStateEvents(u, wasInAir, wasInWater, wasUnderWater);
}

// CUnit::SendPhysicalStateEvents
void Sim::SendPhysicalStateEvents(Unit& u, bool wasInAir, bool wasInWater, bool wasUnderWater) {
	if (listener_ == nullptr || !u.ws.weaponsInited) return;
	const int unitId = u.id;
	const bool inAir = u.inAir, inWater = u.inWater, underWater = u.underWater;
	if (inAir != wasInAir) { if (inAir) listener_->UnitEnteredAir(unitId); else listener_->UnitLeftAir(unitId); }
	if (inWater != wasInWater) { if (inWater) listener_->UnitEnteredWater(unitId); else listener_->UnitLeftWater(unitId); }
	if (underWater != wasUnderWater) { if (underWater) listener_->UnitEnteredUnderwater(unitId); else listener_->UnitLeftUnderwater(unitId); }
}

bool Sim::SetUnitBlocking(int unitId, bool blocking) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (!u->IsMobile()) BlockStructure(*u, blocking ? +1 : -1);
	else if (blocking) MobileBlock(*u);
	else MobileUnBlock(*u);
	return true;
}

// CGroundBlockingObjectMap::GroundBlocked(x, z, ignoreObj): something other
// than `ignoreUnit` is on the square. Structures and features are there by
// their yardmaps; mobile units where they were last put (MobileBlock).
bool Sim::GroundBlockedIgnoring(int sx, int sz, int ignoreUnit) const {
	if (!map_.SquareInMap(sx, sz)) return false;

	const auto it = blockingCells_.find(sz * map_.mapx + sx);
	if (it != blockingCells_.end()) {
		for (const int ref : it->second) {
			if (ref != ignoreUnit) return true;
		}
	}

	for (const int id : active_) {
		if (id == ignoreUnit) continue;
		const Unit& o = units_[size_t(id)];
		if (!o.groundBlocking) continue;
		if (sx >= o.groundBlockSx && sx < o.groundBlockSx + o.xsize && sz >= o.groundBlockSz && sz < o.groundBlockSz + o.zsize) return true;
	}
	return false;
}

// CGroundBlockingObjectMap::CheckYard
bool Sim::CheckYard(const Unit& yardUnit, uint8_t mask) const {
	const int minsX = yardUnit.blockSx, minsZ = yardUnit.blockSz;
	const int maxsX = minsX + yardUnit.xsize, maxsZ = minsZ + yardUnit.zsize;

	for (int z = minsZ; z < maxsZ; ++z) {
		for (int x = minsX; x < maxsX; ++x) {
			if ((GetGroundBlockingMaskAtPos(yardUnit, x, z) & mask) == 0) continue;

			if (GroundBlockedIgnoring(x, z, yardUnit.id)) return false;
		}
	}

	return true;
}

// CQuadField::NoSolidsExact(pos, radius, all physical states, CSTATE_BIT_SOLIDOBJECTS)
bool Sim::NoSolidsExact(const Vec3& pos, float radius) {
	std::vector<int> found;
	QuadSolidsExact(pos, radius, found);
	for (const int id : found) {
		if (units_[size_t(id)].solidObjects) return false;
	}
	QuadFeaturesExact(pos, radius, found);
	for (const int fid : found) {
		const Feature* f = GetFeature(fid);
		if (f == nullptr || !f->collidable) continue;
		// (the quad query measures in the plane; NoSolidsExact in space)
		if ((pos - f->pos).SqLength() >= Square(radius + f->radius)) continue;
		return false;
	}
	return true;
}

// CGameHelper::BuggerOff (the circular form): every allied unit within
// `radius` of `pos` is told to get out of the way.
void Sim::BuggerOffCircle(const Vec3& pos, float radius, bool spherical, bool forced, int teamId, int excludeUnit) {
	// copy on purpose since BuggerOff can call risky stuff
	std::vector<int> found;
	if (spherical) {
		QuadSolidsExact(pos, radius + float(SQUARE_SIZE), found);
	} else {
		QuadUnitsExact(pos, radius + float(SQUARE_SIZE), found);
	}
	const int allyTeamId = AllyTeamOf(teamId);

	for (const int id : found) {
		Unit* u = Find(id);
		if (u == nullptr || u->id == excludeUnit) continue;

		// don't send BuggerOff commands to enemy units
		if (u->allyTeam != allyTeamId) continue;
		if (!forced && u->mover.pushResistant) continue;

		BuggerOff(*u, pos, radius + float(SQUARE_SIZE));
	}
}

// CUnitScript::SetUnitVal, the two values that act on the world.
bool Sim::ScriptHost::SetUnitValue(int unitId, int val, int param) {
	return sim->ScriptSetUnitValue(unitId, val, param);
}

bool Sim::ScriptSetUnitValue(int unitId, int val, int param) {
	SettleTargeting();
	Unit* u = Find(unitId);
	if (u == nullptr) return false;

	switch (val) {
		case cobval::YARD_OPEN: {
			if (HasBlockMap(*u)) {
				// note: if this unit is a factory, engine-controlled
				// OpenYard() and CloseYard() calls can interfere with
				// the yardOpen state
				if (param == 0) {
					if (CanCloseYard(*u)) CloseBlockingYard(u->id);
				} else {
					if (CanOpenYard(*u)) OpenBlockingYard(u->id);
				}
			}
			// (GET YARD_OPEN answers the unit's yardOpen, which only the
			// blocking map changes: handled either way)
			return true;
		}

		case cobval::BUGGER_OFF: {
			if (param != 0) {
				if (u->def->isFactory) {
					const FactoryState& f = u->factory;
					const Vec3 boDir = (f.boRelHeading == 0) ? u->frontdir : VectorFromHeading(int16_t((int(u->heading) + f.boRelHeading) % SPRING_MAX_HEADING));
					BuggerOffCircle(u->pos + boDir * f.boOffset, f.boRadius, f.boSherical, f.boForced, u->team, -1);
				} else {
					BuggerOffCircle(u->pos + u->frontdir * u->radius, u->radius * 1.5f, true, false, u->team, -1);
				}
			}
			return true;
		}

		case cobval::ACTIVATION: {
			// CUnitScript::SetUnitVal
			if (u->def->onoffable) {
				GiveOrder(unitId, Command::OnOff(param != 0));
			} else if (param == 0) {
				Deactivate(*u);
			} else {
				Activate(*u);
			}
			return true;
		}

		case cobval::ARMORED: {
			u->cs.curArmorMultiple = Mix(1.0f, u->cs.armoredMultiple, float(param != 0));
			u->cs.armoredState = (param != 0);
			return true;
		}
		case cobval::WANT_CLOAK: {
			u->los.wantCloak = (param != 0);
			return true;
		}
		case cobval::STEALTH: {
			u->los.stealth = (param != 0);
			return true;
		}

		case cobval::HEADING: {
			// SetHeading(param % COBSCALE, !upright && IsOnGround(), false, upDirSmoothing)
			const int16_t heading = int16_t(param % 65536);
			const bool useGroundNormal = !u->def->upright && u->onGround;
			if (u->isAir) {
				AirSetHeading(*u, heading, useGroundNormal);
			} else {
				u->heading = heading;
				SYNC_SHORT(u->heading, u->id);
				UpdateDirVectors(*u, useGroundNormal, false);
				UpdateMidAndAimPos(*u);
			}
			return true;
		}

		case cobval::CRASHING: {
			ScriptSetCrashing(*u, param != 0);
			return true;
		}
	}

	return false;
}

// ---- CFactory ---------------------------------------------------------------

// CFactory::PreInit, and the build options CFactoryCAI's constructor collects
void Sim::InitFactory(Unit& u) {
	FactoryState& f = u.factory;
	f.buildSpeed = u.def->buildSpeed / float(GAME_SPEED);

	// radius is defined after CUnit::PreInit()
	f.boOffset = u.radius * 0.5f;
	f.boRadius = u.radius * 0.5f;

	for (const int defId : u.def->buildOptions) f.buildOptions[-defId] = 0;

	// NOT RECOIL: stand-in, see UnitDef::scriptedFactory
	ScriptLibrary* library = scripts_.Library();
	if (library != nullptr && u.def->scriptedFactory != nullptr && library->LuaShadow(u.def->scriptName) != nullptr) {
		f.luaOpenFrames = u.def->scriptedFactory->openFrames;
		f.luaWaitsOnMoves = u.def->scriptedFactory->waitsOnMoves;
	}
}

// CFactory::CalcBuildPos. A piece the model does not have is at the unit's origin.
Vec3 Sim::CalcBuildPos(Unit& u, int buildPiece) {
	Vec3 absBuildPos;
	if (GetUnitPieceWorldPos(u.id, buildPiece, absBuildPos)) return absBuildPos;
	return u.pos;
}

// CFactory::Update, up to CBuilding::Update
void Sim::UpdateFactory(Unit& u) {
	FactoryState& f = u.factory;

	if (u.beingBuilt) {
		// factory is under construction, cannot build anything yet

		// this can happen if we started being reclaimed *while* building a
		// unit, in which case our buildee can either be allowed to finish
		// construction (by assisting builders) or has to be killed --> the
		// latter is easier
		if (f.curBuild >= 0) FactoryStopBuild(u);

		return;
	}

	CUnitScript* script = scripts_.GetScript(u.id);

	if (f.luaOpenFrames > 0) UpdateLuaFactoryStance(u);

	if (f.curBuildDefId != 0) {
		// if there is a unit blocking the factory's exit while
		// open and already in build-stance, StartBuild returns
		// early whereas while *closed* (!open) a blockee causes
		// CanOpenYard to return false so the Activate callin is
		// never called
		// the radius can not be too large or assisting (mobile)
		// builders around the factory will be disturbed by this
		if ((frame_ & (UNIT_SLOWUPDATE_RATE >> 1)) == 0 && f.boPerform) {
			const Vec3 boDir = (f.boRelHeading == 0) ? u.frontdir : VectorFromHeading(int16_t((int(u.heading) + f.boRelHeading) % SPRING_MAX_HEADING));
			BuggerOffCircle(u.pos + boDir * f.boOffset, f.boRadius, f.boSherical, f.boForced, u.team, u.id);
		}

		if (!u.yardOpen) {
			if (CanOpenYard(u)) {
				// set yardOpen (a unit that is not on the blocking map has no
				// yard to open but still counts as open)
				if (!OpenBlockingYard(u.id)) {
					u.yardOpen = true;
					if (script != nullptr) script->SetYardOpen(true);
				}
				// NOT RECOIL: stand-in, see UnitDef::scriptedFactory
				if (f.luaOpenFrames > 0) LuaFactoryActivate(u);
				if (script != nullptr) script->Activate(); // set buildStance

				// make sure the idle-check does not immediately trigger
				// (scripts have 7 seconds to set inBuildStance to true)
				f.lastBuildUpdateFrame = frame_;
			}
		}

		if (u.yardOpen && FactoryInBuildStance(u)) {
			if (const UnitDef* buildeeDef = defs_.Find(f.curBuildDefId)) FactoryStartBuild(u, buildeeDef);
		}
	}

	if (f.curBuild >= 0) {
		if (Unit* buildee = Find(f.curBuild)) {
			FactoryUpdateBuild(u, *buildee);
			// daa91e380 (2026.11.06): build call-ins can kill either unit or cancel the build
			if (!EngineAtLeast(kEngine2026_11_06) || (!u.isDead && u.factory.curBuild == buildee->id && !buildee->isDead))
				FactoryFinishBuild(u, *buildee);
		}
	}

	const bool wantClose = (u.yardOpen && (frame_ >= (f.lastBuildUpdateFrame + GAME_SPEED * (UNIT_SLOWUPDATE_RATE >> 1))));
	const bool closeYard = (wantClose && f.curBuild < 0 && CanCloseYard(u));

	if (closeYard) {
		// close the factory after inactivity
		if (!CloseBlockingYard(u.id)) {
			u.yardOpen = false;
			if (script != nullptr) script->SetYardOpen(false);
		}
		if (script != nullptr) script->Deactivate();
		// NOT RECOIL: stand-in, see UnitDef::scriptedFactory
		if (f.luaOpenFrames > 0) f.luaCloseFrame = frame_ + kLuaFactoryCloseDelay;
	}
}

// The factory script's INBUILDSTANCE. NOT RECOIL for a factory whose script
// BAR takes from a .lua file: the stand-in's model of that script (see
// UnitDef::scriptedFactory).
bool Sim::FactoryInBuildStance(const Unit& u) const {
	if (u.factory.luaOpenFrames <= 0) return InBuildStance(u);
	return u.factory.luaInBuildStance;
}

// NOT RECOIL (this and the next three): the stand-in's model of the Lua
// script, see UnitDef::scriptedFactory.
namespace {

// CUnitScript::AddAnim(AMove): a move that is under way gets the new
// destination and speed; the piece's offset is part of the destination
void LuaStartMove(FactoryState::LuaMove& m, float offset, const ScriptTurn& to) {
	m.dest = offset + to.to;
	m.speed = to.speed;
	m.moving = true;
}

// CUnitScript::MoveToward, one script tick
bool LuaTickMove(FactoryState::LuaMove& m) {
	if (!m.moving) return false;
	const float speed = m.speed / float(GAME_SPEED);
	const float delta = m.dest - m.cur;
	if (Fabs(delta) <= speed) {
		m.cur = m.dest;
		m.moving = false;
		return true;
	}
	m.cur += (delta > 0.0f) ? speed : -speed;
	return false;
}

float LuaPieceOffset(const CUnitScript* script, const char* name) {
	if (script == nullptr || script->localModel.def == nullptr) return 0.0f;
	for (const auto& piece : script->localModel.def->pieces) {
		if (piece.name == name) return piece.offset.x;
	}
	return 0.0f;
}

}  // namespace

// script.Activate, on the frame CFactory::Update calls it
void Sim::LuaFactoryActivate(Unit& u) {
	FactoryState& f = u.factory;
	// Activate_real: Signal(SIG_ACTIVATE) ends a Deactivate_real that sleeps
	f.luaCloseFrame = -1;
	// open(): Signal(SIG_OPENCLOSE) ends an open() or close() under way
	// (their moves go on until something else moves the piece)
	f.luaOpenWait = 0;
	f.luaCloseWait = 0;
	f.luaStanceFrame = -1;
	if (!f.luaWaitsOnMoves) {
		// coralab: Sleep(908), Sleep(828), INBUILDSTANCE
		f.luaStanceFrame = frame_ + f.luaOpenFrames;
		return;
	}
	if (!f.luaMovesAtRest) {
		// the doors and cranes start at their pieces' own offsets (the unit's
		// script, which names them, exists from the first Activate on)
		f.luaDoor.cur = f.luaDoor.dest = LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->door);
		f.luaCrane.cur = f.luaCrane.dest = LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->crane);
		f.luaMovesAtRest = true;
	}
	// corlab: the doors, then (LuaFactoryTick) the cranes, the sleep
	LuaStartMove(f.luaDoor, LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->door), u.def->scriptedFactory->doorOpen);
	f.luaOpenWait = 1;
}

// The gadget's GameFrame, for this factory: sleepers that wake on this frame.
void Sim::UpdateLuaFactoryStance(Unit& u) {
	FactoryState& f = u.factory;
	if (f.luaCloseFrame >= 0 && frame_ >= f.luaCloseFrame) {
		// Deactivate_real's Sleep(5000) is over: close(). Signal(SIG_OPENCLOSE)
		// ends an open() under way; INBUILDSTANCE 0 at once
		f.luaInBuildStance = false;
		f.luaStanceFrame = -1;
		f.luaCloseFrame = -1;
		f.luaOpenWait = 0;
		f.luaCloseWait = 0;
		if (f.luaWaitsOnMoves) {
			LuaStartMove(f.luaCrane, LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->crane), u.def->scriptedFactory->craneClosed);
			f.luaCloseWait = 1;
		}
	}
	if (f.luaStanceFrame >= 0 && frame_ >= f.luaStanceFrame) {
		// open()'s last sleep is over
		f.luaInBuildStance = true;
		f.luaStanceFrame = -1;
	}
}

// The script tick, for this factory: its moves take a step, and a thread
// that waited for one that is done runs on.
void Sim::LuaFactoryTick(Unit& u) {
	FactoryState& f = u.factory;
	if (!f.luaWaitsOnMoves) return;
	const bool doorDone = LuaTickMove(f.luaDoor);
	const bool craneDone = LuaTickMove(f.luaCrane);
	if (doorDone) {
		if (f.luaOpenWait == 1) {
			// open(): Move(crane1, x_axis, 21, 42); WaitForMove
			LuaStartMove(f.luaCrane, LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->crane), u.def->scriptedFactory->craneOpen);
			f.luaOpenWait = 2;
		} else if (f.luaCloseWait == 2) {
			f.luaCloseWait = 0;         // close(): Sleep(500), nothing after it
		}
	}
	if (craneDone && f.luaCraneThread != 0) {
		// MoveCrane1: the other way
		const bool far = (f.luaCraneThread == 2);
		LuaStartMove(f.luaCrane, LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->crane), far ? u.def->scriptedFactory->craneFar : u.def->scriptedFactory->craneNear);
		f.luaCraneThread = far ? 1 : 2;
	}
	if (craneDone) {
		if (f.luaOpenWait == 2) {
			// open(): Sleep(1000), then INBUILDSTANCE
			f.luaOpenWait = 0;
			f.luaStanceFrame = frame_ + f.luaOpenFrames;
		} else if (f.luaCloseWait == 1) {
			// close(): Move(door1, x_axis, 0, 17); WaitForMove
			LuaStartMove(f.luaDoor, LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->door), u.def->scriptedFactory->doorClosed);
			f.luaCloseWait = 2;
		}
	}
}

void Sim::FactoryStartBuild(Unit& u, const UnitDef* buildeeDef) {
	if (u.isDead) return;
	FactoryState& f = u.factory;

	CUnitScript* script = scripts_.GetScript(u.id);
	const Vec3 buildPos = CalcBuildPos(u, (script != nullptr) ? script->QueryBuildInfo() : -1);

	// wait until buildPos is no longer blocked (eg. by a previous buildee)
	//
	// it might rarely be the case that a unit got stuck inside the factory
	// or died right after completion and left some wreckage, but that is up
	// to players to fix
	if (GroundBlockedIgnoring(int(uint32_t(ToInt64(buildPos.x / float(SQUARE_SIZE)))), int(uint32_t(ToInt64(buildPos.z / float(SQUARE_SIZE)))), u.id)) return;

	const int buildeeId = CreateNanoframe(buildeeDef->id, u.team, buildPos, u.buildFacing, u.id);
	if (buildeeId < 0) return;
	Unit& buildee = *Find(buildeeId);

	// c9d0299f7 (2026.11.06): UnitCreated can kill the factory or change its
	// order before curBuild is set; leave no orphan nanoframe
	if (EngineAtLeast(kEngine2026_11_06)) {
		if (buildee.isDead) return;
		if (u.isDead) { KillUnitInternal(buildee, nullptr, false, true, -DAMAGE_FACTORY_KILLED); return; }
		if (f.curBuildDefId != buildeeDef->id) { KillUnitInternal(buildee, nullptr, false, true, -DAMAGE_FACTORY_CANCEL); return; }
	}

	// NOT RECOIL: BAR's unit_factory_unblocking gadget, UnitCreated:
	// Spring.SetUnitBlocking(unitID, false)
	if (factoryUnblocking_) {
		MobileUnBlock(buildee);
		buildee.blockOnFinished = true;
	}

	if (!u.def->canBeAssisted) buildee.soloBuilder = u.id;

	if (script != nullptr) script->StartBuilding();
	// NOT RECOIL: stand-in, see UnitDef::scriptedFactory. corlab.lua's
	// script.StartBuilding starts MoveCrane1: the crane goes to 40 at 10 per
	// second, waits, back to 2, waits, and so on while the unit is built
	if (f.luaWaitsOnMoves && f.luaMovesAtRest) {
		LuaStartMove(f.luaCrane, LuaPieceOffset(script, u.def->scriptedFactory->crane), u.def->scriptedFactory->craneFar);
		f.luaCraneThread = 1;
	}

	// set curBuildDef to NULL to indicate construction
	// has started, otherwise we would keep being called
	f.curBuild = buildee.id;
	f.curBuildDefId = 0;
}

void Sim::FactoryUpdateBuild(Unit& u, Unit& buildee) {
	FactoryState& f = u.factory;

	// factory not under construction and
	// nanolathing unit: continue building
	f.lastBuildUpdateFrame = frame_;

	// buildPiece is the rotating platform
	CUnitScript* script = scripts_.GetScript(u.id);
	const int buildPiece = (script != nullptr) ? script->QueryBuildInfo() : -1;

	const Vec3 buildPos = CalcBuildPos(u, buildPiece);
	const float* buildPieceMat = (script != nullptr) ? script->GetPieceMatrix(buildPiece) : nullptr;

	// (a piece that does not exist has the identity matrix)
	const int buildPieceHeading = (buildPieceMat != nullptr) ? HeadingFromVector(buildPieceMat[8], buildPieceMat[10]) : HeadingFromVector(0.0f, 1.0f);
	const int buildFaceHeading = facingHeading[u.buildFacing];

	Vec3 buildeePos = buildPos;

	// note: basically StaticMoveType::SlowUpdate()
	if (buildee.moveDef != nullptr && buildee.moveDef->FloatOnWater() && buildee.pos.y <= 0.0f) buildeePos.y = -buildee.def->waterline;   // (AMoveType::waterline is the unit definition's)

	// rotate unit nanoframe with platform
	SYNC_F3(UnitMidPos(buildee) + (buildeePos - buildee.pos), buildee.id);
	SYNC_F3(UnitAimPos(buildee) + (buildeePos - buildee.pos), buildee.id);
	buildee.pos = buildeePos;
	buildee.heading = int16_t(uint16_t((-buildPieceHeading + buildFaceHeading) & 0xFFFF));
	SYNC_SHORT(buildee.heading, buildee.id);
	UpdateDirVectors(buildee, false);
	// buildee->Move(buildeePos, false); buildee->SetHeading(...): UpdateMidAndAimPos
	UpdateMidAndAimPos(buildee);

	if (!u.queue.empty() && (u.queue.front().id == CMD_WAIT)) {
		UnitAddBuildPower(buildee, u, 0.0f);
		return;
	}

	if (!UnitAddBuildPower(buildee, u, f.buildSpeed)) return;

	// daa91e380 (2026.11.06): AddBuildPower runs Lua (UnitFinished included); no
	// particle for a build destroyed or cancelled meanwhile
	if (EngineAtLeast(kEngine2026_11_06) && (u.isDead || u.factory.curBuild != buildee.id || buildee.isDead)) return;

	CreateNanoParticle(u);
}

void Sim::FactoryFinishBuild(Unit& u, Unit& buildee) {
	if (buildee.beingBuilt) return;
	if (u.def->fullHealthFactory && buildee.health < buildee.maxHealth) return;

	// if not idle, the buildee already has user orders
	const bool buildeeIdle = buildee.queue.empty();
	const bool buildeeMobile = buildee.IsMobile();

	if (buildeeIdle || buildeeMobile) AssignBuildeeOrders(u, buildee);

	// inform our commandAI (CFactoryCAI::FactoryFinishBuild)
	DecreaseQueueCount(u, u.factory.finishedBuildCommand);

	// eventHandler.UnitFromFactory(buildee, this, !buildeeIdle)
	factoryEvents_.push_back({frame_, u.id, buildee.id, !buildeeIdle});
	if (listener_ != nullptr) listener_->OnFactoryEvent(factoryEvents_.back());
	FactoryStopBuild(u);
}

// CFactory::QueueBuild
unsigned int Sim::FactoryQueueBuild(Unit& u, const UnitDef* buildeeDef, const Command& buildCmd) {
	FactoryState& f = u.factory;

	if (f.curBuild >= 0) return FACTORY_KEEP_BUILD_ORDER;
	if (buildeeDef == nullptr) return FACTORY_SKIP_BUILD_ORDER;
	if (NumUnitsByTeamAndDef(u.team, buildeeDef->id) >= buildeeDef->maxThisUnit) return FACTORY_SKIP_BUILD_ORDER;
	// a team at its unit limit keeps the entry and tries again on its next slow update
	if (TeamAtUnitLimit(u.team)) return FACTORY_KEEP_BUILD_ORDER;
	// eventHandler.AllowUnitCreation
	if (callins_.allowUnitCreation) {
		bool drop = true;
		if (!callins_.allowUnitCreation(buildeeDef->id, u.id, drop)) return drop ? FACTORY_SKIP_BUILD_ORDER : FACTORY_KEEP_BUILD_ORDER;
	}
	f.finishedBuildCommand = buildCmd;
	f.curBuildDefId = buildeeDef->id;

	// signal that the build-order was accepted (queued)
	return FACTORY_NEXT_BUILD_ORDER;
}

void Sim::FactoryStopBuild(Unit& u) {
	FactoryState& f = u.factory;

	// cancel a build-in-progress
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->StopBuilding();
	// NOT RECOIL: stand-in, see UnitDef::scriptedFactory. corlab.lua's
	// script.StopBuilding ends MoveCrane1 (Signal(SIG_CRANE1)) and sends the
	// crane to 20 at 20 per second, where it stays until the lab closes
	if (f.luaWaitsOnMoves && f.luaMovesAtRest) {
		f.luaCraneThread = 0;
		LuaStartMove(f.luaCrane, LuaPieceOffset(scripts_.GetScript(u.id), u.def->scriptedFactory->crane), u.def->scriptedFactory->craneIdle);
	}

	if (Unit* curBuild = Find(f.curBuild)) {
		if (curBuild->beingBuilt) {
			AddResources(u, {UnitMetalCost(*curBuild) * curBuild->buildProgress, 0.0f}, false);
			ForcedKillUnit(*curBuild, false, true, -1, false, -DAMAGE_FACTORY_CANCEL);
		}
	}

	f.curBuild = -1;
	f.curBuildDefId = 0;
}

bool Sim::IsCurrentBuildeeMatchingBuildQueueFront(const Unit& u) const {
	const Unit* curBuild = GetUnit(u.factory.curBuild);
	if (curBuild == nullptr || u.queue.empty()) return false;

	return curBuild->def->id == -u.queue.front().id;
}

// CFactory::DependentDied: the unit being built was deleted
void Sim::FactoryDependentDied(int unitId) {
	for (size_t i = 0; i < active_.size(); ++i) {
		Unit& o = units_[size_t(active_[i])];
		if (!o.def->isFactory || o.factory.curBuild != unitId) continue;
		o.factory.curBuild = -1;
		FactoryStopBuild(o);
	}
}

void Sim::SendToEmptySpot(Unit& u, Unit& unit) {
	constexpr int numSteps = 100;

	const float searchRadius = u.radius * 4.0f + unit.radius * 4.0f;
	const float searchAngle = PI / (float(numSteps) * 0.5f);

	const Vec3 exitPos = u.pos + u.frontdir * (u.radius + unit.radius);
	const Vec3 tempPos = u.pos + u.frontdir * searchRadius;

	Vec3 foundPos = tempPos;

	// MoveDef::TestMoveSquare(collider, pos, ZeroVector, true, true): terrain,
	// structures and features under the footprint
	const auto TestSquare = [&](const Vec3& p) {
		if (!TestMoveSquare(unit, p, Vec3(), true, true, false)) return false;
		const int xmid = ToSquare(p.x / float(SQUARE_SIZE)), zmid = ToSquare(p.z / float(SQUARE_SIZE));
		for (int z = zmid - unit.moveDef->zsizeh; z <= zmid + unit.moveDef->zsizeh; ++z) {
			for (int x = xmid - unit.moveDef->xsizeh; x <= xmid + unit.moveDef->xsizeh; ++x) {
				if (path_.FeatureBlocks(*unit.moveDef, x, z)) return false;
			}
		}
		return true;
	};

	for (int i = 0; i < numSteps; ++i) {
		const float a = searchRadius * Cos(float(i) * searchAngle);
		const float b = searchRadius * Sin(float(i) * searchAngle);

		Vec3 testPos = u.pos + u.frontdir * a + u.rightdir * b;

		if (!IsInBounds(map_, testPos)) continue;
		// don't pick spots behind the factory, because
		// units will want to path through it when open
		// (which slows down production)
		if ((testPos - u.pos).Dot(u.frontdir) < 0.0f) continue;

		testPos.y = std::max(0.0f, map_.HeightReal(testPos.x, testPos.z));

		if (!NoSolidsExact(testPos, unit.radius * 1.5f)) continue;
		if (unit.moveDef != nullptr) {
			if (!TestSquare(testPos)) continue;
		}

		foundPos = testPos;
		break;
	}

	const bool giveExit = IsInBounds(map_, exitPos) && !unit.def->canFly;

	if (foundPos.Equals(tempPos)) {
		// no empty spot found, pick one randomly so units do not pile up even more
		// also make sure not to loop forever if we happen to be facing a map border
		// (this is also where a free spot straight ahead on level ground ends
		// up: the first spot tested is tempPos itself)
		foundPos.y = 0.0f;

		for (int i = 0; i < numSteps; ++i) {
			// gsRNG.NextFloat()
			const float x = rng_.NextFloat() * float(numSteps);
			const float a = searchRadius * Cos(x * searchAngle);
			const float b = searchRadius * Sin(x * searchAngle);

			foundPos.x = u.pos.x + u.frontdir.x * a + u.rightdir.x * b;
			foundPos.z = u.pos.z + u.frontdir.z * a + u.rightdir.z * b;

			if (!IsInBounds(map_, foundPos)) continue;
			if ((foundPos - u.pos).Dot(u.frontdir) < 0.0f) continue;

			if (unit.moveDef != nullptr) {
				if (!TestSquare(foundPos)) continue;
			}

			break;
		}

		foundPos.y = std::max(0.0f, map_.HeightReal(foundPos.x, foundPos.z));

		if (callins_.buildeeOrderPos) callins_.buildeeOrderPos(u.id, unit.id, giveExit ? 1 : 0, true, foundPos);
	}

	// first queue a temporary waypoint outside the factory
	// (otherwise units will try to turn before exiting when
	// foundPos lies behind exit and cause jams / get stuck)
	// we assume this temporary point is not itself blocked,
	// unlike the second for which we do call TestMoveSquare
	// (not for aircraft)
	if (giveExit && !unit.def->canFly) GiveCommandSynced(unit, Command::Move(exitPos.x, exitPos.y, exitPos.z, OPT_SHIFT));

	// second actual empty-spot waypoint
	GiveCommandSynced(unit, Command::Move(foundPos.x, foundPos.y, foundPos.z, OPT_SHIFT));
}

void Sim::AssignBuildeeOrders(Unit& u, Unit& unit) {
	const std::deque<Command>& factoryCmdQue = u.factory.newUnitCommands;

	if (factoryCmdQue.empty() && unit.queue.empty()) {
		SendToEmptySpot(u, unit);
		return;
	}

	// dummy rallypoint for aircraft
	Vec3 tmpPos = unit.pos;

	if (!unit.def->canFly) {
		// (modInfo.insertBuiltUnitMoveCommand, which BAR leaves on; ground units)
		// HACK: when a factory has a rallypoint set far enough away
		// to trigger the non-admissible path estimators, we want to
		// avoid units getting stuck inside by issuing them an extra
		// move-order. However, this order can *itself* cause the PF
		// system to consider the path blocked if the extra waypoint
		// falls within the factory's confines, so use a wide berth.
		const Vec3 fpSize = {float(u.def->xsize * SQUARE_SIZE) * 0.5f, 0.0f, float(u.def->zsize * SQUARE_SIZE) * 0.5f};
		const Vec3 fpMins = {unit.pos.x - fpSize.x, 0.0f, unit.pos.z - fpSize.z};
		const Vec3 fpMaxs = {unit.pos.x + fpSize.x, 0.0f, unit.pos.z + fpSize.z};

		Vec3 tmpVec;
		const bool alongZ = (Fabs(u.frontdir.z) > Fabs(u.frontdir.x));

		for (int i = 0; i < 128; i++) {
			tmpVec = u.frontdir * u.radius * (2.0f + float(i) * 0.5f);
			tmpPos = unit.pos + tmpVec;

			const float t = alongZ ? tmpPos.z : tmpPos.x;
			const float lo = alongZ ? fpMins.z : fpMins.x;
			const float hi = alongZ ? fpMaxs.z : fpMaxs.x;
			if ((t < lo) || (t > hi)) break;
		}

		// cClampInBounds
		tmpPos.x = Clamp(tmpPos.x, 0.0f, map_.MaxX());
		tmpPos.z = Clamp(tmpPos.z, 0.0f, map_.MaxZ());
	}

	const Command c = Command::Move(tmpPos.x, tmpPos.y, tmpPos.z);

	if (unit.queue.empty()) {
		GiveCommandSynced(unit, c);

		// copy factory orders for new unit
		int moveIndex = 1;
		// (a copy: an order given to the unit must not reach back into the list)
		const std::deque<Command> orders = factoryCmdQue;
		for (const Command& fc : orders) {
			Command c2 = fc;
			c2.options = uint8_t(c2.options | OPT_SHIFT);

			if (c2.id == CMD_MOVE) {
				// gsRNG.NextFloat(), twice
				const float xjit = rng_.NextFloat() * TWOPI;
				const float zjit = rng_.NextFloat() * TWOPI;

				// apply a small amount of random jitter to move commands
				// such that new units do not all share the same goal-pos
				// and start forming a "trail" back to the factory exit
				Vec3 p2(c2.params[0] + xjit, c2.params[1], c2.params[2] + zjit);
				if (callins_.buildeeOrderPos) callins_.buildeeOrderPos(u.id, unit.id, moveIndex, false, p2);
				++moveIndex;

				c2.params[0] = p2.x; c2.params[1] = p2.y; c2.params[2] = p2.z;
			}

			GiveCommandSynced(unit, c2);
		}
	} else {
		unit.queue.push_front(c);
	}
}

// ---- reading a factory -------------------------------------------------------

bool Sim::GetRealBuildQueue(int unitId, std::vector<std::pair<int, int>>& out) const {
	out.clear();
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || !u->def->isFactory) return false;
	for (const Command& c : u->queue) {
		if (c.id >= 0) continue;
		if (!out.empty() && out.back().first == -c.id) {
			++out.back().second;
		} else {
			out.emplace_back(-c.id, 1);
		}
	}
	return true;
}

bool Sim::GetFactoryCounts(int unitId, std::map<int, int>& out) const {
	out.clear();
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || !u->def->isFactory) return false;
	for (const Command& c : u->queue) {
		if (c.id < 0) ++out[-c.id];
	}
	return true;
}

bool Sim::GetUnitRepeat(int unitId) const {
	const Unit* u = GetUnit(unitId);
	return u != nullptr && u->cai.repeatOrders;
}

const std::deque<Command>* Sim::GetFactoryRallyOrders(int unitId) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || !u->def->isFactory) return nullptr;
	return &u->factory.newUnitCommands;
}

}  // namespace barsim
