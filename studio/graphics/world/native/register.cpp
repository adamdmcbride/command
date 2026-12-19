// Makes every class here known to Godot (binding/command_physics.cpp calls these).
#include "crowd.h"
#include "fog.h"
#include "flow.h"
#include "icons.h"
#include "ground.h"
#include "plants.h"

#include <godot_cpp/classes/project_settings.hpp>

using namespace command;

// What all the parts share.
class CommandWorld : public Object {
	GDCLASS(CommandWorld, Object)
public:
	// How many of the game's units make a metre, for games that do not count in metres; the effects and the weather
	// follow. Set it once, at the start: a change clears the effects there are.
	static void set_metre(double units) {
		ERR_FAIL_COND_MSG(!(units >= 1e-4 && units <= 1e4), "how many units a metre is: 0.0001 to 10000");
		if (float(units) != metre) {
			metre = units;
			Scale::get().changed();
			effects_take_metre();
		}
	}
	static double get_metre() { return metre; }

protected:
	static void _bind_methods() {
		ClassDB::bind_static_method("CommandWorld", D_METHOD("set_metre", "units"), &CommandWorld::set_metre);
		ClassDB::bind_static_method("CommandWorld", D_METHOD("get_metre"), &CommandWorld::get_metre);
	}
};

void register_command_world() {
	// the sun and the ambient light for a weak GPU's world shaders (sunlit.gdshaderinc): global uniforms, which the ground sets from the scene
	// (as settings, since the drawing has not started yet when this runs)
	const struct { const char *name; Vector4 value; } lights[] = { { "command_sun", Vector4(0.3f, 0.9f, 0.3f, 0.0f) }, { "command_sun_light", Vector4(1.0f, 0.95f, 0.85f, 0.0f) }, { "command_ambient", Vector4(0.25f, 0.27f, 0.32f, 0.0f) }, { "command_horizon", Vector4(0.4f, 0.5f, 0.65f, 0.0f) } };
	for (const auto &one : lights) {
		const String setting = String("shader_globals/") + one.name;
		if (!ProjectSettings::get_singleton()->has_setting(setting)) {
			Dictionary about;
			about["type"] = "vec4";
			about["value"] = one.value;
			ProjectSettings::get_singleton()->set_setting(setting, about);
		}
	}
	GDREGISTER_ABSTRACT_CLASS(CommandWorld);
	GDREGISTER_CLASS(CommandMotion);
	GDREGISTER_CLASS(CommandModelMaterial);
	GDREGISTER_CLASS(CommandCrowd);
	GDREGISTER_CLASS(CommandIcons);
	GDREGISTER_CLASS(CommandFog);
	GDREGISTER_CLASS(CommandGround);
	GDREGISTER_CLASS(CommandPlantMaterial);
}
void unregister_command_world() {
	CommandModelMaterial::forget();
	CommandIcons::forget();
	CommandFog::forget();
	CommandGround::forget();
	CommandFlow::forget();
	CommandPlantMaterial::forget();
}
