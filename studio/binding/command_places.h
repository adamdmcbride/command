// A world too big to hold at once.
#pragma once
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>

#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <vector>

class CommandPlaces : public godot::Node3D {
	GDCLASS(CommandPlaces, godot::Node3D);

	struct Kind {
		godot::String path;
		godot::Ref<godot::PackedScene> scene; // while one is near
		godot::Ref<godot::ArrayMesh> far; // what it looks like from far off
		bool asked = false, drawn = false;
		int near = 0;
	};
	struct Place {
		int kind = 0;
		godot::Transform3D at;
		double reach = 0;
		uint64_t node = 0;
		int slot = -1;
		std::tuple<int, int, int> cell;
		bool gone = false;
	};
	// One kind's places in one part of the world: one draw a material.
	struct Cell {
		godot::Ref<godot::MultiMesh> copies;
		std::vector<int> places;
	};
	std::vector<Kind> kinds;
	std::vector<Place> places;
	std::map<std::tuple<int, int, int>, Cell> cells;
	std::set<std::tuple<int, int, int>> changed;
	godot::Vector3 eye;

	bool ask(Kind &kind, bool wait);
	void look(Kind &kind, const godot::Ref<godot::PackedScene> &scene);
	void lay(const std::tuple<int, int, int> &which);
	void show(int id, bool far);
	void come(int id);
	void go(int id);
	void turn(int most);

protected:
	static void _bind_methods();

public:
	int put(const godot::String &scene, const godot::Transform3D &at, double reach);
	void take(int id);
	godot::Node3D *node(int id) const;
	int loaded() const;
	void wait();
	void _process(double) override;
};
