// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The unit side of line of sight: CUnit's sensor parameters (PreInit),
// ChangeLos, UpdateLosStatus / CalcLosStatus / SetLosStatus, GetErrorVector,
// DoSeismicPing's events; CUnitHandler::UpdateUnitLosStates; CLosHandler's
// Init, Update, UpdateHeightMapSynced, InLos / InAirLos / InRadar / InJammer;
// and what LuaSyncedCtrl sets on a unit.
//
// Schedule, as in Recoil (CGame::SimFrame, CUnitHandler::Update): every
// unit's losStatus for every ally team is recomputed each frame after the
// movement update and before the slow updates, from the maps as the previous
// frame's CLosHandler::Update left them; CLosHandler::Update runs near the
// end of the frame (after the wind, before the teams) and moves every unit's
// instances to where the unit is now. Nothing is staggered
// (USE_STAGGERED_UPDATES is 0 in this engine version).
#include "barsim/sim.h"

#include <algorithm>

#include "barsim/json.h"

namespace barsim {

namespace {
constexpr unsigned LOS_ALL_BITS = LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR;
}

bool Sim::LoadSensorDefsJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	const Json& units = root["units"];
	if (!units.IsArray()) { error = "sensor defs: no \"units\" array"; return false; }
	for (const Json& e : units.array) {
		SensorDef d;
		const int id = e.Int("id", 0);
		if (id <= 0) continue;
		d.losRadius = e.Float("losRadius", 0.0f);
		d.airLosRadius = e.Float("airLosRadius", 1.5f * d.losRadius);
		d.radarRadius = e.Int("radarRadius", 0);
		d.sonarRadius = e.Int("sonarRadius", 0);
		d.jammerRadius = e.Int("jammerRadius", 0);
		d.sonarJamRadius = e.Int("sonarJamRadius", 0);
		d.seismicRadius = e.Int("seismicRadius", 0);
		d.seismicSignature = e.Float("seismicSignature", 0.0f);
		d.losHeight = e.Float("losHeight", 20.0f);
		d.radarHeight = e.Float("radarHeight", d.losHeight);
		d.stealth = e.Bool("stealth", false);
		d.sonarStealth = e.Bool("sonarStealth", false);
		d.targfac = e.Bool("targfac", false);
		d.leavesGhost = e.Bool("leavesGhost", false);
		d.canCloak = e.Bool("canCloak", false);
		d.startCloaked = e.Bool("startCloaked", false);
		d.decloakSpherical = e.Bool("decloakSpherical", true);
		d.decloakOnFire = e.Bool("decloakOnFire", true);
		d.decloakDistance = e.Float("decloakDistance", 0.0f);
		d.cloakCost = e.Float("cloakCost", 0.0f);
		d.cloakCostMoving = e.Float("cloakCostMoving", d.cloakCost);
		los_.sensorDefs[id] = d;
	}
	return true;
}

// The definition's sensor values: its sensor_defs.json entry, or what the
// other definition files carry (sight distance; the combat definitions' emit
// height, seismic signature, stealth and cloak fields).
SensorDef Sim::SensorDefOf(const UnitDef& ud) const {
	const auto it = los_.sensorDefs.find(ud.id);
	if (it != los_.sensorDefs.end()) return it->second;
	SensorDef d;
	d.losRadius = ud.sightDistance;
	d.airLosRadius = 1.5f * d.losRadius;
	d.cloakCost = ud.cloakCost;
	d.cloakCostMoving = ud.cloakCostMoving;
	d.leavesGhost = (ud.moveDef < 0) && !ud.canFly;
	if (const CombatUnitDef* cu = defs_.CombatOf(ud)) {
		d.losHeight = d.radarHeight = cu->losHeight;
		d.seismicSignature = cu->seismicSignature;
		d.decloakOnFire = cu->decloakOnFire;
	}
	return d;
}

bool Sim::EnableLos(const LosConfig& config) {
	if (!ready_ || los_.enabled) return false;
	los_.enabled = true;
	los_.config = config;
	los_.config.numAllyTeams = std::max(1, config.numAllyTeams);
	const int n = los_.config.numAllyTeams;

	// CReadMap: the mip levels of the center heightmap
	UpdateMipHeightmaps(map_.center, los_.mipCenterHeightMaps, map_.mapx, map_.mapy, 0, 0, map_.mapx - 1, map_.mapy - 1);
	const auto mip = [&](int level) -> const std::vector<float>* {
		return (level <= 0) ? &map_.center : &los_.mipCenterHeightMaps[size_t(std::min(level, 6) - 1)];
	};

	// CLosHandler::Init
	los_.globalLOS.assign(size_t(n), 0);
	los_.baseRadarErrorSize = 96.0f;
	los_.baseRadarErrorMult = 2.0f;
	los_.radarErrorSizes.assign(size_t(n), 96.0f);
	const int lm = std::clamp(config.losMipLevel, 0, 6), am = std::clamp(config.airMipLevel, 0, 6), rm = std::clamp(config.radarMipLevel, 0, 6);
	los_.los().Init(lm, ILosType::LOS_TYPE_LOS, map_.mapx, map_.mapy, n, &map_.center, mip(lm));
	los_.airLos().Init(am, ILosType::LOS_TYPE_AIRLOS, map_.mapx, map_.mapy, n, &map_.center, mip(am));
	los_.radar().Init(rm, ILosType::LOS_TYPE_RADAR, map_.mapx, map_.mapy, n, &map_.center, mip(rm));
	los_.sonar().Init(rm, ILosType::LOS_TYPE_SONAR, map_.mapx, map_.mapy, n, &map_.center, mip(rm));
	los_.seismic().Init(rm, ILosType::LOS_TYPE_SEISMIC, map_.mapx, map_.mapy, n, &map_.center, mip(rm));
	los_.jammer().Init(rm, ILosType::LOS_TYPE_JAMMER, map_.mapx, map_.mapy, n, &map_.center, mip(rm));
	los_.sonarJammer().Init(rm, ILosType::LOS_TYPE_SONAR_JAMMER, map_.mapx, map_.mapy, n, &map_.center, mip(rm));

	// units that exist already (a host that switches it on late)
	for (const int id : active_) {
		Unit& u = units_[size_t(id)];
		u.los = UnitLosState();
		InitUnitLos(u);
		if (!u.beingBuilt) UnitChangeLos(u);
		if (u.activated && !u.isDead) LosTargfacActivated(u, true);
	}
	return true;
}

// teamHandler.ActiveAllyTeams() is fixed in Recoil; here an ally team that
// first appears with a unit gets its maps then
void Sim::LosEnsureAllyTeam(int allyTeam) {
	if (!los_.enabled || allyTeam < 0) return;
	while (los_.config.numAllyTeams <= allyTeam) {
		los_.config.numAllyTeams++;
		for (ILosType& lt : los_.types) lt.AddAllyTeam();
		los_.globalLOS.push_back(0);
		los_.radarErrorSizes.push_back(96.0f);
		for (const int id : active_) {
			UnitLosState& s = units_[size_t(id)].los;
			if (!s.inited) continue;
			s.losStatus.push_back(0);
			s.posErrorBit.push_back(1);
		}
	}
}

// CUnit::PreInit: the sensor parameters, and "we see ourselves"
void Sim::InitUnitLos(Unit& u) {
	if (!los_.enabled) return;
	LosEnsureAllyTeam(u.allyTeam);
	const SensorDef d = SensorDefOf(*u.def);
	UnitLosState& s = u.los;
	s.inited = true;
	s.losStatus.assign(size_t(los_.config.numAllyTeams), 0);
	s.posErrorBit.assign(size_t(los_.config.numAllyTeams), 1);
	s.losStatus[size_t(u.allyTeam)] = uint8_t(LOS_ALL_MASK_BITS | LOS_ALL_BITS);

	s.realLosRadius = std::clamp(ToInt(d.losRadius), 0, MAX_UNIT_SENSOR_RADIUS);
	s.realAirLosRadius = std::clamp(ToInt(d.airLosRadius), 0, MAX_UNIT_SENSOR_RADIUS);
	s.radarRadius = std::clamp(d.radarRadius, 0, MAX_UNIT_SENSOR_RADIUS);
	s.sonarRadius = std::clamp(d.sonarRadius, 0, MAX_UNIT_SENSOR_RADIUS);
	s.jammerRadius = std::clamp(d.jammerRadius, 0, MAX_UNIT_SENSOR_RADIUS);
	s.sonarJamRadius = std::clamp(d.sonarJamRadius, 0, MAX_UNIT_SENSOR_RADIUS);
	s.seismicRadius = std::clamp(d.seismicRadius, 0, MAX_UNIT_SENSOR_RADIUS);
	s.seismicSignature = d.seismicSignature;

	s.stealth = d.stealth;
	s.sonarStealth = d.sonarStealth;

	// can be overridden by cloak orders during construction
	s.wantCloak |= d.startCloaked;
	s.decloakDistance = d.decloakDistance;

	s.leavesGhost = los_.config.ghostedBuildings && d.leavesGhost;
}

// CUnit::FinishedBuilding: ChangeLos(realLosRadius, realAirLosRadius)
void Sim::UnitChangeLos(Unit& u) {
	if (!u.los.inited) return;
	u.los.losRadius = u.los.realLosRadius;
	u.los.airLosRadius = u.los.realAirLosRadius;
}

// CSolidObject::IsUnderWater: the bit the unit's last UpdatePhysicalState left,
// (midPos.y + radius) < 0. (Not its height: `pos.y + height` is commented out
// in Recoil.)
bool Sim::UnitIsUnderWater(const Unit& u) const { return u.underWater; }

// ---- CLosHandler's queries ---------------------------------------------------

bool Sim::IsPosInLos(const Vec3& pos, int allyTeam) const {
	if (!los_.enabled) return true;
	if (allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	if (los_.globalLOS[size_t(allyTeam)]) return true;
	return los_.los().InSight(pos, allyTeam);
}

bool Sim::IsPosInAirLos(const Vec3& pos, int allyTeam) const {
	if (!los_.enabled) return true;
	if (allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	if (los_.globalLOS[size_t(allyTeam)]) return true;
	return los_.airLos().InSight(pos, allyTeam);
}

bool Sim::IsPosInRadar(const Vec3& pos, int allyTeam) const {
	if (!los_.enabled) return true;
	// position is underwater, only sonar can see it
	// note: only check jammers when we have a common jammer map, else jammers only apply to objects!
	if (pos.y < 0.0f)
		return (los_.sonar().InSight(pos, allyTeam) && !(!los_.config.separateJammers && los_.sonarJammer().InSight(pos, 0)));

	return (los_.radar().InSight(pos, allyTeam) && !(!los_.config.separateJammers && los_.jammer().InSight(pos, 0)));
}

bool Sim::IsPosInJammer(const Vec3& pos, int allyTeam) const {
	if (!los_.enabled) return false;
	const int jammerAlly = los_.config.separateJammers ? allyTeam : 0;

	// (UPSTREAM-SYNC 586b1cd9a, 2026.09.03: the radar jammer only; InSonarJammer is its own)
	if (pos.y < 0.0f && !EngineAtLeast(kEngine2026_09_03)) return los_.sonarJammer().InSight(pos, jammerAlly);

	return los_.jammer().InSight(pos, jammerAlly);
}

bool Sim::IsUnitInJammer(const Unit& unit, int allyTeam) const {
	if (!los_.enabled) return false;
	if (allyTeam == unit.allyTeam) return false;

	const int jammerAlly = los_.config.separateJammers ? unit.allyTeam : 0;

	if (UnitIsUnderWater(unit) && !EngineAtLeast(kEngine2026_09_03)) return los_.sonarJammer().InSight(unit.pos, jammerAlly);
	return los_.jammer().InSight(unit.pos, jammerAlly);
}

// CLosHandler::InSonarJammer(const CUnit*) (UPSTREAM-SYNC 586b1cd9a, 2026.09.03)
bool Sim::IsUnitInSonarJammer(const Unit& unit, int allyTeam) const {
	if (!los_.enabled) return false;
	if (allyTeam == unit.allyTeam) return false;
	const int jammerAlly = los_.config.separateJammers ? unit.allyTeam : 0;
	return los_.sonarJammer().InSight(unit.pos, jammerAlly);
}

bool Sim::IsUnitInRadar(const Unit& unit, int allyTeam) const {
	if (!los_.enabled) return true;
	// unit is discoverable by sonar
	if (unit.inWater) {
		// (from 2026.09.03 the sonar jammer, explicitly; before, InJammer chose by depth)
		const bool jammed = EngineAtLeast(kEngine2026_09_03) ? IsUnitInSonarJammer(unit, allyTeam) : IsUnitInJammer(unit, allyTeam);
		if ((!unit.los.sonarStealth || unit.beingBuilt) && los_.sonar().InSight(unit.pos, allyTeam) && !jammed)
			return true;
	}

	// unit is completely submerged, only sonar can see it
	if (UnitIsUnderWater(unit)) return false;

	// radar stealth
	if (unit.los.stealth && !unit.beingBuilt) return false;

	return (los_.radar().InSight(unit.pos, allyTeam) && !IsUnitInJammer(unit, allyTeam));
}

bool Sim::IsUnitInLos(const Unit& unit, int allyTeam) const {
	if (!los_.enabled) return true;
	if (allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	// NOTE: units are treated differently than world objects in two ways:
	//   1. they can be cloaked (has to be checked BEFORE all other cases)
	//   2. when underwater, they are only considered to be in LOS if they
	//      are also in radar ("sonar") coverage if requireSonarUnderWater
	if (los_.config.alwaysVisibleOverridesCloaked) {
		if (unit.los.alwaysVisible) return true;
		if (unit.los.isCloaked && unit.allyTeam != allyTeam) return false;
	} else {
		if (unit.los.isCloaked && unit.allyTeam != allyTeam) return false;
		if (unit.los.alwaysVisible) return true;
	}

	// isCloaked always overrides globalLOS
	if (los_.globalLOS[size_t(allyTeam)]) return true;

	if (unit.useAirLos) return (los_.airLos().InSight(unit.pos, allyTeam) || los_.airLos().InSight(unit.pos + unit.speed, allyTeam));

	if (los_.config.requireSonarUnderWater) {
		if (UnitIsUnderWater(unit) && !IsUnitInRadar(unit, allyTeam)) return false;
	}

	return (los_.los().InSight(unit.pos, allyTeam) || los_.los().InSight(unit.pos + unit.speed, allyTeam));
}

bool Sim::IsUnitInAirLos(const Unit& unit, int allyTeam) const {
	if (!los_.enabled) return true;
	if (allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	if (los_.config.alwaysVisibleOverridesCloaked) {
		if (unit.los.alwaysVisible) return true;
		if (unit.los.isCloaked && unit.allyTeam != allyTeam) return false;
	} else {
		if (unit.los.isCloaked && unit.allyTeam != allyTeam) return false;
		if (unit.los.alwaysVisible) return true;
	}

	if (los_.globalLOS[size_t(allyTeam)]) return true;

	if (los_.config.requireSonarUnderWater) {
		if (UnitIsUnderWater(unit) && !IsUnitInRadar(unit, allyTeam)) return false;
	}

	return los_.airLos().InSight(unit.pos, allyTeam);
}

// ---- CUnit::losStatus --------------------------------------------------------

unsigned Sim::UnitLosStatus(const Unit& unit, int allyTeam) const {
	if (!los_.enabled || !unit.los.inited) return LOS_ALL_BITS;
	if (allyTeam < 0 || size_t(allyTeam) >= unit.los.losStatus.size()) return 0;
	return unit.los.losStatus[size_t(allyTeam)];
}

void Sim::PushLosEvent(LosEvent::Type type, int unit, int allyTeam, const Vec3& pos, float strength) {
	LosEvent ev;
	ev.type = type;
	ev.frame = frame_;
	ev.unit = unit;
	ev.allyTeam = allyTeam;
	ev.pos = pos;
	ev.strength = strength;
	los_.events.push_back(ev);
}

std::vector<LosEvent> Sim::TakeLosEvents() {
	std::vector<LosEvent> out;
	out.swap(los_.events);
	return out;
}

// CUnit::SetLosStatus
void Sim::UnitSetLosStatus(Unit& u, int at, unsigned newStatus) {
	const int unitId = u.id;
	const unsigned currStatus = u.los.losStatus[size_t(at)];
	const unsigned diffBits = (currStatus ^ newStatus);
	// (a listener may create units from inside a call: the unit table does not
	// move once a listener is set, but go through the id all the same)
	const auto status = [&]() -> uint8_t* {
		Unit* unit = Find(unitId);
		return (unit != nullptr && size_t(at) < unit->los.losStatus.size()) ? &unit->los.losStatus[size_t(at)] : nullptr;
	};

	// add to the state before running the callins
	//
	// note that is not symmetric: UnitEntered* and UnitLeft* are
	// after-the-fact events, yet the Left* call-ins would still see the old
	// state without first clearing the IN{LOS, RADAR} bit
	u.los.losStatus[size_t(at)] = uint8_t(currStatus | newStatus);

	if (diffBits) {
		if (diffBits & LOS_INLOS) {
			if (newStatus & LOS_INLOS) {
				PushLosEvent(LosEvent::EnteredLos, unitId, at);
				if (listener_ != nullptr) listener_->UnitEnteredLos(unitId, at);
			} else {
				// clear before sending the event
				if (uint8_t* s = status()) *s = uint8_t(*s & ~LOS_INLOS);
				PushLosEvent(LosEvent::LeftLos, unitId, at);
				if (listener_ != nullptr) listener_->UnitLeftLos(unitId, at);
			}
		}

		if (diffBits & LOS_INRADAR) {
			if (newStatus & LOS_INRADAR) {
				PushLosEvent(LosEvent::EnteredRadar, unitId, at);
				if (listener_ != nullptr) listener_->UnitEnteredRadar(unitId, at);
			} else {
				// clear before sending the event
				if (uint8_t* s = status()) *s = uint8_t(*s & ~LOS_INRADAR);
				PushLosEvent(LosEvent::LeftRadar, unitId, at);
				if (listener_ != nullptr) listener_->UnitLeftRadar(unitId, at);
			}
		}
	}

	// remove from the state after running the callins
	if (uint8_t* s = status()) *s = uint8_t(*s & newStatus);
}

// CUnit::CalcLosStatus
unsigned Sim::UnitCalcLosStatus(const Unit& u, int at) const {
	const unsigned currStatus = u.los.losStatus[size_t(at)];

	unsigned newStatus = currStatus;
	const unsigned mask = ~(currStatus >> LOS_MASK_SHIFT);

	if (IsUnitInLos(u, at)) {
		newStatus |= (mask & (LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR));
	} else if (IsUnitInRadar(u, at)) {
		newStatus |= (mask & LOS_INRADAR);
		newStatus &= ~(mask & LOS_INLOS);
	} else {
		newStatus &= ~(mask & (LOS_INLOS | LOS_INRADAR | LOS_CONTRADAR));
	}

	return newStatus & 0xffu;
}

// CUnit::UpdateLosStatus
void Sim::UnitUpdateLosStatus(Unit& u, int at) {
	const unsigned currStatus = u.los.losStatus[size_t(at)];
	if ((currStatus & LOS_ALL_MASK_BITS) == LOS_ALL_MASK_BITS) return;   // no need to update, all changes are masked
	UnitSetLosStatus(u, at, UnitCalcLosStatus(u, at));
}

// CUnitHandler::UpdateUnitLosStates
void Sim::UpdateUnitLosStates() {
	if (!los_.enabled) return;
	for (size_t i = 0; i < active_.size(); ++i) {
		const int id = active_[i];
		for (int at = 0; at < los_.config.numAllyTeams; ++at) {
			Unit* u = Find(id);
			if (u == nullptr || !u->los.inited) break;
			UnitUpdateLosStatus(*u, at);
		}
	}
}

// CUnit::GetErrorVector
Vec3 Sim::UnitErrorVector(const Unit& unit, int argAllyTeam) const {
	// (Recoil: false indicates a LuaHandle without full read access)
	if (los_.enabled && (argAllyTeam < 0 || argAllyTeam >= los_.config.numAllyTeams))
		return (unit.posErrorVector * los_.baseRadarErrorSize * 2.0f);

	const bool atErrorMask = (!los_.enabled || !unit.los.inited) ? true : (unit.los.posErrorBit[size_t(argAllyTeam)] != 0);
	const unsigned atSightMask = UnitLosStatus(unit, argAllyTeam);

	const int isVisible = 2 * ((atSightMask & LOS_INLOS) != 0 || AlliedAllyTeams(argAllyTeam, unit.allyTeam));   // in LOS or allied, no error
	const int seenGhost = 4 * ((atSightMask & LOS_PREVLOS) != 0 && unit.los.leavesGhost);                        // seen ghosted immobiles, no error
	const int isOnRadar = 8 * ((atSightMask & LOS_INRADAR) != 0);                                               // current radar contact

	float errorMult = 0.0f;

	switch (isVisible | seenGhost | isOnRadar) {
		case 0: { errorMult = los_.baseRadarErrorSize * 2.0f; } break;                       // !isVisible && !seenGhost && !isOnRadar
		case 8: { errorMult = los_.radarErrorSizes[size_t(argAllyTeam)]; } break;            // !isVisible && !seenGhost &&  isOnRadar
		default: {} break;                                                                   // ( isVisible ||  seenGhost)
	}

	return (unit.posErrorVector * errorMult * float(atErrorMask));
}

// ---- CLosHandler::Update -----------------------------------------------------

// ILosType::UpdateUnit, up to where it has a radius, a height and a square
void Sim::LosUpdateUnit(ILosType& lt, Unit& u) {
	const ILosType::LosType type = lt.type;
	int& uli = u.los.los[size_t(type)];

	// NOTE:
	//   when stunned, units can in principle still be given on/off commands
	const bool sightOnly = (type == ILosType::LOS_TYPE_LOS) || (type == ILosType::LOS_TYPE_AIRLOS);
	const bool noSensors = (!u.activated || u.stunned);
	if (!sightOnly && noSensors) {
		// block any type of radar/jammer coverage when deactivated
		lt.RemoveUnit(uli, false, frame_);
		return;
	}

	/* No point processing LoS, but units can still be cloaked
	 * or underwater, so the other sensors must still be handled */
	if (sightOnly && los_.globalLOS[size_t(u.allyTeam)]) return;

	// GetRadius
	int radius = 0;
	switch (type) {
		case ILosType::LOS_TYPE_LOS:          radius = (u.los.losRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_AIRLOS:       radius = (u.los.airLosRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_RADAR:        radius = (u.los.radarRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_SONAR:        radius = (u.los.sonarRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_JAMMER:       radius = (u.los.jammerRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_SEISMIC:      radius = (u.los.seismicRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_SONAR_JAMMER: radius = (u.los.sonarJamRadius / SQUARE_SIZE) >> lt.mipLevel; break;
		case ILosType::LOS_TYPE_COUNT: break;
	}
	// (most units have few of the seven sensors: nothing to see with and nothing
	// held is nothing to do)
	if (radius <= 0 && uli < 0) return;

	const Vec3 losPos = UnitMidPos(u);
	// GetHeight
	float height = 0.0f;
	if (lt.algoType != ILosType::LOS_ALGO_CIRCLE) {
		const SensorDef d = SensorDefOf(*u.def);
		const float emitHeight = (type == ILosType::LOS_TYPE_LOS || type == ILosType::LOS_TYPE_AIRLOS) ? d.losHeight : d.radarHeight;
		const float losHeight = std::max(losPos.y + emitHeight, 0.0f);
		const int bucketSize = 1 << (lt.mipLevel + 2);
		height = (float(ToInt(losHeight) / bucketSize) + 0.5f) * float(bucketSize);   // save losHeight in buckets
	}
	int baseX, baseY;
	lt.PosToSquare(losPos, baseX, baseY);
	int allyteam = u.allyTeam;

	// jammers share all the same map independent of the allyTeam
	if (type == ILosType::LOS_TYPE_JAMMER || type == ILosType::LOS_TYPE_SONAR_JAMMER) allyteam *= int(los_.config.separateJammers);

	lt.UpdateUnit(uli, u.allyTeam, allyteam, radius, height, baseX, baseY);
}

// CLosHandler::UnitDestroyed (delayed) / UnitReverseBuilt / UnitTaken
void Sim::LosRemoveUnit(Unit& u, bool delayed) {
	if (!los_.enabled || !u.los.inited) return;
	for (ILosType& lt : los_.types) lt.RemoveUnit(u.los.los[size_t(lt.type)], delayed, frame_);
}

// ~CUnit: a unit deleted while it still holds instances (a host removing it
// on the spot) lets go of them as a dying one does; a switched-on targeting
// facility stops counting
void Sim::LosUnitDeleted(Unit& u) {
	if (!los_.enabled || !u.los.inited) return;
	LosRemoveUnit(u, true);
	LosTargfacActivated(u, false);
}

// CUnit::Activate / Deactivate / ~CUnit: a targeting facility halves its ally
// team's radar error while it is switched on
void Sim::LosTargfacActivated(Unit& u, bool on) {
	if (!los_.enabled || !u.los.inited) return;
	if (on == u.los.targfacCounted) return;
	if (!SensorDefOf(*u.def).targfac) return;
	u.los.targfacCounted = on;
	float& size = los_.radarErrorSizes[size_t(u.allyTeam)];
	if (on) size /= los_.baseRadarErrorMult; else size *= los_.baseRadarErrorMult;
}

void Sim::LosUpdate() {
	if (!los_.enabled) return;
	for (ILosType& lt : los_.types) {
		for (size_t i = 0; i < active_.size(); ++i) {
			Unit& u = units_[size_t(active_[i])];
			if (!u.los.inited) continue;
			// (CLosHandler hears UnitDestroyed and UnitReverseBuilt as they
			// happen and lets go of the unit's instances then, a dead unit's
			// after 1.5 seconds; nothing reads the maps between the event and
			// this update of the same frame, so they are let go here)
			if (u.isDead) { lt.RemoveUnit(u.los.los[size_t(lt.type)], true, frame_); continue; }
			if (u.beingBuilt) { lt.RemoveUnit(u.los.los[size_t(lt.type)], false, frame_); continue; }
			LosUpdateUnit(lt, u);
		}
		lt.Update(frame_);
	}
}

// CBasicMapDamage::RecalcArea: readMap->UpdateHeightMapSynced (the mip levels
// of the center heights), then losHandler->UpdateHeightMapSynced
void Sim::LosUpdateHeightMapSynced(int x1, int z1, int x2, int z2) {
	if (!los_.enabled) return;
	// CReadMap::UpdateHeightMapSynced's centerRect
	const int cx1 = std::max(x1 - 1, 0), cz1 = std::max(z1 - 1, 0);
	const int cx2 = std::min(x2 + 1, map_.mapx - 1), cz2 = std::min(z2 + 1, map_.mapy - 1);
	UpdateMipHeightmaps(map_.center, los_.mipCenterHeightMaps, map_.mapx, map_.mapy, cx1, cz1, cx2, cz2);
	for (ILosType& lt : los_.types) lt.UpdateHeightMapSynced(x1, z1, x2, z2, frame_);
}

// CUnit::DoSeismicPing after its two draws: who hears it, and where
void Sim::LosSeismicPing(Unit& u, float rx, float rz, float pingSize) {
	if (!los_.enabled || !u.los.inited) return;
	const Vec3 rndVec(rx, 0.0f, rz);
	const int unitId = u.id;
	for (int a = 0; a < los_.config.numAllyTeams; ++a) {
		const Unit* unit = GetUnit(unitId);
		if (unit == nullptr) return;
		if (!los_.seismic().InSight(unit->pos, a)) continue;

		const Vec3 errVec = rndVec * los_.radarErrorSizes[size_t(a)];
		const Vec3 pingPos = unit->pos + errVec;

		PushLosEvent(LosEvent::SeismicPing, unitId, a, pingPos, pingSize);
		if (listener_ != nullptr) listener_->UnitSeismicPing(unitId, a, pingPos, pingSize);
	}
}

// ---- what Lua sets -----------------------------------------------------------

bool Sim::SetGlobalLos(int allyTeam, bool on) {
	if (!los_.enabled || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	los_.globalLOS[size_t(allyTeam)] = on;
	return true;
}

bool Sim::GetGlobalLos(int allyTeam) const {
	if (!los_.enabled) return true;
	if (allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	return los_.globalLOS[size_t(allyTeam)] != 0;
}

// LuaSyncedCtrl::SetUnitLosMask: "prevents the engine from updating" the bits
bool Sim::SetUnitLosMask(int unitId, int allyTeam, unsigned mask) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->los.inited || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	const unsigned state = u->los.losStatus[size_t(allyTeam)];
	u->los.losStatus[size_t(allyTeam)] = uint8_t(((mask & 0xfu) << LOS_MASK_SHIFT) | (state & 0x0fu));
	UnitSetLosStatus(*u, allyTeam, UnitCalcLosStatus(*u, allyTeam));
	return true;
}

// LuaSyncedCtrl::SetUnitLosState: the state bits, through SetLosStatus (events)
bool Sim::SetUnitLosState(int unitId, int allyTeam, unsigned state) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->los.inited || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	const unsigned curr = u->los.losStatus[size_t(allyTeam)];
	UnitSetLosStatus(*u, allyTeam, (curr & 0xf0u) | (state & 0x0fu));
	return true;
}

bool Sim::SetUnitSensorRadius(int unitId, int type, int& radius) {
	Unit* u = Find(unitId);
	if (u == nullptr || !u->los.inited) return false;
	radius = std::clamp(radius, 0, MAX_UNIT_SENSOR_RADIUS);
	UnitLosState& s = u->los;
	switch (type) {
		case ILosType::LOS_TYPE_LOS: s.realLosRadius = radius; UnitChangeLos(*u); radius = s.losRadius; break;
		case ILosType::LOS_TYPE_AIRLOS: s.realAirLosRadius = radius; UnitChangeLos(*u); radius = s.airLosRadius; break;
		case ILosType::LOS_TYPE_RADAR: s.radarRadius = radius; break;
		case ILosType::LOS_TYPE_SONAR: s.sonarRadius = radius; break;
		case ILosType::LOS_TYPE_SEISMIC: s.seismicRadius = radius; break;
		case ILosType::LOS_TYPE_JAMMER: s.jammerRadius = radius; break;
		case ILosType::LOS_TYPE_SONAR_JAMMER: s.sonarJamRadius = radius; break;
		default: return false;
	}
	return true;
}

int Sim::GetUnitSensorRadius(int unitId, int type) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr) return 0;
	const UnitLosState& s = u->los;
	switch (type) {
		case ILosType::LOS_TYPE_LOS: return s.losRadius;
		case ILosType::LOS_TYPE_AIRLOS: return s.airLosRadius;
		case ILosType::LOS_TYPE_RADAR: return s.radarRadius;
		case ILosType::LOS_TYPE_SONAR: return s.sonarRadius;
		case ILosType::LOS_TYPE_SEISMIC: return s.seismicRadius;
		case ILosType::LOS_TYPE_JAMMER: return s.jammerRadius;
		case ILosType::LOS_TYPE_SONAR_JAMMER: return s.sonarJamRadius;
		default: return 0;
	}
}

bool Sim::SetUnitStealth(int unitId, bool stealth) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->los.stealth = stealth;
	return true;
}

bool Sim::SetUnitSonarStealth(int unitId, bool sonarStealth) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->los.sonarStealth = sonarStealth;
	return true;
}

bool Sim::SetUnitSeismicSignature(int unitId, float signature) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->los.seismicSignature = signature;
	return true;
}

bool Sim::SetUnitAlwaysVisible(int unitId, bool alwaysVisible) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	u->los.alwaysVisible = alwaysVisible;
	return true;
}

bool Sim::SetUnitLeavesGhost(int unitId, bool leavesGhost) {
	Unit* u = Find(unitId);
	if (u == nullptr || !los_.config.ghostedBuildings) return false;
	u->los.leavesGhost = leavesGhost;
	return true;
}

float Sim::GetAllyTeamRadarErrorSize(int allyTeam) const {
	if (!los_.enabled || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return 0.0f;
	return los_.radarErrorSizes[size_t(allyTeam)];
}

bool Sim::SetAllyTeamRadarErrorSize(int allyTeam, float size) {
	if (!los_.enabled || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	los_.radarErrorSizes[size_t(allyTeam)] = size;
	return true;
}

// ---- the state hash ----------------------------------------------------------

void Sim::HashLos(StateSink& sink) const {
	if (!los_.enabled) return;
	sink.Part([this](StateSink& part) {
	for (const ILosType& lt : los_.types) lt.Hash(part);
	part.Count(los_.globalLOS.size());
	for (const uint8_t g : los_.globalLOS) part.Mix(g);
	for (const float f : los_.radarErrorSizes) part.Mix(HashBits(f));
	part.Mix(HashBits(los_.baseRadarErrorSize)); part.Mix(HashBits(los_.baseRadarErrorMult));
	for (const int id : active_) {
		const UnitLosState& s = units_[size_t(id)].los;
		for (const int li : s.los) part.Mix(uint32_t(li));
		part.Mix(uint32_t(s.realLosRadius), uint32_t(s.realAirLosRadius), uint32_t(s.losRadius), uint32_t(s.airLosRadius), uint32_t(s.radarRadius), uint32_t(s.sonarRadius), uint32_t(s.jammerRadius), uint32_t(s.sonarJamRadius), uint32_t(s.seismicRadius), HashBits(s.seismicSignature), HashBits(s.decloakDistance), uint32_t(s.stealth) | (uint32_t(s.sonarStealth) << 1) | (uint32_t(s.alwaysVisible) << 2) | (uint32_t(s.leavesGhost) << 3)
		    | (uint32_t(s.wantCloak) << 4) | (uint32_t(s.isCloaked) << 5) | (uint32_t(s.targfacCounted) << 6) | (uint32_t(s.inited) << 7));
		part.Count(s.losStatus.size());
		part.MixBytes(s.losStatus.data(), s.losStatus.size());
		part.Count(s.posErrorBit.size());
		part.MixBytes(s.posErrorBit.data(), s.posErrorBit.size());
	}
	});
}

}  // namespace barsim

namespace barsim {

// LuaSyncedCtrl::SetUnitPosErrorParams: null leaves a value as it is
bool Sim::SetUnitPosErrorParams(int unitId, const Vec3* vector, const Vec3* delta, const int* nextUpdate, int allyTeam, const bool* bit) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (vector != nullptr) u->posErrorVector = *vector;
	if (delta != nullptr) u->posErrorDelta = *delta;
	if (nextUpdate != nullptr) u->nextPosErrorUpdate = *nextUpdate;
	if (bit != nullptr && u->los.inited && allyTeam >= 0 && size_t(allyTeam) < u->los.posErrorBit.size()) u->los.posErrorBit[size_t(allyTeam)] = *bit;
	return true;
}

bool Sim::GetUnitPosErrorBit(int unitId, int allyTeam) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr || !u->los.inited || allyTeam < 0 || size_t(allyTeam) >= u->los.posErrorBit.size()) return true;
	return u->los.posErrorBit[size_t(allyTeam)] != 0;
}

// LuaSyncedCtrl::SetRadarErrorParams' base size and multiplier
void Sim::SetBaseRadarError(float size, float mult) {
	los_.baseRadarErrorSize = size;
	los_.baseRadarErrorMult = mult;
}

// LuaSyncedCtrl::AddUnitSeismicPing: CUnit::DoSeismicPing(pingSize), draws included
bool Sim::AddUnitSeismicPing(int unitId, float pingSize) {
	Unit* u = Find(unitId);
	if (u == nullptr) return false;
	if (pingSize <= 0.0f) return true;
	const float rx = 0.5f - rng_.NextFloat();
	const float rz = 0.5f - rng_.NextFloat();
	LosSeismicPing(*u, rx, rz, pingSize);
	return true;
}

}  // namespace barsim

namespace barsim {

// ---- for a client -------------------------------------------------------------

// One byte per square of the LOS map (LosGridSize), row by row from z = 0:
// LOS_GRID_* bits, sampled at the square's center on the ground (so a square
// under water shows sonar, as CLosHandler::InRadar(pos) answers).
bool Sim::GetLosGrid(int allyTeam, std::vector<uint8_t>& out, int& width, int& height) const {
	if (!los_.enabled || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return false;
	const ILosType& lt = los_.los();
	width = lt.sizeX;
	height = lt.sizeY;
	out.resize(size_t(width) * size_t(height));
	const float div = float(lt.mipDiv);
	for (int z = 0; z < height; ++z) {
		for (int x = 0; x < width; ++x) {
			const float px = (float(x) + 0.5f) * div, pz = (float(z) + 0.5f) * div;
			const Vec3 pos(px, map_.HeightReal(px, pz), pz);
			out[size_t(z) * size_t(width) + size_t(x)] = uint8_t(
				(IsPosInLos(pos, allyTeam) ? LOS_GRID_LOS : 0) | (IsPosInAirLos(pos, allyTeam) ? LOS_GRID_AIRLOS : 0) |
				(IsPosInRadar(pos, allyTeam) ? LOS_GRID_RADAR : 0) | (IsPosInJammer(pos, allyTeam) ? LOS_GRID_JAMMED : 0));
		}
	}
	return true;
}

bool Sim::LosGridSize(int& width, int& height, int& squareElmos) const {
	if (!los_.enabled) return false;
	width = los_.los().sizeX;
	height = los_.los().sizeY;
	squareElmos = los_.los().mipDiv;
	return true;
}

// Changes whenever GetLosGrid(allyTeam) may answer differently.
uint32_t Sim::LosGridRevision(int allyTeam) const {
	if (!los_.enabled || allyTeam < 0 || allyTeam >= los_.config.numAllyTeams) return 0;
	uint32_t rev = los_.globalLOS[size_t(allyTeam)] ? 0x80000000u : 0u;
	for (const ILosType& lt : los_.types) rev += lt.mapRevision[size_t(allyTeam)];
	// (with one jammer map for everyone it is ally team 0's)
	if (!los_.config.separateJammers && allyTeam != 0) rev += los_.jammer().mapRevision[0] + los_.sonarJammer().mapRevision[0];
	return rev;
}

// What an ally team knows of a unit, and where it believes the unit is.
bool Sim::GetUnitVisibility(int unitId, int allyTeam, UnitVisibility& out) const {
	const Unit* u = GetUnit(unitId);
	if (u == nullptr) return false;
	const unsigned status = UnitLosStatus(*u, allyTeam);
	const bool allied = AlliedAllyTeams(allyTeam, u->allyTeam);
	out.inLos = allied || (status & LOS_INLOS) != 0;
	out.inRadar = allied || (status & LOS_INRADAR) != 0;
	out.prevLos = allied || (status & LOS_PREVLOS) != 0;
	out.contRadar = allied || (status & LOS_CONTRADAR) != 0;
	// CLuaHandle's "typed": the ally team knows what the unit is
	out.typed = out.inLos || (out.prevLos && out.contRadar);
	out.ghost = !out.inLos && out.prevLos && u->los.leavesGhost;
	out.cloaked = u->los.isCloaked;
	out.pos = UnitMidPos(*u) + UnitErrorVector(*u, allyTeam);
	return true;
}

}  // namespace barsim
