// Command Engine planetary simulation (GPL v2 or later).
#pragma once
#include "commandsim/planet.h"

namespace commandsim {

DVec3 CommandEngineArc(DVec3 from, DVec3 to, double fraction);

struct CommandEngineFlight {
	int from = -1, to = -1;
	int launch = 0, leave = 0, enter = 0, land = 0;
	DVec3 origin, destination;
	double startHeight = 0, endHeight = 0;

	bool Active() const { return from >= 0; }
	int PlanetAt(int frame) const;
	DVec3 Position(int frame, DVec3 source, double r1, DVec3 target, double r2) const;
};

} // namespace commandsim
