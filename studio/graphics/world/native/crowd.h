// Thousands of copies of jointed models, one draw a kind (and distance). A copy plays a recording on the graphics card at no
// cost here, or has parts posed by hand, worked out here on all cores.
#pragma once
#include "../../../binding/command_again.h"
#include "icons.h"
#include "material.h"
#include "motion.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/templates/hash_map.hpp>

namespace command {
class CommandCrowd : public Node3D {
	GDCLASS(CommandCrowd, Node3D)
public:
	CommandCrowd();
	// middle, far: the game's own simpler models for further off; without them the model is simplified by itself.
	int add_kind(Node3D *model, Node3D *middle, Node3D *far);
	int add_motion(int kind, const Ref<CommandMotion> &motion);
	PackedStringArray get_parts(int kind) const;
	int find_part(int kind, const String &name) const;
	Ref<ArrayMesh> get_mesh(int kind, int distance) const;

	int add(int kind, const Transform3D &place);
	PackedInt32Array add_many(int kind, const PackedFloat32Array &places);
	void remove(int id);
	// a game's own calls
	int add_one(int kind, const Transform3D &place) {
		command_for_good("CommandCrowd.add in a step: hide it and show it, or add it in _process");
		return add(kind, place);
	}
	void remove_one(int id) {
		command_for_good("CommandCrowd.remove in a step: hide it, or remove it in _process");
		remove(id);
	}
	void clear();
	int get_count() const { return alive; }
	void set_place(int id, const Transform3D &place);
	Transform3D get_place(int id) const;
	void set_places(const PackedInt32Array &ids, const PackedFloat32Array &places);
	PackedVector3Array get_spots(const PackedInt32Array &ids) const;
	void set_moving(int id, const Vector3 &speed, double turn);
	void set_team(int id, const Color &colour);
	void set_damage(int id, double v);
	void set_built(int id, double v);
	void set_glow(int id, double v);
	void set_flash(int id, double v);
	void set_marked(int id, bool outline, bool ring, const Color &colour);
	// Four numbers a copy for a game's own shader (README, "A game's own look"): the first three are the game's, the fourth is how
	// far the copy has faded out.
	void set_numbers(const PackedInt32Array &ids, const PackedFloat32Array &numbers);
	void set_shared(const StringName &name, const Variant &value); // one value for every copy's look, by the shader's name for it

	void play(int id, int motion, double speed, double blend, double from);
	void pose_part(int id, int part, const Transform3D &turn);
	void pose_many(const PackedInt32Array &ids, int part, const PackedVector4Array &turns);
	// Every part of many copies of one kind at once, for a game that animates its units itself: for each copy, twelve numbers for each
	// part in get_parts' order, as in set_places; where the part is in the part it hangs from, or, if in_model, in the model. Any size
	// or stretch; size 0 hides a part. Holds until set again or release_parts. Copies that are gone are passed over.
	void set_poses(const PackedInt32Array &ids, const PackedFloat32Array &places, bool in_model);
	void spin_part(int id, int part, const Vector3 &axis, double speed);
	void release_parts(int id);
	Transform3D get_part_place(int id, int part) const;

	void advance(double seconds);
	void set_paused(bool v) { paused = v; }
	bool get_paused() const { return paused; }
	void set_detail(double middle, double far);
	void set_changeover(double big, double small);
	void set_outline(double pixels);
	void set_ring_ground(const Ref<Texture2D> &heights, const Vector2 &corner, double metres, double base);
	void set_shadows(bool v);
	void set_team_floor(double v); // how brightly team colours show in the dark; see CommandModelMaterial
	Dictionary get_cost() const;

	void _notification(int what);

protected:
	static void _bind_methods();

private:
	static constexpr int HEAD = 6; // texels of state a copy
	// CAST: the shadows of DISTANT copies, cast by the simplest model. The sun's bands may draw a caster twice, and a shadow that
	// small looks the same.
	enum Draw { CLOSE, BETWEEN, DISTANT, PARTIAL, OUTLINED, PARTIAL_FAR, TINY, CAST, DRAWS }; // (NEAR and FAR are Windows' own)
	struct Turned { // a part posed by hand
		int part;
		Pose pose;
		Vector3 axis;
		float spin = 0.0f;
	};
	struct Played {
		int motion = 0;
		float began = 0.0f, speed = 0.0f;
	};
	struct Copy {
		int kind = -1, stamp = 0, slot = 0;
		Transform3D place;
		Vector3 speed;
		float turn = 0.0f, grow = 1.0f;
		Color team = Color(0.1f, 0.35f, 0.9f), mark;
		float damage = 0, built = 1, glow = 1, flash = 0;
		float own[4] = {};
		Played now, before;
		float blend_began = -1e6f, blend_rate = 1.0f;
		std::vector<Turned> turned;
		std::vector<float> whole; // set_poses: three rows of four for each part, from where it rests
		bool whole_new = false;
		float reach = 0.0f; // how far from its middle it comes, if posed
		bool outline = false, ring = false;
		bool led = false; // the game moves it or gave it a side: a unit, not scenery
		CommandIcons *over = nullptr; // whose icon is its, and which
		int icon = -1;
	};
	struct Tape {
		int first = 0, steps = 1; // in poses
		float rate = 30.0f;
		bool loop = true;
	};
	struct Kind {
		Rig rig;
		Ref<ArrayMesh> mesh[4];
		std::vector<Ref<ShaderMaterial>> looks; // every material of its, the outline's too
		Ref<ShaderMaterial> outline;
		AABB box;
		Vector3 middle;
		float across = 1.0f;
		std::vector<Tape> tapes;
		std::vector<Pose> poses; // all recordings, step by step
		Numbers motion, state, live;
		bool motion_new = true, state_new = true, numbers_new = false;
		std::vector<int> ids, with_parts;
		std::vector<Transform3D> rest_back;
		std::vector<std::pair<Vector3, float>> round; // a ball about each part; radius below 0 if it has no points
		bool iconed = false; // the game gave one of its an icon
		Batch draw[DRAWS];
	};
	struct Seen {
		int id;
		float fade;
		int which;
	};

	std::vector<Kind *> kinds;
	HashMap<StringName, Variant> shared;
	std::vector<Copy> copies;
	std::vector<int> spare;
	Batch rings;
	Ref<ShaderMaterial> ring_look;
	int alive = 0, moving = 0;
	double clock = 0.0;
	bool paused = false, shadows = true, dirty = true;
	float middle_px = 110.0f, far_px = 36.0f, big_px = 0.0f, small_px = 0.0f, outline_px = 2.5f, team_floor = -1.0f;
	bool own_changeover = false; // the game said when copies go; else they give way to the icons over them
	struct Over { // the icons there are to give way to
		CommandIcons *icons;
		Eye eye;
		Transform3D in; // the crowd's space to theirs
		std::vector<CommandIcons::Plain> plain;
	};
	std::vector<Over> overs;
	CommandIcons *marker = nullptr; // whose plain marks to use
	uint64_t overs_were = 0, paired_at = 0;
	int bound = 0;
	bool to_pair = false;
	Eye last;
	int drawn[DRAWS] = {}, gone = 0, posed = 0;
	double cost_us = 0.0;

	Copy *copy(int id);
	const Copy *copy(int id) const { return const_cast<CommandCrowd *>(this)->copy(id); }
	bool build(Kind *k, Node3D *middle, Node3D *far);
	void write_state(Kind *k, Copy &c);
	void touch(Copy &c);
	Pose played(const Kind *k, const Copy &c, int part) const;
	void pose_copy(const Kind *k, const Copy &c, Pose *out) const;
	Turned &turned(Copy &c, int part);
	void step(double seconds);
	void draw_all();
	void casts(Kind *k);
	void look_over();
	void pair();
	void let_go(Copy &c);
	void forget_icons();
	float given_way(Kind *k, Copy &c, const Vector3 &at, float across);

public:
	~CommandCrowd();
};
} // namespace command
