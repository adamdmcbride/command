// A world someone made (Command Asset Studio's "world" stage), opened from its folder: land, sea, sky, and every house and tree.
#pragma once
#include "../graphics/world/native/ground.h"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>

#include "command_surface.h"
#include <map>
#include <vector>

class CommandMap : public godot::Node3D {
	GDCLASS(CommandMap, godot::Node3D);
	friend class CommandWorldBuilder;

	struct Model {
		godot::Ref<godot::Mesh> mesh;
		std::vector<godot::Transform3D> places;
		std::vector<bool> floats;
		std::vector<godot::MultiMeshInstance3D *> nodes;
		godot::String kind;
		double tall = 0;
		int64_t made = 0; // content revision, or file time for older worlds
	};
	command::CommandGround *ground = nullptr;
	godot::Dictionary about;
	std::vector<std::pair<godot::String, Model>> models;
	std::map<godot::String, CommandSurface::Grain> grains;
	godot::PackedFloat32Array heights, metres;
	godot::PackedFloat32Array original_heights;
	godot::Ref<godot::Image> original_ground, original_mask;
	std::vector<godot::Vector2> corridor;
	bool touring = false;
	int wide = 0;
	double cell = 1, side = 0;

	bool landscape(const godot::PackedFloat32Array &read, const godot::Array &strokes);
	bool redraw(const godot::Array &strokes);
	void land(const godot::String &folder, const godot::Ref<godot::Image> &picture, const godot::Ref<godot::Image> &kinds);
	void edge(double low);
	void stand(const godot::String &folder, bool streaming);
	void clear_world();
	void update_watch(bool initial);
	bool load_world(const godot::String &folder, bool streaming);
	void sky();
	void dress(Model &model);
	godot::Array placements() const;
	Model *find(const godot::String &name);
	godot::String opened, shown, watched;
	godot::String revision, manifest_text;
	bool preview = false, pending = false, incomplete = false;
	int64_t land_made = 0, world_made = 0;
	double looked = 0;
	godot::MeshInstance3D *over = nullptr;

protected:
	static void _bind_methods();

public:
	bool open(const godot::String &folder);
	void watch(const godot::String &folder);
	godot::String watched_folder() const { return watched; }
	void _process(double delta) override;
	double height(const godot::Vector2 &at) const;
	godot::Dictionary get_about() const { return about; }
	godot::Node3D *get_ground() const { return ground; }
	godot::TypedArray<godot::Transform3D> places(const godot::String &kind) const;
	godot::PackedStringArray things() const;
	int add(const godot::String &thing, const godot::Transform3D &at);
	void move(const godot::String &thing, int which, const godot::Transform3D &at);
	void remove(const godot::String &thing, int which);
	bool save();
	void show_as(const godot::String &what);
	int64_t add_to(const godot::Ref<godot::RefCounted> &physics) const;
};
