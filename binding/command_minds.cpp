// Command Engine's game AI as the class CommandMinds (see src/minds/README.md).
#include "command_floats.h"
#include "command_again.h"
#include "command_paths.h"

#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

using namespace godot;

struct Mind;
extern "C" {
Mind *ci_new();
void ci_free(Mind *);
Mind *ci_copy(const Mind *);
void ci_become(Mind *, const Mind *);
const char *ci_read(Mind *, const char *, size_t, size_t *len);
uint32_t ci_add(Mind *, const char *tree, size_t, const char *kind, size_t, const float *at);
void ci_remove(Mind *, uint32_t);
void ci_place(Mind *, uint32_t, const float *at, const float *facing);
void ci_body(Mind *, uint32_t, uint32_t body);
void ci_senses(Mind *, uint32_t, float sight, float cos, float hearing, const char *kinds, size_t);
void ci_set(Mind *, uint32_t, const char *fact, size_t, uint32_t kind, double number, const float *place, const char *words, size_t);
uint32_t ci_get(Mind *, uint32_t, const char *fact, size_t, double *number, float *place, const char **words, size_t *len);
void ci_noise(Mind *, const float *at, float far, const char *kind, size_t, uint32_t by);
void ci_think(Mind *, float, const World *, Ways *);
size_t ci_started(const Mind *, uint32_t *, size_t most);
const char *ci_act(Mind *, uint32_t, size_t *with, size_t *len);
const char *ci_with_name(Mind *, uint32_t, size_t, size_t *len);
uint32_t ci_with(Mind *, uint32_t, size_t, double *number, float *place, const char **words, size_t *len);
void ci_finish(Mind *, uint32_t, bool worked);
const char *ci_why(Mind *, uint32_t, size_t *len);
const char *ci_trace(Mind *, uint32_t, size_t *len);
}

namespace {
// A text given back: its length comes with the call, so the call is made first.
template <typename Call>
String said(Call call) {
	size_t len = 0;
	const char *words = call(&len);
	return String::utf8(words, len);
}
// A value given back.
template <typename Call>
Variant value(Call call) {
	double number = 0;
	float place[3] = {};
	const char *words = nullptr;
	size_t len = 0;
	switch (call(&number, place, &words, &len)) {
		case 1:
			return number;
		case 2:
			return String::utf8(words, len);
		case 3:
			return Vector3(place[0], place[1], place[2]);
		default:
			return Variant();
	}
}
} // namespace

class CommandMinds : public RefCounted, public CommandKept {
	GDCLASS(CommandMinds, RefCounted)
	Mind *mind = ci_new();

public:
	~CommandMinds() { ci_free(mind); }
	std::shared_ptr<void> keep() const override { return std::shared_ptr<Mind>(ci_copy(mind), ci_free); }
	void go_back(const void *to) override { ci_become(mind, static_cast<const Mind *>(to)); }

	String read(String text) {
		const CharString utf8 = text.utf8();
		return said([&](size_t *len) { return ci_read(mind, utf8.get_data(), utf8.length(), len); });
	}
	int64_t add(String tree, String kind, Vector3 at) {
		const CharString a = tree.utf8(), b = kind.utf8();
		ERR_FAIL_COND_V_MSG(a.length() == 0, -1, "a mind needs the name of a tree");
		const uint32_t id = ci_add(mind, a.get_data(), a.length(), b.get_data(), b.length(), F3(at));
		ERR_FAIL_COND_V_MSG(id == UINT32_MAX, -1, "there is no mind called " + tree);
		return id;
	}
	int64_t add_thing(String kind, Vector3 at) {
		const CharString b = kind.utf8();
		return ci_add(mind, nullptr, 0, b.get_data(), b.length(), F3(at));
	}
	void remove(int64_t id) { ci_remove(mind, id); }
	void place(int64_t id, Vector3 at, Vector3 facing) { ci_place(mind, id, F3(at), F3(facing)); }
	void set_body(int64_t id, int64_t body) { ci_body(mind, id, body); }
	void set_senses(int64_t id, double sight, double degrees, double hearing, PackedStringArray kinds) {
		const CharString all = String("\n").join(kinds).utf8();
		ci_senses(mind, id, sight, Math::cos(Math::deg_to_rad(degrees * 0.5)), hearing, all.get_data(), all.length());
	}
	void set_fact(int64_t id, String fact, Variant to) {
		const CharString name = fact.utf8();
		CharString words;
		uint32_t kind = 0;
		double number = 0;
		Vector3 at;
		switch (to.get_type()) {
			case Variant::NIL:
				break;
			case Variant::BOOL:
				kind = bool(to) ? 1 : 0;
				number = 1;
				break;
			case Variant::INT:
			case Variant::FLOAT:
				kind = 1;
				number = to;
				break;
			case Variant::VECTOR3:
				kind = 3;
				at = to;
				break;
			case Variant::STRING:
			case Variant::STRING_NAME:
				kind = 2;
				words = String(to).utf8();
				break;
			default:
				ERR_FAIL_MSG("a fact is a number, a text, a Vector3, true, false or null");
		}
		ci_set(mind, id, name.get_data(), name.length(), kind, number, F3(at), words.get_data(), words.length());
	}
	Variant get_fact(int64_t id, String fact) const {
		const CharString name = fact.utf8();
		return value([&](double *n, float *p, const char **w, size_t *len) { return ci_get(mind, id, name.get_data(), name.length(), n, p, w, len); });
	}
	void noise(Vector3 at, double far, String kind, int64_t by) {
		const CharString b = kind.utf8();
		ci_noise(mind, F3(at), far, b.get_data(), b.length(), by < 0 ? UINT32_MAX : uint32_t(by));
	}
	void think(double seconds, Ref<RefCounted> through) {
		CommandPaths *paths = Object::cast_to<CommandPaths>(through.ptr());
		ci_think(mind, seconds, command_world(through.ptr()), paths ? paths->get_ways() : nullptr);
	}
	PackedInt32Array get_started() const {
		PackedInt32Array all;
		all.resize(ci_started(mind, nullptr, 0));
		ci_started(mind, reinterpret_cast<uint32_t *>(all.ptrw()), all.size());
		return all;
	}
	String get_action(int64_t id) const {
		size_t with;
		return said([&](size_t *len) { return ci_act(mind, id, &with, len); });
	}
	Dictionary get_args(int64_t id) const {
		Dictionary all;
		size_t with, len;
		ci_act(mind, id, &with, &len);
		for (size_t i = 0; i < with; i++) {
			const String name = said([&](size_t *l) { return ci_with_name(mind, id, i, l); });
			all[name] = value([&](double *n, float *p, const char **w, size_t *l) { return ci_with(mind, id, i, n, p, w, l); });
		}
		return all;
	}
	void finish(int64_t id, bool worked) { ci_finish(mind, id, worked); }
	String get_why(int64_t id) const {
		return said([&](size_t *len) { return ci_why(mind, id, len); });
	}
	String get_trace(int64_t id) const {
		return said([&](size_t *len) { return ci_trace(mind, id, len); });
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("read", "text"), &CommandMinds::read);
		ClassDB::bind_method(D_METHOD("add", "mind", "kind", "position"), &CommandMinds::add);
		ClassDB::bind_method(D_METHOD("add_thing", "kind", "position"), &CommandMinds::add_thing);
		ClassDB::bind_method(D_METHOD("remove", "id"), &CommandMinds::remove);
		ClassDB::bind_method(D_METHOD("place", "id", "position", "facing"), &CommandMinds::place, DEFVAL(Vector3()));
		ClassDB::bind_method(D_METHOD("set_body", "id", "body"), &CommandMinds::set_body);
		ClassDB::bind_method(D_METHOD("set_senses", "id", "sight", "degrees", "hearing", "kinds"), &CommandMinds::set_senses, DEFVAL(PackedStringArray()));
		ClassDB::bind_method(D_METHOD("set_fact", "id", "fact", "value"), &CommandMinds::set_fact);
		ClassDB::bind_method(D_METHOD("get_fact", "id", "fact"), &CommandMinds::get_fact);
		ClassDB::bind_method(D_METHOD("noise", "position", "far", "kind", "by"), &CommandMinds::noise, DEFVAL(-1));
		ClassDB::bind_method(D_METHOD("think", "seconds", "through"), &CommandMinds::think, DEFVAL(Ref<RefCounted>()));
		ClassDB::bind_method(D_METHOD("get_started"), &CommandMinds::get_started);
		ClassDB::bind_method(D_METHOD("get_action", "id"), &CommandMinds::get_action);
		ClassDB::bind_method(D_METHOD("get_args", "id"), &CommandMinds::get_args);
		ClassDB::bind_method(D_METHOD("finish", "id", "worked"), &CommandMinds::finish, DEFVAL(true));
		ClassDB::bind_method(D_METHOD("get_why", "id"), &CommandMinds::get_why);
		ClassDB::bind_method(D_METHOD("get_trace", "id"), &CommandMinds::get_trace);
	}
};

void register_command_minds() { GDREGISTER_CLASS(CommandMinds); }
