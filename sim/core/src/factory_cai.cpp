// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// A factory's order logic: Recoil's CFactoryCAI (GiveCommandReal, SlowUpdate,
// ExecuteStop, DecreaseQueueCount, FactoryFinishBuild, BuildeeChangeCheck) and
// the parts of CCommandAI it leans on (GiveWaitCommand, the REPEAT state).
//
// The production queue is the unit's order queue: one build order (the
// negative unit definition id, no parameters) per unit to build. A build
// order given with OPT_SHIFT counts five times, with OPT_CONTROL twenty times
// (both: a hundred); with OPT_RIGHT that many entries are taken off again,
// from the back of the queue, or from the front with OPT_ALT; OPT_ALT alone
// puts the new entries at the front. An entry that is taken off becomes a
// CMD_STOP in place and is dropped when it reaches the front; a STOP at the
// front cancels the unit under construction. Anything that is not a build
// order goes to the list of orders the factory hands every finished unit
// (newUnitCommands): MOVE sets the rally point, STOP clears it.
//
// CMD_INSERT and CMD_REMOVE work on that list, or with OPT_CONTROL on the
// production queue (InsertBuildCommand, RemoveBuildCommand).
//
// CMD_SELFD given at once destroys the factory itself; queued (and GUARD and
// ATTACK) it is handed on to the units it builds, as in Recoil (SIM-FULL).
//
// Not ported: AdjustGroundAttackCommand for a ground ATTACK handed on (its
// height is the order's), the wait-command bookkeeping of CWaitCommandsAI (a
// client-side helper in Recoil; a plain WAIT works), command descriptions
// (UpdateIconName), AllowCommand and CommandFallback.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

namespace {

constexpr float COMMAND_CANCEL_DIST_SQ = COMMAND_CANCEL_DIST * COMMAND_CANCEL_DIST;

enum {
	FACTORY_SKIP_BUILD_ORDER = 0,
	FACTORY_KEEP_BUILD_ORDER = 1,
	FACTORY_NEXT_BUILD_ORDER = 2,
};

// The choice of keys and their associated multipliers are from OTA.
constexpr int GetCountMultiplierFromOptions(int opts) {
	int ret = 1;
	if (opts & OPT_SHIFT) ret *= 5;
	if (opts & OPT_CONTROL) ret *= 20;
	return ret;
}

}  // namespace

Command Command::Produce(int unitDefId, uint8_t options) {
	Command c;
	c.id = -unitDefId;
	c.options = options;
	return c;
}

Command Command::Repeat(bool on) {
	Command c;
	c.id = CMD_REPEAT;
	c.numParams = 1;
	c.params[0] = on ? 1.0f : 0.0f;
	return c;
}

Command Command::Wait(uint8_t options) {
	Command c;
	c.id = CMD_WAIT;
	c.options = options;
	return c;
}

void Sim::BuildeeChangeCheck(Unit& u) {
	if (!IsCurrentBuildeeMatchingBuildQueueFront(u)) FactoryStopBuild(u);
}

// CFactoryCAI::GiveCommandReal. Returns whether the order was taken.
bool Sim::FactoryCAIGiveCommandReal(Unit& u, const Command& c) {
	FactoryState& f = u.factory;
	const int cmdID = c.id;

	for (int i = 0; i < c.numParams; ++i) {
		if (!(c.params[i] == c.params[i])) return false;
	}

	// move is always allowed for factories (passed to units it produces);
	// CCommandAI::AllowedCommand for the others this sim knows
	switch (cmdID) {
		case CMD_MOVE: {
			if (c.numParams < 3) return false;
		} break;
		case CMD_STOP:
		case CMD_WAIT:
		case CMD_INSERT:
		case CMD_REMOVE: {
		} break;
		case CMD_REPEAT: {
			if (c.numParams < 1 || (c.params[0] != 0.0f && c.params[0] != 1.0f)) return false;
		} break;
		case CMD_FIRE_STATE:
		case CMD_MOVE_STATE: {
			if (c.numParams < 1) return false;
		} break;
		case CMD_PATROL:
		case CMD_FIGHT:
		case CMD_REPAIR:
		case CMD_RECLAIM:
		case CMD_GUARD:
		case CMD_ATTACK:
		case CMD_AREA_ATTACK:
		case CMD_RESURRECT:
		case CMD_RESTORE:
		case CMD_MANUALFIRE:
		case CMD_SELFD: {
			// orders for the units it builds (CCommandAI::AllowedCommand with
			// the factory's own definition; each unit checks its copy again)
			if (!AllowedCommand(u, c)) return false;
		} break;
		default: {
			// build commands
			if (cmdID >= 0 && !IsCustomCommand(cmdID)) return false;
			if (cmdID < 0 && !IsCommandInMap(c)) return false;
		} break;
	}

	auto boi = f.buildOptions.find(cmdID);

	// not a build order (or a build order we do not support, eg. if multiple
	// factories of different types were selected) so queue it to built units
	if (boi == f.buildOptions.end()) {
		if (cmdID < 0) return false;

		// nonQueingCommands: the states
		if (cmdID == CMD_REPEAT || cmdID == CMD_FIRE_STATE || cmdID == CMD_MOVE_STATE || IsNonQueueingCommand(u, cmdID)) return FactoryCAIGiveAllowedCommand(u, c);

		// (WAIT, and SELFD: the factory itself; queued, both are for the units it builds)
		if (!(c.options & OPT_SHIFT) && (cmdID == CMD_WAIT || cmdID == CMD_SELFD)) return FactoryCAIGiveAllowedCommand(u, c);

		if (cmdID == CMD_INSERT || cmdID == CMD_REMOVE) return FactoryCAIGiveAllowedCommand(u, c);

		if (!(c.options & OPT_SHIFT)) {
			u.cai.commandDeathDependences.clear();
			f.newUnitCommands.clear();
		}

		AddCommandDependency(u, c);

		if (cmdID != CMD_STOP) {
			if (cmdID == CMD_WAIT || cmdID == CMD_SELFD) {
				if (!f.newUnitCommands.empty() && (f.newUnitCommands.back().id == cmdID)) {
					f.newUnitCommands.pop_back();
				} else {
					f.newUnitCommands.push_back(c);
				}
			} else {
				// CancelCommands(c, newUnitCommands): an order of the same kind
				// at (nearly) the same spot is taken off instead. For orders
				// that are not build orders GetOverlapQueued finds nothing more.
				bool cancelled = false;
				for (int ci = int(f.newUnitCommands.size()) - 1; ci >= 0; --ci) {
					const Command& c2 = f.newUnitCommands[size_t(ci)];
					if (c2.numParams != c.numParams || c2.id != cmdID) continue;
					if (c.numParams == 1) {
						if (c2.params[0] != c.params[0]) continue;
					} else if (c.numParams >= 3) {
						if ((c.Pos() - c2.Pos()).SqLength2D() >= COMMAND_CANCEL_DIST_SQ) continue;
						if ((c.options & OPT_SHIFT) != 0 && c.IsInternalOrder()) continue;
					} else {
						continue;
					}
					f.newUnitCommands.erase(f.newUnitCommands.begin() + ci);
					cancelled = true;
					break;
				}
				if (cancelled) return true;

				f.newUnitCommands.push_back(c);
			}
		}

		// the first new-unit build order can not be WAIT or SELFD
		while (!f.newUnitCommands.empty()) {
			const int id = f.newUnitCommands.front().id;

			if (id == CMD_WAIT || id == CMD_SELFD) {
				f.newUnitCommands.pop_front();
			} else {
				break;
			}
		}

		return true;
	}

	int& numQueued = boi->second;
	int numItems = GetCountMultiplierFromOptions(c.options);

	if (c.options & OPT_RIGHT) {
		numQueued -= numItems;
		numQueued  = std::max(numQueued, 0);

		int numToErase = numItems;
		if (c.options & OPT_ALT) {
			for (unsigned int cmdNum = 0; cmdNum < u.queue.size() && numToErase; ++cmdNum) {
				if (u.queue[cmdNum].id == cmdID) {
					u.queue[cmdNum] = Command::Stop();
					numToErase--;
				}
			}
		} else {
			for (int cmdNum = int(u.queue.size()) - 1; cmdNum != -1 && numToErase; --cmdNum) {
				if (u.queue[size_t(cmdNum)].id == cmdID) {
					u.queue[size_t(cmdNum)] = Command::Stop();
					numToErase--;
				}
			}
		}
	} else {
		if (c.options & OPT_ALT) {
			Command nc(c);
			nc.options = uint8_t(nc.options | OPT_INTERNAL);
			for (int a = 0; a < numItems; ++a) {
				if (u.cai.repeatOrders) {
					if (u.queue.empty()) {
						u.queue.push_front(nc);
					} else {
						u.queue.insert(u.queue.begin() + 1, nc);
					}
				} else {
					u.queue.push_front(c);
				}
			}

			BuildeeChangeCheck(u);
		} else {
			for (int a = 0; a < numItems; ++a) {
				u.queue.push_back(c);
			}
		}
		numQueued += numItems;
	}

	// (UpdateIconName)
	FactoryCAISlowUpdate(u);
	return true;
}

// CCommandAI::GiveAllowedCommand, as far as a factory gets there: the states
// (the units it builds take its move state and fire state, CUnit::PostInit),
// an unqueued WAIT or SELFD (its own countdown), and CMD_INSERT / CMD_REMOVE (with OPT_CONTROL they work
// on the build queue, without on the orders its units are given).
bool Sim::FactoryCAIGiveAllowedCommand(Unit& u, const Command& c) {
	if (ExecuteStateCommand(u, c)) return true;

	switch (c.id) {
		case CMD_WAIT: {
			GiveWaitCommand(u, c);
			return true;
		}
		case CMD_SELFD: {
			// CCommandAI::GiveAllowedCommand: the factory's own countdown
			GiveAllowedCommand(u, c);
			return true;
		}
		case CMD_INSERT: {
			ExecuteInsert(u, c);
			return true;
		}
		case CMD_REMOVE: {
			ExecuteRemove(u, c);
			return true;
		}
	}
	return false;
}

// CFactoryCAI::InsertBuildCommand
void Sim::FactoryInsertBuildCommand(Unit& u, size_t& at, const Command& newCmd) {
	const auto boi = u.factory.buildOptions.find(newCmd.id);
	int buildCount = GetCountMultiplierFromOptions(newCmd.options);
	if (boi != u.factory.buildOptions.end()) boi->second += buildCount;

	while (buildCount--) {
		u.queue.insert(u.queue.begin() + std::ptrdiff_t(at), newCmd);
	}

	BuildeeChangeCheck(u);
}

// CFactoryCAI::RemoveBuildCommand: true when the queue's front was taken off
// (the build under way is cancelled with it).
bool Sim::FactoryRemoveBuildCommand(Unit& u, size_t at) {
	Command& cmd = u.queue[at];
	const auto boi = u.factory.buildOptions.find(cmd.id);
	if (boi != u.factory.buildOptions.end()) boi->second--;

	if (!u.queue.empty() && (at == 0)) {
		FactoryCAIExecuteStop(u);
		return true;
	}

	if (cmd.id < 0) {
		// build command, convert into a stop command
		cmd = Command::Stop();
	}

	return false;
}

// CCommandAI::GiveWaitCommand
void Sim::GiveWaitCommand(Unit& u, const Command& c) {
	if (u.queue.empty()) {
		u.queue.push_back(c);
		return;
	}
	else if (c.options & OPT_SHIFT) {
		if (u.queue.back().id == CMD_WAIT) {
			u.queue.pop_back();
		} else {
			u.queue.push_back(c);
			return;
		}
	}
	else if (u.queue.front().id == CMD_WAIT) {
		u.queue.pop_front();
		return;
	}
	else {
		// shutdown the current order
		StopMove(u);

		u.cai.inCommand = CMD_STOP;

		u.queue.push_front(c);
		return;
	}

	if (!u.queue.empty()) ExecuteQueue(u);
}

void Sim::DecreaseQueueCount(Unit& u, const Command& buildCommand) {
	// copy in case we get pop'ed
	// NOTE: the queue should not be empty at this point!
	const Command frontCommand = u.queue.empty() ? Command::Stop() : u.queue.front();

	if (!u.cai.repeatOrders || buildCommand.IsInternalOrder()) {
		const auto boi = u.factory.buildOptions.find(buildCommand.id);
		if (boi != u.factory.buildOptions.end()) boi->second--;
	}

	// if true, factory was set to wait and its buildee
	// could only have been finished by assisting units
	// --> make sure not to cancel the wait-order
	if (frontCommand.id == CMD_WAIT) u.queue.pop_front();

	// can only finish the real build-command command if
	// we still have it in our queue (FinishCommand also
	// asserts this)
	if (!u.queue.empty()) FinishCommand(u);

	if (frontCommand.id == CMD_WAIT) u.queue.push_front(frontCommand);
}

void Sim::FactoryCAISlowUpdate(Unit& u) {
	if (u.queue.empty() || u.beingBuilt) return;

	FactoryState& f = u.factory;

	while (!u.queue.empty()) {
		const Command c = u.queue.front();

		const size_t oldQueueSize = u.queue.size();

		if (f.buildOptions.find(c.id) != f.buildOptions.end()) {
			// build-order
			switch (FactoryQueueBuild(u, defs_.Find(-c.id), c)) {
				case FACTORY_SKIP_BUILD_ORDER: {
					// order rejected and we want to skip it permanently
					DecreaseQueueCount(u, c);
				} break;
			}
		} else {
			// regular order (move/wait/etc)
			switch (c.id) {
				case CMD_STOP: {
					/* Targeted hack to optimize bulk STOP orders.
					 * Build orders get replaced by STOP instead of being removed.
					 * Just execute the last in each series to ensure last build is cancelled
					 * otherwise last unit stays being built. */
					if (oldQueueSize == 1 || u.queue[1].id != CMD_STOP) {
						FactoryCAIExecuteStop(u);
					} else {
						u.queue.pop_front();
					}

				} break;
				default: {
					CommandAISlowUpdate(u);
				} break;
			}
		}

		// exit if no command was consumed
		if (oldQueueSize == u.queue.size()) break;
	}
}

void Sim::FactoryCAIExecuteStop(Unit& u) {
	FactoryStopBuild(u);

	u.queue.pop_front();
}

}  // namespace barsim
