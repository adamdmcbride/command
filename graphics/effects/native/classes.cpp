// The classes games use. Each is a node: put one in the scene and call it. Any of them works alone; those in one world share what they draw with.
#include "stage.h"
#include "../../../binding/command_again.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;
using fx::Stage;

namespace {
std::string plain(const String &s) { return s.utf8().get_data(); }
Vector3 unit(const Vector3 &v) { return v.length_squared() > 1e-8f ? v.normalized() : Vector3(0, 1, 0); }
bool fine(const Vector3 &v) { return v.is_finite(); }
} // namespace

#define BIND(m, ...) ClassDB::bind_method(D_METHOD(#m, ##__VA_ARGS__), &C::m)
#define OWN(T) \
	GDCLASS(T, CommandEffect) \
	using C = T; \
protected: \
	static void _bind_methods(); \
public:

// What they all have.
class CommandEffect : public Node {
	GDCLASS(CommandEffect, Node)
	using C = CommandEffect;

protected:
	Stage *stage = nullptr;
	// asked for, perhaps before there is a world: -1 or 0 if not
	int want_on = -1, want_all = -1;
	virtual int kind() const { return -1; } // which By it is
	Vector3 in(const Vector3 &v) const { return v / stage->unit; } // a place or a speed, from the game
	Vector3 out(const Vector3 &v) const { return v * stage->unit; }
	bool begin() { // before making something
		if (stage && kind() >= 0) {
			stage->maker = fx::By(kind());
		}
		return stage;
	}
	void apply() {
		if (!stage) {
			return;
		}
		if (want_all >= 0) {
			stage->set_shown(-1, want_all);
		}
		if (want_on >= 0 && kind() >= 0) {
			stage->set_shown(kind(), want_on);
		}
	}
	static void _bind_methods() {
		BIND(set_sun, "direction", "color", "sky");
		BIND(set_wind, "wind");
		BIND(set_seed, "seed");
		BIND(clear_all);
		BIND(counts);
		BIND(prepare);
		BIND(set_enabled, "on");
		BIND(is_enabled);
		BIND(set_all_enabled, "on");
		BIND(is_all_enabled);
		ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
		ADD_PROPERTY(PropertyInfo(Variant::BOOL, "all_enabled"), "set_all_enabled", "is_all_enabled");
		BIND(material, "name");
		ClassDB::bind_method(D_METHOD("_advance"), &C::advance);
	}
	void _notification(int what) {
		if (what == NOTIFICATION_ENTER_TREE) {
			Viewport *v = get_viewport();
			Ref<World3D> w = v ? v->find_world_3d() : Ref<World3D>();
			if (w.is_valid()) {
				stage = Stage::enter(w->get_scenario());
				apply();
			}
			set_process_priority(1000); // after the game has moved its things
			set_process(true);
		} else if (what == NOTIFICATION_EXIT_TREE && stage) {
			Stage::leave(stage);
			stage = nullptr;
		} else if (what == NOTIFICATION_PROCESS) {
			advance();
		}
	}

public:
	void advance() {
		if (stage) {
			stage->update(this, get_process_delta_time());
		}
	}
	// Shows or hides this kind of effect, or all of them, in this world. What is hidden goes on unseen.
	void set_enabled(bool on) {
		want_on = on;
		apply();
	}
	bool is_enabled() const { return stage && kind() >= 0 ? !(stage->off & 1u << kind()) : want_on != 0; }
	void set_all_enabled(bool on) {
		want_all = on;
		apply();
	}
	bool is_all_enabled() const { return stage ? stage->all_on : want_all != 0; }
	// how smoke, dust and marks are lit; `direction` is towards the sun
	void set_sun(const Vector3 &direction, const Color &color, const Color &sky) {
		if (stage) {
			stage->sun_way = unit(direction);
			stage->sun = color;
			stage->sky = sky;
			stage->sun_changed = true;
		}
	}
	void set_wind(const Vector3 &w) {
		if (stage) {
			stage->steady_wind = in(w);
		}
	}
	void set_seed(int64_t s) {
		if (stage) {
			stage->seed = uint64_t(s);
			stage->drawn_of = 0;
		}
	}
	void clear_all() {
		if (stage) {
			stage->clear();
		}
	}
	// makes ready now, while loading, what would otherwise be made when first seen
	void prepare() {
		if (stage) {
			stage->prepare();
		}
	}
	Dictionary counts() { return stage ? stage->counts() : Dictionary(); }
	// the material of one of the draws ("shield", "orb" ...), for a game that wants its own shader on it
	RID material(const String &name) { return stage ? stage->material_of(plain(name).c_str()) : RID(); }
};

// Effects described by text: explosions, and everything else of the kind.
class CommandBlasts : public CommandEffect {
	OWN(CommandBlasts)
	int kind() const override { return fx::BLASTS; }
	String load_text(const String &text) {
		ERR_FAIL_NULL_V(stage, "not in the scene");
		if (stage->recipes.empty()) {
			stage->add_recipes(fx::BUILT_IN_RECIPES);
		}
		return String::utf8(stage->add_recipes(plain(text)).c_str());
	}
	String load_file(const String &path) {
		String text = FileAccess::get_file_as_string(path);
		return text.is_empty() ? String("nothing to read in ") + path : load_text(text);
	}
	PackedStringArray names() {
		PackedStringArray o;
		if (stage) {
			load_text("");
			for (auto &r : stage->recipes) {
				o.push_back(String::utf8(r.name.c_str()));
			}
		}
		return o;
	}
	int64_t play(const String &name, const Vector3 &at, const Vector3 &up, float scale, const Color &tint, int64_t seed) {
		ERR_FAIL_NULL_V(stage, 0);
		ERR_FAIL_COND_V(!fine(at) || !fine(up), 0);
		if (const int64_t was = command_before(name, at); was >= 0) {
			return was;
		}
		begin();
		int64_t id = stage->play(plain(name), in(at), up, scale, tint, uint64_t(seed));
		ERR_FAIL_COND_V_MSG(!id, 0, "no effect '" + name + "'");
		return command_now(name, at, id);
	}
	void move(int64_t id, const Vector3 &at, const Vector3 &up) {
		if (fx::Burst *b = stage ? stage->bursts.get(id) : nullptr) {
			b->at = in(at);
			b->way = unit(up);
		}
	}
	void set_strength(int64_t id, float k) {
		if (fx::Burst *b = stage ? stage->bursts.get(id) : nullptr) {
			b->strength = std::clamp(k, 0.01f, 20.0f);
		}
	}
	void stop(int64_t id) {
		if (fx::Burst *b = stage ? stage->bursts.get(id) : nullptr) {
			b->stopped = true;
		}
	}
	// the usual ones of a fight
	void muzzle(const Vector3 &at, const Vector3 &way, float size) { play("muzzle", at, way, size, Color(1, 1, 1), 0); }
	void impact(const Vector3 &at, const Vector3 &normal, float size) { play("impact", at, normal, size, Color(1, 1, 1), 0); }
	void debris(const Vector3 &at, const Vector3 &up, float size) { play("debris", at, up, size, Color(1, 1, 1), 0); }
	int64_t burn(const Vector3 &at, float size) { return play("burn", at, Vector3(0, 1, 0), size, Color(1, 1, 1), 0); }
	int64_t smoke(const Vector3 &at, float size) { return play("damage_smoke", at, Vector3(0, 1, 0), size, Color(1, 1, 1), 0); }
};
void CommandBlasts::_bind_methods() {
	BIND(load_text, "text");
	BIND(load_file, "path");
	BIND(names);
	ClassDB::bind_method(D_METHOD("play", "name", "at", "up", "scale", "tint", "seed"), &C::play, DEFVAL(Vector3(0, 1, 0)), DEFVAL(1.0f), DEFVAL(Color(1, 1, 1)), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("move", "id", "at", "up"), &C::move, DEFVAL(Vector3(0, 1, 0)));
	BIND(set_strength, "id", "strength");
	BIND(stop, "id");
	ClassDB::bind_method(D_METHOD("muzzle", "at", "way", "size"), &C::muzzle, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("impact", "at", "normal", "size"), &C::impact, DEFVAL(Vector3(0, 1, 0)), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("debris", "at", "up", "size"), &C::debris, DEFVAL(Vector3(0, 1, 0)), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("burn", "at", "size"), &C::burn, DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("smoke", "at", "size"), &C::smoke, DEFVAL(1.0f));
}

// Things that fly or strike. They fly by themselves until `life` is over, unless the game moves them.
class CommandShots : public CommandEffect {
	OWN(CommandShots)
	int kind() const override { return fx::SHOTS; }
	int64_t fly(int kind, const Vector3 &at, const Vector3 &v, const Color &c, float size, float life) {
		ERR_FAIL_NULL_V(stage, 0);
		ERR_FAIL_COND_V(!fine(at) || !fine(v), 0);
		const String what = "shot " + String::num_int64(kind);
		if (const int64_t was = command_before(what, at); was >= 0) {
			return was;
		}
		begin();
		return command_now(what, at, stage->add_shot(kind, in(at), in(v), Vector3(), c, size, life));
	}
	int64_t bolt(const Vector3 &at, const Vector3 &v, const Color &c, float size, float life) { return fly(fx::BOLT, at, v, c, size, life); }
	int64_t plasma(const Vector3 &at, const Vector3 &v, const Color &c, float size, float life) { return fly(fx::PLASMA, at, v, c, size, life); }
	int64_t big(const Vector3 &at, const Vector3 &v, const Color &c, float size, float life) { return fly(fx::BIG, at, v, c, size, life); }
	int64_t missile(const Vector3 &at, const Vector3 &v, const Color &c, float size, float life) { return fly(fx::MISSILE, at, v, c, size, life); }
	int64_t strike(int kind, const Vector3 &from, const Vector3 &to, const Color &c, float size, float life) {
		ERR_FAIL_NULL_V(stage, 0);
		ERR_FAIL_COND_V(!fine(from) || !fine(to), 0);
		const String what = "shot " + String::num_int64(kind);
		if (const int64_t was = command_before(what, from); was >= 0) {
			return was;
		}
		begin();
		return command_now(what, from, stage->add_shot(kind, in(from), Vector3(), in(to), c, size, life));
	}
	int64_t beam(const Vector3 &from, const Vector3 &to, const Color &c, float size, float life) { return strike(fx::BEAM, from, to, c, size, life); }
	int64_t lightning(const Vector3 &from, const Vector3 &to, const Color &c, float size, float life) { return strike(fx::LIGHTNING, from, to, c, size, life); }
	void move(int64_t id, const Vector3 &at, const Vector3 &velocity) {
		if (fx::Shot *s = stage ? stage->shots.get(id) : nullptr) {
			Vector3 to = in(at), v = in(velocity);
			if (stage->now > s->moved && !to.is_equal_approx(s->at)) {
				// how fast it really goes, should the game say nothing, or say it in another measure
				Vector3 seen = (to - s->at) / float(stage->now - s->moved);
				float was = s->velocity.length();
				if (v.length() > seen.length() * 0.5f) {
					s->velocity = v;
				} else if (!s->driven || was < 1 || seen.length() < was * 6) { // more is a leap, not a flight: one used again
					s->velocity = seen;
				}
				s->moved = stage->now;
			} else if (v.length_squared() > s->velocity.length_squared()) {
				s->velocity = v;
			}
			s->at = to;
			s->driven = true;
		}
	}
	void move_many(const PackedInt64Array &ids, const PackedVector3Array &at, const PackedVector3Array &velocity) {
		ERR_FAIL_COND(ids.size() != at.size() || ids.size() != velocity.size());
		for (int64_t i = 0; i < ids.size(); i++) {
			move(ids[i], at[i], velocity[i]);
		}
	}
	void aim(int64_t id, const Vector3 &from, const Vector3 &to) {
		if (fx::Shot *s = stage ? stage->shots.get(id) : nullptr) {
			s->at = in(from);
			s->to = in(to);
		}
	}
	void remove(int64_t id) {
		if (stage) {
			stage->end_shot(id);
		}
	}
	// how all beams look: times as thick and bright as asked, but no wider (half, in metres) and no brighter than so much
	void set_beams(float thickness, float brightness, float widest, float brightest) {
		if (stage) {
			stage->set_beams(thickness, brightness, widest, brightest);
		}
	}
	bool has(int64_t id) { return stage && stage->shots.get(id); }
	Vector3 place(int64_t id) {
		fx::Shot *s = stage ? stage->shots.get(id) : nullptr;
		return s ? out(s->at) : Vector3();
	}
};
void CommandShots::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bolt", "at", "velocity", "color", "size", "life"), &C::bolt, DEFVAL(Color(5, 2, 0.5f)), DEFVAL(0.12f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("plasma", "at", "velocity", "color", "size", "life"), &C::plasma, DEFVAL(Color(0.4f, 1.7f, 4)), DEFVAL(0.4f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("big", "at", "velocity", "color", "size", "life"), &C::big, DEFVAL(Color(4.5f, 1.7f, 0.4f)), DEFVAL(1.5f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("missile", "at", "velocity", "color", "size", "life"), &C::missile, DEFVAL(Color(5, 2.6f, 1.1f)), DEFVAL(0.3f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("beam", "from", "to", "color", "size", "life"), &C::beam, DEFVAL(Color(4, 0.5f, 0.4f)), DEFVAL(0.2f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("lightning", "from", "to", "color", "size", "life"), &C::lightning, DEFVAL(Color(1.6f, 2.4f, 6)), DEFVAL(0.25f), DEFVAL(0.0f));
	BIND(move, "id", "at", "velocity");
	BIND(move_many, "ids", "at", "velocity");
	BIND(aim, "id", "from", "to");
	BIND(remove, "id");
	ClassDB::bind_method(D_METHOD("set_beams", "thickness", "brightness", "widest", "brightest"), &C::set_beams, DEFVAL(1.0f), DEFVAL(1.0f), DEFVAL(0.15f), DEFVAL(2.2f));
	BIND(has, "id");
	BIND(place, "id");
}

class CommandTrails : public CommandEffect {
	OWN(CommandTrails)
	int kind() const override { return fx::TRAILS; }
	enum { SMOKE, GLOW };
	int64_t add(const Color &c, float width, float life, int style) { return begin() ? stage->add_trail(c, width, life, style == GLOW ? fx::GLOW_TRAIL : fx::SMOKE_TRAIL) : 0; }
	void extend(int64_t id, const Vector3 &at) {
		if (stage && fine(at)) {
			stage->extend(id, in(at));
		}
	}
	void extend_many(const PackedInt64Array &ids, const PackedVector3Array &at) {
		ERR_FAIL_COND(ids.size() != at.size());
		for (int64_t i = 0; i < ids.size(); i++) {
			extend(ids[i], at[i]);
		}
	}
	void finish(int64_t id) {
		if (fx::Trail *t = stage ? stage->trails.get(id) : nullptr) {
			t->done = true;
		}
	}
};
void CommandTrails::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "color", "width", "life", "style"), &C::add, DEFVAL(0.3f), DEFVAL(1.5f), DEFVAL(0));
	BIND(extend, "id", "at");
	BIND(extend_many, "ids", "at");
	BIND(finish, "id");
	BIND_CONSTANT(SMOKE);
	BIND_CONSTANT(GLOW);
}

class CommandShields : public CommandEffect {
	OWN(CommandShields)
	int kind() const override { return fx::SHIELDS; }
	fx::Shield *of(int64_t id) { return stage ? stage->shields.get(id) : nullptr; }
	int64_t add(const Vector3 &at, float radius, const Color &color, const Color &weak) {
		ERR_FAIL_NULL_V(stage, 0);
		fx::Shield s;
		s.at = in(at);
		s.radius = radius / stage->unit;
		s.strength = 1;
		s.seed = fx::Chance(stage->next_seed()).unit();
		s.open = 0;
		s.color = color;
		s.weak = weak;
		s.closing = false;
		for (auto &h : s.hits) {
			h.way = Vector3(0, 1, 0);
			h.power = 0;
			h.born = -1e9;
		}
		return stage->shields.add(s);
	}
	void move(int64_t id, const Vector3 &at) {
		if (auto *s = of(id)) {
			s->at = in(at);
		}
	}
	void set_radius(int64_t id, float r) {
		if (auto *s = of(id)) {
			s->radius = r / stage->unit;
		}
	}
	void set_strength(int64_t id, float k) { // 0..1
		if (auto *s = of(id)) {
			s->strength = std::clamp(k, 0.0f, 1.0f);
		}
	}
	void hit(int64_t id, const Vector3 &place, float power) { // power 1: an ordinary hit
		auto *s = of(id);
		Vector3 where = stage ? in(place) : place;
		if (!s || where.is_equal_approx(s->at)) {
			return;
		}
		Vector3 w = (where - s->at).normalized();
		auto *spot = &s->hits[0];
		for (auto &h : s->hits) { // the oldest makes room, unless one just landed in the same place
			if (stage->now - h.born < 0.1 && h.way.dot(w) > 0.97f) {
				h.power = std::min(h.power + power, 4.0f);
				return;
			}
			if (h.born < spot->born) {
				spot = &h;
			}
		}
		*spot = { w, power, stage->now };
	}
	void remove(int64_t id) {
		if (auto *s = of(id)) {
			s->closing = true;
		}
	}
};
void CommandShields::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "at", "radius", "color", "weak"), &C::add, DEFVAL(Color(0.25f, 0.8f, 2)), DEFVAL(Color(2, 0.45f, 0.15f)));
	BIND(move, "id", "at");
	BIND(set_radius, "id", "radius");
	BIND(set_strength, "id", "strength");
	ClassDB::bind_method(D_METHOD("hit", "id", "where", "power"), &C::hit, DEFVAL(1.0f));
	BIND(remove, "id");
}

class CommandScars : public CommandEffect {
	OWN(CommandScars)
	int kind() const override { return fx::SCARS; }
	void add(const Vector3 &at, float size, const Vector3 &normal, float life, const Color &soot, const Color &glow, float cooling) {
		if (stage && fine(at)) {
			begin();
			stage->add_scar(in(at), unit(normal), size, life, soot, glow, cooling);
		}
	}
	void set_most(int n) { // when there are more, the oldest go
		if (stage) {
			stage->set_max_scars(std::clamp(n, 1, 65536));
		}
	}
	void set_picture(const RID &texture) {
		if (stage) {
			stage->set_scar_picture(texture);
		}
	}
};
void CommandScars::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "at", "size", "normal", "life", "soot", "glow", "cooling"), &C::add, DEFVAL(Vector3(0, 1, 0)), DEFVAL(40.0f),
			DEFVAL(Color(0.01f, 0.009f, 0.008f, 0.9f)), DEFVAL(Color(0, 0, 0)), DEFVAL(2.0f));
	BIND(set_most, "count");
	BIND(set_picture, "texture");
}

class CommandFlames : public CommandEffect {
	OWN(CommandFlames)
	int kind() const override { return fx::FLAMES; }
	enum { JET, ROCKET };
	fx::Flame *of(int64_t id) { return stage ? stage->flames.get(id) : nullptr; }
	int64_t add(const Vector3 &at, const Vector3 &way, float radius, float length, int style, const Color &color, const Color &outer) {
		ERR_FAIL_NULL_V(stage, 0);
		fx::Flame f;
		f.at = in(at);
		f.way = unit(way);
		f.radius = radius;
		f.length = length;
		f.power = 1;
		f.seed = fx::Chance(stage->next_seed()).unit();
		f.style = style;
		f.color = color;
		f.outer = outer;
		return stage->flames.add(f);
	}
	void move(int64_t id, const Vector3 &at, const Vector3 &way) {
		if (auto *f = of(id)) {
			f->at = in(at);
			f->way = unit(way);
		}
	}
	void move_many(const PackedInt64Array &ids, const PackedVector3Array &at, const PackedVector3Array &way) {
		ERR_FAIL_COND(ids.size() != at.size() || ids.size() != way.size());
		for (int64_t i = 0; i < ids.size(); i++) {
			move(ids[i], at[i], way[i]);
		}
	}
	void set_power(int64_t id, float p) {
		if (auto *f = of(id)) {
			f->power = std::clamp(p, 0.0f, 2.0f);
		}
	}
	void remove(int64_t id) {
		if (stage) {
			stage->flames.remove(id);
		}
	}
};
void CommandFlames::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "at", "way", "radius", "length", "style", "color", "outer"), &C::add, DEFVAL(0.3f), DEFVAL(2.5f), DEFVAL(0), DEFVAL(Color(2.2f, 3, 5)),
			DEFVAL(Color(0.35f, 0.7f, 2.4f)));
	BIND(move, "id", "at", "way");
	BIND(move_many, "ids", "at", "way");
	BIND(set_power, "id", "power");
	BIND(remove, "id");
	BIND_CONSTANT(JET);
	BIND_CONSTANT(ROCKET);
}

class CommandHaze : public CommandEffect {
	OWN(CommandHaze)
	int kind() const override { return fx::HAZE; }
	fx::Haze *of(int64_t id) { return stage ? stage->hazes.get(id) : nullptr; }
	// hot air over a place; `way` is how far and which way it rises
	int64_t add(const Vector3 &at, float size, const Vector3 &way, float strength) { return begin() ? stage->add_haze(in(at), way, size, strength, 0, 0) : 0; }
	// a ring of pushed air
	void pop(const Vector3 &at, float size, float life, float strength) {
		if (stage) {
			begin();
			stage->add_haze(in(at), Vector3(), size, strength, 1, std::max(life, 0.02f));
		}
	}
	void move(int64_t id, const Vector3 &at, const Vector3 &way) {
		if (auto *h = of(id)) {
			h->at = in(at);
			h->way = way;
		}
	}
	void set_strength(int64_t id, float k) {
		if (auto *h = of(id)) {
			h->strength = k;
		}
	}
	void remove(int64_t id) {
		if (stage) {
			stage->hazes.remove(id);
		}
	}
};
void CommandHaze::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "at", "size", "way", "strength"), &C::add, DEFVAL(Vector3(0, 2, 0)), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("pop", "at", "size", "life", "strength"), &C::pop, DEFVAL(0.5f), DEFVAL(1.0f));
	BIND(move, "id", "at", "way");
	BIND(set_strength, "id", "strength");
	BIND(remove, "id");
}

class CommandLights : public CommandEffect {
	OWN(CommandLights)
	int kind() const override { return fx::LIGHTS; }
	fx::Lamp *of(int64_t id) { return stage ? stage->lamps.get(id) : nullptr; }
	int64_t add(const Vector3 &at, const Color &c, float range, float energy, float flicker) { return begin() ? stage->add_lamp(in(at), c, range, energy, flicker, 0) : 0; }
	void flash(const Vector3 &at, const Color &c, float range, float energy, float life) {
		if (stage) {
			begin();
			stage->add_lamp(in(at), c, range, energy, 0, std::max(life, 0.02f));
		}
	}
	void move(int64_t id, const Vector3 &at) {
		if (auto *l = of(id)) {
			l->at = in(at);
		}
	}
	void move_many(const PackedInt64Array &ids, const PackedVector3Array &at) {
		ERR_FAIL_COND(ids.size() != at.size());
		for (int64_t i = 0; i < ids.size(); i++) {
			move(ids[i], at[i]);
		}
	}
	void set_energy(int64_t id, float e) {
		if (auto *l = of(id)) {
			l->energy = e;
		}
	}
	void release(int64_t id, float fade) {
		auto *l = of(id);
		if (l && l->let_go < 0) {
			l->let_go = stage->now;
			l->fade = fade;
		}
	}
	void set_most(int n) { // real lights at once; the ones that matter most in the picture get them
		if (stage) {
			stage->max_lamps = std::clamp(n, 0, 256);
		}
	}
};
void CommandLights::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "at", "color", "range", "energy", "flicker"), &C::add, DEFVAL(Color(1, 0.8f, 0.5f)), DEFVAL(8.0f), DEFVAL(2.0f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("flash", "at", "color", "range", "energy", "life"), &C::flash, DEFVAL(Color(1, 0.8f, 0.5f)), DEFVAL(8.0f), DEFVAL(4.0f), DEFVAL(0.3f));
	BIND(move, "id", "at");
	BIND(move_many, "ids", "at");
	BIND(set_energy, "id", "energy");
	ClassDB::bind_method(D_METHOD("release", "id", "fade"), &C::release, DEFVAL(0.3f));
	BIND(set_most, "count");
}

class CommandOrbs : public CommandEffect {
	OWN(CommandOrbs)
	int kind() const override { return fx::ORBS; }
	fx::Orb *of(int64_t id) { return stage ? stage->orbs.get(id) : nullptr; }
	int64_t add(const Vector3 &at, float radius, const Color &color, const Color &second) {
		ERR_FAIL_NULL_V(stage, 0);
		fx::Orb o;
		o.at = in(at);
		o.radius = radius;
		o.energy = 1;
		o.seed = fx::Chance(stage->next_seed()).unit();
		o.color = color;
		o.second = second;
		o.born = stage->now;
		return stage->orbs.add(o);
	}
	void move(int64_t id, const Vector3 &at) {
		if (auto *o = of(id)) {
			o->at = in(at);
		}
	}
	void set_energy(int64_t id, float e) {
		if (auto *o = of(id)) {
			o->energy = std::clamp(e, 0.0f, 1.0f);
		}
	}
	void set_radius(int64_t id, float r) {
		if (auto *o = of(id)) {
			o->radius = r;
		}
	}
	void remove(int64_t id) {
		if (stage) {
			stage->orbs.remove(id);
		}
	}
};
void CommandOrbs::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add", "at", "radius", "color", "second"), &C::add, DEFVAL(1.0f), DEFVAL(Color(0.5f, 2.6f, 1.6f)), DEFVAL(Color(0.1f, 0.5f, 0.6f)));
	BIND(move, "id", "at");
	BIND(set_energy, "id", "energy");
	BIND(set_radius, "id", "radius");
	BIND(remove, "id");
}

// Rain, snow, wind, wet ground, lightning. One weather for a world.
class CommandWeather : public CommandEffect {
	OWN(CommandWeather)
	int kind() const override { return fx::WEATHER; }
	String load_text(const String &text) {
		ERR_FAIL_NULL_V(stage, "not in the scene");
		return String::utf8(stage->add_weathers(plain(text)).c_str());
	}
	String load_file(const String &path) {
		String text = FileAccess::get_file_as_string(path);
		return text.is_empty() ? String("nothing to read in ") + path : load_text(text);
	}
	PackedStringArray names() {
		PackedStringArray o;
		if (stage) {
			stage->add_weathers("");
			for (auto &w : stage->weathers) {
				o.push_back(String::utf8(w.first.c_str()));
			}
			o.sort();
		}
		return o;
	}
	// turns into that weather over so many seconds
	void turn(const String &name, float seconds) {
		ERR_FAIL_NULL(stage);
		ERR_FAIL_COND_MSG(!stage->turn_weather(plain(name), seconds), "no weather '" + name + "'");
	}
	void end(float seconds) {
		if (stage) {
			stage->turn_weather("", seconds);
		}
	}
	void strike(const Vector3 &at, float bright, const Color &c) {
		if (stage && fine(at)) {
			if (stage->recipes.empty()) {
				stage->add_recipes(fx::BUILT_IN_RECIPES);
			}
			stage->strike_sky(in(at), bright, c);
		}
	}
	// the height of the ground, for where lightning strikes by itself
	void set_floor(float y) {
		if (stage) {
			stage->floor_height = y / stage->unit;
		}
	}
	// how hard it blows and which way
	Vector3 wind() { return stage ? out(stage->wind) : Vector3(); }
	// rain, snow, wet, puddles, lying snow (0..1), flash
	Dictionary state() {
		Dictionary d;
		if (stage) {
			const fx::Weather &w = stage->weather;
			d["rain"] = w.rain;
			d["snow"] = w.snow;
			d["wet"] = w.wet;
			d["puddles"] = w.puddles;
			d["lying"] = w.lying;
			d["flash"] = stage->flash;
			d["on"] = stage->weather_on;
		}
		return d;
	}
	void _notification(int what) {
		if (what == NOTIFICATION_PROCESS && stage) {
			std::vector<Vector3> at;
			at.swap(stage->struck);
			for (const Vector3 &p : at) {
				emit_signal("struck", out(p));
			}
		}
	}
};
void CommandWeather::_bind_methods() {
	BIND(load_text, "text");
	BIND(load_file, "path");
	BIND(names);
	ClassDB::bind_method(D_METHOD("turn", "name", "seconds"), &C::turn, DEFVAL(4.0f));
	ClassDB::bind_method(D_METHOD("end", "seconds"), &C::end, DEFVAL(4.0f));
	ClassDB::bind_method(D_METHOD("strike", "at", "bright", "color"), &C::strike, DEFVAL(3.0f), DEFVAL(Color(0.48f, 0.6f, 1)));
	BIND(set_floor, "height");
	BIND(wind);
	BIND(state);
	ADD_SIGNAL(MethodInfo("struck", PropertyInfo(Variant::VECTOR3, "at")));
}

void register_command_effects() {
	// the weather, for any shader: global uniform vec4 command_wind (metres a second), command_blown (how far it has gone),
	// command_ground (wet, puddles, snow); command_hero (who a CommandCamera follows, and how wide)
	// (As settings, since the drawing has not started yet when this runs.)
	for (const char *n : { "command_wind", "command_blown", "command_ground", "command_hero" }) {
		const String setting = String("shader_globals/") + n;
		if (!ProjectSettings::get_singleton()->has_setting(setting)) {
			Dictionary about;
			about["type"] = "vec4";
			about["value"] = Vector4();
			ProjectSettings::get_singleton()->set_setting(setting, about);
		}
	}
	ClassDB::register_abstract_class<CommandEffect>();
	ClassDB::register_class<CommandBlasts>();
	ClassDB::register_class<CommandShots>();
	ClassDB::register_class<CommandTrails>();
	ClassDB::register_class<CommandShields>();
	ClassDB::register_class<CommandScars>();
	ClassDB::register_class<CommandFlames>();
	ClassDB::register_class<CommandHaze>();
	ClassDB::register_class<CommandLights>();
	ClassDB::register_class<CommandOrbs>();
	ClassDB::register_class<CommandWeather>();
}
