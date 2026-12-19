// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What a unit definition says about flying (UnitDef's aircraft and transport
// members, same names and defaults). Read from the "air" object of a flying
// definition in defs.json (defs_air.cpp; sim/oracle/export_air_defs.py), and
// the transport members of a ground or sea transport from its "transport"
// object (no BAR unit has one).
#pragma once

namespace barsim {

struct AirDef {
	bool present = false;             // the definition has an "air" object
	bool canSubmerge = false;
	bool collide = true;
	bool hoverAttack = false;
	bool airStrafe = true;
	bool bankingAllowed = true;
	bool useSmoothMesh = true;
	bool canLoopbackAttack = false;
	bool factoryHeadingTakeoff = true;
	float wantedHeight = 0.0f;        // cruiseAltitude
	float verticalSpeed = 3.0f;
	float dlHoverFactor = -1.0f;      // airHoverFactor; >= 0: does not land
	float wingDrag = 0.07f;
	float wingAngle = 0.08f;
	float frontToSpeed = 0.1f;
	float speedToFront = 0.07f;
	float myGravity = 0.4f;
	float crashDrag = 0.005f;
	float maxBank = 0.8f;
	float maxPitch = 0.45f;
	float turnRadius = 500.0f;
	float maxAileron = 0.015f;
	float maxElevator = 0.01f;
	float maxRudder = 0.004f;
	int transportCapacity = 0;
	int transportSize = 0;
	float transportMass = 100000.0f;
	float loadingRadius = 220.0f;
	int minTransportSize = 0;
	float minTransportMass = 0.0f;
	float unloadSpread = 5.0f;
	float fallSpeed = 0.2f;
	int transportUnloadMethod = 0;    // 0 land, 1 drop, 2 land and release all (BAR: 0 everywhere)
	bool isFirePlatform = false;      // what it carries may shoot
	bool releaseHeld = false;         // what it carries outlives it
	// lane M (R-0277): the transportee's own fall speed under UNLOAD_DROP
	// (0: the transport's fallSpeed). Read for every definition, flying or not.
	float unitFallSpeed = 0.0f;
	// UnitDef::DontLand
	bool DontLand() const { return dlHoverFactor >= 0.0f; }
};

}  // namespace barsim
