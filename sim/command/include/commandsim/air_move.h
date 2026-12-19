// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// What an aircraft's mover holds besides AMoveType's own members (which are in
// GroundMover: goalPos, oldPos, maxSpeed, maxWantedSpeed, progress):
// AAirMoveType and CHoverAirMoveType (Sim/MoveTypes), same names.
#pragma once

#include <cstdint>

#include "commandsim/fmath.h"

namespace commandsim {

// AAirMoveType::AircraftState
enum class AircraftState : uint8_t { Landed = 0, Flying = 1, Landing = 2, Crashing = 3, Takeoff = 4, Hovering = 5 };
// AAirMoveType::CollisionState
enum class AirCollisionState : uint8_t { NoUnit = 0, Direct = 1, Nearby = 2 };
// CHoverAirMoveType::FlyState
enum class AirFlyState : uint8_t { Cruising = 0, Circling = 1, Attacking = 2, Landing = 3 };

struct AirMover {
	// ---- AAirMoveType ----
	AircraftState aircraftState = AircraftState::Landed;
	AirCollisionState collisionState = AirCollisionState::NoUnit;
	// goalpos to resume flying to after landing
	Vec3 oldGoalPos;
	Vec3 reservedLandingPos{-1.0f, -1.0f, -1.0f};
	float landRadiusSq = 0.0f;
	float wantedHeight = 80.0f;
	float orgWantedHeight = 0.0f;       // to reset altitude back
	float accRate = 1.0f;
	float decRate = 1.0f;
	float altitudeRate = 3.0f;
	bool collide = true;                // mods can use this to disable plane collisions
	bool autoLand = true;
	bool dontLand = false;
	bool useSmoothMesh = false;         // controls use of smoothGround for determining altitude
	bool canSubmerge = false;
	bool floatOnWater = false;
	int lastCollidee = -1;              // unit found to be dangerously close to our path

	// ---- CHoverAirMoveType ----
	AirFlyState flyState = AirFlyState::Cruising;
	bool bankingAllowed = true;
	bool airStrafe = true;
	bool wantToStop = false;            // set on StopMoving, to be able to not stop if a new order comes directly after
	float goalDistance = 1.0f;          // used when circling something
	float currentBank = 0.0f;
	float currentPitch = 0.0f;
	float turnRate = 1.0f;
	float maxDrift = 1.0f;
	Vec3 wantedSpeed;
	Vec3 deltaSpeed;                    // used to determine banking (since it is the current acceleration)
	Vec3 circlingPos;
	Vec3 randomWind;                    // buffets the plane when idling
	bool forceHeading = false;          // force the aircraft to turn toward specific heading (for transports)
	int16_t wantedHeading = 0;
	int16_t forcedHeading = 0;
	int waitCounter = 0;                // need to pause between circling steps
	int lastMoveRate = 0;               // scripts expect moverate functions to be called
	// ---- CStrafeAirMoveType ----
	int maneuverBlockTime = 0;
	int maneuverState = 0;
	int maneuverSubState = 0;
	bool loopbackAttack = false;
	bool isFighter = false;
	float wingDrag = 0.07f;
	float wingAngle = 0.1f;
	float invDrag = 0.995f;
	float crashDrag = 0.995f;           // actually the invDrag of crashDrag
	float frontToSpeed = 0.04f;
	float speedToFront = 0.01f;
	float myGravity = 0.8f;
	float maxBank = 0.55f;
	float maxPitch = 0.35f;
	float turnRadius = 150.0f;
	float maxAileron = 0.04f;
	float maxElevator = 0.02f;
	float maxRudder = 0.01f;
	float attackSafetyDistance = 0.0f;
	// used while landing and crashing
	float crashAileron = 0.0f;
	float crashElevator = 0.0f;
	float crashRudder = 0.0f;
	float lastRudderPos[2] = {0.0f, 0.0f};
	float lastElevatorPos[2] = {0.0f, 0.0f};
	float lastAileronPos[2] = {0.0f, 0.0f};

	// ---- CAirCAI ----
	int targetAge = 0;
	int lastPC1 = -1;
	int lastPC2 = -1;

	bool useHeading = false;            // AMoveType::useHeading: only a transport sets it
};

}  // namespace commandsim
