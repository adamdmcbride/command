// Conversations written in ink.
#pragma once
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

class CommandTalk : public godot::RefCounted {
	GDCLASS(CommandTalk, godot::RefCounted);

	void *talk;
	bool ask(const char *what, const godot::String &a, const godot::String &b, godot::String *said = nullptr) const;
	godot::PackedStringArray lines(const char *what) const;

protected:
	static void _bind_methods();

public:
	CommandTalk();
	~CommandTalk();
	bool start(const godot::String &ink, int64_t seed);
	godot::String say();
	godot::PackedStringArray choices() const { return lines("choices"); }
	godot::PackedStringArray tags() const { return lines("tags"); }
	void choose(int64_t which);
	void go(const godot::String &knot);
	godot::Variant value(const godot::String &name) const;
	void set_value(const godot::String &name, const godot::Variant &to);
	godot::String save() const;
	void load(const godot::String &saved);
};
