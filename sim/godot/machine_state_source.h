// machine_state.h for GDScript (foundation/machine_state_v1.gd asks it).
#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <memory>

#include "machine_state.h"

class MachineStateSource : public godot::RefCounted {
	GDCLASS(MachineStateSource, godot::RefCounted)

public:
	// Reads a directory made to look like a Linux system instead (tests), so often.
	void open(const godot::String& root, int every_ms);
	// What was last read; {} until something was. Never waits for a read. An unknown
	// number is -1.
	godot::Dictionary latest();

protected:
	static void _bind_methods();

private:
	std::unique_ptr<machine::MachineWatch> watch_;
};
