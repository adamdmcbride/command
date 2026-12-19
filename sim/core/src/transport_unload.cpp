// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The two unload methods BAR does not use (UnitDef transportUnloadMethod):
// UNLOAD_DROP (1: an aircraft lets its cargo fall on parachutes, at the
// transportee's unitFallSpeed or the transport's fallSpeed) and
// UNLOAD_LANDFLOOD (2: land, then release everything at once). From
// CMobileCAI (Sim/Units/CommandAI/MobileCAI.cpp): UnloadUnits_Land,
// UnloadUnits_Drop, UnloadUnits_LandFlood, UnloadDrop, UnloadLandFlood,
// FindEmptyDropSpots and SpotIsClear. UNLOAD_LAND (0, BAR's) stays in
// transport.cpp. Lane M of R-0277.
#include "barsim/sim.h"
#include "barsim/cob.h"

#include <algorithm>

namespace barsim {

namespace {

bool IsHoverAir(const Unit& u) { return u.isAir && u.def->IsHoveringAirUnit(); }

float HeightAboveWater(const Map& map, float x, float z) { return std::max(0.0f, map.HeightReal(x, z)); }

// GetTransporteeFromUnloadOrder
int TransporteeFromUnloadOrder(const Command& c, const std::vector<TransportedUnit>& transportees) {
	if (transportees.empty()) return -1;
	if (c.numParams < 4) return transportees[0].unitId;
	const int transporteeID = ToInt(c.params[3]);
	for (const TransportedUnit& tu : transportees) {
		if (tu.unitId == transporteeID) return tu.unitId;
	}
	return -1;
}

Command UnloadUnitOrder(const Command& c, const Vec3& pos) {
	Command c2;
	c2.id = CMD_UNLOAD_UNIT;
	c2.options = uint8_t(c.options | OPT_INTERNAL);
	c2.PushParam(pos.x);
	c2.PushParam(pos.y);
	c2.PushParam(pos.z);
	return c2;
}

}  // namespace

// CMobileCAI::UnloadUnits_Land
void Sim::UnloadUnitsLand(Unit& u) {
	const Command c = u.queue.front();
	int transporteeId = -1;
	Vec3 unloadPos;

	for (const TransportedUnit& tu : u.tr.transported) {
		const Unit* carried = GetUnit(tu.unitId);
		if (carried == nullptr) continue;
		const float radius = (c.numParams > 3) ? c.params[3] : 0.0f;
		const float spread = carried->radius * u.def->air.unloadSpread;

		if (FindEmptySpot(u, *carried, c.Pos(), radius, spread, unloadPos)) {
			transporteeId = tu.unitId;
			break;
		}
	}

	if (transporteeId >= 0) {
		Command c2 = UnloadUnitOrder(c, unloadPos);
		c2.PushParam(float(transporteeId));
		u.queue.push_front(c2);
		ExecuteQueue(u);
		return;
	}

	StopMoveAndFinishCommand(u);
}

// CMobileCAI::UnloadUnits_Drop
void Sim::UnloadUnitsDrop(Unit& u) {
	const Command c = u.queue.front();
	const Vec3 startingDropPos = c.Pos();
	const Vec3 approachVector = (startingDropPos - u.pos).Normalized();
	const float radius = (c.numParams > 3) ? c.params[3] : 0.0f;

	std::vector<Vec3> dropSpots;

	const bool canUnload = FindEmptyDropSpots(u, startingDropPos, startingDropPos + approachVector * std::max(16.0f, radius), dropSpots);

	StopMoveAndFinishCommand(u);

	if (canUnload) {
		size_t ti = 0;
		auto di = dropSpots.rbegin();

		for (; ti < u.tr.transported.size() && di != dropSpots.rend(); ++ti, ++di) {
			u.queue.push_front(UnloadUnitOrder(c, *di));
		}

		ExecuteQueue(u);
		return;
	}

	// (Recoil finishes a second order here)
	StopMoveAndFinishCommand(u);
}

// CMobileCAI::UnloadUnits_LandFlood
void Sim::UnloadUnitsLandFlood(Unit& u) {
	const Command c = u.queue.front();
	const Vec3 pos = c.Pos();
	Vec3 found;

	const float radius = (c.numParams > 3) ? c.params[3] : 0.0f;
	const float dist = std::max(64.0f, u.def->air.loadingRadius - radius);

	// (Recoil compares the squared distance with the distance)
	if (pos.SqDistance2D(u.pos) > dist) {
		SetGoal(u, pos, dist);
		return;
	}

	const Unit* transportee = GetUnit(u.tr.transported[0].unitId);

	if (transportee != nullptr && FindEmptySpot(u, *transportee, pos, radius, transportee->radius * u.def->air.unloadSpread, found)) {
		u.queue.push_front(UnloadUnitOrder(c, found));
		ExecuteQueue(u);
		return;
	}

	StopMoveAndFinishCommand(u);
}

// CMobileCAI::UnloadDrop
void Sim::UnloadUnitDrop(Unit& u) {
	const Command c = u.queue.front();
	Vec3 pos = c.Pos();

	// head towards goal
	// note that HoverAirMoveType must be modified to allow
	// non-stop movement through goals for this to work well
	if (u.mover.goalPos.SqDistance2D(pos) > Square(20.0f)) SetGoal(u, pos, float(SQUARE_SIZE));

	const int transporteeId = u.tr.transported[0].unitId;
	CUnitScript* script = scripts_.GetScript(u.id);

	if (IsHoverAir(u)) {
		pos.y = HeightAboveWater(map_, pos.x, pos.z);
		u.air.maxDrift = 1.0f;

		// if near target or passed it accidentally, drop unit
		if (u.pos.SqDistance2D(pos) < Square(40.0f) ||
		    (((pos - u.pos).Normalized()).SqDistance(u.frontdir) > 0.25f && u.pos.SqDistance2D(pos) < float(205 * 205))) {
			HoverAirSetAllowLanding(u, false);

			if (script != nullptr) script->EndTransport();
			DetachUnitFromAir(transporteeId, pos);

			FinishCommand(u);
		}
	} else {
		u.cai.inCommand = CMD_UNLOAD_UNIT;

		StopMove(u);
		if (script != nullptr) script->TransportDrop(transporteeId, pos);
	}
}

// CMobileCAI::UnloadLandFlood: land, then release all units at once
void Sim::UnloadUnitLandFlood(Unit& u) {
	const Command c = u.queue.front();
	Vec3 wantedPos = c.Pos();

	SetGoal(u, wantedPos, float(SQUARE_SIZE));

	const int transporteeId = TransporteeFromUnloadOrder(c, u.tr.transported);
	Unit* transportee = Find(transporteeId);
	if (transportee == nullptr) {
		// (UnloadLand has StopMoveAndFinishCommand here)
		FinishCommand(u);
		return;
	}

	if (wantedPos.SqDistance2D(u.pos) >= Square(u.def->air.loadingRadius * 0.9f)) return;

	CUnitScript* script = scripts_.GetScript(u.id);
	wantedPos.y = GetTransporteeWantedHeight(u, wantedPos, *transportee, nullptr);

	if (IsHoverAir(u)) {
		// lower to ground
		SetGoal(u, wantedPos, float(SQUARE_SIZE));

		AirSetWantedAltitude(u, wantedPos.y - HeightAboveWater(map_, wantedPos.x, wantedPos.z));
		HoverAirForceHeading(u, GetTransporteeWantedHeading(u, *transportee));
		HoverAirSetAllowLanding(u, true);
		u.air.maxDrift = 1.0f;

		// once at ground
		if (u.pos.y - HeightAboveWater(map_, wantedPos.x, wantedPos.z) < float(SQUARE_SIZE)) {
			// nail it to the ground before it tries jumping up, only to land again...
			HoverAirSetState(u, AircraftState::Landed);
			// call this so that other animations such as opening doors may be started
			if (script != nullptr) script->TransportDrop(u.tr.transported[0].unitId, wantedPos);
			DetachUnitFromAir(transporteeId, wantedPos);

			FinishCommand(u);

			if (u.tr.transported.empty()) {
				HoverAirSetAllowLanding(u, true);
				if (script != nullptr) script->EndTransport();
				HoverAirUpdateLanded(u);
			}
		}
	} else {
		// land transports
		u.cai.inCommand = CMD_UNLOAD_UNIT;

		StopMove(u);
		if (script != nullptr) script->TransportDrop(transporteeId, wantedPos);
		DetachUnitFromAir(transporteeId, wantedPos);

		if (u.tr.transported.empty() && script != nullptr) script->EndTransport();
	}
}

// CMobileCAI::FindEmptyDropSpots, with SpotIsClear
bool Sim::FindEmptyDropSpots(Unit& u, Vec3 startpos, Vec3 endpos, std::vector<Vec3>& dropSpots) {
	if (!IsHoverAir(u) || u.tr.transported.empty()) return false;

	const float maxDist = startpos.SqDistance(endpos);
	const Vec3 spreadVector = (endpos - startpos).Normalized() * u.def->air.unloadSpread;

	size_t ti = 0;
	auto radiusOf = [this, &u](size_t i) {
		const Unit* t = GetUnit(u.tr.transported[i].unitId);
		return (t != nullptr) ? t->radius : 0.0f;
	};

	Vec3 nextPos = startpos - spreadVector * radiusOf(ti);

	// remaining spots
	while (ti < u.tr.transported.size()) {
		const Vec3 gap = spreadVector * radiusOf(ti);
		nextPos = nextPos + gap;

		if (startpos.SqDistance(nextPos) > maxDist) break;

		nextPos.y = HeightAboveWater(map_, nextPos.x, nextPos.z);

		// check landing spot is ok for landing on (CMobileCAI::SpotIsClear)
		const Unit* unloadee = GetUnit(u.tr.transported[ti].unitId);
		if (unloadee == nullptr || !CanLoadUnloadAtPos(u, nextPos, *unloadee, nullptr)) continue;
		{
			const float numSquares = std::ceil(unloadee->radius / float(SQUARE_SIZE));
			const float queryRadius = std::max(1.0f, numSquares) * float(SQUARE_SIZE);
			std::vector<int> solids;
			GetSolidsExact(nextPos, queryRadius, solids);
			if (!solids.empty()) continue;
		}

		dropSpots.push_back(nextPos);
		nextPos = nextPos + gap;
		++ti;
	}

	return !dropSpots.empty();
}

}  // namespace barsim
