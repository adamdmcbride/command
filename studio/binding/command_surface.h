#pragma once
#include <godot_cpp/classes/orm_material3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>

class CommandSurface : public godot::RefCounted {
	GDCLASS(CommandSurface, godot::RefCounted);

protected:
	static void _bind_methods();

public:
	static godot::Ref<godot::ORMMaterial3D> make(const godot::String &name, const godot::Color &color, double worn, int seed) { return made(name, color, worn, seed, 1024); }
	// The same, so many dots a side.
	// Bakes one surface as ETC2 into a folder (for `ces build pi`); the file's name, or empty.
	static godot::String bake(const godot::String &name, const godot::Color &color, double worn, int seed, int side, const godot::String &folder);
	static godot::Ref<godot::ORMMaterial3D> made(const godot::String &name, const godot::Color &color, double worn, int seed, int side);
};
