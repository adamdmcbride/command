#pragma once
#include "command_again.h"

#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>

struct World;
struct Ways;

// The world of a CommandPhysics; null for anything else.
World *command_world(godot::Object *physics);

// Finds ways over a ground, and moves crowds along them (see src/paths/README.md).
class CommandPaths : public godot::RefCounted, public CommandKept {
	GDCLASS(CommandPaths, godot::RefCounted)
	Ways *ways = nullptr;

protected:
	static void _bind_methods();

public:
	~CommandPaths();
	std::shared_ptr<void> keep() const override;
	void go_back(const void *to) override;
	Ways *get_ways() const { return ways; }
	bool setup(const godot::Vector3 &corner, const godot::Vector2 &size, double cell, int64_t floors);
	int64_t add_size(double radius, double height, double slope, double step);
	bool set_heights(const godot::PackedFloat32Array &heights);
	void add_physics(const godot::Ref<godot::RefCounted> &physics);
	int64_t add_box(const godot::Vector3 &size, const godot::Transform3D &at);
	void remove_box(int64_t box);
	void set_wall(const godot::Vector3 &from, const godot::Vector3 &to, bool wall);
	void set_cost(const godot::Vector3 &from, const godot::Vector3 &to, int64_t cost);
	int64_t add_link(const godot::Vector3 &from, const godot::Vector3 &to, bool both, int64_t kind);
	void remove_link(int64_t link);
	godot::PackedVector3Array find(int64_t size, const godot::Vector3 &from, const godot::Vector3 &to, bool near);
	bool is_clear(int64_t size, const godot::Vector3 &from, const godot::Vector3 &to);
	int64_t add_agent(int64_t size, const godot::Vector3 &at, double speed);
	void remove_agent(int64_t agent);
	void set_walker(int64_t agent, int64_t walker);
	void set_speed(int64_t agent, double speed);
	void go(const godot::PackedInt32Array &agents, const godot::Vector3 &to);
	void stop(int64_t agent);
	void set_budget(int64_t places);
	void step(double seconds, const godot::Ref<godot::RefCounted> &physics);
	godot::Vector3 get_position(int64_t agent) const;
	godot::Vector3 get_velocity(int64_t agent) const;
	int64_t get_state(int64_t agent) const;
	int64_t get_link(int64_t agent) const;
	godot::PackedInt32Array get_arrived() const;
	godot::PackedFloat32Array get_buffer(int64_t first, int64_t count, double up) const;
	int64_t get_count() const;
	int64_t get_hash() const;
};
