// BAR native simulation core (GPL v2 or later).
//
// What Command hands the simulation about its own units.
#pragma once

#include "barsim/defs.h"
#include "barsim/planet_sim.h"

namespace barsim {

// After the definitions are loaded (and again after the weapons are).
void GiveCommandUnits(DefTable& defs);
// PlanetSim::game
PlanetGame CommandPlanetGame();

}  // namespace barsim
