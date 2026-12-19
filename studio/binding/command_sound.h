#pragma once
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>

struct Sound;

class CommandSound : public godot::RefCounted {
	GDCLASS(CommandSound, godot::RefCounted);

	Sound *sound;
	godot::String own_name;
	double own_again = 0; // seconds apart that a ready sound repeats
	void change(uint32_t kind, double x, double y = 0);
	size_t make(double again);

protected:
	static void _bind_methods();

public:
	CommandSound();
	~CommandSound();
	void tone(const godot::String &voice, double hz, double seconds);
	void tune(const godot::String &voice, const godot::String &notes, double beat);
	void ready(const godot::String &name, int seed);
	void start_at(double seconds);
	void slide(double times);
	void wobble(double often, double half_steps);
	void swell(double rise, double fall);
	void louder(double times);
	void low(double from, double to);
	void high(double hz);
	void rough(double much);
	void echo(double after, double much);
	void room(double seconds, double much);
	godot::Ref<godot::AudioStreamWAV> stream(double again);
	godot::String heard();
	static godot::String hear(const godot::Ref<godot::AudioStreamWAV> &stream);
};
