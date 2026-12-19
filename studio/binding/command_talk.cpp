#include "command_talk.h"

#include <godot_cpp/classes/file_access.hpp>

using namespace godot;

extern "C" {
void *ct_new();
void ct_free(void *);
const char *ct_ask(void *, const char *const texts[3], const size_t lengths[3], bool *good, size_t *length);
}

CommandTalk::CommandTalk() :
		talk(ct_new()) {}
CommandTalk::~CommandTalk() {
	ct_free(talk);
}

bool CommandTalk::ask(const char *what, const String &a, const String &b, String *said) const {
	const CharString w = String(what).utf8(), x = a.utf8(), y = b.utf8();
	const char *const texts[3] = { w.get_data(), x.get_data(), y.get_data() };
	const size_t lengths[3] = { size_t(w.length()), size_t(x.length()), size_t(y.length()) };
	bool good = false;
	size_t length = 0;
	const char *answer = ct_ask(talk, texts, lengths, &good, &length);
	const String text = String::utf8(answer, length);
	ERR_FAIL_COND_V_MSG(!good, false, text);
	if (said) {
		*said = text;
	}
	return true;
}

PackedStringArray CommandTalk::lines(const char *what) const {
	String said;
	ask(what, "", "", &said);
	return said.is_empty() ? PackedStringArray() : said.split("\n");
}

bool CommandTalk::start(const String &ink, int64_t seed) {
	String text = ink;
	if (ink.begins_with("res://") || ink.begins_with("user://")) {
		ERR_FAIL_COND_V_MSG(!FileAccess::file_exists(ink), false, "no file " + ink);
		text = FileAccess::get_file_as_string(ink);
	}
	return ask("start", text, String::num_int64(seed));
}
String CommandTalk::say() {
	String said;
	ask("say", "", "", &said);
	return said;
}
void CommandTalk::choose(int64_t which) {
	ask("choose", String::num_int64(which), "");
}
void CommandTalk::go(const String &knot) {
	ask("go", knot, "");
}
Variant CommandTalk::value(const String &name) const {
	String said;
	if (!ask("value", name, "", &said) || said.is_empty()) {
		return Variant();
	}
	const String rest = said.substr(1);
	switch (said[0]) {
		case 'b':
			return rest == "1";
		case 'i':
			return rest.to_int();
		case 'f':
			return rest.to_float();
		default:
			return rest;
	}
}
void CommandTalk::set_value(const String &name, const Variant &to) {
	switch (to.get_type()) {
		case Variant::BOOL:
			ask("set", name, bool(to) ? "b1" : "b0");
			return;
		case Variant::INT:
			ask("set", name, "i" + String::num_int64(to));
			return;
		case Variant::FLOAT:
			ask("set", name, "f" + String::num(to));
			return;
		case Variant::STRING:
		case Variant::STRING_NAME:
			ask("set", name, "s" + String(to));
			return;
		default:
			ERR_FAIL_MSG("ink keeps numbers, true or false, and text");
	}
}
String CommandTalk::save() const {
	String said;
	ask("save", "", "", &said);
	return said;
}
void CommandTalk::load(const String &saved) {
	ask("load", saved, "");
}

void CommandTalk::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start", "ink", "seed"), &CommandTalk::start, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("say"), &CommandTalk::say);
	ClassDB::bind_method(D_METHOD("choices"), &CommandTalk::choices);
	ClassDB::bind_method(D_METHOD("tags"), &CommandTalk::tags);
	ClassDB::bind_method(D_METHOD("choose", "which"), &CommandTalk::choose);
	ClassDB::bind_method(D_METHOD("go", "knot"), &CommandTalk::go);
	ClassDB::bind_method(D_METHOD("value", "name"), &CommandTalk::value);
	ClassDB::bind_method(D_METHOD("set_value", "name", "value"), &CommandTalk::set_value);
	ClassDB::bind_method(D_METHOD("save"), &CommandTalk::save);
	ClassDB::bind_method(D_METHOD("load", "saved"), &CommandTalk::load);
}
