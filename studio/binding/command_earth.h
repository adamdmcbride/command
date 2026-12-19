// Land that can be dug, with caves: Zylann's godot_voxel, set up and dressed.
#pragma once
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/orm_material3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

class CommandEarth : public godot::Node3D {
	GDCLASS(CommandEarth, godot::Node3D);

	godot::Node3D *land = nullptr, *eye = nullptr; // a VoxelLodTerrain, and the VoxelViewer it is made around
	godot::Ref<godot::RefCounted> tool;
	godot::Ref<godot::ShaderMaterial> look;
	godot::PackedFloat32Array done; // five numbers a change: what, where, how big
	godot::PackedFloat32Array first; // its heights when made: rows of `across`, `apart` metres between them
	int across = 0;
	double apart = 1;
	// for a CommandPhysics: pieces of the land as it is now, made where its bodies go
	godot::Ref<godot::RefCounted> physics, mesher, piece;
	godot::AABB bounds;
	godot::HashMap<godot::Vector3i, uint32_t> pieces; // the body of each; NO_BODY: nothing to touch there
	void touch(const godot::Vector3i &at);
	void let_go();
	void change(int what, const godot::Vector3 &at, double radius);

protected:
	static void _bind_methods();

public:
	~CommandEarth() { let_go(); }
	void make(const godot::PackedFloat32Array &heights, int wide, double cell, double caves, int seed);
	void dig(const godot::Vector3 &at, double radius) { change(0, at, radius); }
	void fill(const godot::Vector3 &at, double radius) { change(1, at, radius); }
	void tunnel(const godot::PackedVector3Array &places, double radius);
	godot::Variant hit(const godot::Vector3 &from, const godot::Vector3 &to) const;
	bool solid(const godot::Vector3 &at) const;
	bool is_drawn(const godot::Vector3 &at) const;
	void set_surfaces(const godot::Ref<godot::ORMMaterial3D> &top, const godot::Ref<godot::ORMMaterial3D> &earth, const godot::Ref<godot::ORMMaterial3D> &rock);
	godot::PackedFloat32Array save() const { return done; }
	void load(const godot::PackedFloat32Array &saved);
	void set_physics(const godot::Ref<godot::RefCounted> &physics);
	void _process(double) override;
	void _physics_process(double) override;
};
