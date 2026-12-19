// Things that break: a model cut into pieces, which fall and lie about, and in time are gone.
#pragma once
#include "command_model.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>

class CommandRubble : public godot::Node3D {
	GDCLASS(CommandRubble, godot::Node3D);

	struct Bit {
		godot::MeshInstance3D *node;
		size_t piece;
		int64_t body; // -1: going
		double scale, age;
		godot::Transform3D at;
		int wall = 0; // that it is part of; 0: none, it fell
		double mass = 0;
	};
	std::vector<CommandModel::Piece> pieces;
	std::vector<std::vector<godot::Vector3>> corners; // of each piece, from its middle
	std::vector<std::vector<size_t>> beside; // the pieces that each touches
	std::vector<Bit> bits; // oldest first
	int walls = 0;
	std::vector<std::vector<bool>> tied; // of each wall, its pieces that hold it up
	godot::Ref<godot::RefCounted> world;
	double whole = 0; // cubic metres
	double seconds = 10;
	uint32_t smashes = 0, chance = 1;

	void *handle() const;
	int64_t stand(size_t piece, const godot::Transform3D &at, double scale, double mass);
	void place(Bit &bit);
	Bit &put(size_t piece, const godot::Transform3D &at, double mass, int wall);
	void fly(Bit &bit, const godot::Vector3 &from, double speed, const godot::Vector3 &motion);
	void find_beside();

protected:
	static void _bind_methods();

public:
	void _physics_process(double delta) override;
	void _ready() override;
	void make(const godot::Ref<CommandModel> &model, const godot::Ref<godot::RefCounted> &world, int count, int seed);
	void smash(const godot::Transform3D &at, const godot::Vector3 &from, double speed, double mass, const godot::Vector3 &motion);
	int stand_up(const godot::Transform3D &at, double mass, const godot::PackedVector3Array &held);
	int hit(const godot::Vector3 &at, double radius, double speed);
	void clear();
	int get_count() const { return int(bits.size()); }
	void set_seconds(double to) { seconds = to; }
	double get_seconds() const { return seconds; }
};
