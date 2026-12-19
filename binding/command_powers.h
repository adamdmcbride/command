// Powers, numbers and buffs; src/powers does it.
#pragma once
#include "command_again.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

class CommandPowers : public godot::RefCounted, public CommandKept {
	GDCLASS(CommandPowers, godot::RefCounted);

	void *powers;
	godot::String said() const;

protected:
	static void _bind_methods();

public:
	CommandPowers();
	~CommandPowers();
	std::shared_ptr<void> keep() const override;
	void go_back(const void *to) override;
	bool define(const godot::Dictionary &powers, const godot::Dictionary &buffs);
	int64_t add(const godot::Variant &what);
	void remove(int64_t id);
	bool use(int64_t id, const godot::String &power);
	void block(int64_t id, const godot::String &power, bool yes);
	godot::String state(int64_t id, const godot::String &power) const;
	double left(int64_t id, const godot::String &power) const;
	double number(int64_t id, const godot::String &name) const;
	void change(int64_t id, const godot::String &name, double by);
	void buff(int64_t id, const godot::String &name, double seconds);
	void step(double seconds);
	godot::String save(int64_t id) const;
};
