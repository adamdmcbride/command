// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What builders do besides building, repairing and reclaiming: raising wrecks
// (CBuilder::UpdateResurrect, CBuilderCAI::ExecuteResurrect), capturing units
// (UpdateCapture, ExecuteCapture) and putting terrain back (StartRestore,
// ExecuteRestore; the levelling itself is in terraform.cpp).
#include "barsim/sim.h"

#include <algorithm>
#include <climits>

namespace barsim {

// ---- CBuilder ------------------------------------------------------------------

void Sim::SetResurrectTarget(Unit& u, Feature& target) {
	BuilderState& b = u.builder;
	if (b.curResurrect == target.id || target.cs.udef == nullptr) return;

	StopBuild(u, false);
	TempHoldFire(u, CMD_RESURRECT);

	b.curResurrect = target.id;

	ScriptStartBuilding(u, target.pos, false);
}

void Sim::SetCaptureTarget(Unit& u, Unit& target) {
	BuilderState& b = u.builder;
	if (b.curCapture == target.id) return;

	StopBuild(u, false);
	TempHoldFire(u, CMD_CAPTURE);

	b.curCapture = target.id;

	ScriptStartBuilding(u, target.pos, false);
}

void Sim::StartRestore(Unit& u, const Vec3& centerPos, float radius) {
	BuilderState& b = u.builder;
	StopBuild(u, false);
	TempHoldFire(u, CMD_RESTORE);

	b.terraforming = true;
	b.restoring = true;
	b.terraformCenter = centerPos;
	b.terraformRadius = radius;

	b.tx1 = ToInt(std::max(0.0f, (centerPos.x - radius) / float(SQUARE_SIZE)));
	b.tx2 = ToInt(std::min(float(map_.mapx), (centerPos.x + radius) / float(SQUARE_SIZE)));
	b.tz1 = ToInt(std::max(0.0f, (centerPos.z - radius) / float(SQUARE_SIZE)));
	b.tz2 = ToInt(std::min(float(map_.mapy), (centerPos.z + radius) / float(SQUARE_SIZE)));

	const std::vector<float>& cur = map_.corner;
	const std::vector<float>& org = map_.originalCorner.empty() ? map_.corner : map_.originalCorner;
	const int mapxp1 = map_.mapx + 1;
	float tcost = 0.0f;

	for (int z = b.tz1; z <= b.tz2; z++) {
		for (int x = b.tx1; x <= b.tx2; x++) {
			tcost += Fabs(org[size_t(z * mapxp1 + x)] - cur[size_t(z * mapxp1 + x)]);
		}
	}
	b.myTerraformLeft = tcost;

	ScriptStartBuilding(u, centerPos, false);
}

bool Sim::UpdateResurrect(Unit& u, const Command& fCommand) {
	const int builderId = u.id;
	BuilderState& b = u.builder;
	Feature* f = FindFeature(b.curResurrect);

	if (f == nullptr || f3SqDist(u, f->pos, u.pos) >= Square(b.buildDistance + f->radius) || !InBuildStance(u)) return false;

	if (fCommand.id == CMD_WAIT) {
		StopBuild(u);
		return true;
	}

	if (f->cs.udef == nullptr) {
		StopBuild(u, true);
		return true;
	}

	if (rules_.reclaimMethod != 1 && f->reclaimLeft < 1.0f) {
		// this corpse has been reclaimed a little, need to restore
		// its resources before we can let the player resurrect it
		FeatureAddBuildPower(*f, u, b.resurrectSpeed);
		return true;
	}

	const UnitDef* resurrecteeDef = f->cs.udef;
	const int featureId = f->id;

	// corpse has been restored, begin resurrection
	const float step = b.resurrectSpeed / resurrecteeDef->buildTime;

	const bool resurrectAllowed = !callins_.allowFeatureBuildStep || callins_.allowFeatureBuildStep(builderId, featureId, step);
	if ((f = FindFeature(featureId)) == nullptr) return true;
	const SResourcePack cost(0.0f, (resurrecteeDef->energyCost * step) * rules_.resurrectEnergyCostFactor);

	if (resurrectAllowed && UseResources(u, cost)) {
		f->cs.resurrectProgress += step;
		f->cs.resurrectProgress = std::min(f->cs.resurrectProgress, 1.0f);
		(void)rng_.NextInt(2);          // (which way the spray goes)
		CreateNanoParticle(u);
	}

	if (f->cs.resurrectProgress < 1.0f) return true;

	if (!f->deleteMe) {
		// resurrect finished and we are the first
		BlockFeature(*f, false);

		std::string error;
		const int resurrecteeId = CreateUnitInternal(resurrecteeDef, u.team, f->pos, false, f->heading, f->cs.buildFacing, &error, -1, false, builderId);
		Unit* self = Find(builderId);
		f = FindFeature(featureId);
		Unit* resurrectee = Find(resurrecteeId);
		if (self == nullptr || f == nullptr) return true;

		if (resurrectee != nullptr) {
			// SetSoloBuilder
			if (resurrecteeDef->canBeAssisted == false) resurrectee->soloBuilder = builderId;
			// resurrectee->SetHeading(heading, !upright && IsOnGround(), false, 0.0f):
			// the heading is already the wreck's, the direction vectors and the
			// mid and aim points are worked out again (XP-10,
			// rez_capture frame 858, 16 writes Recoil's sync checksum sees)
			// Recoil loads the unit facing its build facing; the ground move
			// type's constructor takes flatFrontDir from that, and SetHeading
			// leaves it: until the unit turns (ChangeHeading), its speed is
			// measured along the facing, not the heading (a resurrected
			// armstump that skids to a stop brakes by its speed along the
			// facing: duel_legion frame 12,877)
			if (resurrectee->moveDef != nullptr && !resurrectee->isAir) {
				static constexpr int16_t facingHeading[4] = {0, 16384, 32767, -16384};
				resurrectee->heading = facingHeading[std::clamp(f->cs.buildFacing, 0, 3)];
				{ SYNC_ONLY(const sync_writes::Mute mute;) UpdateDirVectors(*resurrectee, !resurrectee->def->upright && resurrectee->IsMobile()); }
				resurrectee->mover.flatFrontDir = resurrectee->frontdir.TimesXZ().Normalized();
			}
			resurrectee->heading = f->heading;
			SYNC_SHORT(resurrectee->heading, resurrectee->id);
			UpdateDirVectorsSmoothed(*resurrectee, !resurrectee->def->upright && resurrectee->onGround, false, 0.0f);
			UpdateMidAndAimPos(*resurrectee);

			for (const int resurrecterId : resurrecters_) {
				Unit* resurrecter = Find(resurrecterId);
				if (resurrecter == nullptr || resurrecter->queue.empty()) continue;
				Command& c = resurrecter->queue.front();

				if (c.id != CMD_RESURRECT || (c.numParams != 1 && c.numParams != 5)) continue;
				if (ToInt(c.params[0]) != featureId + RECOIL_MAX_UNITS) continue;
				if (resurrecter->allyTeam != self->allyTeam) continue;

				// all units that were rezzing shall assist the repair too
				resurrecter->builder.lastResurrected = resurrecteeId;
				// prevent FinishCommand from removing this command when the
				// feature is deleted, since it is needed to start the repair
				c.params[0] = float(INT_MAX / 2);
			}
		}

		// this takes one simframe to do the deletion
		DeleteFeature(*f);
	}

	if (Unit* self = Find(builderId)) StopBuild(*self, true);
	return true;
}

bool Sim::UpdateCapture(Unit& u, const Command& fCommand) {
	const int builderId = u.id;
	BuilderState& b = u.builder;
	Unit* capturee = Find(b.curCapture);

	if (capturee == nullptr || f3SqDist(u, capturee->pos, u.pos) >= Square(b.buildDistance + capturee->buildeeRadius) || !InBuildStance(u)) return false;

	if (fCommand.id == CMD_WAIT) {
		StopBuild(u);
		return true;
	}
	if (capturee->team == u.team) {
		StopBuild(u, true);
		return true;
	}

	const int captureeId = capturee->id;
	const float captureMagicNumber = (150.0f + (UnitBuildTime(*capturee) / b.captureSpeed) * (capturee->health + capturee->maxHealth) / capturee->maxHealth * 0.4f);
	const float captureProgressStep = 1.0f / captureMagicNumber;
	const float captureProgressTemp = std::min(capturee->captureProgress + captureProgressStep, 1.0f);
	const float captureFraction = captureProgressTemp - capturee->captureProgress;
	const SResourcePack resourceUse(0.0f, UnitEnergyCost(*capturee) * captureFraction * rules_.captureEnergyCostFactor);

	const bool buildStepAllowed = !callins_.allowUnitBuildStep || callins_.allowUnitBuildStep(builderId, captureeId, captureProgressStep);
	const bool captureStepAllowed = (listener_ == nullptr) || listener_->AllowUnitCaptureStep(builderId, captureeId, captureProgressStep);
	if ((capturee = Find(captureeId)) == nullptr) return true;

	if (!(buildStepAllowed && captureStepAllowed && UseResources(u, resourceUse))) return true;

	capturee->captureProgress += captureProgressStep;
	capturee->captureProgress = std::min(capturee->captureProgress, 1.0f);

	CreateNanoParticle(u);

	if (capturee->captureProgress < 1.0f) return true;

	// (refused: the unit type's limit, or a gadget)
	ChangeUnitTeam(captureeId, u.team, true);

	if ((capturee = Find(captureeId)) != nullptr) capturee->captureProgress = 0.0f;
	if (Unit* self = Find(builderId)) StopBuild(*self, true);
	return true;
}

// CBuilderCaches::IsFeatureBeingReclaimed
bool Sim::IsFeatureBeingReclaimed(int featureId, const Unit* friendUnit) const {
	for (const int id : featureReclaimers_) {
		const Unit* u = GetUnit(id);
		if (u == nullptr || u->queue.empty()) continue;
		const Command& c = u->queue.front();
		if (c.id != CMD_RECLAIM || (c.numParams != 1 && c.numParams != 5)) continue;
		if (ToInt(c.params[0]) != featureId + RECOIL_MAX_UNITS) continue;
		if (friendUnit != nullptr && friendUnit->allyTeam != u->allyTeam) continue;
		return true;
	}
	return false;
}

// CBuilderCaches::IsFeatureBeingResurrected
bool Sim::IsFeatureBeingResurrected(int featureId, const Unit* friendUnit) const {
	for (const int id : resurrecters_) {
		const Unit* u = GetUnit(id);
		if (u == nullptr || u->queue.empty()) continue;
		const Command& c = u->queue.front();
		if (c.id != CMD_RESURRECT || c.numParams != 1) continue;
		if (ToInt(c.params[0]) != featureId + RECOIL_MAX_UNITS) continue;
		if (friendUnit != nullptr && friendUnit->allyTeam != u->allyTeam) continue;
		return true;
	}
	return false;
}

// ---- CBuilderCAI ---------------------------------------------------------------

void Sim::ExecuteResurrect(Unit& u) {
	const Command c = u.queue.front();
	// not all builders are resurrect-capable by default
	if (!u.def->canResurrect) return;

	if (c.numParams == 1 || c.numParams == 5) {
		const int id = ToInt(c.params[0]);

		if (id >= RECOIL_MAX_UNITS) { // resurrect feature
			Feature* feature = FindFeature(id - RECOIL_MAX_UNITS);

			if (feature != nullptr && feature->cs.udef != nullptr) {
				// CBuilderCAI::ResurrectObject
				const auto resurrectObject = [&]() {
					if (MoveInBuildRange(u, feature->pos, feature->radius, true)) {
						if (Feature* target = FindFeature(id - RECOIL_MAX_UNITS)) SetResurrectTarget(u, *target);
						return true;
					}
					return (!u.IsMobile() || u.mover.progress != MoveProgress::Failed);
				};
				if ((c.IsInternalOrder() && !(c.options & OPT_CONTROL) && IsFeatureBeingReclaimed(feature->id, &u)) || !resurrectObject()) {
					resurrecters_.erase(u.id);
					StopMoveAndFinishCommand(u);
				} else {
					resurrecters_.insert(u.id);
				}
			} else {
				resurrecters_.erase(u.id);

				if (u.builder.lastResurrected > 0 && Find(u.builder.lastResurrected) != nullptr && u.def->canRepair) {
					// resurrection finished, start repair (by overwriting the current order)
					Command repair;
					repair.id = CMD_REPAIR;
					repair.options = uint8_t(c.options | OPT_INTERNAL);
					repair.tag = c.tag;
					repair.PushParam(float(u.builder.lastResurrected));
					if (c.numParams == 5) for (int i = 1; i < 5; ++i) repair.PushParam(c.params[i]);
					u.queue.front() = repair;

					u.builder.lastResurrected = 0;
					u.cai.inCommand = CMD_STOP;
					BuilderCAISlowUpdate(u);
					return;
				}
				StopMoveAndFinishCommand(u);
			}
		} else { // resurrect unit
			resurrecters_.erase(u.id);
			StopMoveAndFinishCommand(u);
		}
	} else if (c.numParams == 4) {
		// area resurrect
		if (FindResurrectableFeatureAndResurrect(u, c.PosAt(0), c.params[3], c.options, (c.options & OPT_META) != 0)) {
			u.cai.inCommand = CMD_STOP;
			BuilderCAISlowUpdate(u);
			return;
		}
		if (!(c.options & OPT_ALT)) StopMoveAndFinishCommand(u);
	} else {
		// wrong number of parameters
		resurrecters_.erase(u.id);
		StopMoveAndFinishCommand(u);
	}
}

bool Sim::FindResurrectableFeatureAndResurrect(Unit& u, const Vec3& pos, float radius, uint8_t options, bool freshOnly) {
	std::vector<int> features;
	QuadFeaturesExact(pos, radius, features);

	int best = -1;
	float bestDist = 1.0e30f;

	for (const int id : features) {
		const Feature& f = *GetFeature(id);
		if (f.cs.udef == nullptr) continue;
		// (CFeature::IsInLosForAllyTeam: BAR makes every feature visible to every team)
		if (freshOnly && f.reclaimLeft < 1.0f) continue;

		const float dist = f3SqDist(u, f.pos, u.pos);
		if (dist >= bestDist) continue;
		// dont lock-on to units outside of our reach (for immobile builders)
		if (!u.IsMobile() && !IsInBuildRange(u, f.pos, f.radius)) continue;
		if (!(options & OPT_CONTROL) && IsFeatureBeingReclaimed(f.id, &u)) continue;

		bestDist = dist;
		best = id;
	}
	if (best < 0) return false;

	Command c;
	c.id = CMD_RESURRECT;
	c.options = uint8_t(options | OPT_INTERNAL);
	c.PushParam(float(RECOIL_MAX_UNITS + best));
	c.PushParam(pos.x); c.PushParam(pos.y); c.PushParam(pos.z);
	c.PushParam(radius);
	u.queue.push_front(c);
	return true;
}

void Sim::ExecuteCapture(Unit& u) {
	const Command c = u.queue.front();
	// not all builders are capture-capable by default
	if (!u.def->canCapture) return;

	if (c.numParams == 1 || c.numParams == 5) {
		// capture unit
		Unit* unit = Find(ToInt(c.params[0]));

		if (unit == nullptr) {
			StopMoveAndFinishCommand(u);
			return;
		}

		if (c.numParams == 5) {
			const Vec3 pos = c.PosAt(1);
			const float radius = c.params[4] + 100.0f; // do not walk too far outside capture area

			if ((pos - unit->pos).SqLength2D() > (radius * radius) ||
			    (u.builder.curCapture == unit->id && unit->moving && !IsInBuildRange(u, unit->pos, unit->buildeeRadius))) {
				StopMoveAndFinishCommand(u);
				return;
			}
		}

		if (unit->def->capturable && unit->team != u.team && UpdateTargetLostTimer(u, unit->id)) {
			if (MoveInBuildRange(u, unit->pos, unit->buildeeRadius)) {
				if (Unit* target = Find(ToInt(c.params[0]))) SetCaptureTarget(u, *target);
			}
		} else {
			StopMoveAndFinishCommand(u);
		}
	} else if (c.numParams == 4) {
		// area capture
		StopBuild(u);

		if (FindCaptureTargetAndCapture(u, c.PosAt(0), c.params[3], c.options, (c.options & OPT_META) != 0)) {
			u.cai.inCommand = CMD_STOP;
			BuilderCAISlowUpdate(u);
			return;
		}
		if (!(c.options & OPT_ALT)) StopMoveAndFinishCommand(u);
	} else {
		StopMoveAndFinishCommand(u);
	}
}

bool Sim::FindCaptureTargetAndCapture(Unit& u, const Vec3& pos, float radius, uint8_t options, bool healthyOnly) {
	std::vector<int> units;
	QuadUnitsExact(pos, radius, units);

	const Unit* best = nullptr;
	float bestDist = 1.0e30f;
	bool stationary = false;
	const bool ctrlOpt = (options & OPT_CONTROL) != 0;

	for (const int id : units) {
		const Unit& unit = units_[size_t(id)];
		const bool isAlliedUnit = (u.allyTeam == unit.allyTeam);
		const bool isVisibleUnit = (UnitLosStatus(unit, u.allyTeam) & (LOS_INRADAR | LOS_INLOS)) != 0;
		const bool isCapturableUnit = !unit.beingBuilt && unit.def->capturable;

		const bool isEnemyTarget = ((ctrlOpt && u.team != unit.team) || !isAlliedUnit);
		const bool isValidTarget = ((unit.id != u.id) && isVisibleUnit && isCapturableUnit);
		if (!isEnemyTarget || !isValidTarget) continue;

		// capture stationary targets first
		if (unit.moving && stationary) continue;
		if (healthyOnly && unit.health < unit.maxHealth && unit.captureProgress <= 0.0f) continue;

		const float dist = f3SqDist(u, unit.pos, u.pos);
		if (dist < bestDist || (!stationary && !unit.moving)) {
			if (!u.def->canMove && !IsInBuildRange(u, unit.pos, unit.buildeeRadius)) continue;

			stationary |= (!stationary && !unit.moving);
			bestDist = dist;
			best = &unit;
		}
	}
	if (best == nullptr) return false;

	Command c;
	c.id = CMD_CAPTURE;
	c.options = uint8_t(options | OPT_INTERNAL);
	c.PushParam(float(best->id));
	u.queue.push_front(c);
	return true;
}

void Sim::ExecuteRestore(Unit& u) {
	if (!u.def->canRestore) return;

	if (u.cai.inCommand == CMD_RESTORE) {
		if (!u.builder.terraforming) StopMoveAndFinishCommand(u);
		return;
	}

	const Command c = u.queue.front();
	const Vec3 pos(c.params[0], map_.HeightReal(c.params[0], c.params[2]), c.params[2]);
	const float radius = std::min(c.params[3], 200.0f);

	if (MoveInBuildRange(u, pos, radius * 0.7f)) {
		StartRestore(u, pos, radius);
		u.cai.inCommand = CMD_RESTORE;
	}
}

}  // namespace barsim
