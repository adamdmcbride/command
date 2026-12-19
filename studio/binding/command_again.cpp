// A game's own values as they were some steps ago, for CommandOnline: it plays steps ahead, and again when they were otherwise.
// Nothing need be named. From the objects whose functions are the game, everything their variables lead to is kept, and the nodes under
// them. What changes between steps too (a camera, a smooth picture) is only drawn: it is left as it is.
#include "command_again.h"

#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace godot;

std::unordered_set<uint64_t> command_drawn;

// ---- what is seen and heard, once ----

namespace {
struct Shown {
	String what;
	Vector3 at;
	int64_t number;
};
std::map<int64_t, std::vector<Shown>> shown; // by step
std::vector<Shown> before; // in the steps that are played again
int64_t in_step = -1, last_step = -1; // the last that has been played
bool quiet = false;
const char *for_good = nullptr;
} // namespace

bool command_in_step() { return in_step >= 0; }
bool command_in_step_again() { return in_step >= 0 && in_step <= last_step; }
void command_for_good(const char *what) {
	if (in_step >= 0 && for_good == nullptr) {
		for_good = what;
	}
}

static Quaternion turn_of(const Transform3D &at) { return at.basis.determinant() > 0 ? at.basis.get_rotation_quaternion() : Quaternion(); }
void CommandGlide::is(uint64_t thing, const Transform3D &at) {
	const auto found = before.find(thing);
	if (found == before.end() || found->second.is_equal_approx(at)) {
		return;
	}
	Off &off = offs[thing];
	off.by += found->second.origin - at.origin;
	off.turn = (off.turn * turn_of(found->second) * turn_of(at).inverse()).normalized();
}
void CommandGlide::fade() {
	const float left = 0.85f; // a tenth of it after a quarter of a second
	for (auto one = offs.begin(); one != offs.end();) {
		Off &off = one->second;
		off.by *= left;
		off.turn = Quaternion().slerp(off.turn, left);
		one = off.by.length_squared() < 1e-6f && std::abs(off.turn.w) > 0.99999f ? offs.erase(one) : std::next(one);
	}
}
Transform3D CommandGlide::of(uint64_t thing, Transform3D at) const {
	if (const auto found = offs.find(thing); found != offs.end()) {
		at.origin += found->second.by;
		at.basis = Basis(found->second.turn) * at.basis;
	}
	return at;
}

static uint64_t drawing = 0; // usec in this step
CommandOnlyDrawn::CommandOnlyDrawn() : from(Time::get_singleton()->get_ticks_usec()) {}
CommandOnlyDrawn::~CommandOnlyDrawn() { drawing += Time::get_singleton()->get_ticks_usec() - from; }

int64_t command_before(const String &what, const Vector3 &at) {
	if (quiet) {
		return 0;
	}
	for (size_t i = 0; in_step >= 0 && i < before.size(); i++) {
		if (before[i].what == what && !(before[i].at.distance_squared_to(at) > 16)) {
			shown[in_step].push_back(before[i]);
			before.erase(before.begin() + i);
			return shown[in_step].back().number;
		}
	}
	return -1;
}
int64_t command_now(const String &what, const Vector3 &at, int64_t number) {
	if (in_step >= 0) {
		shown[in_step].push_back({ what, at, number });
	}
	return number;
}

// ---- values ----

static bool is_list(const Variant &value) { return value.get_type() == Variant::ARRAY || value.get_type() == Variant::DICTIONARY; }
static bool is_packed(const Variant &value) { return value.get_type() >= Variant::PACKED_BYTE_ARRAY; }
// Lists and objects are the same when they are one, not when they are alike.
static const void *one_of(const Variant &value) {
	switch (value.get_type()) {
		case Variant::ARRAY: {
			const Array list = value;
			return *static_cast<void *const *>(list._native_ptr());
		}
		case Variant::DICTIONARY: {
			const Dictionary list = value;
			return *static_cast<void *const *>(list._native_ptr());
		}
		default:
			return nullptr;
	}
}
static bool same(const Variant &a, const Variant &b) {
	if (a.get_type() != b.get_type()) {
		return false;
	}
	return is_list(a) ? one_of(a) == one_of(b) : a == b;
}
// A packed list is changed in place by all who have it.
static Variant own(const Variant &value) {
	return is_packed(value) ? Variant(value).call("duplicate") : value;
}
static Array own_list(const Array &list, bool packed) {
	Array copy = list.duplicate();
	for (int64_t i = 0; packed && i < copy.size(); i++) {
		copy[i] = own(copy[i]);
	}
	return copy;
}

class CommandAgain : public RefCounted {
	GDCLASS(CommandAgain, RefCounted)

	// One object, list or class of ours, as it was.
	struct Part {
		enum { VALUES, LIST, TABLE, OURS } kind;
		int from; // which part led here, and by what
		Variant by;
		Variant what; // the list, or an object that counts who has it
		uint64_t object = 0;
		const std::vector<StringName> *names = nullptr;
		std::vector<Variant> values; // of the names; a list's: its keys, its values
		bool packed = false;
		std::vector<uint64_t> children;
		bool parent = false;
		std::shared_ptr<void> ours;
	};
	struct Kept {
		std::vector<Part> parts;
		std::unordered_set<const void *> seen;
		std::unordered_map<uint64_t, size_t> objects;
	};
	struct Removed {
		int64_t step;
		uint64_t node, parent;
	};
	std::vector<uint64_t> roots;
	std::map<int64_t, Kept> kept;
	int64_t last = -1; // kept last: what is otherwise now was changed between steps
	std::unordered_map<uint64_t, std::vector<StringName>> scripts; // their variables
	std::unordered_map<uint64_t, std::vector<bool>> drawn; // by object: which of its values are only drawn
	std::unordered_set<const void *> drawn_lists;
	std::vector<Removed> removed;
	String trouble;
	CommandGlide glide;
	std::vector<std::pair<uint64_t, Variant>> drawn_at; // nodes that glide, and where they are

	// A node that a step puts somewhere, to glide.
	static bool place_of(uint64_t id, Transform3D &at) {
		Object *object = ObjectDB::get_instance(id);
		if (const Node3D *in_3d = Object::cast_to<Node3D>(object)) {
			at = in_3d->get_transform();
			return true;
		}
		if (const Node2D *in_2d = Object::cast_to<Node2D>(object)) {
			const Vector2 place = in_2d->get_position();
			at = Transform3D(Basis(), Vector3(place.x, place.y, 0));
			return true;
		}
		return false;
	}

	const std::vector<StringName> &names_of(const Ref<Script> &script) {
		const uint64_t id = script->get_instance_id();
		if (const auto known = scripts.find(id); known != scripts.end()) {
			return known->second;
		}
		std::vector<StringName> &names = scripts[id];
		const TypedArray<Dictionary> list = script->get_script_property_list();
		for (int64_t i = 0; i < list.size(); i++) {
			const Dictionary one = list[i];
			if (int64_t(one["usage"]) & PROPERTY_USAGE_SCRIPT_VARIABLE) {
				names.push_back(one["name"]);
			}
		}
		return names;
	}
	static bool is_for_playing(const Ref<Script> &script) {
		for (Ref<Script> one = script; one.is_valid(); one = one->get_base_script()) {
			const StringName name = one->get_global_name();
			if (name == StringName("CommandOnline") || name == StringName("CommandReplay")) {
				return true;
			}
		}
		return false;
	}
	bool is_drawn(uint64_t object, size_t i) const {
		const auto found = drawn.find(object);
		return found != drawn.end() && i < found->second.size() && found->second[i];
	}
	void mark_drawn(uint64_t object, size_t i) {
		std::vector<bool> &of = drawn[object];
		of.resize(MAX(of.size(), i + 1), false);
		of[i] = true;
	}

	// A node's own values, after its script's: where it is, whether it is seen, how fast it goes.
	enum { PLACE, SEEN, SPEED, NODES_OWN };
	static Variant nodes_own(Object *object, int which) {
		static const StringName velocity("velocity");
		Node3D *in_3d = Object::cast_to<Node3D>(object);
		Node2D *in_2d = in_3d ? nullptr : Object::cast_to<Node2D>(object);
		if (!in_3d && !in_2d) {
			return Variant();
		}
		switch (which) {
			case PLACE:
				return in_3d ? Variant(in_3d->get_transform()) : Variant(in_2d->get_transform());
			case SEEN:
				return in_3d ? in_3d->is_visible() : in_2d->is_visible();
			default:
				return object->is_class("CharacterBody3D") || object->is_class("CharacterBody2D") ? object->get(velocity) : Variant();
		}
	}
	static void set_nodes_own(Object *object, int which, const Variant &to) {
		Node3D *in_3d = Object::cast_to<Node3D>(object);
		Node2D *in_2d = in_3d ? nullptr : Object::cast_to<Node2D>(object);
		if (to.get_type() == Variant::NIL || (!in_3d && !in_2d)) {
			return;
		}
		if (which == PLACE) {
			in_3d ? in_3d->set_transform(to) : in_2d->set_transform(to);
		} else if (which == SEEN) {
			in_3d ? in_3d->set_visible(to) : in_2d->set_visible(to);
		} else {
			object->set("velocity", to);
		}
	}
	static Variant value_of(Object *object, const Part &part, size_t i) {
		return i < part.names->size() ? object->get((*part.names)[i]) : nodes_own(object, int(i - part.names->size()));
	}
	static void set_value(Object *object, const Part &part, size_t i, const Variant &to) {
		if (i < part.names->size()) {
			object->set((*part.names)[i], own(to));
		} else {
			set_nodes_own(object, int(i - part.names->size()), to);
		}
	}

	void visit(Kept &to, const Variant &value, int from, const Variant &by) {
		if (value.get_type() == Variant::OBJECT) {
			Object *object = value.get_validated_object();
			if (object != nullptr) {
				visit_object(to, object, value, from, by);
			}
			return;
		}
		if (!is_list(value) || !to.seen.insert(one_of(value)).second) {
			return;
		}
		const int me = int(to.parts.size());
		Part part;
		part.from = from;
		part.by = by;
		part.what = value;
		if (value.get_type() == Variant::ARRAY) {
			const Array list = value;
			if (list.is_read_only()) {
				return;
			}
			part.kind = Part::LIST;
			const int64_t of = list.get_typed_builtin();
			const bool plain = of != Variant::NIL && of < Variant::OBJECT;
			for (int64_t i = 0; !plain && i < list.size(); i++) {
				part.packed = part.packed || is_packed(list[i]);
			}
			part.values = { own_list(list, part.packed) };
			to.parts.push_back(part);
			for (int64_t i = 0; !plain && i < list.size(); i++) {
				const Variant one = list[i];
				if (one.get_type() >= Variant::OBJECT) {
					visit(to, one, me, i);
				}
			}
		} else {
			const Dictionary table = value;
			if (table.is_read_only()) {
				return;
			}
			part.kind = Part::TABLE;
			const Array keys = table.keys(), values = table.values();
			for (int64_t i = 0; i < values.size(); i++) {
				part.packed = part.packed || is_packed(values[i]);
			}
			part.values = { keys, own_list(values, part.packed) };
			to.parts.push_back(part);
			for (int64_t i = 0; i < keys.size(); i++) {
				const Variant one = values[i];
				if (one.get_type() >= Variant::OBJECT) {
					visit(to, one, me, keys[i]);
				}
			}
		}
	}

	void visit_object(Kept &to, Object *object, const Variant &value, int from, const Variant &by) {
		const uint64_t id = object->get_instance_id();
		Node *node = Object::cast_to<Node>(object);
		if (to.objects.count(id) || Object::cast_to<Viewport>(object) || object->is_class("Camera3D") || object->is_class("Camera2D") || (node && node->is_queued_for_deletion())) {
			return;
		}
		static const std::vector<StringName> none, chance = { "seed", "state" };
		Part part;
		part.kind = Part::VALUES;
		part.from = from;
		part.by = by;
		part.object = id;
		part.names = &none;
		if (Object::cast_to<RefCounted>(object)) {
			part.what = value;
		}
		if (CommandKept *ours = dynamic_cast<CommandKept *>(object)) {
			part.kind = Part::OURS;
			part.ours = ours->keep();
			to.objects[id] = to.parts.size();
			to.parts.push_back(part);
			return;
		} else if (Object::cast_to<RandomNumberGenerator>(object)) {
			part.names = &chance;
		} else {
			// what a game is played with, and that cannot be kept
			const String name = object->get_class();
			for (const char *one : { "CommandBattle", "CommandTalk", "CommandEarth", "CommandCar", "CommandRubble" }) {
				if (name == one && trouble.is_empty()) {
					trouble = name + String(" cannot be kept");
				}
			}
			const Ref<Script> script = object->get_script();
			if (script.is_valid()) {
				if (is_for_playing(script)) {
					return;
				}
				part.names = &names_of(script);
			} else if (!node) {
				return;
			}
		}
		const int me = int(to.parts.size());
		to.objects[id] = me;
		const size_t count = part.names->size() + (node ? NODES_OWN : 0);
		part.values.reserve(count);
		if (node && command_drawn.count(id)) {
			mark_drawn(id, part.names->size() + PLACE);
		}
		for (size_t i = 0; i < count; i++) {
			part.values.push_back(is_drawn(id, i) ? Variant() : own(value_of(object, part, i)));
		}
		part.parent = node != nullptr;
		TypedArray<Node> children;
		if (node) {
			children = node->get_children();
			for (int64_t i = 0; i < children.size(); i++) {
				Node *child = Object::cast_to<Node>(children[i]);
				if (!child->is_queued_for_deletion()) {
					part.children.push_back(child->get_instance_id());
				}
			}
		}
		to.parts.push_back(part);
		for (size_t i = 0; i < count; i++) {
			if (part.values[i].get_type() >= Variant::OBJECT) {
				visit(to, part.values[i], me, part.names->at(i));
			}
		}
		for (int64_t i = 0; i < children.size(); i++) {
			const Variant child = children[i];
			Object *one = child;
			visit_object(to, one, child, me, Object::cast_to<Node>(one)->get_name());
		}
	}

public:
	// Marks what is otherwise than when it was kept last: that was changed between steps, so it is only drawn.
	void look() {
		const auto found = kept.find(last);
		if (found == kept.end()) {
			return;
		}
		for (const Part &part : found->second.parts) {
			if (part.kind == Part::VALUES) {
				Object *object = ObjectDB::get_instance(part.object);
				for (size_t i = 0; object && i < part.values.size(); i++) {
					if (!is_drawn(part.object, i) && !same(value_of(object, part, i), part.values[i])) {
						mark_drawn(part.object, i);
					}
				}
			} else if (part.kind != Part::OURS && !drawn_lists.count(one_of(part.what)) && !as_it_was(part)) {
				drawn_lists.insert(one_of(part.what));
			}
		}
	}

private:
	static bool alike(const Array &a, const Array &b) {
		bool all = a.size() == b.size();
		for (int64_t i = 0; all && i < a.size(); i++) {
			all = same(a[i], b[i]);
		}
		return all;
	}
	static bool as_it_was(const Part &part) {
		if (part.kind == Part::LIST) {
			return alike(part.what, part.values[0]);
		}
		const Dictionary table = part.what;
		return alike(table.keys(), part.values[0]) && alike(table.values(), part.values[1]);
	}

	void put_children(const Part &part, const Kept &now) {
		Node *node = Object::cast_to<Node>(ObjectDB::get_instance(part.object));
		const auto in_now = now.objects.find(part.object);
		if (node == nullptr || in_now == now.objects.end()) {
			return;
		}
		// what the steps since have made goes; what has come between them stays
		for (const uint64_t id : now.parts[in_now->second].children) {
			Node *child = Object::cast_to<Node>(ObjectDB::get_instance(id));
			if (child && child->get_parent() == node && std::find(part.children.begin(), part.children.end(), id) == part.children.end()) {
				node->remove_child(child);
				child->queue_free();
			}
		}
	}

	String path(const Kept &of, int part) const {
		String made;
		for (; part >= 0; part = of.parts[part].from) {
			const String by = of.parts[part].by.stringify();
			const bool in_list = of.parts[part].from >= 0 && of.parts[of.parts[part].from].kind == Part::LIST;
			made = (in_list ? "[" + by + "]" : by) + (made.is_empty() || made.begins_with("[") ? made : "." + made);
		}
		return made;
	}
	static String words(const Variant &value) {
		if (value.get_type() == Variant::OBJECT) {
			Object *object = value.get_validated_object();
			return object ? "a " + object->get_class() : String("nothing");
		}
		return is_list(value) ? (value.get_type() == Variant::ARRAY ? "a list of " + String::num_int64(Array(value).size()) : "a table of " + String::num_int64(Dictionary(value).size())) : value.stringify().left(60);
	}
	// Every plain value of a part: call(name, value).
	template <typename Call>
	void each(const Kept &of, int which, Call call) const {
		const Part &part = of.parts[which];
		const String at = path(of, which);
		if (part.kind == Part::VALUES) {
			static const char *const own_names[] = { "transform", "visible", "velocity" };
			for (size_t i = 0; i < part.values.size(); i++) {
				if (!is_drawn(part.object, i)) {
					const size_t own_from = part.names->size();
					call(at + String(".") + (i < own_from ? String((*part.names)[i]) : String(own_names[i - own_from])), part.values[i]);
				}
			}
		} else if (part.kind != Part::OURS && !drawn_lists.count(one_of(part.what))) {
			const Array values = part.values.back();
			const Array keys = part.kind == Part::TABLE ? Array(part.values[0]) : Array();
			for (int64_t i = 0; i < values.size(); i++) {
				call(part.kind == Part::TABLE ? at + String(".") + keys[i].stringify() : at + String("[") + String::num_int64(i) + "]", values[i]);
			}
		}
	}

public:
	~CommandAgain() {
		undraw();
		forget(INT64_MAX, 0);
	}

	// The objects that the game starts from, once.
	void watch(const Array &objects) {
		for (int64_t i = 0; i < objects.size(); i++) {
			Object *one = objects[i];
			if (one != nullptr) {
				roots.push_back(one->get_instance_id());
			}
		}
		shown.clear();
		before.clear();
		last_step = -1;
		for_good = nullptr;
	}

	void keep(int64_t step) {
		if (const auto before_it = kept.find(last); before_it != kept.end()) {
			for (const Part &part : before_it->second.parts) {
				// (those that go of themselves, between steps, are gone by now)
				Node *node = part.parent ? Object::cast_to<Node>(ObjectDB::get_instance(part.object)) : nullptr;
				if (node && node->is_queued_for_deletion() && trouble.is_empty()) {
					trouble = "a step frees a node: hide it, or take it away with CommandOnline.remove(node)";
				}
			}
		}
		Kept &to = kept[step] = Kept();
		for (const uint64_t id : roots) {
			if (Object *object = ObjectDB::get_instance(id)) {
				visit_object(to, object, Variant(object), -1, "game");
			}
		}
		last = step;
	}
	bool go_back(int64_t step) {
		const auto found = kept.find(step);
		ERR_FAIL_COND_V_MSG(found == kept.end(), false, "that step is not kept");
		look();
		const Kept &to = found->second;
		glide.begin();
		for (const Part &part : to.parts) {
			Transform3D at;
			if (part.parent && !is_drawn(part.object, part.names->size() + PLACE) && place_of(part.object, at)) {
				glide.was(part.object, at);
			}
		}
		for (size_t i = removed.size(); i-- > 0;) {
			if (removed[i].step > step) {
				Node *node = Object::cast_to<Node>(ObjectDB::get_instance(removed[i].node)), *parent = Object::cast_to<Node>(ObjectDB::get_instance(removed[i].parent));
				removed.erase(removed.begin() + i);
				if (node && parent && !node->get_parent()) {
					parent->add_child(node);
				}
			}
		}
		const auto now = kept.find(last);
		for (const Part &part : to.parts) {
			if (part.kind == Part::OURS) {
				if (CommandKept *ours = dynamic_cast<CommandKept *>(ObjectDB::get_instance(part.object))) {
					ours->go_back(part.ours.get());
				}
			} else if (part.kind == Part::VALUES) {
				Object *object = ObjectDB::get_instance(part.object);
				for (size_t i = 0; object && i < part.values.size(); i++) {
					if (!is_drawn(part.object, i) && !same(value_of(object, part, i), part.values[i])) {
						set_value(object, part, i, part.values[i]);
					}
				}
				if (part.parent && now != kept.end()) {
					put_children(part, now->second);
				}
			} else if (!drawn_lists.count(one_of(part.what)) && !as_it_was(part)) {
				if (part.kind == Part::LIST) {
					Array list = part.what;
					list.clear();
					list.append_array(own_list(part.values[0], part.packed));
				} else {
					Dictionary table = part.what;
					const Array keys = part.values[0], values = own_list(part.values[1], part.packed);
					table.clear();
					for (int64_t i = 0; i < keys.size(); i++) {
						table[keys[i]] = values[i];
					}
				}
			}
		}
		before.clear();
		for (auto one = shown.upper_bound(step); one != shown.end(); one = shown.erase(one)) {
			before.insert(before.end(), one->second.begin(), one->second.end());
		}
		last = step;
		return true;
	}
	// No step before this will be gone back to, but every `some`th of the last ten such is kept to look at.
	void forget(int64_t below, int64_t some) {
		for (auto one = kept.begin(); one != kept.end() && one->first < below;) {
			const bool stays = some > 0 && one->first >= 0 && one->first % some == 0 && one->first > below - some * 10;
			one = stays ? std::next(one) : kept.erase(one);
		}
		shown.erase(shown.begin(), shown.upper_bound(below));
		for (size_t i = removed.size(); i-- > 0;) {
			if (removed[i].step <= below) {
				if (Node *node = Object::cast_to<Node>(ObjectDB::get_instance(removed[i].node))) {
					node->queue_free();
				}
				removed.erase(removed.begin() + i);
			}
		}
	}
	bool has(int64_t step) const { return kept.count(step); }

	// A step begins, and ends; then all the steps that are played again have been.
	void begin_step(int64_t step) {
		in_step = step;
		drawing = 0;
	}
	// How many usec of it were only drawing.
	int64_t end_step() {
		if (in_step > last_step) {
			glide.fade();
		}
		last_step = MAX(last_step, in_step);
		in_step = -1;
		return int64_t(drawing);
	}
	// Steps are played as fast as can be, to be where the others are.
	static void set_quiet(bool to) { quiet = to; }
	void settle() {
		before.clear();
		for (const auto &[id, was] : glide.all_before()) {
			Transform3D at;
			if (place_of(id, at)) {
				glide.is(id, at);
			}
		}
		if (const auto now = kept.find(last); now != kept.end()) {
			for (const Part &part : now->second.parts) {
				if (CommandKept *ours = part.kind == Part::OURS ? dynamic_cast<CommandKept *>(ObjectDB::get_instance(part.object)) : nullptr) {
					ours->settled();
				}
			}
		}
	}
	// Between steps, what glides is drawn on its way: draw() after them, and undraw() before.
	void draw() {
		for (const uint64_t id : glide.gliding()) {
			Object *object = ObjectDB::get_instance(id);
			if (Node3D *in_3d = Object::cast_to<Node3D>(object)) {
				drawn_at.push_back({ id, in_3d->get_transform() });
				in_3d->set_transform(glide.of(id, in_3d->get_transform()));
			} else if (Node2D *in_2d = Object::cast_to<Node2D>(object)) {
				const Vector2 at = in_2d->get_position();
				const Vector3 drawn = glide.of(id, Transform3D(Basis(), Vector3(at.x, at.y, 0))).origin;
				drawn_at.push_back({ id, at });
				in_2d->set_position(Vector2(drawn.x, drawn.y));
			}
		}
	}
	void undraw() {
		for (const auto &[id, at] : drawn_at) {
			Object *object = ObjectDB::get_instance(id);
			if (Node3D *in_3d = Object::cast_to<Node3D>(object)) {
				in_3d->set_transform(at);
			} else if (Node2D *in_2d = Object::cast_to<Node2D>(object)) {
				in_2d->set_position(at);
			}
		}
		drawn_at.clear();
	}
	static bool once(const String &what, const Vector3 &at) { return command_before(what, at) < 0 && command_now(what, at, 1); }
	// Takes a node away until it is sure that it goes.
	void remove(Node *node) {
		ERR_FAIL_NULL(node);
		Node *parent = node->get_parent();
		if (in_step < 0 || parent == nullptr) {
			node->queue_free();
			return;
		}
		removed.push_back({ in_step, node->get_instance_id(), parent->get_instance_id() });
		parent->remove_child(node);
	}

	// "" when two steps kept are the same, else the first thing that is not, in words.
	String differs(int64_t one, int64_t other) const {
		const auto a = kept.find(one), b = kept.find(other);
		ERR_FAIL_COND_V(a == kept.end() || b == kept.end(), String());
		const Kept &x = a->second, &y = b->second;
		for (size_t i = 0; i < MIN(x.parts.size(), y.parts.size()); i++) {
			const Part &p = x.parts[i], &q = y.parts[i];
			if (p.kind != q.kind) {
				return path(x, int(i));
			}
			std::vector<std::pair<String, Variant>> all;
			String found;
			each(x, int(i), [&](const String &name, const Variant &value) { all.push_back({ name, value }); });
			size_t k = 0;
			each(y, int(i), [&](const String &name, const Variant &value) {
				const bool good = k < all.size() && (is_list(value) || value.get_type() == Variant::OBJECT ? words(all[k].second) == words(value) : all[k].second == value);
				if (!good && found.is_empty()) {
					found = name;
				}
				k++;
			});
			if (!found.is_empty() || k != all.size()) {
				return found.is_empty() ? path(x, int(i)) : found;
			}
		}
		return x.parts.size() == y.parts.size() ? String() : String("how many things there are");
	}
	// What a step was like: each value by its name, in words.
	Dictionary values(int64_t step) {
		Dictionary all;
		const auto found = kept.find(step);
		if (found == kept.end()) {
			return all;
		}
		const Kept &of = found->second;
		for (size_t i = 0; i < of.parts.size() && all.size() < 4000; i++) {
			const Part &part = of.parts[i];
			if (part.kind == Part::OURS) {
				Object *object = ObjectDB::get_instance(part.object);
				const String at = path(of, int(i));
				CommandKept *ours = dynamic_cast<CommandKept *>(object);
				if (ours == nullptr || ours->hash_now() == 0) {
					continue;
				}
				const std::shared_ptr<void> now = ours->keep();
				ours->go_back(part.ours.get());
				ours->tell_now(all, at);
				ours->go_back(now.get());
			} else {
				each(of, int(i), [&](const String &name, const Variant &value) { all[name] = words(value); });
			}
		}
		return all;
	}
	// Of what every machine has alike, the engine's own, as it is now. 0: there is nothing of that.
	int64_t get_hash() const {
		const auto found = kept.find(last);
		uint64_t hash = 0;
		if (found != kept.end()) {
			for (const Part &part : found->second.parts) {
				if (const CommandKept *ours = part.kind == Part::OURS ? dynamic_cast<const CommandKept *>(ObjectDB::get_instance(part.object)) : nullptr) {
					hash = (hash ^ uint64_t(ours->hash_now())) * 0x100000001b3;
				}
			}
		}
		return int64_t(hash);
	}
	String get_trouble() const { return trouble.is_empty() && for_good ? String(for_good) : trouble; }

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("watch", "objects"), &CommandAgain::watch);
		ClassDB::bind_method(D_METHOD("keep", "step"), &CommandAgain::keep);
		ClassDB::bind_method(D_METHOD("look"), &CommandAgain::look);
		ClassDB::bind_method(D_METHOD("go_back", "step"), &CommandAgain::go_back);
		ClassDB::bind_method(D_METHOD("forget", "below", "some"), &CommandAgain::forget);
		ClassDB::bind_method(D_METHOD("has", "step"), &CommandAgain::has);
		ClassDB::bind_method(D_METHOD("begin_step", "step"), &CommandAgain::begin_step);
		ClassDB::bind_method(D_METHOD("end_step"), &CommandAgain::end_step);
		ClassDB::bind_method(D_METHOD("settle"), &CommandAgain::settle);
		ClassDB::bind_method(D_METHOD("draw"), &CommandAgain::draw);
		ClassDB::bind_method(D_METHOD("undraw"), &CommandAgain::undraw);
		ClassDB::bind_static_method("CommandAgain", D_METHOD("once", "what", "at"), &CommandAgain::once);
		ClassDB::bind_static_method("CommandAgain", D_METHOD("set_quiet", "to"), &CommandAgain::set_quiet);
		ClassDB::bind_method(D_METHOD("remove", "node"), &CommandAgain::remove);
		ClassDB::bind_method(D_METHOD("differs", "one", "other"), &CommandAgain::differs);
		ClassDB::bind_method(D_METHOD("values", "step"), &CommandAgain::values);
		ClassDB::bind_method(D_METHOD("get_hash"), &CommandAgain::get_hash);
		ClassDB::bind_method(D_METHOD("get_trouble"), &CommandAgain::get_trouble);
	}
};

void register_command_again() {
	GDREGISTER_CLASS(CommandAgain);
}
