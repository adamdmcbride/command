// Gameplay fields resolved from the installed build 124731 unit, tool and ammunition definitions.
#pragma once

#include <string_view>

namespace commandsim {

struct PlanetSiloSpec {
	const char* name;
	const char* platform;
	int health, structureMetal, ammoMetal;
	int metalPerSecond, energyPerSecond, capacity, cooldownFrames;
};

struct PlanetEconomySpec {
	const char *name, *armPlatform, *corePlatform, *legionPlatform;
	int health, structureMetal, energyIncome, energyStorage, metalStorage, metalPerDeposit;
};

struct PlanetFactorySpec {
	int health, metal, metalPerSecond, energyPerSecond, cooldownFrames, width, length, sight;
	double EnergyFor(double cost) const { return cost * energyPerSecond / metalPerSecond; }
};

struct PlanetCombatProductSpec {
	float health, metal, speed, acceleration, brake, turn, radius, height, sight;
	float range, rateOfFire, damage, velocity, lifetime, splash, fullSplash;
	bool seeking, aircraft;
	float splashDamage;
};

struct PlanetCommanderSpec {
	float health, metal, speed, acceleration, turn, radius, height, sight;
	float buildRange, metalPerSecond, energyPerSecond, metalIncome, energyIncome, metalStorage, energyStorage;
	float range, rateOfFire, damage, velocity, lifetime;
};

#include "commandsim/planet_structure_data.inc"

inline const PlanetFactorySpec* PlanetFactory(std::string_view name) {
	if (name == "vehicle_factory") return &VehicleFactory;
	if (name == "vehicle_factory_adv") return &AdvancedVehicleFactory;
	if (name == "air_factory") return &AirFactory;
	return nullptr;
}

inline bool IsImperialCommander(std::string_view name) {
	return name == "imperial_delta" || name == "imperial_invictus";
}

inline double PlanetBuildEnergy(std::string_view builder, double metal) {
	if (IsImperialCommander(builder)) return metal * ImperialDelta.energyPerSecond / ImperialDelta.metalPerSecond;
	if (const auto* factory = PlanetFactory(builder)) return factory->EnergyFor(metal);
	return -1;
}

inline const PlanetSiloSpec* PlanetSilo(std::string_view name) {
	for (const auto& spec : PlanetSilos)
		if (name == spec.name) return &spec;
	return nullptr;
}

} // namespace commandsim
