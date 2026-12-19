// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The aircraft part of a unit definition and of the mod rules.
#include "barsim/defs.h"

#include <algorithm>

namespace barsim {

namespace {

void LoadTransportMembers(const Json& j, AirDef& a) {
	a.transportCapacity = j.Int("transportCapacity", a.transportCapacity);
	a.transportSize = j.Int("transportSize", a.transportSize);
	a.transportMass = j.Float("transportMass", a.transportMass);
	a.loadingRadius = j.Float("loadingRadius", a.loadingRadius);
	a.minTransportSize = j.Int("minTransportSize", a.minTransportSize);
	a.minTransportMass = j.Float("minTransportMass", a.minTransportMass);
	a.unloadSpread = j.Float("unloadSpread", a.unloadSpread);
	a.fallSpeed = j.Float("fallSpeed", a.fallSpeed);
	a.transportUnloadMethod = j.Int("transportUnloadMethod", a.transportUnloadMethod);
	a.isFirePlatform = j.Bool("isFirePlatform", a.isFirePlatform);
	a.releaseHeld = j.Bool("releaseHeld", a.releaseHeld);
}

}  // namespace

void DefTable::LoadUnitAir(const Json& entry, UnitDef& ud) {
	AirDef& a = ud.air;
	a = AirDef();
	// (a definition file without the two: the engine's defaults)
	ud.cantBeTransported = entry.Bool("cantBeTransported", ud.moveDef < 0);
	ud.transportByEnemy = entry.Bool("transportByEnemy", true);
	a.unitFallSpeed = entry.Float("unitFallSpeed", a.unitFallSpeed);
	if (!ud.canFly && entry.Has("transport")) {
		// a ground or sea transport (lane M, R-0277): the transport members only
		LoadTransportMembers(entry["transport"], a);
		return;
	}
	if (!ud.canFly || ud.moveDef >= 0 || !entry.Has("air")) return;
	const Json& j = entry["air"];
	a.present = true;
	a.canSubmerge = j.Bool("canSubmerge", a.canSubmerge);
	a.collide = j.Bool("collide", a.collide);
	a.hoverAttack = j.Bool("hoverAttack", a.hoverAttack);
	a.airStrafe = j.Bool("airStrafe", a.airStrafe);
	a.bankingAllowed = j.Bool("bankingAllowed", a.bankingAllowed);
	a.useSmoothMesh = j.Bool("useSmoothMesh", a.useSmoothMesh);
	a.canLoopbackAttack = j.Bool("canLoopbackAttack", a.canLoopbackAttack);
	a.factoryHeadingTakeoff = j.Bool("factoryHeadingTakeoff", a.factoryHeadingTakeoff);
	a.wantedHeight = j.Float("wantedHeight", a.wantedHeight);
	a.verticalSpeed = j.Float("verticalSpeed", a.verticalSpeed);
	a.dlHoverFactor = j.Float("dlHoverFactor", a.dlHoverFactor);
	a.wingDrag = Clamp(j.Float("wingDrag", a.wingDrag), 0.0f, 1.0f);
	a.wingAngle = j.Float("wingAngle", a.wingAngle);
	a.frontToSpeed = j.Float("frontToSpeed", a.frontToSpeed);
	a.speedToFront = j.Float("speedToFront", a.speedToFront);
	a.myGravity = j.Float("myGravity", a.myGravity);
	a.crashDrag = Clamp(j.Float("crashDrag", a.crashDrag), 0.0f, 1.0f);
	a.maxBank = j.Float("maxBank", a.maxBank);
	a.maxPitch = j.Float("maxPitch", a.maxPitch);
	a.turnRadius = j.Float("turnRadius", a.turnRadius);
	a.maxAileron = j.Float("maxAileron", a.maxAileron);
	a.maxElevator = j.Float("maxElevator", a.maxElevator);
	a.maxRudder = j.Float("maxRudder", a.maxRudder);
	LoadTransportMembers(j, a);
}

void DefTable::LoadAirModRules(const Json& m, GameRules& r) {
	r.allowAircraftToLeaveMap = m.Bool("allowAirPlanesToLeaveMap", r.allowAircraftToLeaveMap);
	r.allowAircraftToHitGround = m.Bool("allowAircraftToHitGround", r.allowAircraftToHitGround);
	r.enableSmoothMesh = m.Bool("enableSmoothMesh", r.enableSmoothMesh);
	r.smoothMeshResDivider = std::max(1, m.Int("smoothMeshResDivider", r.smoothMeshResDivider));
	r.smoothMeshSmoothRadius = std::max(1, m.Int("smoothMeshSmoothRadius", r.smoothMeshSmoothRadius));
	if (m.Has("forcedMapGravityStrength") && m["forcedMapGravityStrength"].IsNumber()) {
		r.hasForcedMapGravity = true;
		r.forcedMapGravityStrength = m.Float("forcedMapGravityStrength", 0.0f);
	}
}

void DefTable::ApplyAirModRules(const GameRules& m, GameRules& rules) {
	rules.allowAircraftToLeaveMap = m.allowAircraftToLeaveMap;
	rules.allowAircraftToHitGround = m.allowAircraftToHitGround;
	rules.enableSmoothMesh = m.enableSmoothMesh;
	rules.smoothMeshResDivider = m.smoothMeshResDivider;
	rules.smoothMeshSmoothRadius = m.smoothMeshSmoothRadius;
	rules.hasForcedMapGravity = m.hasForcedMapGravity;
	rules.forcedMapGravityStrength = m.forcedMapGravityStrength;
}

}  // namespace barsim
