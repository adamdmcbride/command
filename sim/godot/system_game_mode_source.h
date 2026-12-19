// system_game_mode.h for GDScript (foundation/game_mode_v1.gd asks it).
#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

class SystemGameMode : public godot::RefCounted {
	GDCLASS(SystemGameMode, godot::RefCounted)

public:
	// What is true now (see gamemode::Report); costs a few reads, not for every frame.
	godot::Dictionary report();
	// For a match: {"high_qos": bool, "linux_gamemode": bool}. Answers as report().
	godot::Dictionary begin(const godot::Dictionary& options);
	void end();
	// Windows: the calling thread joins or leaves MMCSS "Games"; elsewhere false.
	bool games_task_here(bool join);

protected:
	static void _bind_methods();
};
