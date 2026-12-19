// The last touch to a model made in code: no two parts quite alike, edges worn, corners dark, leaves; and all of it one material, drawn at once.
#pragma once
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/core/class_db.hpp>

class CommandFinish : public godot::RefCounted {
	GDCLASS(CommandFinish, godot::RefCounted);

protected:
	static void _bind_methods();

public:
	static godot::Ref<godot::ArrayMesh> mesh(const godot::Ref<godot::Mesh> &from, const godot::Dictionary &how);
	static godot::Ref<godot::ShaderMaterial> material(bool leaves);
	static godot::TypedArray<godot::ArrayMesh> gathered(const godot::TypedArray<godot::ArrayMesh> &meshes, const godot::TypedArray<godot::Transform3D> &places, const godot::PackedInt32Array &into, int count);
	static void evening(double much);
	static void snow(double much);
	static godot::PackedStringArray stuffs();
	static void forget();
};
