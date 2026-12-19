// Command Engine planetary simulation (GPL v2 or later).
#pragma once

#include "commandsim/planet.h"

namespace commandsim {

// The initial center is periapsis. The tangent is the direction of travel there.
// Positions use system space. Unit poses stay in planet space.
struct CommandEngineOrbit {
	DVec3 initial, focus, tangent;
	int periodFrames = 0;
	double eccentricity = 0.0;
	int parent = -1;  // Parent-local coordinates when orbiting another planet.
	double mass = 0;  // PA system mass; zero for layouts without gravity-well transfers.
	// Optional non-integral period and orbital phase at match time zero.
	double exactPeriodFrames = 0;
	double epochMeanAnomaly = 0;
	double Period() const { return exactPeriodFrames > 0 ? exactPeriodFrames : periodFrames; }
	bool Valid() const;
	DVec3 Center(int frame) const;
	// Evaluate an ellipse at a supplied orbital phase, in radians. The caller owns the clock.
	DVec3 CenterAtMeanAnomaly(double mean) const;
};

// Powered departure from a planet's gravity well. Frames are relative to the match clock.
struct CommandEngineDeparture {
	int orderFrame = -1;
	int parkingFrame = 0;
	double departureRate = 0, parkingRate = 0;
	CommandEngineOrbit ellipse, circle;
	DVec3 normal;
	bool Plan(const CommandEngineOrbit& initial, double parkingRadius, int order);
	DVec3 Position(const CommandEngineOrbit& initial, int frame) const;
	bool OutwardCrossing(DVec3 previous, DVec3 current, DVec3 outward) const;
};

enum class TransferStage { None, Escape, StellarTransfer, StellarParking, TargetTransfer, FinalGuidance, PoweredGuidance };

struct CommandEngineTransferArc {
	TransferStage stage = TransferStage::None;
	int start = 0;
	double firstMean = 0, rate = 0;
	CommandEngineOrbit shape;
	bool Begin(TransferStage next, DVec3 radial, DVec3 normal, double targetRadius,
	           const CommandEngineOrbit& reference, int frame);
	CommandEngineOrbit Facing(DVec3 periapsis) const;
	void AlignAtEntry(DVec3 position, DVec3 periapsis);
	DVec3 Position(int frame) const { return shape.CenterAtMeanAnomaly(firstMean+rate*(frame-start)); }
};

double CommandEngineSurfaceDistance(DVec3 a, DVec3 b, double radius);

}  // namespace commandsim
