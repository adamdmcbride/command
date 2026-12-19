// Sounds in games, made by calls, each on the part last started.
#include "command_sound.h"

#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

using namespace godot;

extern "C" {
Sound *cs_new();
void cs_free(Sound *);
bool cs_tone(Sound *, const char *voice, size_t, double hz, double seconds);
uint32_t cs_tune(Sound *, const char *voice, size_t, const char *notes, size_t, double beat);
bool cs_ready(Sound *, const char *name, size_t, uint32_t seed);
double cs_ready_again(const char *name, size_t);
bool cs_do(Sound *, uint32_t kind, double x, double y);
size_t cs_make(Sound *, double again);
void cs_read(const Sound *, float *);
size_t cs_heard(Sound *, const float *, size_t, double rate);
size_t cs_said(const Sound *, char *, size_t);
}

static String said(const Sound *sound) {
	char text[512];
	return String::utf8(text, cs_said(sound, text, sizeof(text)));
}

CommandSound::CommandSound() : sound(cs_new()) {}
CommandSound::~CommandSound() { cs_free(sound); }

void CommandSound::tone(const String &voice, double hz, double seconds) {
	const CharString v = voice.utf8();
	ERR_FAIL_COND_MSG(seconds <= 0, "a tone lasts more than 0 seconds");
	ERR_FAIL_COND_MSG(!cs_tone(sound, v.get_data(), v.length(), hz, seconds), "no voice \"" + voice + "\": sine, square, saw, triangle, string, bell or noise");
}
void CommandSound::tune(const String &voice, const String &notes, double beat) {
	const CharString v = voice.utf8(), n = notes.utf8();
	ERR_FAIL_COND_MSG(beat <= 0, "a beat lasts more than 0 seconds");
	const uint32_t bad = cs_tune(sound, v.get_data(), v.length(), n.get_data(), n.length(), beat);
	ERR_FAIL_COND_MSG(bad == 1, "no voice \"" + voice + "\": sine, square, saw, triangle, string, bell or noise");
	ERR_FAIL_COND_MSG(bad == 2, "not a note: \"" + said(sound) + "\"; they are like C4, F#3, Bb5*2, C4+E4 or -");
}
void CommandSound::ready(const String &name, int seed) {
	const CharString n = name.utf8();
	ERR_FAIL_COND_MSG(!cs_ready(sound, n.get_data(), n.length(), seed), "no ready sound \"" + name + "\": there are " + said(sound));
	own_name = name;
	own_again = cs_ready_again(n.get_data(), n.length());
}

void CommandSound::change(uint32_t kind, double x, double y) {
	ERR_FAIL_COND_MSG(!cs_do(sound, kind, x, y), "start with a sound: tone, tune or ready");
}
void CommandSound::start_at(double seconds) { change(0, seconds); }
void CommandSound::slide(double times) { change(1, times); }
void CommandSound::wobble(double often, double half_steps) { change(2, often, half_steps); }
void CommandSound::swell(double rise, double fall) { change(3, rise, fall); }
void CommandSound::louder(double times) { change(4, times); }
void CommandSound::low(double from, double to) { change(5, from, to > 0 ? to : from); }
void CommandSound::high(double hz) { change(6, hz); }
void CommandSound::rough(double much) { change(7, much); }
void CommandSound::echo(double after, double much) { change(8, after, much); }
void CommandSound::room(double seconds, double much) { change(9, seconds, much); }

size_t CommandSound::make(double again) {
	if (has_method("_make")) {
		Sound *old = sound;
		sound = cs_new();
		cs_free(old);
		const Ref<Resource> script = get_script();
		own_name = script->get_path().get_file().get_basename();
		call("_make");
	}
	return cs_make(sound, again < 0 ? own_again : again);
}

Ref<AudioStreamWAV> CommandSound::stream(double again) {
	PackedFloat32Array samples;
	samples.resize(make(again));
	cs_read(sound, samples.ptrw());
	PackedByteArray data;
	data.resize(samples.size() * 2);
	for (int64_t i = 0; i < samples.size(); i++) {
		data.encode_s16(i * 2, int(Math::round(samples[i] * 32767.0f)));
	}
	Ref<AudioStreamWAV> wav;
	wav.instantiate();
	wav->set_name(own_name);
	wav->set_format(AudioStreamWAV::FORMAT_16_BITS);
	wav->set_mix_rate(44100);
	wav->set_data(data);
	if ((again < 0 ? own_again : again) > 0) {
		wav->set_loop_mode(AudioStreamWAV::LOOP_FORWARD);
		wav->set_loop_end(samples.size());
	}
	return wav;
}

String CommandSound::heard() {
	PackedFloat32Array samples;
	samples.resize(make(-1));
	cs_read(sound, samples.ptrw());
	cs_heard(sound, samples.ptr(), samples.size(), 44100);
	return said(sound);
}

String CommandSound::hear(const Ref<AudioStreamWAV> &stream) {
	ERR_FAIL_COND_V_MSG(stream.is_null(), String(), "no wav to hear");
	const AudioStreamWAV::Format format = stream->get_format();
	ERR_FAIL_COND_V_MSG(format > AudioStreamWAV::FORMAT_16_BITS, String(), "only wavs that are not compressed can be heard");
	const PackedByteArray data = stream->get_data();
	const int wide = (format == AudioStreamWAV::FORMAT_16_BITS ? 2 : 1), across = wide * (stream->is_stereo() ? 2 : 1);
	PackedFloat32Array samples;
	samples.resize(data.size() / across);
	float *out = samples.ptrw();
	for (int64_t i = 0; i < samples.size(); i++) {
		float sum = 0;
		for (int at = 0; at < across; at += wide) {
			sum += wide == 2 ? data.decode_s16(i * across + at) / 32768.0f : data.decode_s8(i * across + at) / 128.0f;
		}
		out[i] = sum * wide / across;
	}
	Sound *ear = cs_new();
	cs_heard(ear, samples.ptr(), samples.size(), stream->get_mix_rate());
	const String words = said(ear);
	cs_free(ear);
	return words;
}

void CommandSound::_bind_methods() {
	ClassDB::bind_method(D_METHOD("tone", "voice", "hz", "seconds"), &CommandSound::tone);
	ClassDB::bind_method(D_METHOD("tune", "voice", "notes", "beat"), &CommandSound::tune, DEFVAL(0.25));
	ClassDB::bind_method(D_METHOD("ready", "name", "seed"), &CommandSound::ready, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("start_at", "seconds"), &CommandSound::start_at);
	ClassDB::bind_method(D_METHOD("slide", "times"), &CommandSound::slide);
	ClassDB::bind_method(D_METHOD("wobble", "often", "half_steps"), &CommandSound::wobble);
	ClassDB::bind_method(D_METHOD("swell", "rise", "fall"), &CommandSound::swell);
	ClassDB::bind_method(D_METHOD("louder", "times"), &CommandSound::louder);
	ClassDB::bind_method(D_METHOD("low", "from", "to"), &CommandSound::low, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("high", "hz"), &CommandSound::high);
	ClassDB::bind_method(D_METHOD("rough", "much"), &CommandSound::rough);
	ClassDB::bind_method(D_METHOD("echo", "after", "much"), &CommandSound::echo);
	ClassDB::bind_method(D_METHOD("room", "seconds", "much"), &CommandSound::room);
	ClassDB::bind_method(D_METHOD("stream", "again"), &CommandSound::stream, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("heard"), &CommandSound::heard);
	ClassDB::bind_static_method("CommandSound", D_METHOD("hear", "stream"), &CommandSound::hear);
}
