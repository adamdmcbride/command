// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The order logic: Recoil's CCommandAI (AllowedCommand, GiveAllowedCommand,
// ExecuteStateCommand, ExecuteInsert, ExecuteRemove, CancelCommands,
// GetOverlapQueued, FinishCommand, SlowUpdate, command death dependences),
// CMobileCAI (GiveCommandReal, SlowUpdate, Execute, ExecuteMove,
// ExecutePatrol, ExecuteFight, ExecuteStop, SetGoal, StopMove, BuggerOff,
// NonMoving, the slow guard) and CBuilderCAI (GiveCommandReal, SlowUpdate,
// ExecuteBuildCmd, ExecuteRepair, ExecuteReclaim, ExecuteGuard, ExecutePatrol,
// ExecuteFight, FindReclaimTarget, FindReclaimTargetAndReclaim,
// FindRepairTargetAndRepair, OutOfImmobileRange, MoveInBuildRange,
// IsBuildPosBlocked, ReclaimFeature) with CBuilderCaches.
//
// Which unit has which (CUnitLoader::NewCommandAI): a factory a CFactoryCAI
// (factory_cai.cpp), any other builder a CBuilderCAI whether it can move or
// not (a nano turret), other units with a move class a CMobileCAI, the rest
// (plain structures) a CCommandAI.
//
// Orders this sim knows: STOP, WAIT, INSERT, REMOVE and the states (ON/OFF,
// REPEAT, MOVE_STATE, FIRE_STATE) for every unit that has them; MOVE, PATROL
// and FIGHT for units that move; build orders, REPAIR, RECLAIM (one target or
// an area), GUARD, PATROL and FIGHT for builders. Anything else is refused:
// GiveOrder returns false.
//
// Not ported, each because what it needs is not in the sim yet: ATTACK and
// everything a FIGHT or PATROL order does with weapons, GUARD for units that
// are not builders (it follows and defends), RESURRECT (no wrecks), CAPTURE,
// RESTORE, self-destruct, the linked waits (time, death, squad, gather:
// CWaitCommandsAI) and the Lua callins a BAR gadget can refuse or change an
// order through (AllowCommand, AllowUnitCreation, CommandFallback). There is
// no line of sight: a target that exists is seen, so the target-lost timer
// never runs down.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// The tagged September source has both rules. Preserve recorded results until
// the comparison runner can be checked against a matching upstream replay.
#if defined(BARSIM_COMPARE_SEPTEMBER_QUEUE) && BARSIM_COMPARE_SEPTEMBER_QUEUE
static constexpr int kBuilderQueueRules = Sim::kEngine2026_09_03;
#else
static constexpr int kBuilderQueueRules = Sim::kEngine2026_11_06;
#endif

namespace {

// Recoil's Sign(): zero counts as negative.
float SignPM(float v) { return (v > 0.0f) ? 1.0f : -1.0f; }

bool IsNaN(float v) { return !(v == v); }

// SpringMath's ClosestPointOnLine: the point of the piece l1..l2 nearest p
Vec3 ClosestPointOnLine(const Vec3& l1, const Vec3& l2, const Vec3& p) {
	const Vec3 ldir(l2 - l1);
	const Vec3 pdir(p - l1);

	const float length = ldir.Length();

	if (length < 1e-4f) return l1;

	const float pdist = ldir.Dot(pdir) / length;
	const float cdist = Clamp(pdist, 0.0f, length);

	return (l1 + ldir * (cdist / length));
}

// SpringMath's LinePointDist
float LinePointDist(const Vec3& l1, const Vec3& l2, const Vec3& p) {
	const Vec3 dir = (l2 - l1).Normalized();
	const Vec3 vec = dir * Clamp(dir.Dot(p - l1), 0.0f, dir.Dot(l2 - l1));
	const Vec3  p2 = p - vec;
	return (p2 - l1).Length();
}

// CBuilderCAI::ReclaimOption
enum ReclaimOption : unsigned {
	REC_NORESCHECK = 1 << 0,
	REC_UNITS      = 1 << 1,
	REC_NONREZ     = 1 << 2,
	REC_ENEMY      = 1 << 3,
	REC_ENEMYONLY  = 1 << 4,
	REC_SPECIAL    = 1 << 5,
};

}  // namespace

// ---- commands ---------------------------------------------------------------

Command Command::Move(float x, float y, float z, uint8_t options) {
	Command c;
	c.id = CMD_MOVE;
	c.options = options;
	c.numParams = 3;
	c.params[0] = x; c.params[1] = y; c.params[2] = z;
	return c;
}

Command Command::Stop() {
	Command c;
	c.id = CMD_STOP;
	return c;
}

Command Command::OnOff(bool on) {
	Command c;
	c.id = CMD_ONOFF;
	c.numParams = 1;
	c.params[0] = on ? 1.0f : 0.0f;
	return c;
}

Command Command::Build(int unitDefId, float x, float y, float z, int facing, uint8_t options) {
	Command c;
	c.id = -unitDefId;
	c.options = options;
	c.numParams = 4;
	c.params[0] = x; c.params[1] = y; c.params[2] = z; c.params[3] = float(facing);
	return c;
}

Command Command::Repair(int unitId, uint8_t options) {
	Command c;
	c.id = CMD_REPAIR;
	c.options = options;
	c.numParams = 1;
	c.params[0] = float(unitId);
	return c;
}

Command Command::ReclaimUnit(int unitId, uint8_t options) {
	Command c;
	c.id = CMD_RECLAIM;
	c.options = options;
	c.numParams = 1;
	c.params[0] = float(unitId);
	return c;
}

Command Command::ReclaimFeature(int featureId, uint8_t options) {
	return ReclaimUnit(featureId + RECOIL_MAX_UNITS, options);
}

Command Command::Guard(int unitId, uint8_t options) {
	Command c;
	c.id = CMD_GUARD;
	c.options = options;
	c.numParams = 1;
	c.params[0] = float(unitId);
	return c;
}

Command Command::AreaReclaim(float x, float y, float z, float radius, uint8_t options) {
	Command c;
	c.id = CMD_RECLAIM;
	c.options = options;
	c.numParams = 4;
	c.params[0] = x; c.params[1] = y; c.params[2] = z; c.params[3] = radius;
	return c;
}

Command Command::AreaRepair(float x, float y, float z, float radius, uint8_t options) {
	Command c = AreaReclaim(x, y, z, radius, options);
	c.id = CMD_REPAIR;
	return c;
}

Command Command::Patrol(float x, float y, float z, uint8_t options) {
	Command c = Move(x, y, z, options);
	c.id = CMD_PATROL;
	return c;
}

Command Command::Fight(float x, float y, float z, uint8_t options) {
	Command c = Move(x, y, z, options);
	c.id = CMD_FIGHT;
	return c;
}

Command Command::MoveState(int state) {
	Command c;
	c.id = CMD_MOVE_STATE;
	c.numParams = 1;
	c.params[0] = float(state);
	return c;
}

Command Command::FireState(int state) {
	Command c = MoveState(state);
	c.id = CMD_FIRE_STATE;
	return c;
}

Command Command::InsertAt(int pos, const Command& cmd) {
	Command c;
	c.id = CMD_INSERT;
	c.options = OPT_ALT;
	c.PushParam(float(pos));
	c.PushParam(float(cmd.id));
	c.PushParam(float(cmd.options));
	for (int i = 0; i < cmd.numParams; ++i) c.PushParam(cmd.params[i]);
	return c;
}

Command Command::InsertAtTag(uint32_t tag, const Command& cmd, bool after) {
	Command c = InsertAt(int(tag), cmd);
	c.options = after ? OPT_RIGHT : 0;
	return c;
}

Command Command::Remove(int tagOrId, bool byId) {
	Command c;
	c.id = CMD_REMOVE;
	c.options = byId ? OPT_ALT : 0;
	c.PushParam(float(tagOrId));
	return c;
}

bool Command::IsObjectCommand(int& cpos) const {
	switch (id) {
		case CMD_ATTACK:
		case CMD_FIGHT:
		case CMD_MANUALFIRE:
			cpos = 0;
			return (1 <= numParams && numParams < 3);
		case CMD_GUARD:
		case CMD_LOAD_ONTO:
			cpos = 0;
			return (numParams >= 1);
		case CMD_UNLOAD_UNIT:
			cpos = 3;
			return (numParams >= 4);
		case CMD_CAPTURE:
		case CMD_LOAD_UNITS:
		case CMD_RECLAIM:
		case CMD_REPAIR:
		case CMD_RESURRECT:
			cpos = 0;
			return (1 <= numParams && numParams < 4);
		case CMD_INSERT: {
			if (numParams < 3) return false;

			Command icmd;
			icmd.id = ToInt(params[1]);
			icmd.options = uint8_t(ToInt(params[2]));
			for (int p = 3; p < numParams; p++) icmd.PushParam(params[p]);

			if (!icmd.IsObjectCommand(cpos)) return false;

			cpos += 3;
			return true;
		}
	}
	return false;
}

bool Command::IsAreaCommand() const {
	switch (id) {
		case CMD_CAPTURE:
		case CMD_LOAD_UNITS:
		case CMD_RECLAIM:
		case CMD_REPAIR:
		case CMD_RESURRECT:
			// params[0..2] always holds the position, params[3] the radius
			return (numParams == 4);
		case CMD_UNLOAD_UNITS:
			return (numParams == 5);
		default: break;
	}
	return false;
}

bool Command::IsMoveCommand() const {
	switch (id) {
		case CMD_ATTACK:
		case CMD_CAPTURE:
		case CMD_FIGHT:
		case CMD_GUARD:
		case CMD_LOAD_UNITS:
		case CMD_UNLOAD_UNIT:
		case CMD_UNLOAD_UNITS:
		case CMD_MANUALFIRE:
		case CMD_MOVE:
		case CMD_PATROL:
		case CMD_RECLAIM:
		case CMD_REPAIR:
		case CMD_RESTORE:
		case CMD_RESURRECT:
			return true;

		case CMD_SELFD:
		case CMD_STOP:
		case CMD_WAIT:
			return false;

		default: break;
	}

	// build commands are no different from reclaim or repair commands
	// in that they can require a unit to move, so return true when we
	// have one
	return (id < 0);
}

// BuildInfo::Parse
bool Sim::ParseBuildInfo(const Command& c, BuildInfo& bi) const {
	if (c.numParams < 3) return false;

	// (this must come before the id check: GetOverlapQueued reads <pos> of
	// any positional command)
	bi.pos = c.Pos();

	if (c.id >= 0) return false;

	bi.def = defs_.Find(-c.id);
	bi.buildFacing = 0;

	if (c.numParams == 4) {
		const int f = ToInt(c.params[3]);
		bi.buildFacing = (f < 0 ? -f : f) % NUM_FACINGS;
	}

	return true;
}

BuildInfo Sim::CurrentBuild(const Unit& u) const {
	BuildInfo bi;
	bi.def = defs_.Find(u.cai.buildDefId);
	bi.pos = u.cai.buildPos;
	bi.buildFacing = u.cai.buildFacing;
	return bi;
}

// ---- CCommandAI ---------------------------------------------------------------

bool Sim::IsCommandInMap(const Command& c) const {
	if (c.numParams < 3) return true;

	Vec3 pos;

	switch (c.id) {
		case CMD_CAPTURE:
		case CMD_RECLAIM:
		case CMD_REPAIR: { pos = c.PosAt(1 * int(c.numParams == 5)); } break;
		default:         { pos = c.Pos(); } break;
	}

	// float3::IsInBounds
	return ((pos.x >= 0.0f && pos.x <= map_.MaxX()) && (pos.z >= 0.0f && pos.z <= map_.MaxZ()));
}

// CCommandAI::nonQueingCommands: the state orders a unit has
bool Sim::IsNonQueueingCommand(const Unit& u, int cmdID) const {
	switch (cmdID) {
		case CMD_FIRE_STATE:
		case CMD_MOVE_STATE:
		case CMD_REPEAT:
		case CMD_ONOFF:
			return true;
		case CMD_IDLEMODE:
		case CMD_AUTOREPAIRLEVEL:
			return u.isAir;
	}
	return IsCustomCommand(cmdID) && listener_->CustomCommandIsState(u.id, cmdID);
}

// CCommandAI::AllowedCommand (CMobileCAI's adds only transport rules), for the
// orders this sim knows and the game's own; every other id is refused.
bool Sim::AllowedCommand(const Unit& u, const Command& c) const {
	const int cmdID = c.id;
	const UnitDef& ud = *u.def;

	for (int i = 0; i < c.numParams; ++i) {
		if (IsNaN(c.params[i])) return false;
	}

	switch (cmdID) {
		case CMD_MOVE:
		case CMD_AREA_ATTACK:
		case CMD_RECLAIM:
		case CMD_REPAIR:
		case CMD_RESURRECT:
		case CMD_PATROL:
		case CMD_RESTORE:
		case CMD_MANUALFIRE:
		case CMD_UNLOAD_UNIT:
		case CMD_UNLOAD_UNITS:
		case CMD_FIGHT: {
			if (!IsCommandInMap(c)) return false;
		} break;

		default: {
			// build commands
			if (cmdID < 0) {
				if (!IsCommandInMap(c)) return false;

				// non-builders cannot ever execute these
				if (!ud.isFactory && !IsBuilderCAI(u)) return false;

				// {Builder,Factory}CAI::GiveCommandReal handle the case where
				// the unit cannot build this
				return true;
			}
		} break;
	}

	const bool npOrder = (c.numParams == 0); // no-param

	switch (cmdID) {
		case CMD_STOP:
		case CMD_WAIT:
		case CMD_INSERT:
		case CMD_REMOVE:
		case CMD_SELFD:
			return true;

		// (the rules of their own: TransportAllowedCommand)
		case CMD_LOAD_ONTO:
		case CMD_LOAD_UNITS:
		case CMD_UNLOAD_UNIT:
		case CMD_UNLOAD_UNITS:
			return true;

		case CMD_AREA_ATTACK: {
			// CAirCAI has it, and what can attack may be given it
			return HasAirCAI(u) && ud.canAttack && ud.numWeapons > 0 && c.numParams >= 3;
		}
		case CMD_MANUALFIRE:
			if (u.cs.def == nullptr || !u.cs.def->canManualFire) return false;
			[[fallthrough]];
		case CMD_ATTACK: {
			// IsAttackCapable: UnitDef::CanAttack
			if (!(ud.canAttack && (ud.canKamikaze || ud.numWeapons > 0 || ud.isFactory))) return false;
			// (a factory hands the order on to what it builds: factory_cai.cpp)

			if (c.numParams == 1) {
				// GetCommandUnit
				if (GetUnit(ToInt(c.params[0])) == nullptr) return false;
			} else {
				const bool isGroundTargeted = (c.numParams > 3 && c.params[3] == 0.0f) || c.numParams == 3;
				// don't allow direct ground attack out of map
				if (isGroundTargeted && !IsCommandInMap(c)) return false;
				if (c.numParams < 3) return false;
				// (AdjustGroundAttackCommand: in GiveAllowedCommand)
			}
			return true;
		}

		case CMD_MOVE: {
			if (ud.isFactory ? !ud.canMove : !u.IsMobile()) return false;
			return (c.numParams >= 3);
		}
		case CMD_FIGHT: {
			if (!ud.canFight) return false;
			// (with one parameter it names a unit to attack: no weapons yet)
			return (c.numParams >= 3);
		}
		case CMD_PATROL: {
			if (!ud.canPatrol) return false;
			return (c.numParams >= 3);
		}
		case CMD_GUARD: {
			if (!ud.canGuard || npOrder) return false;
			// (a factory hands the order on to what it builds: factory_cai.cpp)
			return IsBuilderCAI(u) || u.IsMobile() || ud.isFactory;
		}

		case CMD_RECLAIM: {
			if (c.IsAreaCommand()) return true;
			if (!ud.canReclaim) return false;

			const Unit* reclaimeeUnit = (!npOrder) ? GetUnit(ToInt(c.params[0])) : nullptr;

			if (reclaimeeUnit != nullptr) {
				if (!reclaimeeUnit->def->reclaimable) return false;
				if (!AllowedReclaim(*reclaimeeUnit, u)) return false;
				// (an aircraft that has left the map)
				if (!InBounds(reclaimeeUnit->pos)) return false;
			} else {
				const int reclaimeeFeatureID = (!npOrder) ? ToInt(c.params[0]) : 0;

				if (reclaimeeFeatureID >= RECOIL_MAX_UNITS) {
					const Feature* reclaimeeFeature = GetFeature(reclaimeeFeatureID - RECOIL_MAX_UNITS);

					if (reclaimeeFeature != nullptr && !reclaimeeFeature->def->reclaimable) return false;
				}
			}
			return true;
		}

		case CMD_RESURRECT: return ud.canResurrect && !npOrder;
		case CMD_CAPTURE: {
			const Unit* capturee = (!npOrder && !c.IsAreaCommand()) ? GetUnit(ToInt(c.params[0])) : nullptr;
			if (!ud.canCapture || npOrder) return false;
			return capturee == nullptr || InBounds(capturee->pos);
		}
		case CMD_RESTORE: return ud.canRestore && combatRules_.mapDamage && (c.numParams >= 4);

		case CMD_REPAIR: {
			const Unit* repairee = (!npOrder && !c.IsAreaCommand()) ? GetUnit(ToInt(c.params[0])) : nullptr;

			if (!ud.canRepair && !ud.canAssist) return false;
			if (repairee != nullptr && !InBounds(repairee->pos)) return false;
			if (repairee != nullptr && ((repairee->beingBuilt && !ud.canAssist) || (!repairee->beingBuilt && !ud.canRepair))) return false;
			return true;
		}

		case CMD_FIRE_STATE: {
			// UnitDef::CanChangeFireState
			const bool canChange = ud.canFireControl && (ud.canKamikaze || ud.numWeapons > 0 || ud.isFactory);
			return (!npOrder && canChange);
		}
		case CMD_MOVE_STATE: {
			return (!npOrder && (ud.canMove || u.IsMobile() || ud.isBuilder));
		}
		// aircraft (CMobileCAI::GiveCommandReal)
		case CMD_IDLEMODE:
		case CMD_AUTOREPAIRLEVEL:
			return u.isAir ? !npOrder : (listener_ != nullptr);   // (what is no aircraft queues it, like an order it does not know)
		case CMD_REPEAT: {
			if (npOrder || !ud.canRepeat) return false;
			return (c.params[0] == 1.0f || c.params[0] == 0.0f);
		}
		case CMD_ONOFF: {
			// only for units that can be switched, never while being
			// built, and only 0 or 1
			if (npOrder || !ud.onoffable || u.beingBuilt) return false;
			return (c.params[0] == 1.0f || c.params[0] == 0.0f);
		}
		case CMD_STOCKPILE: {
			return (StockpileWeapon(u) != nullptr);
		}
	}

	// an order of the game's own goes into the queue like any other (and empties
	// it, unless it is queued); what it does is CommandFallback's to say
	return IsCustomCommand(cmdID);
}

bool Sim::GiveOrder(int unitId, const Command& command) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	// a player's direct control (Recoil's own network messages, not commands: no Lua sees them)
	if (command.id >= CMD_DIRECT_CONTROL && command.id <= CMD_DIRECT_RELEASE) return DirectControlOrder(*u, command);
	// CCommandAI::GiveCommand: eventHandler.AllowCommand, then UnitCommand
	if (listener_ != nullptr) {
		if (!listener_->AllowCommand(unitId, command, false, false)) return false;
		listener_->UnitCommand(unitId, command, false, false);
		u = Find(unitId);
		if (u == nullptr) return false;
	}
	if (gameHooks_ != nullptr && !gameHooks_->AllowCommand(*this, *u, command)) return true;
	if (command.id == CMD_INSERT) {
		// The engine takes a CMD_INSERT and drops it in ExecuteInsert when
		// the order inside is one the unit may not have (a builder has let go
		// of its work by then). Say so to the caller.
		if (command.numParams < 3) return false;
		Command inner;
		inner.id = ToInt(command.params[1]);
		inner.options = uint8_t(ToInt(command.params[2]));
		for (int p = 3; p < command.numParams; p++) inner.PushParam(command.params[p]);
		const bool innerAllowed = AllowedCommand(*u, inner);
		const size_t before = u->queue.size() + u->factory.newUnitCommands.size();
		const bool taken = GiveCommandReal(*u, command);
		// (nor does it insert anything when the tag it names is not in the queue)
		u = Find(unitId);
		return taken && innerAllowed && u != nullptr && (u->queue.size() + u->factory.newUnitCommands.size()) != before;
	}
	if (command.id == CMD_REMOVE) {
		// likewise CMD_REMOVE: true when it took something off (ExecuteRemove
		// says nothing when no queued order has the tag or id)
		const size_t sizeBefore = u->queue.size() + u->factory.newUnitCommands.size();
		std::vector<uint32_t> tags;
		for (const Command& qc : u->queue) tags.push_back(qc.tag);
		for (const Command& qc : u->factory.newUnitCommands) tags.push_back(qc.tag);
		const bool taken = GiveCommandReal(*u, command);
		u = Find(unitId);
		if (!taken || u == nullptr) return false;
		std::vector<uint32_t> tagsAfter;
		for (const Command& qc : u->queue) tagsAfter.push_back(qc.tag);
		for (const Command& qc : u->factory.newUnitCommands) tagsAfter.push_back(qc.tag);
		return (u->queue.size() + u->factory.newUnitCommands.size()) != sizeBefore || tags != tagsAfter;
	}
	return GiveCommandReal(*u, command);
}

// {CFactoryCAI, CBuilderCAI, CMobileCAI, CCommandAI}::GiveCommandReal. Returns
// whether the order was taken.
bool Sim::GiveCommandReal(Unit& u, const Command& c) {
	if (u.id != slowUnit_) SettleTargeting(false);
	// CFactoryCAI::GiveCommandReal (factory_cai.cpp)
	if (u.def->isFactory) return FactoryCAIGiveCommandReal(u, c);

	if (IsBuilderCAI(u)) return BuilderCAIGiveCommandReal(u, c);
	if (HasAirCAI(u)) return AirCAIGiveCommandReal(u, c);

	if (!AllowedCommand(u, c)) return false;

	if (u.IsMobile()) {
		if (!TransportAllowedCommand(u, c)) return false;
		MobileCAIGiveCommandReal(u, c);
	} else {
		GiveAllowedCommand(u, c);
	}
	return true;
}

// CBuilderCAI::GiveCommandReal
bool Sim::BuilderCAIGiveCommandReal(Unit& u, const Command& c) {
	if (!AllowedCommand(u, c)) return false;

	// don't guard yourself
	if ((c.id == CMD_GUARD) && (c.numParams == 1) && (ToInt(c.params[0]) == u.id)) return false;

	// stop building/reclaiming/... if the new command is not queued, i.e. replaces our current activity
	if ((c.id != CMD_WAIT) && !(c.options & OPT_SHIFT)) {
		if (!IsNonQueueingCommand(u, c.id)) {
			u.cai.building = false;
			StopBuild(u);
		}
	}

	const bool isBuildOption = (c.id < 0) && std::find(u.def->buildOptions.begin(), u.def->buildOptions.end(), -c.id) != u.def->buildOptions.end();

	if (isBuildOption) {
		if (c.numParams < 3) return false;

		BuildInfo bi;
		bi.pos = c.Pos();

		if (c.numParams == 4) {
			const int f = ToInt(c.params[3]);
			bi.buildFacing = (f < 0 ? -f : f) % NUM_FACINGS;
		}

		bi.def = defs_.Find(-c.id);
		if (bi.def == nullptr) return false;
		bi.pos = Pos2BuildPos(bi);

		// We are a static building, check if the buildcmd is in range
		// (GetBuildOptionRadius: the model radius of what is to be built)
		if (!u.def->canMove && !u.IsMobile()) {
			if (!IsInBuildRange(u, bi.pos, bi.def->radius)) return false;
		}

		int nanoFrame = -1;

		// check if the buildpos is blocked
		if (IsBuildPosBlocked(u, bi, &nanoFrame)) return false;

		// if it is a nanoframe help to finish it
		if (nanoFrame >= 0) {
			Command c2 = Command::Repair(nanoFrame, uint8_t(c.options | OPT_INTERNAL));
			MobileCAIGiveCommandReal(u, c2);
			MobileCAIGiveCommandReal(u, c);
			return true;
		}
	} else {
		if (c.id < 0) return false;
	}

	MobileCAIGiveCommandReal(u, c);
	return true;
}

// CMobileCAI::GiveCommandReal
void Sim::MobileCAIGiveCommandReal(Unit& u, const Command& c) {
	if (!AllowedCommand(u, c)) return;

	// the orders only aircraft have (air_move.cpp)
	if (AirStateCommand(u, c)) return;

	// directly issued queueing commands always cancel temporary (i.e. auto-generated attack) orders
	const bool directCmd = ((c.options & OPT_SHIFT) == 0);
	const bool queingCmd = !IsNonQueueingCommand(u, c.id);

	if (directCmd && queingCmd) {
		u.cai.tempOrder = false;

		SetTransportee(u, nullptr);
		StopSlowGuard(u);
	}

	GiveAllowedCommand(u, c);
}

// CCommandAI::ExecuteStateCommand: orders that set a state are applied at
// once and never queued.
bool Sim::ExecuteStateCommand(Unit& u, const Command& c) {
	switch (c.id) {
		case CMD_FIRE_STATE: {
			if (c.numParams < 1) return false;
			u.fireState = ToInt(c.params[0]);
			return true;
		}
		case CMD_MOVE_STATE: {
			if (c.numParams < 1) return false;
			u.moveState = ToInt(c.params[0]);
			return true;
		}
		case CMD_REPEAT: {
			if (c.numParams < 1) return false;
			if (c.params[0] == 1.0f) {
				u.cai.repeatOrders = true;
			} else if (c.params[0] == 0.0f) {
				u.cai.repeatOrders = false;
			} else {
				// cause some code parts need it to be either 0 or 1,
				// we can not accept any other values as valid
				return false;
			}
			return true;
		}
		case CMD_ONOFF: {
			if (c.numParams < 1) return false;
			if (c.params[0] == 1.0f) {
				Activate(u);
			} else if (c.params[0] == 0.0f) {
				Deactivate(u);
			} else {
				return false;
			}
			return true;
		}
		case CMD_STOCKPILE: {
			return ExecuteStockpileCommand(u, c);
		}
	}

	// if this is a custom lua command, call CommandFallback
	// (ignoring the result) since it can't stay in the queue
	if (IsCustomCommand(c.id) && listener_->CustomCommandIsState(u.id, c.id)) {
		listener_->CommandFallback(u.id, c);
		return true;
	}

	return false;
}

// CCommandAI::GiveAllowedCommand
void Sim::GiveAllowedCommand(Unit& u, const Command& command) {
	if (ExecuteStateCommand(u, command)) return;

	switch (command.id) {
		case CMD_SELFD: {
			// UnitDef::canSelfD (canSelfDestruct; true for every BAR unit)
			if ((u.cs.def == nullptr) || u.cs.def->canSelfD) {
				if ((!(command.options & OPT_SHIFT) || u.queue.empty()) && EngineAtLeast(kEngine2026_11_06)) {
					// (UPSTREAM-SYNC e66036579: a countdown in seconds, to a target frame)
					if (u.cs.selfDTargetFrame > 0) CancelSelfD(u);
					else StartSelfD(u, (u.cs.def != nullptr) ? u.cs.def->selfDCountdownSeconds : 5.0f);
				}
				else if (!(command.options & OPT_SHIFT) || u.queue.empty()) {
					if (u.cs.selfDCountdown != 0) {
						u.cs.selfDCountdown = 0;
					} else {
						u.cs.selfDCountdown = ((u.cs.def != nullptr) ? u.cs.def->selfDCountdown : 5) * 2 + 1;
					}
					PushCombatEvent(CombatEvent::SelfDestruct, u.id, u.cs.selfDCountdown, 0, 0, 0.0f, 0.0f, u.pos);
				}
				else if (u.queue.back().id == CMD_SELFD) {
					u.queue.pop_back();
				} else {
					u.queue.push_back(command);
				}
			}
			return;
		}
		case CMD_WAIT: {
			GiveWaitCommand(u, command);
			return;
		}
		case CMD_INSERT: {
			ExecuteInsert(u, command);
			return;
		}
		case CMD_REMOVE: {
			ExecuteRemove(u, command);
			return;
		}
	}

	Command c = command;
	if ((c.id == CMD_ATTACK || c.id == CMD_MANUALFIRE) && c.numParams >= 3) {
		// AdjustGroundAttackCommand (CCommandAI::AllowedCommand): the height is
		// min(the order's, CGround::GetHeightAboveWater)
		c.params[1] = std::min(c.params[1], std::max(map_.HeightReal(c.params[0], c.params[2]), 0.0f));
	}

	// flush the queue for immediate commands
	// NOTE: CMD_STOP can be a queued order (!)
	if (!(c.options & OPT_SHIFT)) {
		// ClearTargetLock((commandQue.empty())? Command(CMD_STOP): commandQue.front())
		if (!u.queue.empty()) ClearTargetLock(u, u.queue.front());
		u.cai.commandDeathDependences.clear();
		// SetOrderTarget(nullptr): if c is an attack command, the actual
		// order-target gets set via ExecuteAttack
		u.cai.orderTarget = -1;
		// (UPSTREAM-SYNC 8f47fd283, 2026.09.03: a stale targetDied goes with the old queue)
		if (EngineAtLeast(kEngine2026_09_03)) u.cai.targetDied = false;
		u.queue.clear();
		u.cai.inCommand = CMD_STOP;
	}

	AddCommandDependency(u, c);

	if (c.id == CMD_PATROL) {
		// a patrol goes round: unless one is queued already, the route's first
		// point is where the order before it ends (or where the unit stands)
		size_t ci = 0;
		for (; ci != u.queue.size() && u.queue[ci].id != CMD_PATROL; ++ci) {
			// just increment
		}
		if (ci == u.queue.size()) {
			if (u.queue.empty()) {
				u.queue.push_back(Command::Patrol(u.pos.x, u.pos.y, u.pos.z, c.options));
			} else {
				do {
					--ci;

					if (u.queue[ci].numParams >= 3) {
						Command c2 = u.queue[ci];
						c2.id = CMD_PATROL;
						c2.options = c.options;
						c2.timeOut = Command().timeOut;
						u.queue.push_back(c2);
						break;
					} else if (ci == 0) {
						u.queue.push_back(Command::Patrol(u.pos.x, u.pos.y, u.pos.z, c.options));
						break;
					}
				}
				while (ci != 0);
			}
		}
	}

	// cancel duplicated commands
	bool first;
	if (CancelCommands(c, u.queue, first) > 0) {
		if (first) {
			u.queue.push_front(Command::Stop());
			ExecuteQueue(u);
		}
		return;
	}

	// do not allow overlapping commands
	if (HasOverlapQueued(u, c)) return;

	if (c.id == CMD_ATTACK) {
		// avoid weaponless units moving to 0 distance when given attack order
		if (u.weapons.empty() && !u.def->canKamikaze) {
			u.queue.push_back(Command::Stop());
			return;
		}
	}

	u.queue.push_back(c);

	if (u.queue.size() == 1 && !u.beingBuilt && !u.stunned) ExecuteQueue(u);
}

// CCommandAI::ClearTargetLock: if no meta-bit attack lock, clear the order
void Sim::ClearTargetLock(Unit& u, const Command& c) {
	if (((c.id == CMD_ATTACK) || (c.id == CMD_MANUALFIRE)) && (c.options & OPT_META) == 0) UnitDropCurrentAttackTargetInternal(u);
}

// CCommandAI::ExecuteInsert: params are the place (an index with OPT_ALT,
// else the tag of a queued order), then the new order's id, options and
// parameters.
void Sim::ExecuteInsert(Unit& u, const Command& c) {
	if (c.numParams < 3) return;

	// make the command
	Command newCmd;
	newCmd.id = ToInt(c.params[1]);
	newCmd.options = uint8_t(ToInt(c.params[2]));
	for (int p = 3; p < c.numParams; p++) newCmd.PushParam(c.params[p]);

	// validate the command
	if (!AllowedCommand(u, newCmd)) return;
	if (!TransportAllowedCommand(u, newCmd)) return;

	CommandQueue* queue = &u.queue;

	bool facBuildQueue = false;
	const bool isFactory = u.def->isFactory;
	if (isFactory) {
		if (c.options & OPT_CONTROL) {
			// check the build order
			const auto& bOpts = u.factory.buildOptions;
			if ((newCmd.id != CMD_STOP) && (newCmd.id != CMD_WAIT) &&
			    ((newCmd.id >= 0) || (bOpts.find(newCmd.id) == bOpts.end()))) {
				return;
			}
			facBuildQueue = true;
		} else {
			// use the new commands
			queue = &u.factory.newUnitCommands;
		}
	}

	size_t insertIt = 0;

	if (c.options & OPT_ALT) {
		// treat param0 as a position
		int pos = ToInt(c.params[0]);
		const int qsize = int(queue->size());

		// convert negative indices, leave positive values untouched
		pos = std::max(0, pos + (qsize + 1) * int(pos < 0));
		pos = std::min(pos, qsize);

		insertIt = size_t(pos);
	} else {
		// treat param0 as a command tag
		const uint32_t tag = uint32_t(ToInt64(c.params[0]));

		bool found = false;

		for (size_t ci = 0; ci != queue->size(); ++ci) {
			if ((found = ((*queue)[ci].tag == tag))) {
				insertIt = ci;
				break;
			}
		}

		if (!found) return;

		if ((c.options & OPT_RIGHT) && (insertIt != queue->size())) {
			++insertIt; // insert after the tagged command
		}
	}

	// (UPSTREAM-SYNC 10baea878, 2026.11.06: an inserted order gets its death dependency too)
	if (EngineAtLeast(kEngine2026_11_06)) AddCommandDependency(u, newCmd);

	if (facBuildQueue) {
		FactoryInsertBuildCommand(u, insertIt, newCmd);
		if (!u.stunned) ExecuteQueue(u);
		return;
	}

	// shutdown the current order if the insertion is at the beginning
	if (!queue->empty() && (insertIt == 0)) {
		u.cai.inCommand = CMD_STOP;
		// the rest of Recoil's shutdown: the old front order is done (Recoil has it in 2026.06.08
		// too; native's 2026.06.08 profile keeps its recorded behaviour, so it comes with 2026.11.06)
		if (EngineAtLeast(kEngine2026_11_06)) {
			u.cai.targetDied = false;
			u.cai.orderTarget = -1;   // SetOrderTarget(nullptr)
			const Command front = queue->front();
			if (listener_ != nullptr) listener_->UnitCmdDone(u.id, front);
			ClearTargetLock(u, front);
		}
	}

	queue->insert(queue->begin() + std::ptrdiff_t(insertIt), newCmd);

	if (u.stunned) return;

	ExecuteQueue(u);
}

// CCommandAI::ExecuteRemove: params are tags, or with OPT_ALT order ids.
void Sim::ExecuteRemove(Unit& u, const Command& c) {
	CommandQueue* queue = &u.queue;
	const bool isFactory = u.def->isFactory;

	// if false, remove commands by tag
	const bool removeByID = (c.options & OPT_ALT) != 0;
	// disable repeating during the removals
	const bool prevRepeat = u.cai.repeatOrders;

	// erase commands by a list of command types
	bool active = false;
	bool facBuildQueue = false;

	if (isFactory) {
		if (c.options & OPT_CONTROL) {
			// keep using the build-order queue
			facBuildQueue = true;
		} else {
			// use the command-queue for new units
			queue = &u.factory.newUnitCommands;
		}
	}

	if ((c.numParams <= 0) || queue->empty()) return;

	u.cai.repeatOrders = false;

	for (int p = 0; p < c.numParams; p++) {
		const int removeValue = ToInt(c.params[p]); // tag or id

		if (facBuildQueue && !removeByID && (removeValue == 0)) {
			// don't remove commands with tag 0 from build queues, they
			// are used the same way that CMD_STOP is (to void orders)
			continue;
		}

		size_t ci;

		do {
			for (ci = 0; ci != queue->size(); ++ci) {
				const Command& qc = (*queue)[ci];

				if (removeByID) {
					if (qc.id != removeValue) continue;
				} else {
					if (int(qc.tag) != removeValue) continue;
				}

				if (facBuildQueue) {
					// if ci == queue->begin() and !queue->empty(), this pop_front()'s
					// via CFAI::ExecuteStop; otherwise only modifies *ci (not <queue>)
					if (FactoryRemoveBuildCommand(u, ci)) {
						ci = 0;
						break;
					}
				}

				if (!isFactory && (ci == 0)) {
					if (!active) {
						active = true;
						FinishCommand(u);
						ci = 0;
						break;
					}
					active = true;
				}

				queue->erase(queue->begin() + std::ptrdiff_t(ci));
				ci = 0;

				// the removal may have corrupted the iterator
				break;
			}
		} while (ci != queue->size());
	}

	u.cai.repeatOrders = prevRepeat;
}

// CCommandAI::GetCancelQueued: index of a queued order the new one cancels,
// or -1.
int Sim::GetCancelQueued(const Command& c, const CommandQueue& q) const {
	for (int ci = int(q.size()) - 1; ci >= 0; --ci) {
		const Command& c2 = q[size_t(ci)];
		const int cmdID = c.id;
		const int cmd2ID = c2.id;

		const bool attackAndFight = (cmdID == CMD_ATTACK && cmd2ID == CMD_FIGHT && c2.numParams == 1);

		if (c2.numParams != c.numParams) continue;

		if ((cmdID == cmd2ID) || (cmdID < 0 && cmd2ID < 0) || attackAndFight) {
			if (c.numParams == 1) {
				// assume the param is a unit-ID or feature-ID
				if (c2.params[0] == c.params[0]) return ci;
			}
			else if (c.numParams >= 3) {
				if (cmdID < 0) {
					BuildInfo bc1, bc2;
					ParseBuildInfo(c, bc1);
					ParseBuildInfo(c2, bc2);

					if (bc1.def == nullptr) continue;
					if (bc2.def == nullptr) continue;

					// 3929fd229 (2026.11.06): QueuedBuildOverlap::Test says CANCEL
					if (EngineAtLeast(kEngine2026_11_06)) {
						if (QueuedBuildOverlapTest(bc2, bc1) == QueuedOverlap::Cancel) return ci;
						continue;
					}

					if (Fabs(bc1.pos.x - bc2.pos.x) * 2 <= float(std::max(bc1.GetXSize(), bc2.GetXSize()) * SQUARE_SIZE) &&
					    Fabs(bc1.pos.z - bc2.pos.z) * 2 <= float(std::max(bc1.GetZSize(), bc2.GetZSize()) * SQUARE_SIZE)) {
						return ci;
					}
				} else {
					// assume c and c2 are positional commands
					const Vec3 c1p = c.Pos();
					const Vec3 c2p = c2.Pos();

					if ((c1p - c2p).SqLength2D() >= (COMMAND_CANCEL_DIST * COMMAND_CANCEL_DIST)) continue;
					if ((c.options & OPT_SHIFT) != 0 && c.IsInternalOrder()) continue;

					return ci;
				}
			}
		}
	}

	return -1;
}

// CCommandAI::CancelCommands
int Sim::CancelCommands(const Command& c, CommandQueue& q, bool& first) {
	first = false;
	int cancelCount = 0;

	while (true) {
		const int ci = GetCancelQueued(c, q);

		if (ci < 0) return cancelCount;

		first = first || (ci == 0);
		cancelCount++;

		int lastErase = ci;

		// a WAIT right behind the cancelled order goes with it
		if ((size_t(ci) + 1 != q.size()) && (q[size_t(ci) + 1].id == CMD_WAIT)) {
			lastErase = ci + 1;
			cancelCount++;
		}

		q.erase(q.begin() + ci, q.begin() + lastErase + 1);

		if (c.id >= 0) return cancelCount; // only delete one non-build order
	}

	return cancelCount;
}

// CCommandAI::GetOverlapQueued, as a yes or no
bool Sim::HasOverlapQueued(const Unit& u, const Command& c) const {
	BuildInfo cbi;
	ParseBuildInfo(c, cbi);

	for (int ci = int(u.queue.size()) - 1; ci >= 0; --ci) {
		const Command& t = u.queue[size_t(ci)];

		if (t.numParams != c.numParams) continue;

		if (t.id == c.id || (c.id < 0 && t.id < 0)) {
			if (c.numParams == 1) {
				// assume the param is a unit or feature id
				if (t.params[0] == c.params[0]) return true;
			}
			else if (c.numParams >= 3) {
				// assume c and t are positional commands
				// NOTE: uses a BuildInfo structure, but <t> can be ANY command
				BuildInfo tbi;
				if (ParseBuildInfo(t, tbi)) {
					if (cbi.def == nullptr) continue;
					if (tbi.def == nullptr) continue;

					// 3929fd229 (2026.11.06): any overlap QueuedBuildOverlap::Test finds
					if (EngineAtLeast(kEngine2026_11_06)) {
						if (QueuedBuildOverlapTest(tbi, cbi) != QueuedOverlap::None) return true;
						continue;
					}

					const float dist2X = 2.0f * Fabs(cbi.pos.x - tbi.pos.x);
					const float dist2Z = 2.0f * Fabs(cbi.pos.z - tbi.pos.z);
					const float addSizeX = float(SQUARE_SIZE * (cbi.GetXSize() + tbi.GetXSize()));
					const float addSizeZ = float(SQUARE_SIZE * (cbi.GetZSize() + tbi.GetZSize()));
					const float maxSizeX = float(SQUARE_SIZE * std::max(cbi.GetXSize(), tbi.GetXSize()));
					const float maxSizeZ = float(SQUARE_SIZE * std::max(cbi.GetZSize(), tbi.GetZSize()));

					if (((dist2X > maxSizeX) || (dist2Z > maxSizeZ)) &&
					    ((dist2X < addSizeX) && (dist2Z < addSizeZ))) {
						return true;
					}
				} else {
					if ((cbi.pos - tbi.pos).SqLength2D() >= (COMMAND_CANCEL_DIST * COMMAND_CANCEL_DIST)) continue;
					if ((c.options & OPT_SHIFT) != 0 && c.IsInternalOrder()) continue;

					return true;
				}
			}
		}
	}
	return false;
}

// CCommandAI::AddCommandDependency: remember the object an order names
void Sim::AddCommandDependency(Unit& u, const Command& c) {
	int cpos;

	if (!c.IsObjectCommand(cpos)) return;

	const int refId = ToInt(c.params[cpos]);
	const bool exists = (refId < RECOIL_MAX_UNITS) ? (GetUnit(refId) != nullptr) : (GetFeature(refId - RECOIL_MAX_UNITS) != nullptr);
	if (!exists) return;

	std::vector<int>& deps = u.cai.commandDeathDependences;
	if (std::find(deps.begin(), deps.end(), refId) == deps.end()) deps.push_back(refId);
}

// CCommandAI::DependentDied: the object `refId` (a unit id, or a feature id
// + RECOIL_MAX_UNITS) is being deleted; orders that name it are removed
// (ExecuteRemove by tag: the front one by finishing it). A factory's own
// queue has no such orders; the ones it hands its units do.
void Sim::CommandDependentDied(int refId, const std::vector<int>& ids) {
	for (const int id : ids) {
		Unit& o = units_[size_t(id)];
		if (o.id != id) continue;
		std::vector<int>& deps = o.cai.commandDeathDependences;
		const auto dep = std::find(deps.begin(), deps.end(), refId);
		if (dep == deps.end()) continue;
		deps.erase(dep);
		if (o.id == refId) continue;

		const CommandQueue& dq = o.def->isFactory ? o.factory.newUnitCommands : o.queue;
		int lastTag;
		int curTag = -1;
		do {
			lastTag = curTag;
			for (size_t qi = 0; qi < dq.size(); ++qi) {
				const Command& qc = dq[qi];
				int cpos;
				if (qc.IsObjectCommand(cpos) && (ToInt(qc.params[cpos]) == refId)) {
					ExecuteRemove(o, Command::Remove(curTag = int(qc.tag)));
					break;
				}
			}
		} while (curTag != lastTag);
	}
}

// CCommandAI::UpdateTargetLostTimer
int Sim::UpdateTargetLostTimer(Unit& u, int targetUnitID) {
	const Unit* targetUnit = GetUnit(targetUnitID);

	if (targetUnit == nullptr) return (u.cai.targetLostTimer = 0);

	// keep tracking so long as target is on radar (or indefinitely if immobile);
	// without line of sight every target counts as on radar (Sim::UnitLosStatus)
	if (!los_.enabled) return (u.cai.targetLostTimer = TARGET_LOST_TIMER);
	if (targetUnit->moveDef == nullptr && !targetUnit->def->canFly) return (u.cai.targetLostTimer = TARGET_LOST_TIMER);
	if (UnitLosStatus(*targetUnit, u.allyTeam) & LOS_INRADAR) return (u.cai.targetLostTimer = TARGET_LOST_TIMER);

	return (u.cai.targetLostTimer = std::max(u.cai.targetLostTimer - 1, 0));
}

// CCommandAI::HasMoreMoveCommands
bool Sim::HasMoreMoveCommands(const Unit& u, bool skipFirstCmd) const {
	for (size_t i = ((skipFirstCmd && !u.queue.empty()) ? 1 : 0); i < u.queue.size(); ++i) {
		if (u.queue[i].IsMoveCommand()) return true;
	}
	return false;
}

// {CBuilderCAI, CMobileCAI, CCommandAI}::FinishCommand
void Sim::FinishCommand(Unit& u) {
	// CBuilderCAI::FinishCommand
	u.cai.buildRetries = 0;
	SetTransportee(u, nullptr);

	// CMobileCAI::FinishCommand (CAirCAI's does not call it)
	if (HasAirCAI(u)) {
		u.air.targetAge = 0;
	} else if (!u.queue.empty() && !u.queue.front().IsInternalOrder()) u.cai.lastUserGoal = u.pos;

	if (!HasAirCAI(u)) {
		u.cai.tempOrder = false;

		StopSlowGuard(u);
	}

	// CCommandAI::FinishCommand: with repeat on, the order goes to the back
	// of the queue
	Command finished = Command::Stop();
	const bool hadCommand = !u.queue.empty();
	if (!u.queue.empty()) {
		const Command cmd = u.queue.front(); // copy is needed here
		finished = cmd;

		const bool dontRepeat = cmd.IsInternalOrder();
		const bool pushCommand = (cmd.id != CMD_STOP && cmd.id != CMD_PATROL);

		if (u.cai.repeatOrders && !dontRepeat && pushCommand) u.queue.push_back(cmd);

		u.queue.pop_front();
	}

	u.cai.inCommand = CMD_STOP;

	u.cai.targetDied = false;
	u.cai.orderTarget = -1;   // SetOrderTarget(nullptr)
	// eventHandler.UnitCmdDone(owner, cmd)
	if (listener_ != nullptr && hadCommand) listener_->UnitCmdDone(u.id, finished);
	ClearTargetLock(u, finished);

	// eventHandler.UnitIdle(owner)
	if (listener_ != nullptr && hadCommand && u.queue.empty()) listener_->UnitIdle(u.id);

	// Cap recursive finishes by the initial remaining queue length and by 64.
	if (EngineAtLeast(kBuilderQueueRules)) {
		if (u.lastFinishCommandFrame != frame_) {
			u.lastFinishCommandFrame = frame_;
			u.finishCommandBudget = int(std::min(u.queue.size(), size_t(64)));
		} else if (u.finishCommandBudget <= 0) {
			TransportFinishCommand(u);
			return;
		} else {
			u.finishCommandBudget--;
		}
		if (!u.stunned) ExecuteQueue(u);
	} else
	if (u.lastFinishCommandFrame != frame_) {
		u.lastFinishCommandFrame = frame_;

		if (!u.stunned) ExecuteQueue(u);
	}

	// CMobileCAI::FinishCommand, after CCommandAI's
	TransportFinishCommand(u);
}

// commandAI->SlowUpdate()
void Sim::ExecuteQueue(Unit& u) {
	if (u.def->isFactory) {
		FactoryCAISlowUpdate(u);
	} else if (IsBuilderCAI(u)) {
		BuilderCAISlowUpdate(u);
	} else if (HasAirCAI(u)) {
		AirCAISlowUpdate(u);
	} else if (u.IsMobile()) {
		MobileCAISlowUpdate(u);
	} else {
		CommandAISlowUpdate(u);
	}
}

// CCommandAI::SlowUpdate
void Sim::CommandAISlowUpdate(Unit& u) {
	if (u.queue.empty()) return;

	const Command c = u.queue.front();

	switch (c.id) {
		case CMD_WAIT: {
			return;
		}
		case CMD_SELFD: {
			if (EngineAtLeast(kEngine2026_11_06)) {
				if (u.cs.selfDTargetFrame > 0) CancelSelfD(u);
				else if ((u.cs.def == nullptr) || u.cs.def->canSelfD) StartSelfD(u, (u.cs.def != nullptr) ? u.cs.def->selfDCountdownSeconds : 5.0f);
				FinishCommand(u);
				return;
			}
			if ((u.cs.selfDCountdown != 0) || !((u.cs.def == nullptr) || u.cs.def->canSelfD)) {
				u.cs.selfDCountdown = 0;
			} else {
				u.cs.selfDCountdown = (((u.cs.def != nullptr) ? u.cs.def->selfDCountdown : 5) * 2) + 1;
			}
			PushCombatEvent(CombatEvent::SelfDestruct, u.id, u.cs.selfDCountdown, 0, 0, 0.0f, 0.0f, u.pos);
			FinishCommand(u);
			return;
		}
		case CMD_STOP: {
			// CCommandAI::ExecuteStop
			UnitDropCurrentAttackTargetInternal(u);
			for (Weapon& w : u.weapons) WeaponDropCurrentTarget(w);
			FinishCommand(u);
			return;
		}
		case CMD_ATTACK:
		case CMD_MANUALFIRE: {
			// the virtual ExecuteAttack: CMobileCAI's for everything that
			// moves or builds, CCommandAI's for the rest
			if (HasAirCAI(u)) {
				AirCAIExecuteAttack(u);
			} else if (u.IsMobile() || IsBuilderCAI(u)) {
				MobileCAIExecuteAttack(u);
			} else {
				CommandAIExecuteAttack(u);
			}
			return;
		}
	}

	if (ExecuteStateCommand(u, c)) {
		FinishCommand(u);
		return;
	}

	// luaRules wants the command to stay at the front
	const int id = u.id;
	if (IsCustomCommand(c.id) && !listener_->CommandFallback(id, c)) return;
	Unit* now = Find(id);
	if (now != nullptr && !now->queue.empty()) FinishCommand(*now);
}

// ---- CMobileCAI ---------------------------------------------------------------

void Sim::MobileCAISlowUpdate(Unit& u) {
	if (!u.queue.empty() && u.queue.front().timeOut < frame_) {
		StopMoveAndFinishCommand(u);
		return;
	}

	if (u.queue.empty()) {
		MobileAutoGenerateTarget(u);

		// the attack order could terminate directly and thus cause a loop
		if (u.queue.empty() || u.queue.front().id == CMD_ATTACK) return;
	}

	MobileCAIExecute(u);
}

// CMobileCAI::MobileAutoGenerateTarget, without the search for something to
// attack: an idle unit that still stands where its last order left it gets
// out of the way when it was told to (NonMoving).
void Sim::MobileAutoGenerateTarget(Unit& u) {
	//FIXME merge with CWeapon::AutoTarget()
	// (AUTO_GENERATE_ATTACK_ORDERS)
	if (MobileCAIGenerateAttackCmd(u)) {
		u.cai.tempOrder = true;
		return;
	}

	if (u.scriptMoveCtrl) return;

	u.cai.lastIdleCheck = frame_;

	// owner->HaveTarget()
	if (u.ws.curTarget.type != WeaponTarget::None) {
		NonMoving(u);
		return;
	}
	if ((u.pos - u.cai.lastUserGoal).SqLength2D() <= (MAX_USERGOAL_TOLERANCE_DIST * MAX_USERGOAL_TOLERANCE_DIST)) {
		NonMoving(u);
	}
}

// CMobileCAI::Execute
void Sim::MobileCAIExecute(Unit& u) {
	const Command& c = u.queue.front();

	// (a static builder has a CMobileCAI, too)
	if (c.id == CMD_LOAD_ONTO) { ExecuteLoadOnto(u); return; }
	if (u.IsMobile()) {
		switch (c.id) {
			case CMD_MOVE:   { ExecuteMove(u);            return; }
			case CMD_PATROL: { MobileCAIExecutePatrol(u); return; }
			case CMD_FIGHT:  { MobileCAIExecuteFight(u);  return; }
			case CMD_GUARD:  { MobileCAIExecuteGuard(u);  return; }
		}
		if (u.def->IsTransportUnit()) {
			switch (c.id) {
				case CMD_LOAD_UNITS:   { ExecuteLoadUnits(u);   return; }
				case CMD_UNLOAD_UNITS: { ExecuteUnloadUnits(u); return; }
				case CMD_UNLOAD_UNIT:  { ExecuteUnloadUnit(u);  return; }
			}
		}
	}
	if (c.id == CMD_STOP) { ExecuteStop(u); return; }

	CommandAISlowUpdate(u);
}

// CMobileCAI::ExecuteStop
void Sim::ExecuteStop(Unit& u) {
	StopMove(u);
	// CCommandAI::ExecuteStop
	UnitDropCurrentAttackTargetInternal(u);
	for (Weapon& w : u.weapons) WeaponDropCurrentTarget(w);
	FinishCommand(u);
}

// CMobileCAI::ExecuteMove (also the last step of a FIGHT order)
void Sim::ExecuteMove(Unit& u) {
	if (u.isAir && !u.scriptMoveCtrl) { AirExecuteMove(u); return; }
	const Command& c = u.queue.front();
	GroundMover& m = u.mover;
	const Vec3 cmdPos = c.Pos();
	const float sqGoalDist = cmdPos.SqDistance2D(u.pos);

	// (re)target the mover unless its goal is already this order's position;
	// a goal that failed or was reached is deliberately not retried here.
	// CGroundMoveType::IsMovingTowards compares the whole goal with pos * XZVector:
	// a goal with a height (AMoveType::SetGoal(pos) when MoveCtrl lets go of a
	// unit that is at its goal) is not this position, and the order sets the goal
	// again (XP-8: a raptor patrolling from where it spawned, pve_raptors_x
	// frame 4,137)
	// MoveCtrl swaps the active mover for CScriptMoveType. Its StartMoving and
	// StopMoving do nothing, IsAtGoal is false and its goal radius is one square.
	// The queued order remains available when the game restores the normal mover.
	float goalRadius = float(SQUARE_SIZE);
	if (!u.scriptMoveCtrl) {
		const bool movingTowards = m.goalPos.Equals(cmdPos.TimesXZ()) && m.goalRadius == m.goalRadius + m.extraRadius * 0.0f;
		if (!movingTowards) StartMoving(u, cmdPos, float(SQUARE_SIZE));
		goalRadius = m.goalRadius + m.extraRadius;
	}

	if (sqGoalDist < Square(goalRadius) || (!u.scriptMoveCtrl && m.atGoal)) {
		if (!HasMoreMoveCommands(u)) StopMove(u);
		FinishCommand(u);
		return;
	}
	if (!u.scriptMoveCtrl && m.progress == MoveProgress::Failed) {
		StopMoveAndFinishCommand(u);
		return;
	}
	// bypass cancel-distance check for internal (BUGGER_OFF) move commands
	// (not for internal CMD_FIGHT's created by ExecutePatrol; these should
	// get cancelled like regular user fight-commands);
	// with more moves queued, a waypoint counts as reached from a distance
	if (sqGoalDist >= m.cancelDistanceSq || (c.IsInternalOrder() && !c.IsAttackCommand()) || !HasMoreMoveCommands(u)) return;
	FinishCommand(u);
}

// CMobileCAI::ExecutePatrol: the patrol point goes to the back of the queue
// and an internal FIGHT order to it is carried out.
void Sim::MobileCAIExecutePatrol(Unit& u) {
	const Command c = u.queue.front();
	if (c.numParams < 3) return;

	const Command temp = Command::Fight(c.params[0], c.params[1], c.params[2], uint8_t(c.options | OPT_INTERNAL));

	u.queue.push_back(c);
	u.queue.pop_front();
	u.queue.push_front(temp);

	if (listener_ != nullptr) { Command patrol; patrol.id = CMD_PATROL; listener_->AiCommandFinished(u.id, patrol); }
	MobileCAIExecuteFight(u);
}

// CMobileCAI::ExecuteFight. Without weapons nothing is ever found to attack,
// which leaves the walk along the line from where the order began
// (commandPos1) to its position (commandPos2).
void Sim::MobileCAIExecuteFight(Unit& u) {
	CommandAIState& cai = u.cai;

	// (a FIGHT order that names a unit: the attack half, mobile_attack_cai.cpp)
	if (MobileCAIFightWithWeapons(u, true)) return;

	const Command& c = u.queue.front();

	if (cai.tempOrder) {
		cai.inCommand = CMD_FIGHT;
		cai.tempOrder = false;
	}
	if (c.numParams < 3) return;

	if (c.numParams >= 6) {
		if (cai.inCommand == CMD_STOP) cai.commandPos1 = c.PosAt(3);
	} else {
		// Some hackery to make sure the line (commandPos1,commandPos2) is NOT
		// rotated (only shortened) if we reach this because the previous return
		// fight command finished by the 'if((curPos-pos).SqLength2D()<(64*64))'
		// condition, but is actually updated correctly if you click somewhere
		// outside the area close to the line (for a new command).
		cai.commandPos1 = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos);
		if ((u.pos - cai.commandPos1).SqLength2D() > (96 * 96)) {
			cai.commandPos1 = u.pos;
		}
	}

	if (cai.inCommand == CMD_STOP) {
		cai.inCommand = CMD_FIGHT;
		cai.commandPos2 = c.Pos();
		cai.lastUserGoal = cai.commandPos2;
	}

	// the search for an enemy to attack on the way (mobile_attack_cai.cpp)
	if (MobileCAIFightWithWeapons(u, false)) return;

	ExecuteMove(u);
}

// CCommandAI::PushOrUpdateReturnFight: before a FIGHT order goes off to do
// something it found, the place to come back to is put in front of it.
void Sim::PushOrUpdateReturnFight(Unit& u) {
	Command& c = u.queue.front();

	const Vec3 pos = ClosestPointOnLine(u.cai.commandPos1, u.cai.commandPos2, u.pos);
	if (c.numParams >= 6) {
		c.params[0] = pos.x; c.params[1] = pos.y; c.params[2] = pos.z;
	} else {
		// make the new fight command inherit <c>'s options
		Command c2 = Command::Fight(pos.x, pos.y, pos.z, c.options);
		c2.PushParam(c.params[0]); c2.PushParam(c.params[1]); c2.PushParam(c.params[2]);
		u.queue.push_front(c2);
	}
}

// CMobileCAI::StopSlowGuard / StartSlowGuard
void Sim::StopSlowGuard(Unit& u) {
	if (!u.cai.slowGuard) return;

	u.cai.slowGuard = false;

	// restore maxWantedSpeed to our current maxSpeed
	// (StartSlowGuard modifies maxWantedSpeed, so we
	// do not know its old value here)
	u.mover.maxWantedSpeed = u.mover.maxSpeed;
}

void Sim::StartSlowGuard(Unit& u, float speed) {
	if (u.cai.slowGuard) return;

	u.cai.slowGuard = true;

	if (speed <= 0.0f) return;
	if (u.queue.empty()) return;
	if (u.mover.maxSpeed < speed) return;

	// when guarding, temporarily adopt the maximum
	// (forward) speed of the guardee unit as our own
	// WANTED maximum
	u.mover.maxWantedSpeed = speed;
}

// CMobileCAI::SetGoal
void Sim::SetGoal(Unit& u, const Vec3& pos, float goalRadius) {
	if (u.scriptMoveCtrl) return;
	if (u.isAir) {
		if (!AirIsMovingTowards(u, pos)) AirStartMoving(u, pos, goalRadius);
		return;
	}
	// (CStaticMoveType::StartMoving does nothing)
	if (u.moveDef == nullptr) return;
	const GroundMover& m = u.mover;
	// check if owner already has a move order to this position with the same radius
	// (CGroundMoveType::IsMovingTowards)
	// (the height too, as ExecuteMove does)
	const bool sameGoal = m.goalPos.Equals(pos.TimesXZ());
	if (sameGoal && m.goalRadius == goalRadius && m.progress == MoveProgress::Active) return;

	// give new move order
	StartMoving(u, pos, goalRadius);
}

void Sim::StopMove(Unit& u) {
	if (u.scriptMoveCtrl) return;
	if (u.isAir) { AirStopMoving(u); return; }
	if (u.moveDef != nullptr) StopMoving(u);
}

void Sim::StopMoveAndFinishCommand(Unit& u) {
	StopMove(u);
	FinishCommand(u);
}

// CMobileCAI::BuggerOff (CBuilderCAI::BuggerOff for static builders: ignored)
void Sim::BuggerOff(Unit& u, const Vec3& pos, float radius) {
	// CAirCAI::BuggerOff
	if (HasAirCAI(u) && !u.scriptMoveCtrl) { StrafeAirTakeoff(u); return; }
	if (u.moveDef == nullptr) return;
	CommandAIState& cai = u.cai;

	if (radius < 0.0f) {
		cai.lastBuggerOffTime = frame_ - BUGGER_OFF_TTL;
		return;
	}

	if (!cai.buggerOffPos.Equals(pos)) {
		cai.buggerOffAttempts = 0;
	}

	cai.lastBuggerOffTime = frame_;

	cai.buggerOffPos = pos;
	cai.buggerOffRadius = radius;
}

// CMobileCAI::NonMoving: a unit that was told to get out of the way and has
// nothing else to do gives itself a move out of the area.
void Sim::NonMoving(Unit& u) {
	if (u.moveDef == nullptr) return;
	CommandAIState& cai = u.cai;

	if (cai.lastBuggerOffTime <= (frame_ - BUGGER_OFF_TTL)) return;

	if ((u.pos - cai.buggerOffPos).SqLength2D() >= Square(cai.buggerOffRadius + u.radius * 1.4f)) return;

	Vec3 buggerPos(-1.0f, -1.0f, -1.0f);
	Vec3 buggerVec;
	Vec3 buggerDirection;

	// increase the target distance if continuing to fail to clear
	const float targetDistance = cai.buggerOffRadius + u.radius * (1.0f + 0.4f * float(cai.buggerOffAttempts));

	const auto IsInMap = [&](const Vec3& p) {
		return ((p.x >= 0.0f && p.x <= map_.MaxX() + 1.0f) && (p.z >= 0.0f && p.z <= map_.MaxZ() + 1.0f));
	};
	// MoveDef::TestMoveSquare: terrain, structures and features under the footprint
	const auto TestSquare = [&](const Vec3& p, const Vec3& dir) {
		if (!TestMoveSquare(u, p, dir, true, true, false)) return false;
		const int xmid = ToSquare(p.x / float(SQUARE_SIZE)), zmid = ToSquare(p.z / float(SQUARE_SIZE));
		for (int z = zmid - u.moveDef->zsizeh; z <= zmid + u.moveDef->zsizeh; ++z) {
			for (int x = xmid - u.moveDef->xsizeh; x <= xmid + u.moveDef->xsizeh; ++x) {
				if (path_.FeatureBlocks(*u.moveDef, x, z)) return false;
			}
		}
		return true;
	};

	if (cai.buggerOffAttempts < 4) {
		// head in the opposite direction of the center. since the buggeroff is a circle,
		// this is the shortest distance out.
		buggerVec = cai.buggerOffPos - u.pos;
		buggerDirection = buggerVec;
		buggerDirection = -(buggerDirection.Normalized2D());
		if (buggerDirection.Equals(buggerVec)) {
			// unit was directly on top of buggerOffPos, so zero length direction
			buggerDirection = Vec3(1.0f, 0.0f, 0.0f);
		}
		// if closest position isn't acceptable, then search rotations for better positions
		constexpr Vec3 rotation45deg{0.7071067811865475f, 0.0f, 0.7071067811865475f};
		for (int i = 0; i < 10; i++) {
			buggerPos = cai.buggerOffPos + buggerDirection * targetDistance;

			if (TestSquare(buggerPos, buggerVec) && IsInMap(buggerPos)) {
				break;
			}
			if (i == 0) {
				// everything is on a grid anyways, just search 45 degree rotations from nearest axis
				// (float3::snapToAxis)
				const float nx = Fabs(buggerDirection.x), ny = Fabs(buggerDirection.y), nz = Fabs(buggerDirection.z);
				if (nx > ny && nx > nz) {
					buggerDirection = Vec3(SignPM(buggerDirection.x), 0.0f, 0.0f);
				} else if (ny > nx && ny > nz) {
					buggerDirection = Vec3(0.0f, SignPM(buggerDirection.y), 0.0f);
				} else {
					buggerDirection = Vec3(0.0f, 0.0f, SignPM(buggerDirection.z));
				}
			} else {
				// float3::rotate2D
				const float nx = buggerDirection.x * rotation45deg.x - buggerDirection.z * rotation45deg.z;
				const float nz = buggerDirection.x * rotation45deg.z + buggerDirection.z * rotation45deg.x;
				buggerDirection = Vec3(nx, buggerDirection.y, nz);
			}
		}
	} else {
		// previous bugger off attempts failed, just try random locations
		for (int i = 0; i < 16 && !IsInMap(buggerPos); i++) {
			// gsRNG.NextVector2D(): three draws per try, the middle one unused
			buggerVec = rng_.NextVector2D();
			buggerPos = cai.buggerOffPos + buggerVec.Normalized() * (cai.buggerOffRadius + u.radius * 2.0f);
		}
	}

	Command c = Command::Move(buggerPos.x, buggerPos.y, buggerPos.z, OPT_INTERNAL);
	c.timeOut = frame_ + BUGGER_OFF_TTL;
	u.queue.push_front(c);

	cai.buggerOffAttempts++;
}

// ---- CBuilderCaches -----------------------------------------------------------

// Checks if a unit is being reclaimed by a friendly con: a builder that got
// as far as its reclaim target and still has that order in front. Builders
// that no longer do are dropped from the list on the way, as in Recoil.
bool Sim::IsUnitBeingReclaimed(const Unit& unit, const Unit* friendUnit) {
	bool retval = false;

	std::vector<int> removees;

	for (const int id : reclaimers_) {
		const Unit* r = GetUnit(id);
		if (r == nullptr || r->queue.empty()) {
			removees.push_back(id);
			continue;
		}
		const Command& c = r->queue.front();
		if (c.id != CMD_RECLAIM || (c.numParams != 1 && c.numParams != 5)) {
			removees.push_back(id);
			continue;
		}
		const int cmdUnitId = ToInt(c.params[0]);
		if (cmdUnitId == unit.id && (friendUnit == nullptr || friendUnit->allyTeam == r->allyTeam)) {
			retval = true;
			break;
		}
	}

	for (const int removee : removees) reclaimers_.erase(removee);

	return retval;
}

// ---- CBuilderCAI --------------------------------------------------------------

float Sim::f3SqDist(const Unit& u, const Vec3& a, const Vec3& b) const {
	const Vec3 d = a - b;
	return u.builder.range3D ? d.SqLength() : d.SqLength2D();
}

bool Sim::IsInBuildRange(const Unit& u, const Vec3& objPos, float objRadius) const {
	const float immDistSqr = f3SqDist(u, u.pos, objPos);
	const float buildDist = GetBuildRange(u, objRadius);

	return (immDistSqr <= (buildDist * buildDist));
}

bool Sim::MoveInBuildRange(Unit& u, const Vec3& objPos, float objRadius, bool checkMoveTypeForFailed) {
	// a static builder's mover never moves and never fails
	if (!u.IsMobile()) return IsInBuildRange(u, objPos, objRadius);

	if (!IsInBuildRange(u, objPos, objRadius)) {
		// (the fail-check is ignored for an aircraft: its mover is unreliable about it)
		const bool checkFailed = checkMoveTypeForFailed && !u.isAir;
		// check if the AMoveType::Failed belongs to the same goal position
		const bool haveFailed = (u.mover.progress == MoveProgress::Failed && f3SqDist(u, u.mover.goalPos, objPos) > 1.0f);

		if (checkFailed && haveFailed) {
			// don't call SetGoal() it would reset moveType->progressState
			// and so later code couldn't check if the move command failed
			return false;
		}

		// too far away, start a move command
		SetGoal(u, objPos, GetBuildRange(u, objRadius) * 0.9f);
		return false;
	}

	// StopMoveAndKeepPointing (pointing only matters for armed units)
	StopMove(u);
	if (u.isAir) AirKeepPointingTo(u, objPos, std::max(GetBuildRange(u, objRadius) * 0.9f, 10.0f), false);

	return true;
}

bool Sim::IsBuildPosBlocked(Unit& owner, const BuildInfo& bi, int* nanoFrame) {
	int featureId = -1;
	const BuildSquareStatus status = TestUnitBuildSquare(bi, featureId, owner.allyTeam);

	// open area, reclaimable feature or movable unit
	if (status != BUILDSQUARE_BLOCKED) return false;

	const Unit* u = nullptr;

	int minsX, minsZ;
	GetMapPosStatic(bi.pos, bi.GetXSize(), bi.GetZSize(), minsX, minsZ);
	const int maxsX = minsX + bi.GetXSize(), maxsZ = minsZ + bi.GetZSize();
	for (int z = minsZ; z < maxsZ; ++z) {
		for (int x = minsX; x < maxsX; ++x) {
			const int s = GroundBlockedObject(x, z, -1, nullptr);

			if (s < 0) continue;

			// just ourselves, does not count
			if (s == owner.id) continue;

			if (s >= RECOIL_MAX_UNITS) { u = nullptr; continue; }
			u = &units_[size_t(s)];

			// figure out if object is soft- or hard-blocking
			if (u->beingBuilt) {
				// we can't or don't want assist finishing the nanoframe
				// if a mobile unit blocks the position, wait until it is
				// finished & moved
				if (!CanAssistUnit(owner, *u, bi.def)) continue;

				// unfinished nanoframe, assist it
				if (nanoFrame != nullptr && owner.allyTeam == u->allyTeam) *nanoFrame = u->id;

				return false; //be greedy here
			}
		}
	}

	// if a *unit* object is not present, then either
	// there is a feature or the terrain is unsuitable
	// (in the former case feature must be reclaimable)
	if (u == nullptr) {
		const Feature* feature = GetFeature(featureId);
		return (feature == nullptr || !feature->def->reclaimable);
	}

	// unit blocks the pos, can it move away?
	return (u->immobile);
}

// CBuilderCAI::OutOfImmobileRange: a builder that cannot move drops an order
// it gave itself for something that is (no longer) in reach.
bool Sim::OutOfImmobileRange(const Unit& u, const Command& cmd) const {
	// builder can move
	if (u.def->canMove || u.IsMobile()) return false;

	// not an internal object-targeted command
	if (!cmd.IsInternalOrder() || (cmd.numParams != 1)) return false;

	const int objID = ToInt(cmd.params[0]);
	Vec3 objPos;
	float objRadius;

	if (const Unit* obj = GetUnit(objID)) {
		objPos = obj->pos;
		objRadius = obj->buildeeRadius;
	} else if (const Feature* f = GetFeature(objID - RECOIL_MAX_UNITS)) {
		// features don't move, but maybe the unit was transported?
		objPos = f->pos;
		objRadius = f->radius;
	} else {
		return false;
	}

	switch (cmd.id) {
		case CMD_REPAIR:
		case CMD_RECLAIM:
		case CMD_RESURRECT:
		case CMD_CAPTURE: {
			if (!IsInBuildRange(u, objPos, objRadius)) return true;
		} break;
	}

	return false;
}

void Sim::BuilderCAISlowUpdate(Unit& u) {
	if (u.queue.empty()) {
		MobileCAISlowUpdate(u);
		return;
	}

	if (u.beingBuilt || u.stunned) return;

	if (OutOfImmobileRange(u, u.queue.front())) {
		FinishCommand(u);
		return;
	}

	const int id = u.queue.front().id;

	switch (id) {
		case CMD_STOP:    { BuilderCAIExecuteStop(u);   return; }
		case CMD_REPAIR:  { ExecuteRepair(u);           return; }
		case CMD_GUARD:   { ExecuteGuard(u);            return; }
		case CMD_RECLAIM: { ExecuteReclaim(u);          return; }
		case CMD_RESURRECT: { ExecuteResurrect(u);      return; }
		case CMD_CAPTURE: { ExecuteCapture(u);          return; }
		case CMD_RESTORE: { ExecuteRestore(u);          return; }
		case CMD_PATROL:  { BuilderCAIExecutePatrol(u); return; }
		case CMD_FIGHT:   { BuilderCAIExecuteFight(u);  return; }
		default: {
			if (id < 0) {
				ExecuteBuildCmd(u);
			} else {
				MobileCAISlowUpdate(u);
			}

			return;
		}
	}
}

void Sim::ReclaimFeature(Unit& u, int featureId) {
	const Feature* f = GetFeature(featureId);
	if (f == nullptr || !u.def->canReclaim || !f->def->reclaimable) {
		// FIXME user shouldn't be able to queue buildings on top of features
		// in the first place (in this case).
		StopMoveAndFinishCommand(u);
	} else {
		u.queue.push_front(Command::ReclaimFeature(f->id));
		// this assumes that the reclaim command can never return directly
		// without having reclaimed the target
		BuilderCAISlowUpdate(u);
	}
}

void Sim::BuilderCAIExecuteStop(Unit& u) {
	u.cai.building = false;
	StopBuild(u);
	ExecuteStop(u);
}

void Sim::ExecuteBuildCmd(Unit& u) {
	CommandAIState& cai = u.cai;
	BuilderState& ownerBuilder = u.builder;
	const Command c = u.queue.front();

	if (std::find(u.def->buildOptions.begin(), u.def->buildOptions.end(), -c.id) == u.def->buildOptions.end()) return;

	if (cai.inCommand == CMD_STOP) {
		BuildInfo bi;

		// note:
		//   need at least 3 parameters or BuildInfo will fail to parse
		if (!ParseBuildInfo(c, bi) || bi.def == nullptr) {
			StopMoveAndFinishCommand(u);
			return;
		}

		// snap build-position to multiples of SQUARE_SIZE
		bi.pos.x = BuildFloor(c.params[0] / float(SQUARE_SIZE)) * float(SQUARE_SIZE);
		bi.pos.z = BuildFloor(c.params[2] / float(SQUARE_SIZE)) * float(SQUARE_SIZE);

		int f = -1;
		TestUnitBuildSquare(bi, f, u.allyTeam);

		if (f >= 0) {
			ReclaimFeature(u, f);
			return;
		}

		// <build> is never parsed (except in PostLoad) so just copy it
		// (UPSTREAM-SYNC 05c054cbe, 2026.09.03: snapped to the position the build will use)
		const bool earlyBlockCheck = EngineAtLeast(kEngine2026_09_03);
		if (earlyBlockCheck) bi.pos = Pos2BuildPos(bi);
		cai.buildDefId = bi.def->id;
		cai.buildPos = bi.pos;
		cai.buildFacing = bi.buildFacing;
		cai.inCommand = c.id;

		// (UPSTREAM-SYNC daddb4836, 2026.09.03) one-time early check: if repeating the order (or
		// first run), skip immediately if now blocked
		if (earlyBlockCheck && IsBuildPosBlocked(u, bi, nullptr)) {
			StopMoveAndFinishCommand(u);
			return;
		}
	}

	// guard against dangling non-build commands
	if (cai.inCommand >= CMD_STOP) return;

	BuildInfo build = CurrentBuild(u);
	if (build.def == nullptr) { StopMoveAndFinishCommand(u); return; }

	float objRadius = build.def->buildeeBuildRadius;
	if (objRadius < 0.f) objRadius = std::max(0.f, build.def->radius);

	if (cai.building) {
		// keep moving until 3D distance to buildPos is LEQ our buildDistance
		MoveInBuildRange(u, build.pos, objRadius);

		if (ownerBuilder.curBuild == -1 && !ownerBuilder.terraforming) {
			cai.building = false;
			StopMoveAndFinishCommand(u);
		}

		return;
	}

	// keep moving until 3D distance to buildPos is LEQ our buildDistance
	build.pos = Pos2BuildPos(build);
	cai.buildPos = build.pos;
	if (MoveInBuildRange(u, build.pos, objRadius, true)) {
		if (IsBuildPosBlocked(u, build, nullptr)) {
			StopMoveAndFinishCommand(u);
			return;
		}

		// eventHandler.AllowUnitCreation
		if (callins_.allowUnitCreation) {
			bool drop = true;
			if (!callins_.allowUnitCreation(build.def->id, u.id, drop)) {
				if (drop) StopMoveAndFinishCommand(u);
				return;
			}
		}

		// a team at its unit limit waits with the order in front
		if (TeamAtUnitLimit(u.team)) return;

		int f = -1;

		bool inWaitStance = false;
		bool limitReached = false;

		const bool started = StartBuild(u, build, f, inWaitStance, limitReached);
		cai.buildPos = build.pos;
		if (started || (++cai.buildRetries > 30)) {
			cai.building = true;
			return;
		}

		// we can't reliably check if the unit-limit has been reached until
		// the builder has reached the construction site
		if (limitReached) {
			// CancelRestrictedUnit
			StopMoveAndFinishCommand(u);
			StopMove(u);
			return;
		}

		if (f >= 0) {
			cai.inCommand = CMD_STOP;
			ReclaimFeature(u, f);
			return;
		}

		if (!inWaitStance) {
			const float xhalf = float(((build.buildFacing & 1) == 0) ? build.def->xsize : build.def->zsize) * 0.5f * float(SQUARE_SIZE);
			const float zhalf = float(((build.buildFacing & 1) == 1) ? build.def->xsize : build.def->zsize) * 0.5f * float(SQUARE_SIZE);

			const Vec3 mins{build.pos.x - xhalf, build.pos.y, build.pos.z - zhalf};
			const Vec3 maxs{build.pos.x + xhalf, build.pos.y, build.pos.z + zhalf};

			BuggerOffRectangle(mins, maxs, true, u.team, -1);

			NonMoving(u);
			return;
		}

		return;
	}

	if (u.IsMobile() && u.mover.progress == MoveProgress::Failed) {
		if (++cai.buildRetries > 5) {
			StopMoveAndFinishCommand(u);
			return;
		}
	}

	// we are on the way to the buildpos, meanwhile it can happen
	// that another builder already finished our buildcmd or blocked
	// the buildpos with another building (skip our buildcmd then)
	if ((++cai.randomCounter % 5) == 0) {
		if (IsBuildPosBlocked(u, build, nullptr)) {
			StopMoveAndFinishCommand(u);
			return;
		}
	}
}

// CBuilderCAI::TargetInterceptable
bool Sim::TargetInterceptable(const Unit& u, const Unit& unit, float targetSpeed) const {
	// if the target is moving away at a higher speed than we can manage, there is little point in chasing it
	const float maxSpeed = u.mover.maxSpeed;
	if (targetSpeed <= maxSpeed) return true;
	const Vec3 unitToPos = unit.pos - u.pos;
	return ((unitToPos.x * unit.speed.x + unitToPos.z * unit.speed.z) <= unitToPos.Length2D() * maxSpeed);
}

// CBuilder::CanRepairUnit
bool Sim::CanRepairUnit(const Unit& builder, const Unit& u) const {
	if (!builder.def->canRepair) return false;
	if (u.beingBuilt) return false;
	if (u.health >= u.maxHealth) return false;

	return (u.def->repairable);
}

void Sim::ExecuteRepair(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();
	// not all builders are repair-capable by default
	if (!u.def->canRepair) return;

	if (c.numParams == 1 || c.numParams == 5) {
		// repair unit
		Unit* unit = Find(ToInt(c.params[0]));

		if (unit == nullptr) {
			StopMoveAndFinishCommand(u);
			return;
		}

		if (cai.tempOrder && u.moveState <= MOVESTATE_MANEUVER) {
			// limit how far away we go when not roaming
			if (LinePointDist(cai.commandPos1, cai.commandPos2, unit->pos) > std::max(500.0f, GetBuildRange(u, unit->buildeeRadius))) {
				StopMoveAndFinishCommand(u);
				return;
			}
		}

		if (c.numParams == 5) {
			const Vec3 pos = c.PosAt(1);
			const float radius = c.params[4] + 100.0f; // do not walk too far outside repair area

			if ((pos - unit->pos).SqLength2D() > radius * radius ||
				(unit->moving && ((c.IsInternalOrder() && !TargetInterceptable(u, *unit, unit->speed.Length2D())) || u.builder.curBuild == unit->id)
				&& !IsInBuildRange(u, unit->pos, unit->buildeeRadius))) {
				StopMoveAndFinishCommand(u);
				return;
			}
		}

		// do not consider units under construction irreparable
		// even if they can be repaired
		bool canRepairUnit = true;
		canRepairUnit &= ((unit->beingBuilt) || (unit->def->repairable && (unit->health < unit->maxHealth)));
		canRepairUnit &= ((unit != &u) || u.def->canSelfRepair);
		canRepairUnit &= ((unit->soloBuilder == -1) || (unit->soloBuilder == u.id));
		canRepairUnit &= (!c.IsInternalOrder() || (c.options & OPT_CONTROL) || !IsUnitBeingReclaimed(*unit, &u));
		canRepairUnit &= (UpdateTargetLostTimer(u, unit->id) != 0);

		if (canRepairUnit) {
			if (MoveInBuildRange(u, unit->pos, unit->buildeeRadius)) SetRepairTarget(u, *unit);
		} else {
			StopMoveAndFinishCommand(u);
		}
	} else if (c.numParams == 4) {
		// area repair
		const Vec3 pos = c.Pos();
		const float radius = c.params[3];

		StopBuild(u);
		if (FindRepairTargetAndRepair(u, pos, radius, c.options, false, (c.options & OPT_META) != 0)) {
			cai.inCommand = CMD_STOP;
			BuilderCAISlowUpdate(u);
			return;
		}

		if (!(c.options & OPT_ALT)) StopMoveAndFinishCommand(u);
	} else {
		StopMoveAndFinishCommand(u);
	}
}

// CBuilderCAI::ReclaimObject
bool Sim::ReclaimObject(Unit& u, const Vec3& objPos, float objRadius, int unitId, int featureId) {
	if (MoveInBuildRange(u, objPos, objRadius)) {
		if (unitId >= 0) {
			if (Unit* target = Find(unitId)) SetReclaimTargetUnit(u, *target);
		} else {
			if (Feature* target = FindFeature(featureId)) SetReclaimTargetFeature(u, *target);
		}
		return true;
	}

	return (!u.IsMobile() || u.mover.progress != MoveProgress::Failed);
}

void Sim::ExecuteReclaim(Unit& u) {
	CommandAIState& cai = u.cai;
	const Command c = u.queue.front();
	// not all builders are reclaim-capable by default
	if (!u.def->canReclaim) return;

	if (c.numParams == 1 || c.numParams == 5) {
		const int signedId = ToInt(c.params[0]);

		if (signedId < 0) return;

		const int uid = signedId;

		const bool checkForBetterTarget = ((++cai.randomCounter % 5) == 0);
		if (checkForBetterTarget && c.IsInternalOrder() && (c.numParams >= 5)) {
			// regular check if there is a closer reclaim target
			bool haveObj = false;
			Vec3 objPos;

			if (uid >= RECOIL_MAX_UNITS) {
				if (const Feature* obj = GetFeature(uid - RECOIL_MAX_UNITS)) { haveObj = true; objPos = obj->pos; }
			} else {
				if (const Unit* obj = GetUnit(uid)) { haveObj = true; objPos = obj->pos; }
			}

			if (haveObj) {
				const Vec3 pos = c.PosAt(1);
				const float radius = c.params[4];
				const float curdist = pos.SqDistance2D(objPos);

				const bool recUnits = !!(c.options & OPT_META);
				const bool recEnemyOnly = (c.options & OPT_META) && (c.options & OPT_CONTROL);
				const bool recSpecial = !!(c.options & OPT_CONTROL);

				unsigned recopt = REC_NORESCHECK;
				if (recUnits)     recopt |= REC_UNITS;
				if (recEnemyOnly) recopt |= REC_ENEMYONLY;
				if (recSpecial)   recopt |= REC_SPECIAL;

				const int rid = FindReclaimTarget(u, pos, radius, c.options, recopt, curdist);
				if ((rid > 0) && (rid != uid)) {
					StopMoveAndFinishCommand(u);
					reclaimers_.erase(u.id);
					featureReclaimers_.erase(u.id);
					return;
				}
			}
		}

		if (uid >= RECOIL_MAX_UNITS) { // reclaim feature
			const Feature* feature = GetFeature(uid - RECOIL_MAX_UNITS);

			if (feature != nullptr) {
				if ((c.IsInternalOrder() && !(c.options & OPT_CONTROL) && IsFeatureBeingResurrected(feature->id, &u)) || !ReclaimObject(u, feature->pos, feature->radius, -1, feature->id)) {
					StopMoveAndFinishCommand(u);
					featureReclaimers_.erase(u.id);
				} else {
					featureReclaimers_.insert(u.id);
				}
			} else {
				StopMoveAndFinishCommand(u);
				featureReclaimers_.erase(u.id);
			}

			reclaimers_.erase(u.id);
		} else { // reclaim unit
			Unit* unit = Find(uid);

			if (unit != nullptr && c.numParams == 5) {
				const Vec3 pos = c.PosAt(1);
				const float radius = c.params[4] + 100.0f; // do not walk too far outside reclaim area

				const bool outOfReclaimRange =
					(pos.SqDistance2D(unit->pos) > radius * radius) ||
					(u.builder.reclaimingUnit && u.builder.curReclaimUnit == unit->id && unit->moving && !IsInBuildRange(u, unit->pos, unit->buildeeRadius));
				const bool busyAlliedBuilder =
					unit->def->isBuilder &&
					!unit->queue.empty() &&
					(u.allyTeam == unit->allyTeam);

				if (outOfReclaimRange || busyAlliedBuilder) {
					StopMoveAndFinishCommand(u);
					reclaimers_.erase(u.id);
					featureReclaimers_.erase(u.id);
					return;
				}
			}

			if (unit != nullptr && unit != &u && unit->def->reclaimable && UpdateTargetLostTimer(u, unit->id) && AllowedReclaim(*unit, u)) {
				if (!ReclaimObject(u, unit->pos, unit->buildeeRadius, unit->id, -1)) {
					StopMoveAndFinishCommand(u);
				} else {
					reclaimers_.insert(u.id);
				}
			} else {
				reclaimers_.erase(u.id);
				StopMoveAndFinishCommand(u);
			}

			featureReclaimers_.erase(u.id);
		}
	} else if (c.numParams == 4) {
		// area reclaim
		const Vec3 pos = c.Pos();
		const float radius = c.params[3];
		const bool recUnits = !!(c.options & OPT_META);
		const bool recEnemyOnly = (c.options & OPT_META) && (c.options & OPT_CONTROL);
		const bool recSpecial = !!(c.options & OPT_CONTROL);

		reclaimers_.erase(u.id);
		featureReclaimers_.erase(u.id);
		StopBuild(u);

		unsigned recopt = REC_NORESCHECK;
		if (recUnits)     recopt |= REC_UNITS;
		if (recEnemyOnly) recopt |= REC_ENEMYONLY;
		if (recSpecial)   recopt |= REC_SPECIAL;

		if (FindReclaimTargetAndReclaim(u, pos, radius, c.options, recopt)) {
			cai.inCommand = CMD_STOP;
			BuilderCAISlowUpdate(u);
			return;
		}

		if (!(c.options & OPT_ALT)) StopMoveAndFinishCommand(u);
	} else {
		// wrong number of parameters
		reclaimers_.erase(u.id);
		featureReclaimers_.erase(u.id);
		StopMoveAndFinishCommand(u);
	}
}

// CBuilderCAI::ExecuteGuard
void Sim::ExecuteGuard(Unit& u) {
	const Command c = u.queue.front();
	if (!u.def->canGuard) return;

	Unit* guardee = Find(ToInt(c.params[0]));

	if (guardee == nullptr) {
		StopMoveAndFinishCommand(u);
		return;
	}
	if (guardee == &u) {
		StopMoveAndFinishCommand(u);
		return;
	}
	if (UpdateTargetLostTimer(u, guardee->id) == 0) {
		StopMoveAndFinishCommand(u);
		return;
	}

	// (a CBuilder: a builder that is not a factory, nano turrets included)
	if (IsBuilderCAI(*guardee)) {
		BuilderState& b = guardee->builder;
		if (b.terraforming) {
			if (MoveInBuildRange(u, b.terraformCenter, b.terraformRadius * 0.7f)) {
				// CBuilder::HelpTerraform
				if (u.builder.helpTerraform != guardee->id) {
					StopBuild(u, false);
					u.builder.helpTerraform = guardee->id;
					ScriptStartBuilding(u, b.terraformCenter, false);
				}
			} else {
				StopSlowGuard(u);
			}
			return;
		} else if ((b.curReclaimUnit >= 0 || b.curReclaimFeature >= 0) && u.def->canReclaim) {
			StopSlowGuard(u);
			bool ok = false;
			if (b.reclaimingUnit) {
				if (const Unit* t = GetUnit(b.curReclaimUnit)) ok = ReclaimObject(u, t->pos, t->buildeeRadius, t->id, -1);
			} else {
				if (const Feature* t = GetFeature(b.curReclaimFeature)) ok = ReclaimObject(u, t->pos, t->radius, -1, t->id);
			}
			if (!ok) StopMove(u);
			return;
		} else {
			StopBuild(u);
		}

		const Unit* curBuild = GetUnit(b.curBuild);
		const bool pushRepairCommand =
			(  curBuild != nullptr) &&
			(  curBuild->soloBuilder == -1 || curBuild->soloBuilder == u.id) &&
			(( curBuild->beingBuilt && u.def->canAssist) ||
			( !curBuild->beingBuilt && u.def->canRepair));

		if (pushRepairCommand) {
			StopSlowGuard(u);

			// Internal repairs must not be copied into a repeating queue.
			u.queue.push_front(Command::Repair(curBuild->id, uint8_t(c.options | (EngineAtLeast(kBuilderQueueRules) ? OPT_INTERNAL : 0))));
			u.cai.inCommand = CMD_STOP;
			BuilderCAISlowUpdate(u);
			return;
		}
	}

	if (guardee->def->isFactory) {
		const Unit* curBuild = GetUnit(guardee->factory.curBuild);
		const bool pushRepairCommand =
			(  curBuild != nullptr) &&
			(  curBuild->soloBuilder == -1 || curBuild->soloBuilder == u.id) &&
			(( curBuild->beingBuilt && u.def->canAssist) ||
			 (!curBuild->beingBuilt && u.def->canRepair));

		if (pushRepairCommand) {
			StopSlowGuard(u);

			u.queue.push_front(Command::Repair(curBuild->id, uint8_t(c.options | (EngineAtLeast(kBuilderQueueRules) ? OPT_INTERNAL : 0))));
			u.cai.inCommand = CMD_STOP;
			// SlowUpdate();
			return;
		}
	}

	if (!(c.options & OPT_CONTROL) && IsUnitBeingReclaimed(*guardee, &u)) return;

	const Vec3 pos    = guardee->pos;
	const float radius = (guardee->immobile) ? guardee->buildeeRadius : guardee->buildeeRadius * 0.8f; // in case of mobile units reduce radius a bit

	if (MoveInBuildRange(u, pos, radius)) {
		StartSlowGuard(u, guardee->mover.maxSpeed);

		const bool pushRepairCommand =
			(  guardee->health < guardee->maxHealth) &&
			(  guardee->soloBuilder == -1 || guardee->soloBuilder == u.id) &&
			(( guardee->beingBuilt && u.def->canAssist) ||
			 (!guardee->beingBuilt && u.def->canRepair));

		if (pushRepairCommand) {
			StopSlowGuard(u);

			u.queue.push_front(Command::Repair(guardee->id, c.options));
			u.cai.inCommand = CMD_STOP;
			return;
		}

		NonMoving(u);
	} else {
		StopSlowGuard(u);
	}
}

// CBuilderCAI::ExecutePatrol: the patrol point goes to the back of the queue
// and an internal FIGHT order to it is carried out.
void Sim::BuilderCAIExecutePatrol(Unit& u) {
	const Command c = u.queue.front();
	if (!u.def->canPatrol) return;

	if (c.numParams < 3) return;

	const Command temp = Command::Fight(c.params[0], c.params[1], c.params[2], uint8_t(c.options | OPT_INTERNAL));

	u.queue.push_back(c);
	u.queue.pop_front();
	u.queue.push_front(temp);
	if (listener_ != nullptr) { Command patrol; patrol.id = CMD_PATROL; listener_->AiCommandFinished(u.id, patrol); }
	BuilderCAISlowUpdate(u);
}

// CBuilderCAI::ExecuteFight: on the way to the order's position the builder
// looks, from the nearest point of its line, for something to repair or
// help build and then for something to reclaim; what it finds goes in front
// of the queue as an internal order, with a return point behind it.
// OPT_META: also reclaim enemy units; OPT_META | OPT_CONTROL: only that;
// OPT_ALT: resurrect mode (only finished units are repaired, wrecks are not
// reclaimed).
void Sim::BuilderCAIExecuteFight(Unit& u) {
	CommandAIState& cai = u.cai;

	if (cai.tempOrder) {
		cai.tempOrder = false;
		cai.inCommand = CMD_FIGHT;
	}
	if (u.queue.front().numParams < 3) return;

	if (u.queue.front().numParams >= 6) {
		if (cai.inCommand == CMD_STOP) cai.commandPos1 = u.queue.front().PosAt(3);
	} else {
		// Some hackery to make sure the line (commandPos1,commandPos2) is NOT
		// rotated (only shortened) if we reach this because the previous return
		// fight command finished by the 'if((curPos-pos).SqLength2D()<(64*64)){'
		// condition, but is actually updated correctly if you click somewhere
		// outside the area close to the line (for a new command).
		cai.commandPos1 = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos);
		if (f3SqDist(u, u.pos, cai.commandPos1) > Square(96.0f)) cai.commandPos1 = u.pos;
	}

	Vec3 pos = u.queue.front().Pos();
	if (cai.inCommand == CMD_STOP) {
		cai.inCommand = CMD_FIGHT;
		cai.commandPos2 = pos;
	}

	const Vec3 curPosOnLine = ClosestPointOnLine(cai.commandPos1, cai.commandPos2, u.pos);

	if (u.queue.front().numParams >= 6) pos = curPosOnLine;

	// (float3 operator!=: all three components; the mover's goal is flat)
	if (u.IsMobile() && !pos.Equals(u.mover.goalPos)) SetGoal(u, pos, float(SQUARE_SIZE));

	const UnitDef& ownerDef = *u.def;
	const uint8_t opts = u.queue.front().options;

	const bool resurrectMode = !!(opts & OPT_ALT);
	const bool reclaimEnemyMode = !!(opts & OPT_META);
	const bool reclaimEnemyOnlyMode = (opts & OPT_CONTROL) && (opts & OPT_META);

	unsigned recopt = 0;
	if (resurrectMode       ) recopt |= REC_NONREZ;
	if (reclaimEnemyMode    ) recopt |= REC_ENEMY;
	if (reclaimEnemyOnlyMode) recopt |= REC_ENEMYONLY;

	const float searchRadius = (u.immobile ? 0.0f : (300.0f * float(u.moveState))) + u.builder.buildDistance;

	// Priority 1: Repair
	if (!reclaimEnemyOnlyMode && (ownerDef.canRepair || ownerDef.canAssist) && FindRepairTargetAndRepair(u, curPosOnLine, searchRadius, opts, true, resurrectMode)) {
		cai.tempOrder = true;
		cai.inCommand = CMD_STOP;

		if (cai.lastPC1 != frame_) {  //avoid infinite loops
			cai.lastPC1 = frame_;
			BuilderCAISlowUpdate(u);
		}

		return;
	}

	// Priority 2: Resurrect (optional)
	if (!reclaimEnemyOnlyMode && resurrectMode && ownerDef.canResurrect && FindResurrectableFeatureAndResurrect(u, curPosOnLine, searchRadius, opts, false)) {
		cai.tempOrder = true;
		cai.inCommand = CMD_STOP;

		if (cai.lastPC2 != frame_) {  //avoid infinite loops
			cai.lastPC2 = frame_;
			BuilderCAISlowUpdate(u);
		}

		return;
	}

	// Priority 3: Reclaim / reclaim non resurrectable (optional) / reclaim enemy units (optional)
	if (ownerDef.canReclaim && FindReclaimTargetAndReclaim(u, curPosOnLine, searchRadius, opts, recopt)) {
		cai.tempOrder = true;
		cai.inCommand = CMD_STOP;

		if (cai.lastPC3 != frame_) {  //avoid infinite loops
			cai.lastPC3 = frame_;
			BuilderCAISlowUpdate(u);
		}

		return;
	}

	if (f3SqDist(u, u.pos, pos) < Square(64.0f)) {
		StopMoveAndFinishCommand(u);
		return;
	}

	if (!u.IsMobile()) return;
	if (u.ws.curTarget.type != WeaponTarget::None && u.mover.progress != MoveProgress::Done) {
		StopMove(u);
	} else {
		SetGoal(u, u.mover.goalPos, float(SQUARE_SIZE));
	}
}

// CBuilderCAI::FindReclaimTarget: a unit id, a feature id + RECOIL_MAX_UNITS,
// or -1.
int Sim::FindReclaimTarget(Unit& u, const Vec3& pos, float radius, uint8_t cmdopt, unsigned recoptions, float bestStartDist) {
	(void)cmdopt;
	const bool noResCheck   = recoptions & REC_NORESCHECK;
	const bool recUnits     = recoptions & REC_UNITS;
	const bool recNonRez    = recoptions & REC_NONREZ;
	const bool recEnemy     = recoptions & REC_ENEMY;
	const bool recEnemyOnly = recoptions & REC_ENEMYONLY;
	const bool recSpecial   = recoptions & REC_SPECIAL;

	bool haveBest = false;
	float bestDist = bestStartDist;
	bool stationary = false;
	int rid = -1;

	if (recUnits || recEnemy || recEnemyOnly) {
		std::vector<int> found;
		QuadUnitsExact(pos, radius, found);

		for (const int id : found) {
			const Unit& t = units_[size_t(id)];
			if (&t == &u) continue;
			if (!t.def->reclaimable) continue;
			if (!((!recEnemy && !recEnemyOnly) || (u.allyTeam != t.allyTeam))) continue;
			// (all four bits while line of sight is off: Sim::UnitLosStatus)
			if (!(UnitLosStatus(t, u.allyTeam) & (LOS_INRADAR | LOS_INLOS))) continue;

			// reclaim stationary targets first
			if (t.moving && stationary) continue;

			// do not reclaim friendly builders that are busy
			if (t.def->isBuilder && (u.allyTeam == t.allyTeam) && !t.queue.empty()) continue;

			const float dist = f3SqDist(u, t.pos, u.pos);
			if (dist < bestDist || (!stationary && !t.moving)) {
				if (u.immobile && !IsInBuildRange(u, t.pos, t.buildeeRadius)) continue;

				if (!stationary && !t.moving) stationary = true;

				bestDist = dist;
				haveBest = true;
				rid = t.id;
			}
		}
	}

	if ((!haveBest || !stationary) && !recEnemyOnly) {
		haveBest = false;
		const Team& team = teams_[size_t(u.team)];
		std::vector<int> found;
		QuadFeaturesExact(pos, radius, found);
		bool metal = false;
		int best = -1;

		for (const int id : found) {
			const Feature& f = features_[size_t(featureIndex_[size_t(id)])];
			if (!f.def->reclaimable) continue;
			if (!recSpecial && !f.def->autoreclaim) continue;

			if (recNonRez && f.cs.udef != nullptr) continue;

			if (recSpecial && metal && f.DefResources().metal <= 0.0f) continue;

			const float dist = f3SqDist(u, f.pos, u.pos);

			if ((dist < bestDist || (recSpecial && !metal && f.DefResources().metal > 0.0f)) &&
				(noResCheck ||
				((f.DefResources().metal  > 0.0f) && (team.res.metal  < team.resStorage.metal)) ||
				((f.DefResources().energy > 0.0f) && (team.res.energy < team.resStorage.energy)))
			) {
				// (BAR makes every feature visible to every team)

				if (!u.def->canMove && !u.IsMobile() && !IsInBuildRange(u, f.pos, f.radius)) continue;

				if (IsFeatureBeingResurrected(f.id, &u)) continue;

				metal |= (recSpecial && !metal && f.DefResources().metal > 0.0f);

				bestDist = dist;
				best = f.id;
			}
		}

		if (best >= 0) rid = RECOIL_MAX_UNITS + best;
	}

	return rid;
}

// CBuilderCAI::FindReclaimTargetAndReclaim
bool Sim::FindReclaimTargetAndReclaim(Unit& u, const Vec3& pos, float radius, uint8_t cmdopt, unsigned recoptions) {
	const int rid = FindReclaimTarget(u, pos, radius, cmdopt, recoptions);

	if (rid < 0) return false;

	// FIGHT commands always resource check
	if (!(recoptions & REC_NORESCHECK)) PushOrUpdateReturnFight(u);

	Command c = Command::ReclaimUnit(rid, uint8_t(cmdopt | OPT_INTERNAL));
	c.PushParam(pos.x); c.PushParam(pos.y); c.PushParam(pos.z);
	c.PushParam(radius);
	u.queue.push_front(c);
	return true;
}

// CBuilderCAI::FindRepairTargetAndRepair
bool Sim::FindRepairTargetAndRepair(Unit& u, const Vec3& pos, float radius, uint8_t options, bool attackEnemy, bool builtOnly) {
	std::vector<int> found;
	QuadUnitsExact(pos, radius, found);
	const Unit* bestUnit = nullptr;

	const float maxSpeed = u.mover.maxSpeed;
	float unitSpeed = 0.0f;
	float bestDist = 1.0e30f;

	bool haveEnemy = false;
	bool trySelfRepair = false;
	bool stationary = false;

	for (const int id : found) {
		const Unit* unit = &units_[size_t(id)];
		if (u.allyTeam == unit->allyTeam) {
			if (!haveEnemy && (unit->health < unit->maxHealth)) {
				// don't help allies build unless set on roam
				if (unit->beingBuilt && u.team != unit->team && (u.moveState != MOVESTATE_ROAM)) continue;

				// don't help factories produce units when set on hold pos
				if (unit->beingBuilt && unit->moveDef != nullptr && (u.moveState == MOVESTATE_HOLDPOS)) continue;

				// don't assist or repair if can't assist or repair
				if (!CanAssistUnit(u, *unit, nullptr) && !CanRepairUnit(u, *unit)) continue;

				if (unit == &u) {
					trySelfRepair = true;
					continue;
				}
				// repair stationary targets first
				if (unit->moving && stationary) continue;

				if (builtOnly && unit->beingBuilt) continue;

				float dist = f3SqDist(u, unit->pos, u.pos);

				// avoid targets that are faster than our max speed
				if (unit->moving) {
					unitSpeed = unit->speed.Length2D();
					dist *= (1.0f + std::max(unitSpeed - maxSpeed, 0.0f));
				}
				if (dist < bestDist || (!stationary && !unit->moving)) {
					// dont lock-on to units outside of our reach (for immobile builders)
					if ((u.immobile || (unit->moving && !TargetInterceptable(u, *unit, unitSpeed))) && !IsInBuildRange(u, unit->pos, unit->buildeeRadius)) continue;

					// don't repair stuff that's being reclaimed
					if (!(options & OPT_CONTROL) && IsUnitBeingReclaimed(*unit, &u)) continue;

					stationary |= (!stationary && !unit->moving);

					bestDist = dist;
					bestUnit = unit;
				}
			}
		} else {
			if (unit->cs.neutral) continue;

			if (!attackEnemy || !u.def->canAttack || (u.ws.maxRange <= 0.0f)) continue;

			if (!(UnitLosStatus(*unit, u.allyTeam) & (LOS_INRADAR | LOS_INLOS))) continue;

			const float dist = f3SqDist(u, unit->pos, u.pos);

			if ((dist < bestDist) || !haveEnemy) {
				if (u.immobile && ((dist - unit->buildeeRadius) > u.ws.maxRange)) continue;

				bestUnit = unit;
				bestDist = dist;
				haveEnemy = true;
			}
		}
	}

	if (bestUnit == nullptr) {
		if (!trySelfRepair || !u.def->canSelfRepair || (u.health >= u.maxHealth)) return false;

		bestUnit = &u;
	}

	if (!haveEnemy) {
		if (attackEnemy) PushOrUpdateReturnFight(u);

		Command c = Command::Repair(bestUnit->id, uint8_t(options | OPT_INTERNAL));
		c.PushParam(pos.x); c.PushParam(pos.y); c.PushParam(pos.z);
		c.PushParam(radius);
		u.queue.push_front(c);
	} else {
		PushOrUpdateReturnFight(u); // attackEnemy must be true
		Command c;
		c.id = CMD_ATTACK;
		c.options = uint8_t(options | OPT_INTERNAL);
		c.PushParam(float(bestUnit->id));
		u.queue.push_front(c);
	}

	return true;
}

}  // namespace barsim
