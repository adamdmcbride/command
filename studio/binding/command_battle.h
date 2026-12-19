// Battles of thousands of units: movement, weapons, building, economy and sight, the same on every machine. ../../sim/core does it.
#pragma once
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <memory>

class CommandBattle : public godot::RefCounted {
	GDCLASS(CommandBattle, godot::RefCounted);

	struct Inside;
	std::unique_ptr<Inside> in;
	bool order(const godot::PackedInt32Array &units, int id, std::initializer_list<float> with, bool queue);
	bool go(const godot::PackedInt32Array &units, int id, const godot::Vector2 &to, bool queue);

protected:
	static void _bind_methods();

public:
	CommandBattle();
	~CommandBattle();
	bool start(const godot::Dictionary &battle);
	bool add_team(int64_t team, int64_t side, double metal, double energy);
	int64_t add_unit(const godot::String &name, int64_t team, const godot::Vector2 &at, double degrees);
	void remove_unit(int64_t unit);
	bool move(const godot::PackedInt32Array &units, const godot::Vector2 &to, bool queue);
	bool fight(const godot::PackedInt32Array &units, const godot::Vector2 &to, bool queue);
	bool patrol(const godot::PackedInt32Array &units, const godot::Vector2 &to, bool queue);
	bool attack(const godot::PackedInt32Array &units, int64_t target, bool queue);
	bool guard(const godot::PackedInt32Array &units, int64_t who, bool queue);
	bool repair(const godot::PackedInt32Array &units, int64_t who, bool queue);
	bool build(const godot::PackedInt32Array &units, const godot::String &name, const godot::Vector2 &at, int64_t facing, bool queue);
	bool make(int64_t factory, const godot::String &name, int64_t count);
	bool stop(const godot::PackedInt32Array &units);
	bool give_order(int64_t unit, int64_t id, const godot::PackedFloat32Array &with, int64_t options);
	void step(int64_t frames);
	godot::PackedInt64Array step_hashes(int64_t frames);
	int64_t get_frame() const;
	int64_t get_hash() const;
	double get_height(const godot::Vector2 &at) const;
	godot::PackedInt32Array get_units() const;
	godot::Dictionary get_unit(int64_t unit, int64_t side) const;
	godot::Dictionary get_team(int64_t team) const;
	godot::Dictionary get_view(int64_t side) const;
	godot::Array take_events();
};
