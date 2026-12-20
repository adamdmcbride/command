#include "crowd.h"

#include "outline.gen.h"
#include "simplify.h"
#include "ring.gen.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/classes/time.hpp>

#include <memory>
#include <unordered_map>

using namespace command;

static const float TINY_PX = 4.0f; // smaller than this, the simplest shape, and no shadow

// A copy's number carries its place in the list and a stamp, so one kept after its copy went is not taken for another.
static int number(int index, int stamp) { return index | (stamp & 0x3ff) << 20; }

CommandCrowd::CommandCrowd() {}

CommandCrowd::~CommandCrowd() {
	forget_icons();
	for (Kind *k : kinds) {
		delete k;
	}
}

CommandCrowd::Copy *CommandCrowd::copy(int id) {
	int i = id & 0xfffff;
	if (id < 0 || i >= int(copies.size()) || copies[i].kind < 0 || (copies[i].stamp & 0x3ff) != id >> 20) {
		return nullptr;
	}
	return &copies[i];
}

// ---- kinds -------------------------------------------------------------------------------------------------------------

namespace {
struct Sheet { // all of a model's surfaces with one material, in the model's space at rest
	Ref<Material> material;
	std::vector<Vector3> at, normal, smooth;
	std::vector<float> tangent, which, weigh;
	std::vector<Vector2> uv, uv2;
	std::vector<Color> colour;
	std::vector<int> index;
	bool tangents = false, uv2s = false;
};
} // namespace

// stands_for: for another model's rig, the part of the first one that each of its parts goes with.
static void take_surface(Sheet &out, const Rig &rig, const Rig::Piece &piece, int surface, const std::vector<int> &stands_for) {
	Ref<Mesh> mesh = piece.node->get_mesh();
	Array a = mesh->surface_get_arrays(surface);
	PackedVector3Array v = a[Mesh::ARRAY_VERTEX], n = a[Mesh::ARRAY_NORMAL];
	PackedFloat32Array tangent = a[Mesh::ARRAY_TANGENT], weights = a[Mesh::ARRAY_WEIGHTS];
	PackedColorArray colour = a[Mesh::ARRAY_COLOR];
	PackedVector2Array uv = a[Mesh::ARRAY_TEX_UV], uv2 = a[Mesh::ARRAY_TEX_UV2];
	PackedInt32Array bones = a[Mesh::ARRAY_BONES], index = a[Mesh::ARRAY_INDEX];
	int count = v.size(), first = int(out.at.size());
	// the parts each bone of the skin stands for, and where it puts a point at rest
	std::vector<int> part;
	std::vector<Transform3D> rest;
	Ref<Skin> skin = piece.node->get_skin();
	Node *hung = piece.node->get_node_or_null(piece.node->get_skeleton_path());
	if (bones.size() >= count * 4) {
		for (const auto &s : rig.skeletons) {
			if (s.first != hung) {
				continue;
			}
			int binds = skin.is_valid() ? skin->get_bind_count() : s.first->get_bone_count();
			for (int b = 0; b < binds; b++) {
				int bone = b;
				if (skin.is_valid()) {
					bone = skin->get_bind_bone(b);
					if (bone < 0) {
						bone = s.first->find_bone(skin->get_bind_name(b));
					}
				}
				int p = s.second + std::max(0, bone);
				part.push_back(p);
				rest.push_back(skin.is_valid() ? rig.rest[p] * skin->get_bind_pose(b) : rig.rest[piece.part]);
			}
		}
	}
	int per = count > 0 && !part.empty() ? bones.size() / count : 0;
	const Transform3D whole = rig.rest[piece.part];
	for (int i = 0; i < count; i++) {
		Transform3D t = whole;
		float w[4] = { 1, 0, 0, 0 }, p[4] = { float(piece.part), 0, 0, 0 };
		if (per >= 4) { // the four strongest pulls
			std::vector<std::pair<float, int>> pulls;
			for (int j = 0; j < per; j++) {
				int b = bones[i * per + j];
				if (weights[i * per + j] > 0.0f && b < int(part.size())) {
					pulls.push_back({ weights[i * per + j], b });
				}
			}
			std::sort(pulls.begin(), pulls.end(), [](auto &x, auto &y) { return x.first > y.first; });
			pulls.resize(std::min<size_t>(4, pulls.size()));
			float sum = 0.0f;
			for (auto &x : pulls) {
				sum += x.first;
			}
			if (sum > 0.0f) {
				t = Transform3D(Basis(Vector3(), Vector3(), Vector3()), Vector3());
				w[0] = 0.0f;
				for (size_t j = 0; j < pulls.size(); j++) {
					w[j] = pulls[j].first / sum;
					p[j] = float(part[pulls[j].second]);
					const Transform3D &r = rest[pulls[j].second];
					for (int row = 0; row < 3; row++) {
						t.basis.rows[row] += r.basis.rows[row] * w[j];
					}
					t.origin += r.origin * w[j];
				}
			}
		}
		out.at.push_back(t.xform(v[i]));
		Vector3 facing = i < n.size() ? n[i] : Vector3(0, 1, 0);
		out.normal.push_back(std::fabs(t.basis.determinant()) > 1e-20 ? t.basis.inverse().transposed().xform(facing).normalized() : facing);
		if (tangent.size() >= (i + 1) * 4) {
			out.tangents = true;
			Vector3 g = t.basis.xform(Vector3(tangent[i * 4], tangent[i * 4 + 1], tangent[i * 4 + 2])).normalized();
			out.tangent.insert(out.tangent.end(), { float(g.x), float(g.y), float(g.z), tangent[i * 4 + 3] });
		} else {
			out.tangent.insert(out.tangent.end(), { 1, 0, 0, 1 });
		}
		out.uv.push_back(i < uv.size() ? uv[i] : Vector2());
		out.uv2s = out.uv2s || uv2.size() > 0;
		out.uv2.push_back(i < uv2.size() ? uv2[i] : Vector2());
		out.colour.push_back(i < colour.size() ? colour[i] : Color(1, 1, 1, 1));
		for (float &x : p) {
			x = stands_for.empty() ? x : float(stands_for[size_t(x)]);
		}
		out.which.insert(out.which.end(), p, p + 4);
		out.weigh.insert(out.weigh.end(), w, w + 4);
	}
	bool flipped = whole.basis.determinant() < 0.0f;
	int corners = index.size() > 0 ? index.size() : count;
	for (int i = 0; i + 2 < corners; i += 3) {
		int c[3];
		for (int j = 0; j < 3; j++) {
			c[j] = first + (index.size() > 0 ? index[i + j] : i + j);
		}
		out.index.insert(out.index.end(), { c[0], flipped ? c[2] : c[1], flipped ? c[1] : c[2] });
	}
}

// Normals averaged over points in the same spot, so a grown shape has no gaps at its edges.
static void smooth_out(Sheet &s) {
	struct Key {
		int64_t x, y, z, part;
		bool operator==(const Key &o) const { return x == o.x && y == o.y && z == o.z && part == o.part; }
	};
	struct Hash {
		size_t operator()(const Key &k) const { return size_t(k.x * 73856093 ^ k.y * 19349663 ^ k.z * 83492791 ^ k.part * 49979687); }
	};
	std::unordered_map<Key, Vector3, Hash> sums;
	auto key = [&](size_t i) { return Key{ std::llround(s.at[i].x * 4096.0), std::llround(s.at[i].y * 4096.0), std::llround(s.at[i].z * 4096.0), int64_t(s.which[i * 4]) }; };
	for (size_t i = 0; i + 2 < s.index.size(); i += 3) {
		int c[3] = { s.index[i], s.index[i + 1], s.index[i + 2] };
		for (int j = 0; j < 3; j++) { // weighed by the corner's angle, so a face cut into triangles pulls once
			Vector3 a = (s.at[c[(j + 1) % 3]] - s.at[c[j]]).normalized(), b = (s.at[c[(j + 2) % 3]] - s.at[c[j]]).normalized();
			sums[key(c[j])] += s.normal[c[j]] * std::acos(Math::clamp(float(a.dot(b)), -1.0f, 1.0f));
		}
	}
	for (size_t i = 0; i < s.at.size(); i++) {
		Vector3 n = sums[key(i)];
		s.smooth.push_back(n.length_squared() > 1e-8f ? n.normalized() : s.normal[i]);
	}
}

template <class Packed, class T>
static Packed packed(const std::vector<T> &v) {
	Packed p;
	p.resize(v.size());
	std::copy(v.begin(), v.end(), p.ptrw());
	return p;
}

static std::vector<Sheet> take(const Rig &rig, const std::vector<int> &stands_for) {
	std::vector<Sheet> sheets;
	for (const Rig::Piece &piece : rig.pieces) {
		for (int s = 0; s < piece.node->get_mesh()->get_surface_count(); s++) {
			Ref<ArrayMesh> made = piece.node->get_mesh();
			if (made.is_valid() && made->surface_get_primitive_type(s) != Mesh::PRIMITIVE_TRIANGLES) {
				WARN_PRINT("a model's lines, points and strips are not drawn in a crowd; only its triangles");
				continue;
			}
			Ref<Material> m = piece.node->get_active_material(s);
			Sheet *to = nullptr;
			for (Sheet &sheet : sheets) {
				if (sheet.material == m) {
					to = &sheet;
				}
			}
			if (!to) {
				sheets.emplace_back();
				to = &sheets.back();
				to->material = m;
			}
			take_surface(*to, rig, piece, s, stands_for);
		}
	}
	sheets.erase(std::remove_if(sheets.begin(), sheets.end(), [](const Sheet &s) { return s.index.empty(); }), sheets.end());
	return sheets;
}

// The same sheet with about this share of its triangles.
static std::vector<int> simpler(const Sheet &s, float want, float most_wrong) {
	std::vector<float> at, looks;
	std::vector<int> part;
	for (size_t i = 0; i < s.at.size(); i++) {
		at.insert(at.end(), { float(s.at[i].x), float(s.at[i].y), float(s.at[i].z) });
		const Vector3 &n = s.normal[i];
		const Color &c = s.colour[i];
		looks.insert(looks.end(), { float(n.x), float(n.y), float(n.z), c.r, c.g, c.b, c.a, float(s.uv[i].x), float(s.uv[i].y) });
		part.push_back(int(s.which[i * 4]));
	}
	const float weigh[9] = { 0.25f, 0.25f, 0.25f, 0.5f, 0.5f, 0.5f, 1.0f, s.tangents ? 0.5f : 0.1f, s.tangents ? 0.5f : 0.1f };
	return simplify(s.index, at, looks, weigh, 9, part, want, most_wrong);
}

bool CommandCrowd::build(Kind *k, Node3D *middle, Node3D *far) {
	std::vector<Sheet> own[3]; // the model's, and the simpler ones the game gave
	own[0] = take(k->rig, {});
	Node3D *given[3] = { nullptr, middle, far };
	for (int d = 1; d < 3; d++) {
		if (!given[d]) {
			continue;
		}
		Rig rig;
		rig.read(given[d]);
		std::vector<int> stands_for;
		for (size_t i = 0; i < rig.names.size(); i++) { // a part the model does not have rides on the one it hangs from, or the first
			int p = k->rig.find(rig.names[i]);
			stands_for.push_back(p >= 0 ? p : rig.parent[i] >= 0 ? stands_for[rig.parent[i]] : 0);
		}
		own[d] = take(rig, stands_for);
	}
	if (own[0].empty()) {
		return false;
	}
	const uint64_t float4 = Mesh::ARRAY_CUSTOM_RGBA_FLOAT, float3 = Mesh::ARRAY_CUSTOM_RGB_FLOAT;
	const uint64_t format = (float4 << Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT) | (float4 << Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT) | (float3 << Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT);
	std::vector<Array> arrays[3];
	std::vector<Ref<ShaderMaterial>> solid[3], partial[3];
	bool first = true;
	const size_t parts = k->rig.names.size();
	std::vector<AABB> boxes(parts);
	std::unique_ptr<bool[]> any(new bool[parts]());
	for (int d = 0; d < 3; d++) {
		for (Sheet &s : own[d]) {
			smooth_out(s);
			if (d == 0) {
				for (const Vector3 &p : s.at) {
					k->box = first ? AABB(p, Vector3()) : k->box.expand(p);
					first = false;
				}
				for (size_t i = 0; i < s.at.size(); i++) {
					for (int j = 0; j < 4; j++) {
						if (s.weigh[i * 4 + j] > 0.0f) {
							AABB &b = boxes[size_t(s.which[i * 4 + j])];
							bool &has = any[size_t(s.which[i * 4 + j])];
							b = has ? b.expand(s.at[i]) : AABB(s.at[i], Vector3());
							has = true;
						}
					}
				}
			}
			std::vector<float> smooth;
			for (const Vector3 &n : s.smooth) {
				smooth.insert(smooth.end(), { float(n.x), float(n.y), float(n.z) });
			}
			Array a;
			a.resize(Mesh::ARRAY_MAX);
			a[Mesh::ARRAY_VERTEX] = packed<PackedVector3Array>(s.at);
			a[Mesh::ARRAY_NORMAL] = packed<PackedVector3Array>(s.normal);
			if (s.tangents) {
				a[Mesh::ARRAY_TANGENT] = packed<PackedFloat32Array>(s.tangent);
			}
			a[Mesh::ARRAY_COLOR] = packed<PackedColorArray>(s.colour);
			a[Mesh::ARRAY_TEX_UV] = packed<PackedVector2Array>(s.uv);
			if (s.uv2s) {
				a[Mesh::ARRAY_TEX_UV2] = packed<PackedVector2Array>(s.uv2);
			}
			a[Mesh::ARRAY_CUSTOM0] = packed<PackedFloat32Array>(s.which);
			a[Mesh::ARRAY_CUSTOM1] = packed<PackedFloat32Array>(s.weigh);
			a[Mesh::ARRAY_CUSTOM2] = packed<PackedFloat32Array>(smooth);
			arrays[d].push_back(a);
			Ref<CommandModelMaterial> look = CommandModelMaterial::from(s.material);
			Ref<ShaderMaterial> own_look = CommandModelMaterial::posed(s.material, false);
			solid[d].push_back(own_look.is_valid() ? own_look : look->version(CommandModelMaterial::CROWD));
			partial[d].push_back(own_look.is_valid() ? CommandModelMaterial::posed(s.material, true) : look->version(CommandModelMaterial::CROWD | CommandModelMaterial::PARTIAL));
		}
	}
	for (size_t i = 0; i < parts; i++) {
		k->round.push_back({ boxes[i].get_center(), any[i] ? float(boxes[i].size.length()) * 0.5f : -1.0f });
		k->rest_back.push_back(std::fabs(k->rig.rest[i].basis.determinant()) > 1e-20 ? k->rig.rest[i].affine_inverse() : Transform3D());
	}
	Ref<ArrayMesh> half_made[3]; // for copies being built or fading: near, and far
	std::vector<std::vector<int>> simplest; // the far one's
	for (int d = 0; d < 4; d++) {
		k->mesh[d].instantiate();
		// where this distance's shape comes from: the game's, or the next nearer one the game gave, simplified
		int from = d < 3 && !own[d].empty() ? d : d == 3 && !own[2].empty() ? 2 : d >= 2 && !own[1].empty() ? 1 : 0;
		const bool same = from == d;
		for (size_t s = 0; s < own[from].size(); s++) {
			Array a = arrays[from][s].duplicate();
			std::vector<int> index = same ? own[from][s].index : d == 3 ? simpler(own[from][s], from == 2 ? 0.2f : 0.02f, 0.1f) : simpler(own[from][s], d == 1 ? 0.45f : from == 1 ? 0.3f : 0.1f, d == 1 ? 0.02f : 0.08f);
			if (index.empty()) {
				index = d == 3 ? simplest[s] : own[from][s].index;
			}
			a[Mesh::ARRAY_INDEX] = packed<PackedInt32Array>(index);
			if (d == 2) {
				simplest.push_back(index);
			}
			k->mesh[d]->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, a, TypedArray<Array>(), Dictionary(), format);
			k->mesh[d]->surface_set_material(int(s), solid[from][s]);
		}
		if (d == 0 || d == 2) {
			half_made[d] = k->mesh[d]->duplicate();
			for (size_t s = 0; s < partial[from].size(); s++) {
				half_made[d]->surface_set_material(int(s), partial[from][s]);
			}
		}
	}
	Ref<ShaderMaterial> outline;
	outline.instantiate();
	outline->set_shader(shader_of(posing(outline_shader).c_str()));
	outline->set_shader_parameter("thick", outline_px);
	outline->set_shader_parameter("most", k->box.size.length() * 0.025f);
	k->middle = k->box.get_center();
	k->across = k->box.size.length();
	k->outline = outline;
	for (auto &list : { solid[0], solid[1], solid[2], partial[0], partial[1], partial[2], std::vector<Ref<ShaderMaterial>>{ outline } }) {
		k->looks.insert(k->looks.end(), list.begin(), list.end());
	}
	for (Ref<ShaderMaterial> &m : k->looks) {
		if (team_floor >= 0.0f) {
			m->set_shader_parameter("team_floor", team_floor);
		}
		for (const KeyValue<StringName, Variant> &e : shared) {
			m->set_shader_parameter(e.key, e.value);
		}
		m->set_shader_parameter("parts", int(k->rig.names.size()));
		m->set_shader_parameter("build_span", Vector2(k->box.position.y, k->box.get_end().y));
	}
	const Ref<ArrayMesh> drawn_as[DRAWS] = { k->mesh[0], k->mesh[1], k->mesh[2], half_made[0], k->mesh[1], half_made[2], k->mesh[3], k->mesh[3] };
	for (int d = 0; d < DRAWS; d++) {
		k->draw[d].make(this, drawn_as[d], Batch::needs_colours(), true, d == OUTLINED ? Ref<Material>(outline) : Ref<Material>());
	}
	casts(k);
	return true;
}

int CommandCrowd::add_kind(Node3D *model, Node3D *middle, Node3D *far) {
	ERR_FAIL_NULL_V(model, -1);
	Kind *k = new Kind;
	k->rig.read(model);
	if (!build(k, middle, far)) {
		delete k;
		ERR_FAIL_V_MSG(-1, "the model has no triangles");
	}
	k->rig.pieces.clear(); // the model itself may go now
	k->rig.skeletons.clear();
	k->motion.half = true;
	k->tapes.push_back(Tape()); // recording 0: at rest
	k->poses.resize(k->rig.names.size());
	kinds.push_back(k);
	return int(kinds.size()) - 1;
}

int CommandCrowd::add_motion(int kind, const Ref<CommandMotion> &motion) {
	ERR_FAIL_INDEX_V(kind, int(kinds.size()), -1);
	ERR_FAIL_COND_V(motion.is_null() || motion->get_steps() == 0, -1);
	Kind *k = kinds[kind];
	int n = int(k->rig.names.size());
	std::vector<int> from(n, -1); // matched by name: a recording of a model with other parts still plays on those they share
	for (int i = 0; i < n; i++) {
		from[i] = int(motion->parts.find(k->rig.names[i]));
	}
	Tape t;
	t.first = int(k->poses.size()) / n;
	t.steps = motion->get_steps();
	t.rate = motion->rate;
	t.loop = motion->loop;
	for (int s = 0; s < t.steps; s++) {
		for (int i = 0; i < n; i++) {
			k->poses.push_back(from[i] >= 0 ? motion->step(s, from[i]) : Pose());
		}
	}
	k->tapes.push_back(t);
	k->motion_new = true;
	dirty = true;
	return int(k->tapes.size()) - 1;
}

PackedStringArray CommandCrowd::get_parts(int kind) const {
	PackedStringArray a;
	ERR_FAIL_INDEX_V(kind, int(kinds.size()), a);
	for (const String &s : kinds[kind]->rig.names) {
		a.push_back(s);
	}
	return a;
}
int CommandCrowd::find_part(int kind, const String &name) const {
	ERR_FAIL_INDEX_V(kind, int(kinds.size()), -1);
	return kinds[kind]->rig.find(name);
}
Ref<ArrayMesh> CommandCrowd::get_mesh(int kind, int distance) const {
	ERR_FAIL_INDEX_V(distance, 4, Ref<ArrayMesh>());
	ERR_FAIL_INDEX_V(kind, int(kinds.size()), Ref<ArrayMesh>());
	return kinds[kind]->mesh[distance];
}

// ---- copies ------------------------------------------------------------------------------------------------------------

#define COPY_OR(id, ...)                                     \
	Copy *c = copy(id);                                      \
	ERR_FAIL_NULL_V_MSG(c, __VA_ARGS__, "no such copy");
#define COPY(id)                                             \
	Copy *c = copy(id);                                      \
	ERR_FAIL_NULL_MSG(c, "no such copy");                    \
	dirty = true;

static float grown(const Transform3D &t) {
	const Vector3 s = t.basis.get_scale().abs();
	return std::max(s.x, std::max(s.y, s.z));
}

int CommandCrowd::add(int kind, const Transform3D &place) {
	ERR_FAIL_INDEX_V(kind, int(kinds.size()), -1);
	int i;
	if (spare.empty()) {
		i = int(copies.size());
		ERR_FAIL_COND_V_MSG(i > 0xfffff, -1, "too many copies");
		copies.emplace_back();
	} else {
		i = spare.back();
		spare.pop_back();
	}
	Kind *k = kinds[kind];
	Copy &c = copies[i];
	int stamp = c.stamp;
	c = Copy();
	c.stamp = stamp;
	c.kind = kind;
	c.place = place;
	c.grow = grown(place);
	c.slot = int(k->ids.size());
	k->ids.push_back(i);
	k->state.size(int(k->ids.size()) * HEAD);
	write_state(k, c);
	alive++;
	dirty = true;
	return number(i, c.stamp);
}

static Transform3D place_of(const float *f) {
	return Transform3D(Basis(Vector3(f[0], f[4], f[8]), Vector3(f[1], f[5], f[9]), Vector3(f[2], f[6], f[10])), Vector3(f[3], f[7], f[11]));
}

PackedInt32Array CommandCrowd::add_many(int kind, const PackedFloat32Array &places) {
	PackedInt32Array ids;
	for (int i = 0; i + 12 <= places.size(); i += 12) {
		ids.push_back(add(kind, place_of(places.ptr() + i)));
	}
	return ids;
}

void CommandCrowd::remove(int id) {
	COPY(id)
	Kind *k = kinds[c->kind];
	int last = k->ids.back();
	k->ids[c->slot] = last;
	copies[last].slot = c->slot;
	k->ids.pop_back();
	k->state_new = true;
	if (last != (id & 0xfffff)) {
		write_state(k, copies[last]);
	}
	if (c->speed != Vector3() || c->turn != 0.0f) {
		moving--;
	}
	let_go(*c);
	c->kind = -1;
	c->stamp++;
	c->turned.clear();
	c->whole.clear();
	spare.push_back(id & 0xfffff);
	alive--;
}

void CommandCrowd::clear() {
	for (size_t i = 0; i < copies.size(); i++) {
		if (copies[i].kind >= 0) {
			remove(number(int(i), copies[i].stamp));
		}
	}
}

void CommandCrowd::set_place(int id, const Transform3D &place) {
	COPY(id)
	c->place = place;
	c->grow = grown(place);
	c->led = true;
}
Transform3D CommandCrowd::get_place(int id) const {
	const Copy *c = copy(id);
	ERR_FAIL_NULL_V(c, Transform3D());
	return c->place;
}
void CommandCrowd::set_places(const PackedInt32Array &ids, const PackedFloat32Array &places) {
	ERR_FAIL_COND(places.size() < ids.size() * 12);
	dirty = true;
	for (int i = 0; i < ids.size(); i++) {
		if (Copy *c = copy(ids[i])) { // one that is gone does not hold up the rest
			c->place = place_of(places.ptr() + i * 12);
			c->grow = grown(c->place);
			c->led = true;
		}
	}
}
PackedVector3Array CommandCrowd::get_spots(const PackedInt32Array &ids) const {
	PackedVector3Array out;
	out.resize(ids.size());
	for (int i = 0; i < ids.size(); i++) {
		const Copy *c = copy(ids[i]);
		out.set(i, c ? c->place.xform(kinds[c->kind]->middle) : Vector3());
	}
	return out;
}
void CommandCrowd::set_moving(int id, const Vector3 &speed, double turn) {
	COPY(id)
	bool was = c->speed != Vector3() || c->turn != 0.0f, is = speed != Vector3() || turn != 0.0;
	moving += int(is) - int(was);
	c->speed = speed;
	c->turn = turn;
	c->led = true;
}

void CommandCrowd::touch(Copy &c) {
	write_state(kinds[c.kind], c);
}
void CommandCrowd::set_team(int id, const Color &v) {
	COPY(id)
	c->team = v;
	c->led = true;
	touch(*c);
}
void CommandCrowd::set_damage(int id, double v) {
	COPY(id)
	c->damage = v;
	touch(*c);
}
void CommandCrowd::set_built(int id, double v) {
	COPY(id)
	c->built = v;
	touch(*c);
}
void CommandCrowd::set_glow(int id, double v) {
	COPY(id)
	c->glow = v;
	touch(*c);
}
void CommandCrowd::set_flash(int id, double v) {
	COPY(id)
	c->flash = v;
	touch(*c);
}
void CommandCrowd::set_marked(int id, bool outline, bool ring, const Color &colour) {
	COPY(id)
	c->outline = outline;
	c->ring = ring;
	c->mark = colour;
	touch(*c);
}

void CommandCrowd::play(int id, int motion, double speed, double blend, double from) {
	COPY(id)
	ERR_FAIL_INDEX(motion, int(kinds[c->kind]->tapes.size()));
	c->before = c->now;
	c->now.motion = motion;
	c->now.speed = speed;
	c->now.began = float(clock) - (speed != 0.0 ? from / speed : 0.0);
	c->blend_began = blend > 0.0 ? float(clock) : -1e6f;
	c->blend_rate = blend > 0.0 ? 1.0f / blend : 1.0f;
	touch(*c);
}

CommandCrowd::Turned &CommandCrowd::turned(Copy &c, int part) {
	for (Turned &t : c.turned) {
		if (t.part == part) {
			return t;
		}
	}
	if (c.turned.empty()) {
		kinds[c.kind]->state_new = true;
	}
	// kept in order, so a parent's turn is there before its children's
	auto at = c.turned.begin();
	while (at != c.turned.end() && at->part < part) {
		++at;
	}
	Turned t;
	t.part = part;
	return *c.turned.insert(at, t);
}
void CommandCrowd::pose_part(int id, int part, const Transform3D &turn) {
	COPY(id)
	ERR_FAIL_INDEX(part, int(kinds[c->kind]->rig.names.size()));
	turned(*c, part).pose = Pose::from(turn);
}
void CommandCrowd::pose_many(const PackedInt32Array &ids, int part, const PackedVector4Array &turns) {
	ERR_FAIL_COND(turns.size() < ids.size());
	dirty = true;
	for (int i = 0; i < ids.size(); i++) {
		Copy *c = copy(ids[i]);
		if (!c) {
			continue;
		}
		ERR_FAIL_INDEX(part, int(kinds[c->kind]->rig.names.size()));
		const Vector4 q = turns[i];
		turned(*c, part).pose.turn = Quaternion(q.x, q.y, q.z, q.w).normalized();
	}
}
void CommandCrowd::set_poses(const PackedInt32Array &ids, const PackedFloat32Array &places, bool in_model) {
	const Kind *k = nullptr;
	int kind = -1, n = 0;
	for (int i = 0; i < ids.size(); i++) {
		Copy *c = copy(ids[i]);
		if (!c) {
			continue;
		}
		if (!k) {
			kind = c->kind;
			k = kinds[kind];
			n = int(k->rig.names.size());
			ERR_FAIL_COND_MSG(int64_t(places.size()) < int64_t(ids.size()) * n * 12, "twelve numbers are needed for each part of each copy");
		}
		ERR_FAIL_COND_MSG(c->kind != kind, "all the copies must be of one kind");
		if (c->whole.empty()) {
			c->whole.resize(size_t(n) * 12);
			kinds[kind]->state_new = true;
		}
	}
	if (!k) {
		return;
	}
	const int *id = ids.ptr();
	const float *from = places.ptr();
	share_out((ids.size() + 31) / 32, 2, [&](int block) {
		std::vector<Transform3D> in(n);
		int end = std::min(int(ids.size()), (block + 1) * 32);
		for (int i = block * 32; i < end; i++) {
			Copy *c = copy(id[i]);
			if (!c) {
				continue;
			}
			const float *f = from + size_t(i) * n * 12;
			float reach = 0.0f;
			for (int p = 0; p < n; p++, f += 12) {
				Transform3D t = place_of(f);
				int up = k->rig.parent[p];
				in[p] = !in_model && up >= 0 ? in[up] * t : t;
				t = in[p] * k->rest_back[p];
				Batch::place(&c->whole[size_t(p) * 12], t);
				if (k->round[p].second >= 0.0f) {
					float big = std::sqrt(std::max(t.basis.get_column(0).length_squared(), std::max(t.basis.get_column(1).length_squared(), t.basis.get_column(2).length_squared())));
					reach = std::max(reach, float(t.xform(k->round[p].first).distance_to(k->middle)) + k->round[p].second * big);
				}
			}
			c->reach = reach;
			c->whole_new = true;
		}
	});
	dirty = true;
}
void CommandCrowd::spin_part(int id, int part, const Vector3 &axis, double speed) {
	COPY(id)
	ERR_FAIL_INDEX(part, int(kinds[c->kind]->rig.names.size()));
	Turned &t = turned(*c, part);
	t.axis = axis.normalized();
	t.spin = speed;
}
void CommandCrowd::release_parts(int id) {
	COPY(id)
	c->turned.clear();
	c->whole.clear();
	c->reach = 0.0f;
	touch(*c);
}

// What the graphics card does for recorded motion (posing.gdshaderinc), done here.
Pose CommandCrowd::played(const Kind *k, const Copy &c, int part) const {
	int n = int(k->rig.names.size());
	auto one = [&](const Played &p) {
		const Tape &t = k->tapes[p.motion];
		float at = (float(clock) - p.began) * p.speed * t.rate;
		at = t.loop ? Math::fposmod(at, float(t.steps)) : Math::clamp(at, 0.0f, float(t.steps - 1));
		int a = std::min(int(at), t.steps - 1), b = t.loop ? (a + 1) % t.steps : std::min(a + 1, t.steps - 1);
		const Pose &pa = k->poses[size_t(t.first + a) * n + part];
		return a == b ? pa : mix(pa, k->poses[size_t(t.first + b) * n + part], at - a);
	};
	Pose p = one(c.now);
	float t = (float(clock) - c.blend_began) * c.blend_rate;
	return t < 1.0f ? mix(one(c.before), p, t * t * (3.0f - 2.0f * t)) : p;
}

void CommandCrowd::pose_copy(const Kind *k, const Copy &c, Pose *out) const {
	int n = int(k->rig.names.size());
	thread_local std::vector<Pose> change; // how much each part has been moved off its recording
	thread_local std::vector<char> changed;
	change.resize(n);
	changed.assign(n, 0);
	bool still = c.now.motion == 0 && (float(clock) - c.blend_began) * c.blend_rate >= 1.0f;
	size_t next = 0;
	for (int i = 0; i < n; i++) {
		Pose p = still ? Pose() : played(k, c, i);
		int up = k->rig.parent[i];
		if (up >= 0 && changed[up]) {
			change[i] = change[up];
			changed[i] = 1;
			p = change[i] * p;
		}
		if (next < c.turned.size() && c.turned[next].part == i) {
			const Turned &t = c.turned[next++];
			Pose turn = t.pose;
			if (t.spin != 0.0f) {
				turn.turn = turn.turn * Quaternion(t.axis, float(Math::fposmod(clock * t.spin, godot::Math::TAU)));
			}
			// about the joint, in the part's own directions
			Pose now = p * k->rig.joint[i] * turn * k->rig.joint_back[i];
			Pose by = now * p.inverse();
			change[i] = changed[i] ? by * change[i] : by;
			changed[i] = 1;
			p = now;
		}
		out[i] = p;
	}
}

Transform3D CommandCrowd::get_part_place(int id, int part) const {
	const Copy *c = copy(id);
	ERR_FAIL_NULL_V(c, Transform3D());
	const Kind *k = kinds[c->kind];
	ERR_FAIL_INDEX_V(part, int(k->rig.names.size()), Transform3D());
	if (!c->whole.empty()) {
		return c->place * place_of(&c->whole[size_t(part) * 12]) * k->rig.rest[part];
	}
	std::vector<Pose> poses(k->rig.names.size());
	pose_copy(k, *c, poses.data());
	return c->place * poses[part].transform() * k->rig.rest[part];
}

// ---- drawing -----------------------------------------------------------------------------------------------------------

void CommandCrowd::set_numbers(const PackedInt32Array &ids, const PackedFloat32Array &numbers) {
	ERR_FAIL_COND(numbers.size() < ids.size() * 4);
	for (int i = 0; i < ids.size(); i++) {
		Copy *c = copy(ids[i]);
		if (!c) {
			continue;
		}
		const float *n = numbers.ptr() + i * 4;
		dirty = dirty || c->own[3] != n[3];
		std::memcpy(c->own, n, 16);
		Kind *k = kinds[c->kind];
		std::memcpy(k->state.floats() + (size_t(c->slot) * HEAD + 5) * 4, n, 16);
		k->numbers_new = true;
	}
}

void CommandCrowd::set_shared(const StringName &name, const Variant &value) {
	shared[name] = value;
	for (Kind *k : kinds) {
		for (const Ref<ShaderMaterial> &m : k->looks) {
			m->set_shader_parameter(name, value);
		}
	}
}

void CommandCrowd::write_state(Kind *k, Copy &c) {
	k->state_new = true;
	float *f = k->state.floats() + size_t(c.slot) * HEAD * 4;
	const Color t = c.team.srgb_to_linear();
	auto tape = [&](const Played &p) {
		const Tape &a = k->tapes[p.motion];
		f[0] = float(a.first * int(k->rig.names.size()) * 2);
		f[1] = a.loop ? float(a.steps) : -float(a.steps);
		f[2] = p.began;
		f[3] = p.speed * a.rate;
		f += 4;
	};
	const float mark = float(c.mark.get_r8() + c.mark.get_g8() * 256 + c.mark.get_b8() * 65536);
	const float head[8] = { t.r, t.g, t.b, c.damage, c.built, c.glow, c.flash, mark };
	std::memcpy(f, head, 32);
	f += 8;
	tape(c.now);
	tape(c.before);
	f[0] = c.blend_began;
	f[1] = c.blend_rate;
	f[2] = -1.0f;
	f[3] = 0.0f;
	std::memcpy(f + 4, c.own, 16);
}

void CommandCrowd::step(double seconds) {
	clock += seconds;
	if (moving > 0 && seconds != 0.0) {
		float dt = float(seconds);
		share_out((int(copies.size()) + 511) / 512, 4, [&](int block) {
			int end = std::min(int(copies.size()), (block + 1) * 512);
			for (int i = block * 512; i < end; i++) {
				Copy &c = copies[i];
				if (c.kind < 0) {
					continue;
				}
				if (c.turn != 0.0f) {
					Basis b(Vector3(0, 1, 0), c.turn * dt);
					c.place.basis = b * c.place.basis;
					c.speed = b.xform(c.speed);
				}
				c.place.origin += c.speed * dt;
			}
		});
		dirty = true;
	}
}

void CommandCrowd::advance(double seconds) {
	step(seconds);
	dirty = true;
}

// ---- giving way to icons -----------------------------------------------------------------------------------------------
// Far out a copy goes as its icon comes. The game says nothing of which icon is which copy's: it is the one at its place.

void CommandCrowd::let_go(Copy &c) {
	if (c.icon < 0) {
		return;
	}
	if (std::find(CommandIcons::all.begin(), CommandIcons::all.end(), c.over) != CommandIcons::all.end()) {
		if (CommandIcons::Thing *t = c.over->thing(c.icon)) {
			t->taken = false;
		}
	}
	c.icon = -1;
	bound--;
	to_pair = true;
}

void CommandCrowd::forget_icons() {
	for (Copy &c : copies) {
		let_go(c);
	}
	for (CommandIcons *i : CommandIcons::all) {
		i->set_plain(this, {});
	}
	overs.clear();
	overs_were = 0;
	marker = nullptr;
}

// Which icons there are now.
void CommandCrowd::look_over() {
	overs.clear();
	uint64_t are = 0;
	if (!own_changeover) {
		for (CommandIcons *i : CommandIcons::all) {
			if (i->things.empty() || i->get_viewport() != get_viewport() || !i->is_visible_in_tree() || !i->can_process()) {
				continue;
			}
			Eye eye = Eye::of(i);
			if (eye.valid) {
				are = are * 31 + i->get_instance_id() + i->changes;
				overs.push_back({ i, eye, i->get_global_transform().affine_inverse() * get_global_transform(), {} });
			}
		}
	}
	if (are != overs_were) {
		overs_were = are;
		to_pair = true;
		dirty = dirty || bound > 0;
	}
	to_pair = to_pair || dirty;
	const uint64_t frame = Engine::get_singleton()->get_process_frames();
	if (to_pair && !overs.empty() && alive > bound && (paired_at == 0 || frame >= paired_at + 15)) { // now and then is enough: till then both are drawn
		paired_at = std::max<uint64_t>(frame, 1);
		to_pair = false;
		pair();
	}
}

void CommandCrowd::pair() {
	struct Free {
		Vector3 at;
		int id;
		float across;
		Copy *owner = nullptr;
		float distance = 1e30f;
	};
	for (Over &o : overs) {
		std::vector<Free> free;
		float widest = 0.0f;
		for (size_t i = 0; i < o.icons->things.size(); i++) {
			const CommandIcons::Thing &t = o.icons->things[i];
			if (t.used && !t.taken && t.across > 0.0f) {
				free.push_back({ t.at, number(int(i), t.stamp), t.across });
				widest = std::max(widest, t.across);
			}
		}
		if (free.empty()) {
			continue;
		}
		// squares of land, so that each copy looks at the few icons near it
		const float cell = widest * 4.0f;
		auto square = [&](const Vector3 &p, int x, int z) { return (int64_t(std::floor(p.x / cell)) + x) << 32 ^ ((int64_t(std::floor(p.z / cell)) + z) & 0xffffffff); };
		std::unordered_map<int64_t, std::vector<Free *>> on;
		for (Free &f : free) {
			on[square(f.at, 0, 0)].push_back(&f);
		}
		for (Copy &c : copies) {
			if (c.kind < 0 || c.icon >= 0 || c.grow <= 0.0f) {
				continue;
			}
			Kind *k = kinds[c.kind];
			const float across = k->across * c.grow;
			const Vector3 foot = o.in.xform(c.place.origin), middle = o.in.xform(c.place.xform(k->middle));
			Free *best = nullptr;
			float nearest = 1e30f;
			for (int x = -1; x <= 1; x++) {
				for (int z = -1; z <= 1; z++) {
					auto here = on.find(square(middle, x, z));
					if (here == on.end()) {
						continue;
					}
					for (Free *f : here->second) {
						const float off = std::min(f->at.distance_to(foot), f->at.distance_to(middle));
						if (f->id >= 0 && off < nearest && off <= std::min(across, f->across * 4.0f) * 0.75f && f->across <= across * 4.0f && across <= f->across * 8.0f) {
							best = f;
							nearest = off;
						}
					}
				}
			}
			// Resolve competing claims before marking a kind. A large walker
			// must not take a nearby tank's icon just because it came first.
			if (best && nearest < best->distance) {
				best->owner = &c;
				best->distance = nearest;
			}
		}
		for (const Free &f : free) {
			if (!f.owner) {
				continue;
			}
			Copy &c = *f.owner;
			c.over = marker = o.icons;
			c.icon = f.id;
			o.icons->thing(c.icon)->taken = true;
			kinds[c.kind]->iconed = dirty = true;
			bound++;
		}
	}
}

// How far a copy has given way to an icon: 0 not at all, 1 wholly. One of which the game gave no icon gets a plain mark, if others
// of its crowd have icons and it is no scenery.
float CommandCrowd::given_way(Kind *k, Copy &c, const Vector3 &at, float across) {
	if (c.icon >= 0) {
		for (const Over &o : overs) {
			if (o.icons != c.over) {
				continue;
			}
			const CommandIcons::Thing *t = o.icons->thing(c.icon);
			if (t && t->colour.a > 0.5f && t->at.distance_to(o.in.xform(at)) <= std::max(across, t->across) * 3.0f) {
				return o.icons->blend_of(o.eye, t->at, t->across);
			}
			if (!t || t->colour.a > 0.5f) {
				let_go(c);
			}
			return 0.0f;
		}
		if (std::find(CommandIcons::all.begin(), CommandIcons::all.end(), c.over) == CommandIcons::all.end()) {
			let_go(c);
		}
		return 0.0f; // its icons are hidden
	}
	if (bound == 0 || k->iconed || !c.led || c.own[3] >= 1.0f || across < 1e-4f) {
		return 0.0f;
	}
	for (Over &o : overs) {
		if (o.icons == marker) {
			const Vector3 p = o.in.xform(at);
			const float blend = o.icons->blend_of(o.eye, p, across);
			if (blend > 0.0f) {
				o.plain.push_back({ p, c.team.srgb_to_linear(), across, 1.0f - c.own[3], c.outline || c.ring });
			}
			return blend;
		}
	}
	return 0.0f;
}

void CommandCrowd::draw_all() {
	uint64_t began = Time::get_singleton()->get_ticks_usec();
	Eye eye = Eye::of(this);
	if (!eye.valid) {
		return;
	}
	if (eye != last) {
		dirty = true;
		last = eye;
	}
	look_over();
	posed = 0;
	AABB around;
	bool any = false, redraw = dirty;
	const int were_bound = bound;
	if (redraw) {
		std::fill(drawn, drawn + DRAWS, 0);
		gone = 0;
		rings.begin();
	}
	for (Kind *k : kinds) {
		if (k->ids.empty() && std::all_of(k->draw, k->draw + DRAWS, [](const Batch &b) { return b.count == 0; })) {
			continue;
		}
		// hand-posed copies
		if (k->state_new) {
			k->with_parts.clear();
			for (int i : k->ids) {
				Copy &c = copies[i];
				if (!c.turned.empty() || !c.whole.empty()) {
					k->with_parts.push_back(i);
				}
			}
		}
		int n = int(k->rig.names.size()), hands = int(k->with_parts.size());
		bool live_new = k->live.texture.is_null();
		bool changed = k->state_new;
		for (int j = 0; j < hands && !changed; j++) {
			const Copy &c = copies[k->with_parts[j]];
			changed = c.whole.empty() || c.whole_new;
		}
		if (hands > 0 && changed) {
			k->live.size(hands * n * 3);
			float *live = k->live.floats(), *state = k->state.floats();
			if (k->state_new) {
				for (int j = 0; j < hands; j++) {
					state[(size_t(copies[k->with_parts[j]].slot) * HEAD + 4) * 4 + 2] = float(j * n * 3);
				}
			}
			share_out((hands + 63) / 64, 2, [&](int block) {
				std::vector<Pose> poses(n);
				int end = std::min(hands, (block + 1) * 64);
				for (int j = block * 64; j < end; j++) {
					Copy &c = copies[k->with_parts[j]];
					float *to = live + size_t(j) * n * 12;
					if (!c.whole.empty()) {
						std::memcpy(to, c.whole.data(), size_t(n) * 48);
						c.whole_new = false;
						continue;
					}
					pose_copy(k, c, poses.data());
					c.reach = 0.0f;
					for (int i = 0; i < n; i++) {
						Batch::place(to + i * 12, poses[i].transform());
						if (k->round[i].second >= 0.0f) {
							c.reach = std::max(c.reach, float(poses[i].transform().xform(k->round[i].first).distance_to(k->middle)) + k->round[i].second * poses[i].scale);
						}
					}
				}
			});
			posed += hands;
			live_new = true;
		}
		bool textures = false;
		if (live_new) {
			textures = k->live.texture.is_null();
			k->live.send();
		}
		if (k->motion_new) {
			k->motion.size(int(k->poses.size()) * 2);
			uint16_t *h = k->motion.halves();
			for (size_t i = 0; i < k->poses.size(); i++) {
				write_half(h + i * 8, k->poses[i]);
			}
			k->motion.send();
			textures = true;
		}
		if (k->state_new) {
			textures = textures || k->state.texture.is_null();
			k->state.send();
		}
		if (k->numbers_new && !k->state_new) {
			k->state.send();
		}
		k->motion_new = k->state_new = k->numbers_new = false;
		for (const Ref<ShaderMaterial> &m : k->looks) {
			m->set_shader_parameter("clock", clock);
			if (textures) {
				m->set_shader_parameter("state_map", k->state.texture);
				m->set_shader_parameter("live_map", k->live.texture);
				m->set_shader_parameter("motion_map", k->motion.texture);
			}
		}
		if (!redraw) {
			continue;
		}
		for (Batch &b : k->draw) {
			b.begin();
		}
		for (int i : k->ids) {
			Copy &c = copies[i];
			Vector3 at = c.place.xform(k->middle);
			float across = k->across * c.grow;
			// far off the sides still counts: its shadow may fall in view, and a moving part may reach out
			const float reach = std::max(across, c.reach * c.grow);
			if (!eye.sees(at, std::max(across * 1.6f, reach))) {
				continue;
			}
			float px = eye.size_in_pixels(at, across);
			float fade = 0.0f;
			if (big_px > small_px) {
				fade = Math::clamp((big_px - px) / (big_px - small_px), 0.0f, 1.0f);
			} else if (!overs.empty()) {
				fade = given_way(k, c, at, across);
			}
			fade = std::max(fade, c.own[3]);
			if (c.ring) {
				float *f = rings.next();
				float r = std::max(k->box.size.x, k->box.size.z) * 0.62f * c.grow;
				Batch::place(f, Transform3D(Basis().scaled(Vector3(r, r, r)), c.place.origin));
				const Color q = c.mark.srgb_to_linear();
				f[12] = q.r, f[13] = q.g, f[14] = q.b, f[15] = q.a;
			}
			AABB one(at - Vector3(reach, reach, reach), Vector3(reach, reach, reach) * 2.0f);
			around = any ? around.merge(one) : one;
			any = true;
			if (fade >= 1.0f) {
				gone++;
				continue;
			}
			const bool whole = c.built >= 1.0f && fade <= 0.0f;
			int which = px > middle_px ? (whole ? CLOSE : PARTIAL) : px > far_px ? (whole ? BETWEEN : PARTIAL) : !whole ? PARTIAL_FAR : px > TINY_PX ? DISTANT : TINY;
			float *f = k->draw[which].next();
			Batch::place(f, c.place);
			f = k->draw[which].custom(f);
			f[0] = float(c.slot & 1023), f[1] = fade, f[2] = float(c.slot >> 10), f[3] = 0;
			drawn[which]++;
			if (which == DISTANT && shadows) {
				f = k->draw[CAST].next();
				Batch::place(f, c.place);
				f = k->draw[CAST].custom(f);
				f[0] = float(c.slot & 1023), f[1] = 0, f[2] = float(c.slot >> 10), f[3] = 0;
			}
			if (c.outline && fade <= 0.5f) {
				f = k->draw[OUTLINED].next();
				Batch::place(f, c.place);
				f = k->draw[OUTLINED].custom(f);
				f[0] = float(c.slot & 1023), f[1] = 0, f[2] = float(c.slot >> 10), f[3] = 0;
				drawn[OUTLINED]++;
			}
		}
	}
	if (redraw) {
		for (Kind *k : kinds) {
			for (Batch &b : k->draw) {
				b.end(around);
			}
		}
		if (rings.count > 0 && !rings.node) {
			Ref<ArrayMesh> mesh;
			mesh.instantiate();
			PackedVector3Array v;
			PackedVector2Array uv;
			PackedInt32Array index;
			const int N = 64;
			for (int i = 0; i <= N; i++) {
				for (int s = -1; s <= 1; s++) {
					float t = i * float(godot::Math::TAU) / N;
					v.push_back(Vector3(std::cos(t), 0, std::sin(t)));
					uv.push_back(Vector2(i / float(N), s));
				}
			}
			for (int i = 0; i < N; i++) {
				for (int s = 0; s < 2; s++) {
					int a = i * 3 + s;
					const int six[6] = { a, a + 1, a + 3, a + 1, a + 4, a + 3 };
					for (int x : six) {
						index.push_back(x);
					}
				}
			}
			Array a;
			a.resize(Mesh::ARRAY_MAX);
			a[Mesh::ARRAY_VERTEX] = v;
			a[Mesh::ARRAY_TEX_UV] = uv;
			a[Mesh::ARRAY_INDEX] = index;
			mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, a);
			if (ring_look.is_null()) {
				ring_look.instantiate();
				ring_look->set_shader(shader_of(ring_shader));
			}
			PackedFloat32Array keep = rings.data;
			int count = rings.count;
			rings.make(this, mesh, false, true, ring_look);
			rings.node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			rings.data = keep;
			rings.count = count;
		}
		rings.end(around);
		for (Over &o : overs) {
			o.icons->set_plain(this, std::move(o.plain));
		}
		dirty = bound != were_bound;
	}
	if (ring_look.is_valid() && rings.count > 0) {
		ring_look->set_shader_parameter("clock", clock);
	}
	cost_us = double(Time::get_singleton()->get_ticks_usec() - began);
}

void CommandCrowd::_notification(int what) {
	switch (what) {
		case NOTIFICATION_ENTER_TREE:
			set_process_internal(true);
			set_process_priority(1000); // after the game has moved things
			break;
		case NOTIFICATION_EXIT_TREE:
			forget_icons();
			break;
		case NOTIFICATION_VISIBILITY_CHANGED:
			if (!is_visible_in_tree()) {
				for (CommandIcons *i : CommandIcons::all) {
					i->set_plain(this, {});
				}
			}
			dirty = true;
			break;
		case NOTIFICATION_INTERNAL_PROCESS:
			if (!paused) {
				step(get_process_delta_time());
			}
			if (is_visible_in_tree()) {
				draw_all();
			}
			break;
	}
}

void CommandCrowd::set_detail(double middle, double far) {
	middle_px = middle;
	far_px = far;
	dirty = true;
}
void CommandCrowd::set_changeover(double big, double small) {
	big_px = big;
	small_px = small;
	own_changeover = true;
	forget_icons();
	dirty = true;
}
void CommandCrowd::set_outline(double pixels) {
	outline_px = pixels;
	for (Kind *k : kinds) {
		k->outline->set_shader_parameter("thick", pixels);
	}
}
void CommandCrowd::set_ring_ground(const Ref<Texture2D> &heights, const Vector2 &corner, double metres, double base) {
	if (ring_look.is_null()) {
		ring_look.instantiate();
		ring_look->set_shader(shader_of(ring_shader));
	}
	ring_look->set_shader_parameter("ground", heights);
	ring_look->set_shader_parameter("ground_place", Vector4(corner.x, corner.y, heights.is_valid() ? metres : 0.0, 0.0));
	ring_look->set_shader_parameter("ground_base", base);
}
void CommandCrowd::set_team_floor(double v) {
	team_floor = Math::clamp(v, 0.0, 1.0);
	for (Kind *k : kinds) {
		for (const Ref<ShaderMaterial> &m : k->looks) {
			m->set_shader_parameter("team_floor", team_floor);
		}
	}
}
void CommandCrowd::set_shadows(bool v) {
	shadows = v;
	dirty = true; // CAST is filled or emptied on the next draw
	for (Kind *k : kinds) {
		casts(k);
	}
}
void CommandCrowd::casts(Kind *k) {
	for (int d = 0; d < DRAWS; d++) {
		const bool cast = shadows && d != OUTLINED && d != TINY && d != DISTANT;
		k->draw[d].node->set_cast_shadows_setting(d == CAST ? GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY
				: cast ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
}

Dictionary CommandCrowd::get_cost() const {
	Dictionary d;
	d["microseconds"] = cost_us;
	d["near"] = drawn[CLOSE];
	d["middle"] = drawn[BETWEEN];
	d["far"] = drawn[DISTANT];
	d["tiny"] = drawn[TINY];
	d["partial"] = drawn[PARTIAL] + drawn[PARTIAL_FAR];
	d["outlined"] = drawn[OUTLINED];
	d["gone"] = gone; // icons stand for them, or they have faded out
	d["shadows"] = shadows ? drawn[CLOSE] + drawn[BETWEEN] + drawn[DISTANT] + drawn[PARTIAL] + drawn[PARTIAL_FAR] : 0;
	d["posed"] = posed;
	return d;
}

void CommandCrowd::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_kind", "model", "middle", "far"), &CommandCrowd::add_kind, DEFVAL(Variant()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("add_motion", "kind", "motion"), &CommandCrowd::add_motion);
	ClassDB::bind_method(D_METHOD("get_parts", "kind"), &CommandCrowd::get_parts);
	ClassDB::bind_method(D_METHOD("find_part", "kind", "name"), &CommandCrowd::find_part);
	ClassDB::bind_method(D_METHOD("get_mesh", "kind", "distance"), &CommandCrowd::get_mesh, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("add", "kind", "place"), &CommandCrowd::add_one);
	ClassDB::bind_method(D_METHOD("add_many", "kind", "places"), &CommandCrowd::add_many);
	ClassDB::bind_method(D_METHOD("remove", "id"), &CommandCrowd::remove_one);
	ClassDB::bind_method(D_METHOD("clear"), &CommandCrowd::clear);
	ClassDB::bind_method(D_METHOD("get_count"), &CommandCrowd::get_count);
	ClassDB::bind_method(D_METHOD("set_place", "id", "place"), &CommandCrowd::set_place);
	ClassDB::bind_method(D_METHOD("get_place", "id"), &CommandCrowd::get_place);
	ClassDB::bind_method(D_METHOD("set_places", "ids", "places"), &CommandCrowd::set_places);
	ClassDB::bind_method(D_METHOD("get_spots", "ids"), &CommandCrowd::get_spots);
	ClassDB::bind_method(D_METHOD("set_moving", "id", "speed", "turn"), &CommandCrowd::set_moving, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_team", "id", "colour"), &CommandCrowd::set_team);
	ClassDB::bind_method(D_METHOD("set_damage", "id", "amount"), &CommandCrowd::set_damage);
	ClassDB::bind_method(D_METHOD("set_built", "id", "amount"), &CommandCrowd::set_built);
	ClassDB::bind_method(D_METHOD("set_glow", "id", "amount"), &CommandCrowd::set_glow);
	ClassDB::bind_method(D_METHOD("set_flash", "id", "amount"), &CommandCrowd::set_flash);
	ClassDB::bind_method(D_METHOD("set_marked", "id", "outline", "ring", "colour"), &CommandCrowd::set_marked);
	ClassDB::bind_method(D_METHOD("play", "id", "motion", "speed", "blend", "from"), &CommandCrowd::play, DEFVAL(1.0), DEFVAL(0.2), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("pose_part", "id", "part", "turn"), &CommandCrowd::pose_part);
	ClassDB::bind_method(D_METHOD("pose_many", "ids", "part", "turns"), &CommandCrowd::pose_many);
	ClassDB::bind_method(D_METHOD("set_poses", "ids", "places", "in_model"), &CommandCrowd::set_poses, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_numbers", "ids", "numbers"), &CommandCrowd::set_numbers);
	ClassDB::bind_method(D_METHOD("set_shared", "name", "value"), &CommandCrowd::set_shared);
	ClassDB::bind_method(D_METHOD("set_team_floor", "amount"), &CommandCrowd::set_team_floor);
	ClassDB::bind_method(D_METHOD("spin_part", "id", "part", "axis", "speed"), &CommandCrowd::spin_part);
	ClassDB::bind_method(D_METHOD("release_parts", "id"), &CommandCrowd::release_parts);
	ClassDB::bind_method(D_METHOD("get_part_place", "id", "part"), &CommandCrowd::get_part_place);
	ClassDB::bind_method(D_METHOD("advance", "seconds"), &CommandCrowd::advance);
	ClassDB::bind_method(D_METHOD("set_paused", "paused"), &CommandCrowd::set_paused);
	ClassDB::bind_method(D_METHOD("get_paused"), &CommandCrowd::get_paused);
	ClassDB::bind_method(D_METHOD("set_detail", "middle", "far"), &CommandCrowd::set_detail);
	ClassDB::bind_method(D_METHOD("set_changeover", "big", "small"), &CommandCrowd::set_changeover);
	ClassDB::bind_method(D_METHOD("set_outline", "pixels"), &CommandCrowd::set_outline);
	ClassDB::bind_method(D_METHOD("set_ring_ground", "heights", "corner", "metres", "base"), &CommandCrowd::set_ring_ground, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_shadows", "on"), &CommandCrowd::set_shadows);
	ClassDB::bind_method(D_METHOD("get_cost"), &CommandCrowd::get_cost);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "paused"), "set_paused", "get_paused");
}
