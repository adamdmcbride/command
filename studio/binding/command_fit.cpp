// Bones that fit a model of a person: one closed skin round it (studio/src/models/blend.rs), Pinocchio's bones in that, and for each
// point of the model the weights of the skin nearest it.
#include "command_characters.h"
#include "command_model.h"

#include <string>
#include <unordered_map>

using namespace godot;

extern "C" {
struct Model;
Model *cm_new();
void cm_free(Model *);
void cm_close(Model *, uint32_t cells);
void cm_take(Model *, const float *points, size_t count, const uint32_t *corners, size_t corner_count, uint32_t paint);
void cm_last(const Model *, size_t *out2, double *points, uint32_t *corners);
bool command_fit(const double *points, size_t count, const unsigned *corners, size_t corner_count, double *joints, float *weights);
}

namespace {
const int CELLS = 96, MOST = 90000; // a person's skin has 40 to 80 thousand points at that; more takes minutes

struct Round {
	std::vector<double> points;
	std::vector<uint32_t> corners;
	std::vector<float> weights; // 17 a point
	double joints[18][3];

	bool fit(const Ref<Mesh> &mesh, const Transform3D &place, int cells) {
		Model *model = cm_new();
		PackedVector3Array all;
		std::vector<uint32_t> order;
		for (int i = 0; i < mesh->get_surface_count(); i++) {
			const Array arrays = mesh->surface_get_arrays(i);
			const PackedVector3Array some = arrays[Mesh::ARRAY_VERTEX];
			const PackedInt32Array index = arrays[Mesh::ARRAY_INDEX];
			const int from = all.size();
			for (const Vector3 &p : some) {
				all.push_back(place.xform(p));
			}
			for (int k = 0; k + 2 < (index.is_empty() ? some.size() : index.size()); k += 3) {
				for (const int c : { k, k + 2, k + 1 }) { // Godot's go clockwise
					order.push_back(from + (index.is_empty() ? c : index[c]));
				}
			}
		}
		size_t many[2] = { 0, 0 };
		if (!order.empty()) {
			cm_take(model, reinterpret_cast<const float *>(all.ptr()), all.size(), order.data(), order.size(), 0);
			cm_close(model, cells);
			cm_last(model, many, nullptr, nullptr);
			points.resize(many[0] * 3);
			corners.resize(many[1] * 3);
			cm_last(model, many, points.data(), corners.data());
		}
		cm_free(model);
		weights.resize(many[0] * 17);
		return many[0] > 0 && many[0] < MOST && command_fit(points.data(), many[0], corners.data(), corners.size(), joints[0], weights.data());
	}
};
} // namespace

// Which bone of ours each of Pinocchio's 17 is (the one that ends in its joint 1, 2, ... 17): told by ours' names. Some are two of ours:
// their first half, and their second.
static const char *const BONES[17][2] = {
	{ "chest", "spine" }, { "spine", "hips" }, { "neck", "head" },
	{ "hips", "hips" }, { "thigh.R", "thigh.R" }, { "shin.R", "shin.R" }, { "foot.R", "foot.R" },
	{ "hips", "hips" }, { "thigh.L", "thigh.L" }, { "shin.L", "shin.L" }, { "foot.L", "foot.L" },
	{ "chest", "chest" }, { "upper_arm.R", "upper_arm.R" }, { "forearm.R", "forearm.R" },
	{ "chest", "chest" }, { "upper_arm.L", "upper_arm.L" }, { "forearm.L", "forearm.L" },
};
static const int BEFORE[18] = { -1, 0, 1, 0, 2, 4, 5, 6, 2, 8, 9, 10, 0, 12, 13, 0, 15, 16 };
// The joint each bone of ours begins at, and the one it is after.
struct Ours {
	const char *name;
	int parent, joint, toward;
	double much;
};
static const Ours OURS[] = {
	{ "hips", -1, 2, 2, 0 }, { "spine", 0, 2, 1, 0.5 }, { "chest", 1, 1, 0, 0.4 }, { "neck", 2, 0, 3, 0.25 }, { "head", 3, 0, 3, 0.55 },
	{ "upper_arm.R", 2, 12, 12, 0 }, { "forearm.R", 5, 13, 13, 0 }, { "hand.R", 6, 14, 14, 0 },
	{ "upper_arm.L", 2, 15, 15, 0 }, { "forearm.L", 8, 16, 16, 0 }, { "hand.L", 9, 17, 17, 0 },
	{ "thigh.R", 0, 4, 4, 0 }, { "shin.R", 11, 5, 5, 0 }, { "foot.R", 12, 6, 6, 0 }, { "toe.R", 13, 7, 7, 0 },
	{ "thigh.L", 0, 8, 8, 0 }, { "shin.L", 15, 9, 9, 0 }, { "foot.L", 16, 10, 10, 0 }, { "toe.L", 17, 11, 11, 0 },
};

Ref<ArrayMesh> CommandCharacters::fit_person(const Ref<Mesh> &mesh, double height, const Vector3 &front) {
	Ref<ArrayMesh> out = mesh;
	ERR_FAIL_COND_V_MSG(mesh.is_null() || mesh->get_surface_count() == 0, out, "fit_person needs a mesh");
	ERR_FAIL_COND_V_MSG(height <= 0, out, "a person needs a height above 0");
	if (!out.is_valid() || !out->has_meta("bones")) {
		// to stand at 0, so tall, facing -z; and Pinocchio's person faces +z: its left is at -x, where ours has its right
		const Vector3 ahead = Vector3(front.x, 0, front.z).normalized();
		const AABB size = mesh->get_aabb();
		ERR_FAIL_COND_V_MSG(size.size.y <= 0, Ref<ArrayMesh>(), "that mesh is flat");
		const Basis face = Basis(Vector3(0, 1, 0), ahead.signed_angle_to(Vector3(0, 0, -1), Vector3(0, 1, 0)));
		const double scale = height / size.size.y;
		const Vector3 middle = size.get_center();
		const Transform3D stand = Transform3D(face.scaled(Vector3(scale, scale, scale)), face.xform(Vector3(middle.x, size.position.y, middle.z)) * -scale);
		const Basis turn = Basis(Vector3(0, 1, 0), 3.14159265358979);
		const Basis before = turn * stand.basis;
		Round skin;
		// a little coarser, what did not fit may
		ERR_FAIL_COND_V_MSG(!skin.fit(mesh, Transform3D(before, turn.xform(stand.origin)), CELLS) && !skin.fit(mesh, Transform3D(before, turn.xform(stand.origin)), CELLS * 2 / 3), Ref<ArrayMesh>(),
				"no bones fit it: it must be one person, upright, with arms and legs apart from each other and the body, facing `front`");
		Vector3 joints[18];
		for (int i = 0; i < 18; i++) {
			joints[i] = Vector3(skin.joints[i][0], skin.joints[i][1], skin.joints[i][2]);
		}
		const double tall = joints[3].distance_to(joints[6]);
		Array bones;
		for (const Ours &bone : OURS) {
			const Vector3 at = joints[bone.joint].lerp(joints[bone.toward], bone.much);
			bones.push_back(Array::make(String(bone.name), bone.parent, turn.inverse().xform(at), tall * 0.03));
		}
		std::unordered_map<std::string, int> number;
		for (size_t i = 0; i < std::size(OURS); i++) {
			number[OURS[i].name] = i;
		}
		// the points of the skin, by the cubes they are in
		AABB room;
		for (size_t i = 0; i < skin.points.size(); i += 3) {
			const Vector3 p(skin.points[i], skin.points[i + 1], skin.points[i + 2]);
			room = i == 0 ? AABB(p, Vector3()) : room.expand(p);
		}
		const double cube = MAX(room.get_longest_axis_size() / 40, 1e-6);
		const auto key = [](int x, int y, int z) { return int64_t(x + 512) << 40 | int64_t(y + 512) << 20 | int64_t(z + 512); };
		std::unordered_map<int64_t, std::vector<int>> cubes;
		const auto cell = [&](const Vector3 &p) { return Vector3i(((p - room.position) / cube).floor()).clamp(Vector3i(-400, -400, -400), Vector3i(400, 400, 400)); };
		for (size_t i = 0; i * 3 < skin.points.size(); i++) {
			const Vector3i c = cell(Vector3(skin.points[i * 3], skin.points[i * 3 + 1], skin.points[i * 3 + 2]));
			cubes[key(c.x, c.y, c.z)].push_back(i);
		}
		const auto nearest = [&](const Vector3 &p) {
			const Vector3i c = cell(p);
			int best = 0;
			double least = INFINITY;
			for (int ring = 0; ring < 42; ring++) {
				if (least <= (ring - 1) * cube * (ring - 1) * cube) {
					break;
				}
				for (int x = -ring; x <= ring; x++) {
					for (int y = -ring; y <= ring; y++) {
						const bool rim = Math::abs(x) == ring || Math::abs(y) == ring;
						for (int z = -ring; z <= ring; z += rim ? 1 : MAX(ring * 2, 1)) {
							const auto found = cubes.find(key(c.x + x, c.y + y, c.z + z));
							if (found == cubes.end()) {
								continue;
							}
							for (const int i : found->second) {
								const double far = p.distance_squared_to(Vector3(skin.points[i * 3], skin.points[i * 3 + 1], skin.points[i * 3 + 2]));
								if (far < least) {
									least = far;
									best = i;
								}
							}
						}
					}
				}
			}
			return best;
		};
		const Ref<ArrayMesh> plain = join_paints(mesh);
		out.instantiate();
		for (int s = 0; s < plain->get_surface_count(); s++) {
			Array arrays = plain->surface_get_arrays(s);
			PackedVector3Array points = arrays[Mesh::ARRAY_VERTEX];
			PackedVector3Array normals = arrays[Mesh::ARRAY_NORMAL];
			PackedFloat32Array along = arrays[Mesh::ARRAY_TANGENT];
			for (Vector3 &p : points) {
				p = stand.xform(p);
			}
			for (Vector3 &n : normals) {
				n = face.xform(n);
			}
			for (int i = 0; i + 3 < along.size(); i += 4) {
				const Vector3 t = face.xform(Vector3(along[i], along[i + 1], along[i + 2]));
				along[i] = t.x, along[i + 1] = t.y, along[i + 2] = t.z;
			}
			arrays[Mesh::ARRAY_VERTEX] = points;
			if (!normals.is_empty()) {
				arrays[Mesh::ARRAY_NORMAL] = normals;
			}
			if (!along.is_empty()) {
				arrays[Mesh::ARRAY_TANGENT] = along;
			}
			PackedInt32Array which;
			PackedFloat32Array much;
			for (const Vector3 &here : points) {
				const Vector3 p = turn.xform(here);
				const float *of = &skin.weights[nearest(p) * 17];
				float sum[std::size(OURS)] = {};
				for (int k = 0; k < 17; k++) {
					const Vector3 from = joints[BEFORE[k + 1]], way = joints[k + 1] - from;
					const double along = CLAMP((p - from).dot(way) / MAX(way.length_squared(), 1e-12), 0.0, 1.0);
					const double late = Math::smoothstep(0.3, 0.7, along);
					sum[number[BONES[k][0]]] += of[k] * (1 - late);
					sum[number[BONES[k][1]]] += of[k] * late;
				}
				int top[4];
				double all = 0;
				for (int &t : top) {
					t = std::max_element(sum, sum + std::size(OURS)) - sum;
					all += sum[t];
					which.push_back(t);
					much.push_back(sum[t]);
					sum[t] = -1;
				}
				for (int k = 4; k > 0; k--) {
					const int at = much.size() - k;
					much[at] = all > 1e-6 ? MAX(much[at], 0.0f) / all : (k == 4 ? 1.0 : 0.0);
				}
			}
			arrays[Mesh::ARRAY_BONES] = which;
			arrays[Mesh::ARRAY_WEIGHTS] = much;
			out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
			out->surface_set_material(s, plain->surface_get_material(s));
		}
		out->set_meta("bones", bones);
	}
	for (const Variant &one : Array(out->get_meta("bones"))) {
		const Array bone = one;
		add_bone(bone[0], bone[1], bone[2], bone[3]);
	}
	if (make_skeleton(Vector3(0, 0, -1)) && make_moves(1.4, 4.2)) {
		show_mesh(out);
	}
	return out;
}
