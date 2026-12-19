#include "command_powers.h"

#include <godot_cpp/classes/json.hpp>

using namespace godot;

extern "C" {
void *cb_new();
void cb_free(void *);
void *cb_copy(const void *);
void cb_become(void *, const void *);
size_t cb_said(const void *, char *, size_t);
bool cb_define(void *, const char *, size_t);
uint32_t cb_add(void *, const char *, size_t);
void cb_remove(void *, uint32_t);
bool cb_save(void *, uint32_t);
int32_t cb_use(void *, uint32_t, const char *, size_t);
bool cb_block(void *, uint32_t, const char *, size_t, bool);
double cb_is(void *, uint32_t, const char *, size_t);
double cb_number(void *, uint32_t, const char *, size_t);
bool cb_change(void *, uint32_t, const char *, size_t, double);
bool cb_buff(void *, uint32_t, const char *, size_t, double);
void cb_step(void *, double);
uint32_t cb_next(void *);
}

// What a call takes for some words.
#define WORDS(text) text.get_data(), size_t(text.length())

CommandPowers::CommandPowers() :
		powers(cb_new()) {}
CommandPowers::~CommandPowers() {
	cb_free(powers);
}
std::shared_ptr<void> CommandPowers::keep() const {
	return std::shared_ptr<void>(cb_copy(powers), cb_free);
}
void CommandPowers::go_back(const void *to) {
	cb_become(powers, to);
}
String CommandPowers::said() const {
	CharString text;
	const size_t length = cb_said(powers, nullptr, 0);
	ERR_FAIL_COND_V(text.resize_uninitialized(length + 1) != OK, String());
	cb_said(powers, text.ptrw(), length);
	text.ptrw()[length] = 0;
	return String::utf8(text.get_data(), length);
}
bool CommandPowers::define(const Dictionary &some, const Dictionary &buffs) {
	Dictionary all;
	all["powers"] = some;
	all["buffs"] = buffs;
	const CharString text = JSON::stringify(all, "", true, true).utf8();
	ERR_FAIL_COND_V_MSG(!cb_define(powers, WORDS(text)), false, said());
	return true;
}
int64_t CommandPowers::add(const Variant &what) {
	const CharString text = (what.get_type() == Variant::STRING ? String(what) : JSON::stringify(what, "", true, true)).utf8();
	const uint32_t id = cb_add(powers, WORDS(text));
	ERR_FAIL_COND_V_MSG(id == 0, 0, said());
	return id;
}
void CommandPowers::remove(int64_t id) {
	cb_remove(powers, uint32_t(id));
}
bool CommandPowers::use(int64_t id, const String &power) {
	const CharString name = power.utf8();
	const int32_t did = cb_use(powers, uint32_t(id), WORDS(name));
	ERR_FAIL_COND_V_MSG(did < 0, false, said());
	return did > 0;
}
void CommandPowers::block(int64_t id, const String &power, bool yes) {
	const CharString name = power.utf8();
	ERR_FAIL_COND_MSG(!cb_block(powers, uint32_t(id), WORDS(name), yes), said());
}
String CommandPowers::state(int64_t id, const String &power) const {
	const CharString name = power.utf8();
	ERR_FAIL_COND_V_MSG(cb_is(powers, uint32_t(id), WORDS(name)) < 0, String(), said());
	return said();
}
double CommandPowers::left(int64_t id, const String &power) const {
	const CharString name = power.utf8();
	const double left = cb_is(powers, uint32_t(id), WORDS(name));
	ERR_FAIL_COND_V_MSG(left < 0, 0, said());
	return left;
}
double CommandPowers::number(int64_t id, const String &of) const {
	const CharString name = of.utf8();
	const double x = cb_number(powers, uint32_t(id), WORDS(name));
	ERR_FAIL_COND_V_MSG(Math::is_nan(x), 0, said());
	return x;
}
void CommandPowers::change(int64_t id, const String &of, double by) {
	const CharString name = of.utf8();
	ERR_FAIL_COND_MSG(!cb_change(powers, uint32_t(id), WORDS(name), by), said());
}
void CommandPowers::buff(int64_t id, const String &of, double seconds) {
	const CharString name = of.utf8();
	ERR_FAIL_COND_MSG(!cb_buff(powers, uint32_t(id), WORDS(name), seconds), said());
}
void CommandPowers::step(double seconds) {
	cb_step(powers, seconds);
	// what begins because of these is told too, but not without end
	for (int i = 0; i < 1000; i++) {
		const uint32_t id = cb_next(powers);
		if (id == 0) {
			return;
		}
		const Array what = JSON::parse_string(said());
		emit_signal(bool(what[1]) ? "began" : "ended", int64_t(id), what[0]);
	}
}
String CommandPowers::save(int64_t id) const {
	ERR_FAIL_COND_V_MSG(!cb_save(powers, uint32_t(id)), String(), said());
	return said();
}

void CommandPowers::_bind_methods() {
	ClassDB::bind_method(D_METHOD("define", "powers", "buffs"), &CommandPowers::define, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("add", "what"), &CommandPowers::add);
	ClassDB::bind_method(D_METHOD("remove", "id"), &CommandPowers::remove);
	ClassDB::bind_method(D_METHOD("use", "id", "power"), &CommandPowers::use);
	ClassDB::bind_method(D_METHOD("block", "id", "power", "yes"), &CommandPowers::block, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("state", "id", "power"), &CommandPowers::state);
	ClassDB::bind_method(D_METHOD("left", "id", "power"), &CommandPowers::left);
	ClassDB::bind_method(D_METHOD("number", "id", "name"), &CommandPowers::number);
	ClassDB::bind_method(D_METHOD("change", "id", "name", "by"), &CommandPowers::change);
	ClassDB::bind_method(D_METHOD("buff", "id", "name", "seconds"), &CommandPowers::buff, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("step", "seconds"), &CommandPowers::step);
	ClassDB::bind_method(D_METHOD("save", "id"), &CommandPowers::save);
	ADD_SIGNAL(MethodInfo("began", PropertyInfo(Variant::INT, "id"), PropertyInfo(Variant::STRING, "power")));
	ADD_SIGNAL(MethodInfo("ended", PropertyInfo(Variant::INT, "id"), PropertyInfo(Variant::STRING, "power")));
}
