// Characters in games: bones, motion made by code or loaded, what they do when, feet on the ground. The work is in src/anim.
#include "command_floats.h"
#include "command_characters.h"

#include "../graphics/tracks.h"
#include "../graphics/world/native/crowd.h"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

extern "C" {
Anim *ca_new();
void ca_free(Anim *);
const char *ca_wrong(const Anim *);
void ca_set(Anim *, size_t threads, float near);
bool ca_person(Anim *, float height);
size_t ca_bone(Anim *, const char *name, int32_t parent, const float *rest, float thick);
bool ca_ready(Anim *, const float *front, bool *legs);
bool ca_moves(Anim *, float walk, float run);
bool ca_clip(Anim *, const char *name, const float *places, size_t frames, float seconds, bool loops, int32_t root);
bool ca_event(Anim *, const char *clip, float at, const char *name);
bool ca_states(Anim *, const char *text);
bool ca_poses(Anim *, const char *name, const char *text);
bool ca_act(Anim *, uint32_t id, const char *name, float speed);
const char *ca_acting(Anim *, uint32_t id);
const char *ca_clip_names(Anim *);
bool ca_playing(const Anim *, uint32_t, uint32_t *clip, float *phase, float *pace);
size_t ca_tape(const Anim *, size_t clip, float *out, float *seconds, bool *loops);
size_t ca_bones(const Anim *);
int32_t ca_find(const Anim *, const char *name);
void ca_rest(const Anim *, size_t bone, float *out);
void ca_rest_local(const Anim *, size_t bone, float *out);
void ca_weights(const Anim *, const float *points, size_t count, int32_t *bones, float *weights);
uint32_t ca_add(Anim *, const float *at, const float *facing);
void ca_remove(Anim *, uint32_t);
bool ca_has(const Anim *, uint32_t);
void ca_walker(Anim *, uint32_t, uint32_t body);
void ca_drive(Anim *, uint32_t, const float *at, const float *velocity, bool floor);
void ca_rooted(Anim *, uint32_t, bool);
void ca_keep_first(Anim *, size_t count);
void ca_aim(Anim *, uint32_t, uint32_t what, const float *at);
bool ca_set_value(Anim *, uint32_t, const char *name, float);
float ca_value(const Anim *, uint32_t, const char *name);
void ca_update(Anim *, float seconds, const float *eye, const World *);
size_t ca_count(const Anim *);
bool ca_place(const Anim *, uint32_t, float *out);
void ca_model(const Anim *, uint32_t, size_t bone, float *out);
void ca_pose(const Anim *, uint32_t, float *out);
void ca_skin(const Anim *, uint32_t, float *out);
void ca_moved(const Anim *, uint32_t, float *out);
const char *ca_state(Anim *, uint32_t);
const char *ca_trace(Anim *, uint32_t);
const char *ca_took(Anim *, uint32_t);
uint64_t ca_hash(const Anim *);
}

namespace {
Transform3D placed(const float *f) { return Transform3D(Basis(Quaternion(f[3], f[4], f[5], f[6]).normalized()), Vector3(f[0], f[1], f[2])); }
void put(const Vector3 &at, const Quaternion &q, float *f) {
	const float all[7] = { float(at.x), float(at.y), float(at.z), float(q.x), float(q.y), float(q.z), float(q.w) };
	std::copy(all, all + 7, f);
}
RenderingServer *draw() { return RenderingServer::get_singleton(); }
} // namespace

// A bone's place told from its parent, as the model has it, without any size; and back.
Transform3D CommandCharacters::Bones::put(size_t bone, const Transform3D &at) const {
	return parents.empty() ? at : parents[bone] < 0 ? base * at : Transform3D(at.basis, at.origin * sizes[bone]);
}
Transform3D CommandCharacters::Bones::back(size_t bone, const Transform3D &at) const {
	return parents.empty() ? at : parents[bone] < 0 ? base.affine_inverse() * at : Transform3D(at.basis, at.origin / sizes[bone]);
}

CommandCharacters::CommandCharacters() : anim(ca_new()) {}
CommandCharacters::~CommandCharacters() {
	over();
	ca_free(anim);
}

bool CommandCharacters::fine(bool ok) const {
	ERR_FAIL_COND_V_MSG(!ok, false, String::utf8(ca_wrong(anim)));
	return true;
}
bool CommandCharacters::known(int64_t id) const {
	ERR_FAIL_COND_V_MSG(!has(id), false, "no such character");
	return true;
}

// Everyone goes: the skeleton is about to change.
void CommandCharacters::over() {
	for (Shown &one : shown) {
		hide_one(one);
	}
	shown.clear();
	end_far();
}

bool CommandCharacters::make_person(double height) {
	ERR_FAIL_COND_V_MSG(height <= 0, false, "a person needs a height above 0");
	over();
	own = Bones();
	return fine(ca_person(anim, height)) && make_moves(1.4, 4.2);
}

int64_t CommandCharacters::add_bone(const String &name, int64_t parent, const Vector3 &position, double thickness) {
	ERR_FAIL_COND_V_MSG(thickness <= 0, -1, "a bone needs a thickness above 0: how far its flesh reaches");
	ERR_FAIL_COND_V_MSG(parent >= int64_t(order.size()), -1, "a bone's parent is one added before it, or -1");
	float rest[7];
	// told from its parent, as it is in the end
	put(parent < 0 ? position : position - Vector3(spots[parent * 3], spots[parent * 3 + 1], spots[parent * 3 + 2]), Quaternion(), rest);
	spots.insert(spots.end(), { float(position.x), float(position.y), float(position.z) });
	order.push_back(ca_bone(anim, name.utf8().get_data(), parent, rest, thickness));
	return order.back();
}

bool CommandCharacters::make_skeleton(const Vector3 &front) {
	over();
	order.clear();
	spots.clear();
	own = Bones();
	bool legs = false;
	return fine(ca_ready(anim, F3(front), &legs));
}

bool CommandCharacters::use_skeleton(Skeleton3D *skeleton, const Vector3 &front) {
	ERR_FAIL_NULL_V_MSG(skeleton, false, "needs a Skeleton3D: find it in the model with find_children(\"*\", \"Skeleton3D\")");
	ERR_FAIL_COND_V_MSG(!order.empty(), false, "bones were added already");
	const Bones its = take_bones(skeleton);
	if (!make_skeleton(front)) {
		return false;
	}
	own = its;
	return true;
}

// Gives a model's bones to the next skeleton made. Its bones' sizes go into their places, and where its skeleton is into its first bones'.
CommandCharacters::Bones CommandCharacters::take_bones(const Skeleton3D *skeleton) {
	Bones its;
	for (const Node *node = skeleton, *top = skeleton->get_owner(); top != nullptr && node != top; node = node->get_parent()) {
		const Node3D *at = Object::cast_to<Node3D>(node);
		its.base = at ? at->get_transform() * its.base : its.base;
	}
	for (int i = 0; i < skeleton->get_bone_count(); i++) {
		const int parent = skeleton->get_bone_parent(i);
		const Transform3D at = its.base * skeleton->get_bone_global_rest(i);
		const Transform3D up = parent < 0 ? Transform3D() : its.base * skeleton->get_bone_global_rest(parent);
		const Quaternion q = up.basis.get_rotation_quaternion().inverse();
		its.parents.push_back(parent);
		its.sizes.push_back(up.basis.get_scale().x);
		its.rest.push_back(skeleton->get_bone_rest(i));
		float rest[7];
		put(q.xform(at.origin - up.origin), q * at.basis.get_rotation_quaternion(), rest);
		ca_bone(anim, skeleton->get_bone_name(i).utf8().get_data(), parent, rest, 0.05);
	}
	return its;
}

bool CommandCharacters::make_moves(double walk, double run) {
	ERR_FAIL_COND_V_MSG(walk <= 0 || run <= walk, false, "walk and run are speeds in metres a second, the run faster");
	end_far();
	return fine(ca_moves(anim, walk, run));
}

bool CommandCharacters::add_animation(const String &name, const Ref<Animation> &from, const String &root, Skeleton3D *made_for) {
	ERR_FAIL_COND_V_MSG(from.is_null(), false, "needs an Animation: get one with AnimationPlayer.get_animation(name)");
	ERR_FAIL_COND_V_MSG(ca_bones(anim) == 0 || !order.empty(), false, "needs a skeleton first: use_skeleton or make_person");
	const command::Tracks tracks(from, [&](const String &, const String &bone) { return bone.is_empty() ? -1 : made_for ? made_for->find_bone(bone) : ca_find(anim, bone.utf8().get_data()); });
	ERR_FAIL_COND_V_MSG(tracks.empty(), false, name + String(": none of its tracks move a bone of this skeleton"));
	const int bone = root.is_empty() ? -1 : ca_find(anim, root.utf8().get_data());
	ERR_FAIL_COND_V_MSG(!root.is_empty() && bone < 0, false, String("no bone ") + root);
	Bones its = own;
	if (made_for) {
		its = take_bones(made_for);
	} else if (its.rest.empty()) { // bones made by code
		for (size_t b = 0; b < ca_bones(anim); b++) {
			float rest[7];
			ca_rest_local(anim, b, rest);
			its.rest.push_back(placed(rest));
		}
	}
	const size_t bones = its.rest.size();
	const double seconds = from->get_length();
	const bool loops = from->get_loop_mode() != Animation::LOOP_NONE;
	const int steps = MAX(1, int(Math::ceil(seconds * 30)));
	const int frames = loops ? steps : steps + 1;
	std::vector<float> places(frames * bones * 7);
	for (int i = 0; i < frames; i++) {
		std::vector<Transform3D> local = its.rest;
		tracks.at(seconds * i / steps, local);
		for (size_t b = 0; b < bones; b++) {
			const Transform3D at = its.put(b, local[b]);
			put(at.origin, at.basis.get_rotation_quaternion(), &places[(i * bones + b) * 7]);
		}
	}
	end_far();
	return fine(ca_clip(anim, name.utf8().get_data(), places.data(), frames, seconds, loops, bone));
}

bool CommandCharacters::add_event(const String &clip, double at, const String &name) { return fine(ca_event(anim, clip.utf8().get_data(), at, name.utf8().get_data())); }
bool CommandCharacters::add_move(const String &name, const String &poses) {
	end_far();
	return fine(ca_poses(anim, name.utf8().get_data(), poses.utf8().get_data()));
}
bool CommandCharacters::play(int64_t id, const String &name, double speed) { return known(id) && fine(ca_act(anim, id, name.utf8().get_data(), speed)); }
String CommandCharacters::get_playing(int64_t id) const { return known(id) ? String::utf8(ca_acting(anim, id)) : String(); }
bool CommandCharacters::set_states(const String &text) { return fine(ca_states(anim, text.utf8().get_data())); }

// Paints that differ only in colour become one, with the colours in the points: each character is drawn as many times as there are
// surfaces, and again for shadows.
static Ref<ArrayMesh> joined(const Ref<ArrayMesh> &from) {
	struct Coat {
		Ref<StandardMaterial3D> paint;
		PackedVector3Array points, normals;
		PackedVector2Array uvs;
		PackedColorArray colors;
		PackedInt32Array corners;
	};
	std::vector<Coat> coats;
	Ref<ArrayMesh> out;
	out.instantiate();
	for (int i = 0; i < from->get_surface_count(); i++) {
		const Ref<StandardMaterial3D> paint = from->surface_get_material(i);
		const Array arrays = from->surface_get_arrays(i);
		const PackedVector3Array points = arrays[Mesh::ARRAY_VERTEX], normals = arrays[Mesh::ARRAY_NORMAL];
		const PackedVector2Array uvs = arrays[Mesh::ARRAY_TEX_UV];
		const PackedInt32Array corners = arrays[Mesh::ARRAY_INDEX];
		const bool plain = paint.is_valid() && paint->get_transparency() == BaseMaterial3D::TRANSPARENCY_DISABLED && !paint->get_feature(BaseMaterial3D::FEATURE_EMISSION) &&
				paint->get_next_pass().is_null() && paint->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_null() && paint->get_texture(BaseMaterial3D::TEXTURE_NORMAL).is_null() &&
				arrays[Mesh::ARRAY_COLOR].get_type() == Variant::NIL && normals.size() == points.size() && uvs.size() == points.size() && !corners.is_empty();
		if (!plain) {
			out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
			out->surface_set_material(out->get_surface_count() - 1, from->surface_get_material(i));
			continue;
		}
		size_t k = 0;
		while (k < coats.size() && (coats[k].paint->get_roughness() != paint->get_roughness() || coats[k].paint->get_metallic() != paint->get_metallic())) {
			k++;
		}
		if (k == coats.size()) {
			coats.push_back({ paint->duplicate() });
		}
		Coat &coat = coats[k];
		for (int32_t corner : corners) {
			coat.corners.push_back(coat.points.size() + corner);
		}
		PackedColorArray colors;
		colors.resize(points.size());
		colors.fill(paint->get_albedo());
		coat.points.append_array(points);
		coat.normals.append_array(normals);
		coat.uvs.append_array(uvs);
		coat.colors.append_array(colors);
	}
	for (Coat &coat : coats) {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = coat.points;
		arrays[Mesh::ARRAY_NORMAL] = coat.normals;
		arrays[Mesh::ARRAY_TEX_UV] = coat.uvs;
		arrays[Mesh::ARRAY_COLOR] = coat.colors;
		arrays[Mesh::ARRAY_INDEX] = coat.corners;
		coat.paint->set_albedo(Color(1, 1, 1));
		coat.paint->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		coat.paint->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
		out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		out->surface_set_material(out->get_surface_count() - 1, coat.paint);
	}
	return out;
}

Ref<ArrayMesh> CommandCharacters::join_paints(const Ref<Mesh> &from) {
	const Ref<ArrayMesh> own = from;
	if (own.is_valid()) {
		return joined(own);
	}
	Ref<ArrayMesh> made;
	made.instantiate();
	for (int i = 0; i < from->get_surface_count(); i++) {
		made->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, from->surface_get_arrays(i));
		made->surface_set_material(i, from->surface_get_material(i));
	}
	return joined(made);
}

Ref<ArrayMesh> CommandCharacters::skin_mesh(const Ref<ArrayMesh> &plain) const {
	Ref<ArrayMesh> out;
	ERR_FAIL_COND_V_MSG(plain.is_null() || ca_bones(anim) == 0, out, "needs a mesh, and a skeleton first: make_person, make_skeleton or use_skeleton");
	const Ref<ArrayMesh> from = joined(plain);
	out.instantiate();
	for (int i = 0; i < from->get_surface_count(); i++) {
		Array arrays = from->surface_get_arrays(i);
		const PackedVector3Array points = arrays[Mesh::ARRAY_VERTEX];
		PackedInt32Array bones;
		PackedFloat32Array weights;
		bones.resize(points.size() * 4);
		weights.resize(points.size() * 4);
		ca_weights(anim, reinterpret_cast<const float *>(points.ptr()), points.size(), bones.ptrw(), weights.ptrw());
		arrays[Mesh::ARRAY_BONES] = bones;
		arrays[Mesh::ARRAY_WEIGHTS] = weights;
		out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		out->surface_set_material(i, from->surface_get_material(i));
	}
	return out;
}

void CommandCharacters::set_mesh(const Ref<ArrayMesh> &from) { show_mesh(skin_mesh(from)); }

void CommandCharacters::show_mesh(const Ref<ArrayMesh> &skinned) {
	end_far();
	mesh = skinned;
	for (size_t i = 0; i < shown.size(); i++) {
		hide_one(shown[i]);
		show_one(i);
	}
}

void CommandCharacters::set_physics(const Ref<RefCounted> &from) {
	ERR_FAIL_COND_MSG(from.is_valid() && !from->is_class("CommandPhysics"), "needs a CommandPhysics");
	physics = from;
	world = from.is_null() ? nullptr : reinterpret_cast<const World *>(int64_t(from->call("get_handle")));
}

void CommandCharacters::set_detail(double metres, int64_t threads) {
	near = metres;
	ca_set(anim, CLAMP(threads, 0, 64), metres);
}

int64_t CommandCharacters::add(int64_t walker, const Vector3 &position) {
	ERR_FAIL_COND_V_MSG(ca_bones(anim) == 0, -1, "needs bones first: make_person, make_skeleton or use_skeleton");
	ERR_FAIL_COND_V_MSG(walker >= 0 && world == nullptr, -1, "a walker needs set_physics first");
	const uint32_t id = ca_add(anim, F3(position), F3(Vector3()));
	if (walker >= 0) {
		ca_walker(anim, id, walker);
	}
	shown.resize(id + 1);
	shown[id].walker = walker;
	show_one(id);
	if (mesh.is_valid() && far == nullptr && !far_tried && is_inside_tree()) {
		make_far(); // now, while the game is loading: made when the first one walks away it takes a second, and its shaders, in the middle of play
	}
	return id;
}

void CommandCharacters::show_one(int64_t id) {
	Shown &one = shown[id];
	if (mesh.is_null() || one.node != 0 || !has(id) || !is_inside_tree()) {
		return;
	}
	one.bones = draw()->skeleton_create();
	draw()->skeleton_allocate_data(one.bones, ca_bones(anim));
	one.instance = draw()->instance_create2(mesh->get_rid(), get_world_3d()->get_scenario());
	draw()->instance_attach_skeleton(one.instance, one.bones);
	draw()->instance_set_visible(one.instance, is_visible_in_tree());
	draw_one(id);
}

// Those far off are drawn by a CommandCrowd, which plays their clips on the graphics card: its one kind is our mesh on our bones.
void CommandCharacters::make_far() {
	far_tried = true;
	for (int i = 0; i < mesh->get_surface_count(); i++) { // a crowd draws plain paints as they are, and no others
		const Ref<BaseMaterial3D> paint = mesh->surface_get_material(i);
		if (paint.is_null() || paint->get_transparency() != BaseMaterial3D::TRANSPARENCY_DISABLED || paint->get_next_pass().is_valid()) {
			return;
		}
	}
	Node3D *model = memnew(Node3D);
	Skeleton3D *skeleton = memnew(Skeleton3D);
	MeshInstance3D *flesh = memnew(MeshInstance3D);
	skeleton->set_name("bones");
	model->add_child(skeleton);
	skeleton->add_child(flesh);
	const size_t bones = ca_bones(anim);
	PackedStringArray parts;
	for (size_t b = 0; b < bones; b++) {
		float f[7];
		ca_rest(anim, b, f);
		skeleton->add_bone(String::num_int64(b));
		skeleton->set_bone_rest(b, placed(f));
		parts.push_back(String("bones:") + String::num_int64(b));
	}
	flesh->set_mesh(mesh);
	flesh->set_skeleton_path(NodePath(".."));
	far = memnew(command::CommandCrowd);
	far->set_as_top_level(true);
	far->set_paused(true); // it goes on when the characters do
	far->set_changeover(0, 0); // people near and far must be drawn alike: no icons take over from these only
	far->set_detail(40, 10); // its simplest shape mixes a person's colours
	add_child(far, false, INTERNAL_MODE_BACK);
	const int kind = far->add_kind(model, nullptr, nullptr);
	memdelete(model);
	float seconds;
	bool loops;
	for (size_t clip = 0; kind == 0 && ca_tape(anim, clip, nullptr, &seconds, &loops) > 0; clip++) {
		std::vector<float> places(ca_tape(anim, clip, nullptr, &seconds, &loops) * bones * 7);
		const size_t frames = ca_tape(anim, clip, places.data(), &seconds, &loops);
		Ref<command::CommandMotion> tape;
		tape.instantiate();
		tape->parts = parts;
		tape->loop = loops;
		tape->rate = MAX(frames - (loops ? 0 : 1), 1) / seconds;
		tape->data.resize(frames * bones * 16);
		for (size_t i = 0; i < frames; i++) {
			for (size_t b = 0; b < bones; b++) {
				const Transform3D at = placed(&places[(i * bones + b) * 7]);
				tape->put(i, b, { at.basis.get_quaternion(), at.origin, 1.0f });
			}
		}
		far->add_motion(kind, tape);
	}
}

// Something of what it draws changes: it is made anew when next there is something far off.
void CommandCharacters::end_far() {
	for (Shown &one : shown) {
		come_near(one);
	}
	if (far) {
		far->queue_free();
	}
	far = nullptr;
	far_tried = false;
}

void CommandCharacters::come_near(Shown &one) {
	if (one.copy >= 0) {
		far->remove(one.copy);
		one.copy = one.clip = -1;
		if (one.instance.is_valid()) {
			draw()->instance_set_visible(one.instance, is_visible_in_tree());
		}
	}
}

// Draws one as one of the crowd, if it is far off and does nothing but walk, stand and the like.
bool CommandCharacters::draw_far(int64_t id, const Transform3D &place, double away) {
	Shown &one = shown[id];
	uint32_t clip;
	float phase, pace, seconds;
	bool loops;
	const bool plain = ca_playing(anim, id, &clip, &phase, &pace);
	if (away > near && plain && far == nullptr && !far_tried) {
		make_far();
	}
	if (far == nullptr || !plain || away < near * (one.copy < 0 ? 1.1 : 1.0)) {
		if (one.copy >= 0) {
			come_near(one);
			draw_one(id);
		}
		return false;
	}
	const bool first = one.copy < 0;
	if (first) {
		one.copy = far->add(0, place);
		draw()->instance_set_visible(one.instance, false);
	} else {
		far->set_place(one.copy, place);
	}
	if (int(clip) != one.clip || Math::abs(pace - one.pace) > one.pace * 0.15) {
		one.clip = clip;
		one.pace = pace;
		ca_tape(anim, clip, nullptr, &seconds, &loops);
		// in the crowd, recording 0 is the model at rest
		far->play(one.copy, clip + 1, MAX(pace * seconds, 0.01), first ? 0.0 : 0.2, phase * seconds);
	}
	return true;
}

void CommandCharacters::hide_one(Shown &one) {
	come_near(one);
	for (RID *rid : { &one.instance, &one.bones }) {
		if (rid->is_valid()) {
			draw()->free_rid(*rid);
		}
		*rid = RID();
	}
}

// Its bones, where they are now.
void CommandCharacters::draw_one(int64_t id) {
	const Shown &one = shown[id];
	const size_t bones = ca_bones(anim);
	numbers.resize(bones * 7);
	if (one.instance.is_valid()) {
		ca_skin(anim, id, numbers.data());
		for (size_t b = 0; b < bones; b++) {
			draw()->skeleton_bone_set_transform(one.bones, b, placed(&numbers[b * 7]));
		}
	} else if (Skeleton3D *skeleton = one.skeleton ? Object::cast_to<Skeleton3D>(ObjectDB::get_instance(one.skeleton)) : nullptr) {
		ca_pose(anim, id, numbers.data());
		for (size_t b = 0; b < bones; b++) {
			const Transform3D at = placed(&numbers[b * 7]);
			const Transform3D its = own.back(b, at);
			skeleton->set_bone_pose_position(b, its.origin);
			skeleton->set_bone_pose_rotation(b, its.basis.get_rotation_quaternion());
		}
	}
}

void CommandCharacters::wear(int64_t id, Node3D *node) {
	if (!known(id)) {
		return;
	}
	ERR_FAIL_NULL(node);
	Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(node);
	if (skeleton == nullptr) {
		const TypedArray<Node> all = node->find_children("*", "Skeleton3D", true, false);
		skeleton = all.is_empty() ? nullptr : Object::cast_to<Skeleton3D>(all[0]);
	}
	ERR_FAIL_NULL_MSG(skeleton, "the model has no Skeleton3D in it");
	ERR_FAIL_COND_MSG(size_t(skeleton->get_bone_count()) != ca_bones(anim), "the model has other bones than these characters: use_skeleton it first");
	hide_one(shown[id]);
	shown[id].node = node->get_instance_id();
	command_drawn.insert(node->get_instance_id());
	shown[id].skeleton = skeleton->get_instance_id();
}

static const int LONG_GONE = 300; // updates after which nobody goes back to where one was
static Node3D *one_node(uint64_t node) { return node ? Object::cast_to<Node3D>(ObjectDB::get_instance(node)) : nullptr; }

void CommandCharacters::remove(int64_t id) {
	if (known(id)) {
		hide_one(shown[id]);
		if (command_in_step()) {
			if (Node3D *node = one_node(shown[id].node)) {
				node->hide();
			}
			shown[id].gone = 1;
		} else {
			ca_remove(anim, id);
			shown[id] = Shown();
		}
	}
}
std::shared_ptr<void> CommandCharacters::keep() const {
	auto there = std::make_shared<std::vector<bool>>();
	for (size_t id = 0; id < shown.size(); id++) {
		there->push_back(has(id));
	}
	return there;
}
void CommandCharacters::go_back(const void *to) {
	const std::vector<bool> &there = *static_cast<const std::vector<bool> *>(to);
	for (size_t id = 0; id < shown.size(); id++) {
		if (id >= there.size()) {
			hide_one(shown[id]);
		} else if (there[id] && shown[id].gone) {
			shown[id].gone = 0;
			if (Node3D *node = one_node(shown[id].node)) {
				node->show();
			}
			show_one(id);
		}
	}
	shown.resize(MIN(shown.size(), there.size()));
	ca_keep_first(anim, shown.size());
}
bool CommandCharacters::has(int64_t id) const { return id >= 0 && id <= UINT32_MAX && ca_has(anim, id) && !(size_t(id) < shown.size() && shown[id].gone); }
void CommandCharacters::drive(int64_t id, const Vector3 &position, const Vector3 &velocity, bool floor) {
	if (known(id)) {
		ca_drive(anim, id, F3(position), F3(velocity), floor);
	}
}
void CommandCharacters::set_rooted(int64_t id, bool on) {
	if (known(id)) {
		ca_rooted(anim, id, on);
		rooted = rooted || on;
	}
}
void CommandCharacters::aim(int64_t id, uint32_t what, const Vector3 *at) {
	if (known(id)) {
		ca_aim(anim, id, what, at ? F3(*at).f : nullptr);
	}
}
void CommandCharacters::face(int64_t id, const Vector3 &way) { aim(id, 0, &way); }
void CommandCharacters::stop_facing(int64_t id) { aim(id, 0, nullptr); }
void CommandCharacters::look(int64_t id, const Vector3 &at) { aim(id, 1, &at); }
void CommandCharacters::stop_looking(int64_t id) { aim(id, 1, nullptr); }
void CommandCharacters::reach(int64_t id, int64_t hand, const Vector3 &at) {
	ERR_FAIL_INDEX(hand, 2);
	aim(id, 2 + hand, &at);
}
void CommandCharacters::stop_reaching(int64_t id, int64_t hand) {
	ERR_FAIL_INDEX(hand, 2);
	aim(id, 2 + hand, nullptr);
}
void CommandCharacters::set_value(int64_t id, const String &name, double value) {
	if (known(id)) {
		fine(ca_set_value(anim, id, name.utf8().get_data(), value));
	}
}
double CommandCharacters::get_value(int64_t id, const String &name) const { return known(id) ? ca_value(anim, id, name.utf8().get_data()) : 0; }

void CommandCharacters::step(double seconds, const Vector3 &eye) {
	if (command_in_step_again()) {
		return; // they have moved on already
	}
	if (rooted) {
		command_for_good("a character that its animation moves (set_rooted)");
	}
	const CommandOnlyDrawn drawing;
	ca_update(anim, seconds, F3(eye), world);
	if (far) {
		far->advance(seconds);
	}
	for (size_t id = 0; id < shown.size(); id++) {
		float f[7];
		Shown &one = shown[id];
		if (one.gone && ++one.gone > LONG_GONE) {
			ca_remove(anim, id);
			one = Shown();
		}
		if (!has(id)) {
			continue;
		}
		const bool fresh = ca_place(anim, id, f);
		if (one.instance.is_valid()) {
			Transform3D place = placed(f);
			place.origin += command_glide(physics.ptr(), one.walker);
			if (draw_far(id, place, place.origin.distance_to(eye))) {
				continue;
			}
			draw()->instance_set_transform(one.instance, place);
		} else if (Node3D *node = one_node(one.node)) {
			Transform3D place = placed(f);
			place.origin += command_glide(physics.ptr(), one.walker);
			node->set_global_transform(place);
		} else {
			continue;
		}
		if (fresh) {
			draw_one(id);
		}
	}
}

String CommandCharacters::get_state(int64_t id) const { return known(id) ? String::utf8(ca_state(anim, id)) : String(); }
String CommandCharacters::get_trace(int64_t id) const { return known(id) ? String::utf8(ca_trace(anim, id)) : String(); }
Array CommandCharacters::take_events() {
	Array all;
	for (size_t id = 0; id < ca_count(anim); id++) {
		while (const char *name = ca_took(anim, id)) {
			all.push_back(Array::make(int64_t(id), String::utf8(name)));
		}
	}
	return all;
}
Transform3D CommandCharacters::get_place(int64_t id) const {
	float f[7];
	if (!known(id)) {
		return Transform3D();
	}
	ca_place(anim, id, f);
	return placed(f);
}
Transform3D CommandCharacters::get_bone(int64_t id, const String &bone) const {
	float f[7];
	const int32_t i = ca_find(anim, bone.utf8().get_data());
	ERR_FAIL_COND_V_MSG(i < 0, Transform3D(), String("no bone ") + bone);
	if (!known(id)) {
		return Transform3D();
	}
	ca_model(anim, id, i, f);
	return get_place(id) * placed(f);
}
Vector3 CommandCharacters::get_rest(const String &bone) const {
	float f[7];
	const int32_t i = ca_find(anim, bone.utf8().get_data());
	ERR_FAIL_COND_V_MSG(i < 0, Vector3(), String("no bone ") + bone);
	ca_rest(anim, i, f);
	return placed(f).origin;
}
Transform3D CommandCharacters::get_root_motion(int64_t id) const {
	float f[7];
	if (!known(id)) {
		return Transform3D();
	}
	ca_moved(anim, id, f);
	return placed(f);
}
PackedStringArray CommandCharacters::get_clips() const { return String::utf8(ca_clip_names(anim)).split("\n", false); }
int64_t CommandCharacters::get_hash() const { return int64_t(ca_hash(anim)); }

void CommandCharacters::_notification(int what) {
	if (what == NOTIFICATION_ENTER_WORLD) {
		for (size_t i = 0; i < shown.size(); i++) {
			show_one(i);
		}
	} else if (what == NOTIFICATION_EXIT_WORLD) {
		for (Shown &one : shown) {
			hide_one(one);
		}
		end_far();
	} else if (what == NOTIFICATION_VISIBILITY_CHANGED && is_inside_tree()) {
		for (Shown &one : shown) {
			if (one.instance.is_valid() && one.copy < 0) {
				draw()->instance_set_visible(one.instance, is_visible_in_tree());
			}
		}
	}
}

void CommandCharacters::_bind_methods() {
	ClassDB::bind_method(D_METHOD("make_person", "height"), &CommandCharacters::make_person, DEFVAL(1.75));
	ClassDB::bind_method(D_METHOD("add_bone", "name", "parent", "position", "thickness"), &CommandCharacters::add_bone);
	ClassDB::bind_method(D_METHOD("make_skeleton", "front"), &CommandCharacters::make_skeleton, DEFVAL(Vector3(0, 0, -1)));
	ClassDB::bind_method(D_METHOD("use_skeleton", "skeleton", "front"), &CommandCharacters::use_skeleton, DEFVAL(Vector3(0, 0, 1)));
	ClassDB::bind_method(D_METHOD("make_moves", "walk", "run"), &CommandCharacters::make_moves, DEFVAL(1.4), DEFVAL(4.2));
	ClassDB::bind_method(D_METHOD("add_animation", "name", "animation", "root_bone", "made_for"), &CommandCharacters::add_animation, DEFVAL(String()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("add_event", "clip", "at", "name"), &CommandCharacters::add_event);
	ClassDB::bind_method(D_METHOD("set_states", "text"), &CommandCharacters::set_states);
	ClassDB::bind_method(D_METHOD("set_mesh", "mesh"), &CommandCharacters::set_mesh);
	ClassDB::bind_method(D_METHOD("skin_mesh", "mesh"), &CommandCharacters::skin_mesh);
	ClassDB::bind_method(D_METHOD("set_physics", "physics"), &CommandCharacters::set_physics);
	ClassDB::bind_method(D_METHOD("set_detail", "near", "threads"), &CommandCharacters::set_detail, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("add", "walker", "position"), &CommandCharacters::add, DEFVAL(-1), DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("remove", "character"), &CommandCharacters::remove);
	ClassDB::bind_method(D_METHOD("has", "character"), &CommandCharacters::has);
	ClassDB::bind_method(D_METHOD("drive", "character", "position", "velocity", "floor"), &CommandCharacters::drive, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("fit_person", "mesh", "height", "front"), &CommandCharacters::fit_person, DEFVAL(1.75), DEFVAL(Vector3(0, 0, -1)));
	ClassDB::bind_method(D_METHOD("add_move", "name", "poses"), &CommandCharacters::add_move);
	ClassDB::bind_method(D_METHOD("play", "character", "name", "speed"), &CommandCharacters::play, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("get_playing", "character"), &CommandCharacters::get_playing);
	ClassDB::bind_method(D_METHOD("set_rooted", "character", "on"), &CommandCharacters::set_rooted);
	ClassDB::bind_method(D_METHOD("face", "character", "direction"), &CommandCharacters::face);
	ClassDB::bind_method(D_METHOD("stop_facing", "character"), &CommandCharacters::stop_facing);
	ClassDB::bind_method(D_METHOD("look", "character", "at"), &CommandCharacters::look);
	ClassDB::bind_method(D_METHOD("stop_looking", "character"), &CommandCharacters::stop_looking);
	ClassDB::bind_method(D_METHOD("reach", "character", "hand", "at"), &CommandCharacters::reach);
	ClassDB::bind_method(D_METHOD("stop_reaching", "character", "hand"), &CommandCharacters::stop_reaching);
	ClassDB::bind_method(D_METHOD("set_value", "character", "name", "value"), &CommandCharacters::set_value);
	ClassDB::bind_method(D_METHOD("get_value", "character", "name"), &CommandCharacters::get_value);
	ClassDB::bind_method(D_METHOD("step", "seconds", "eye"), &CommandCharacters::step);
	ClassDB::bind_method(D_METHOD("get_state", "character"), &CommandCharacters::get_state);
	ClassDB::bind_method(D_METHOD("get_trace", "character"), &CommandCharacters::get_trace);
	ClassDB::bind_method(D_METHOD("take_events"), &CommandCharacters::take_events);
	ClassDB::bind_method(D_METHOD("get_place", "character"), &CommandCharacters::get_place);
	ClassDB::bind_method(D_METHOD("get_bone", "character", "bone"), &CommandCharacters::get_bone);
	ClassDB::bind_method(D_METHOD("get_rest", "bone"), &CommandCharacters::get_rest);
	ClassDB::bind_method(D_METHOD("get_root_motion", "character"), &CommandCharacters::get_root_motion);
	ClassDB::bind_method(D_METHOD("get_clips"), &CommandCharacters::get_clips);
	ClassDB::bind_method(D_METHOD("get_hash"), &CommandCharacters::get_hash);
	ClassDB::bind_method(D_METHOD("wear", "character", "model"), &CommandCharacters::wear);
}
