// Wind for any tree or grass mesh: a material, so it works on single plants and on a MultiMesh of thousands alike.
#pragma once
#include "common.h"

#include <godot_cpp/classes/material.hpp>

namespace command {
class CommandPlantMaterial : public ShaderMaterial {
	GDCLASS(CommandPlantMaterial, ShaderMaterial)
public:
	CommandPlantMaterial();
	~CommandPlantMaterial();
	static Ref<CommandPlantMaterial> from(const Ref<Material> &material);
	// way: along x and z; strength: 0 none, 1 a gale.
	void set_wind(const Vector2 &way, double strength);
	// The same from a wind in metres a second, gusts and all: what a weather part hands over. 20 m/s is a gale.
	void set_air(const Vector3 &wind);
	void blow(const Vector3 &wind, const Vector2 &blown); // how far that wind has gone is told, rather than worked out
	static void set_air_everywhere(const Vector3 &wind); // for every plant material there is, and those made later
	// metres between gusts, metres a second, and 0 (steady) to 1 (all gusts)
	void set_gusts(double metres, double speed, double amount);
	// the mesh's height from its foot at y = 0; stiffness above 1 bends less; flutter of leaves and twigs
	void set_plant(double height, double stiffness, double flutter);
	void set_two_sided(bool v);
	void set_clock(double seconds); // below 0: the engine's own time
	static void forget();

protected:
	static void _bind_methods();

private:
	Vector2 way = Vector2(1, 0), gone;
	double strength = 0.5, gust_speed = 12.0, clock = -1.0;
	bool two_sided = false;

	void pick(); // the shader that does no more than is asked
	void change(const Vector2 &way, double gust_speed);
};
void plants_in_wind(const Vector3 &wind, const Vector3 &blown);
Vector3 wind_now();
} // namespace command
