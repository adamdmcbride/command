// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What a unit keeps about being carried by another and carrying others:
// CUnit's transport members (Sim/Units/Unit.h). The rules are in transport.cpp.
#pragma once

#include <cstdint>
#include <vector>

namespace commandsim {

// CUnit::TransportedUnit
struct TransportedUnit {
	int unitId = -1;
	int piece = -1;                     // script piece it hangs on; -1 = hidden inside ("void")
};

struct TransportState {
	int transporterId = -1;             // transport that the unit is currently in
	std::vector<TransportedUnit> transported;
	int capacityUsed = 0;
	float massUsed = 0.0f;
	// id of transport that the unit is about to be {un}loaded by
	int loadingTransportId = -1;
	int unloadingTransportId = -1;
	bool requestRemoveUnloadTransportId = false;
	// CSolidObject::PSTATE_BIT_INVOID, and what SetVoidState pushed
	bool inVoid = false;
	bool savedProjCollidable = true, savedRayCollidable = true, savedSolidObjects = true, savedIgnoreHits = false;
	// CUnit::Drop: falling (PSTATE_BIT_FALLING), and how fast
	bool falling = false;
	float fallSpeed = 0.2f;
};

}  // namespace commandsim
