// Modelling in games: a model made by calls, each on the part last started.
#include "command_floats.h"
#include "command_model.h"

#include "../retopology/retopo_core.hh"

#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>

using namespace godot;

Ref<ArrayMesh> command_levels(const Ref<ArrayMesh> &mesh, const Array &pose = Array());

extern "C" {
Model *cm_new();
void cm_free(Model *);
void cm_shape(Model *, uint32_t kind, float a, float b, float c, float d);
void cm_prism(Model *, const float *outline, size_t count, float height);
void cm_lathe(Model *, const float *outline, size_t count, uint32_t sides);
void cm_pipe(Model *, const float *path, size_t count, uint32_t sides);
void cm_paint(Model *, uint32_t);
void cm_angle(Model *, float);
size_t cm_parts(const Model *);
void cm_do(Model *, uint32_t kind, float x, float y, float z, float w);
size_t cm_pick(Model *, const float *low, const float *high, const float *way);
void cm_dye(Model *);
void cm_pull(Model *, const float *way, float far, float size);
void cm_repeat(Model *, uint32_t count, const float *step, const float *axis, float angle);
uint32_t cm_join(Model *, uint32_t how);
void cm_blend(Model *, float radius, size_t count);
size_t cm_draw(Model *);
size_t cm_break(Model *, uint32_t count, uint32_t seed, uint32_t *wrong);
size_t cm_piece(Model *, size_t, float *out7);
void cm_drawn(const Model *, size_t, uint32_t *out);
void cm_take(Model *, const float *points, size_t count, const uint32_t *corners, size_t corner_count, uint32_t paint);
void cm_last(const Model *, size_t *out2, double *points, uint32_t *corners);
void cm_remade(Model *, const double *points, size_t count, const int32_t *starts, size_t faces, const int32_t *corners);
void cm_read(const Model *, size_t, float *points, float *normals, float *uvs, int32_t *corners);
}

static_assert(sizeof(real_t) == sizeof(float));

CommandModel::CommandModel() : model(cm_new()) {}
CommandModel::~CommandModel() { cm_free(model); }

void CommandModel::shape(uint32_t kind, double a, double b, double c, double d) { cm_shape(model, kind, a, b, c, d); }
void CommandModel::change(uint32_t kind, const Vector3 &p, double w) {
	ERR_FAIL_COND_MSG(cm_parts(model) == 0, "start with a shape: box, ball, cylinder, cone, ring, sheet, prism, lathe or pipe");
	cm_do(model, kind, p.x, p.y, p.z, w);
}

void CommandModel::box(const Vector3 &size) { shape(0, size.x, size.y, size.z, 0); }
void CommandModel::ball(double radius, int sides) { shape(1, radius, sides, 0, 0); }
void CommandModel::cylinder(double radius, double height, int sides) { shape(2, radius, radius, height, sides); }
void CommandModel::cone(double low, double high, double height, int sides) { shape(2, low, high, height, sides); }
void CommandModel::ring(double radius, double thickness, int sides) { shape(3, radius, thickness, sides, 0); }
void CommandModel::sheet(const Vector2 &size, int across, int along) { shape(4, size.x, size.y, across, along); }
void CommandModel::prism(const PackedVector2Array &outline, double height) {
	ERR_FAIL_COND_MSG(outline.size() < 3, "a prism's outline has 3 places or more");
	cm_prism(model, reinterpret_cast<const float *>(outline.ptr()), outline.size(), height);
}
void CommandModel::lathe(const PackedVector2Array &outline, int sides) {
	ERR_FAIL_COND_MSG(outline.size() < 2, "a lathe's outline has 2 places or more, each (radius, height)");
	cm_lathe(model, reinterpret_cast<const float *>(outline.ptr()), outline.size(), sides);
}
void CommandModel::pipe(const PackedVector4Array &path, int sides) {
	ERR_FAIL_COND_MSG(path.size() < 2, "a pipe's path has 2 places or more, each (x, y, z, radius)");
	cm_pipe(model, reinterpret_cast<const float *>(path.ptr()), path.size(), sides);
}

// A part from a drawn mesh, such as one of a .glb.
bool CommandModel::take(const Ref<Mesh> &mesh) {
	ERR_FAIL_COND_V_MSG(mesh.is_null(), false, "take needs a mesh");
	size_t taken = 0;
	for (int i = 0; i < mesh->get_surface_count(); i++) {
		const Array arrays = mesh->surface_get_arrays(i);
		const PackedVector3Array points = arrays[Mesh::ARRAY_VERTEX];
		const PackedInt32Array order = arrays[Mesh::ARRAY_INDEX];
		std::vector<uint32_t> corners(order.size() ? order.size() : points.size());
		for (size_t k = 0; k < corners.size(); k++) {
			corners[k] = order.size() ? order[k] : k;
		}
		corners.resize(corners.size() / 3 * 3);
		for (size_t k = 0; k < corners.size(); k += 3) {
			std::swap(corners[k + 1], corners[k + 2]); // Godot's go clockwise
		}
		if (corners.empty()) {
			continue;
		}
		const Ref<Material> material = mesh->surface_get_material(i);
		int64_t paint = 0;
		if (material.is_valid()) {
			paint = paints.find(material);
			if (paint < 0) {
				paint = paints.size();
				paints.push_back(material);
			}
			paint++;
		}
		cm_take(model, reinterpret_cast<const float *>(points.ptr()), points.size(), corners.data(), corners.size(), paint);
		if (taken++ > 0) {
			cm_join(model, 3);
		}
	}
	ERR_FAIL_COND_V_MSG(taken == 0, false, "that mesh has no triangles");
	return true;
}

bool CommandModel::tidy(int faces) {
	ERR_FAIL_COND_V_MSG(cm_parts(model) == 0, false, "start with a shape, or take a mesh");
	ERR_FAIL_COND_V_MSG(faces < 8 || faces > 1000000, false, "tidy to 8 faces or more");
	size_t many[2] = { 0, 0 };
	cm_last(model, many, nullptr, nullptr);
	std::vector<double> points(many[0] * 3);
	std::vector<uint32_t> corners(many[1] * 3);
	cm_last(model, many, points.data(), corners.data());
	namespace retopo = blender::geometry::retopo;
	retopo::TriMesh from;
	for (size_t i = 0; i < points.size(); i += 3) {
		retopo::Vec3 p;
		p.x = points[i], p.y = points[i + 1], p.z = points[i + 2];
		from.positions.push_back(p);
	}
	for (size_t i = 0; i < corners.size(); i += 3) {
		from.tris.push_back({ int(corners[i]), int(corners[i + 1]), int(corners[i + 2]) });
	}
	retopo::Params wanted;
	wanted.target_faces = faces;
	const retopo::Result got = retopo::remesh(from, wanted);
	ERR_FAIL_COND_V_MSG(got.status != retopo::Status::Ok, false, "that part could not be tidied, so it is as it was");
	points.clear();
	for (const retopo::Vec3 &p : got.mesh.positions) {
		points.insert(points.end(), { p.x, p.y, p.z });
	}
	cm_remade(model, points.data(), got.mesh.positions.size(), got.mesh.face_offsets.data(), got.mesh.faces_num(), got.mesh.corner_verts.data());
	return true;
}

void CommandModel::move(const Vector3 &by) { change(0, by); }
void CommandModel::turn(const Vector3 &axis, double degrees) { change(1, axis, Math::deg_to_rad(degrees)); }
void CommandModel::scale(const Vector3 &by) {
	ERR_FAIL_COND_MSG(by.x == 0 || by.y == 0 || by.z == 0, "a scale of 0 leaves nothing");
	change(2, by);
}
void CommandModel::mirror(const Vector3 &axis) { change(3, axis); }
void CommandModel::bevel(double width, int steps) { change(5, Vector3(width, steps, 0)); }
void CommandModel::smooth(int times) { change(6, Vector3(times, 0, 0)); }
void CommandModel::bumps(double far, double size, int seed) { change(7, Vector3(far, size, seed)); }
void CommandModel::taper(double top) { change(8, Vector3(top, 0, 0)); }
void CommandModel::twist(double degrees) { change(9, Vector3(Math::deg_to_rad(degrees), 0, 0)); }
void CommandModel::pull(const Vector3 &way, double far, double size) {
	ERR_FAIL_COND_MSG(cm_parts(model) == 0, "start with a shape");
	cm_pull(model, F3(way), far, size);
}
int CommandModel::pick(const AABB &box, const Vector3 &way) {
	ERR_FAIL_COND_V_MSG(cm_parts(model) == 0, 0, "start with a shape");
	const AABB all = box.abs().grow(0.001);
	const size_t found = cm_pick(model, F3(all.position), F3(all.get_end()), F3(way));
	ERR_FAIL_COND_V_MSG(found == 0, 0, "pick found no face of the last part with its middle in that box" + String(way == Vector3() ? "" : " that looks that way"));
	return found;
}
void CommandModel::pick_all() { cm_pick(model, nullptr, nullptr, nullptr); }
void CommandModel::dye() { cm_dye(model); }
void CommandModel::slice(const Vector3 &way, double far) { change(10, way, far); }
void CommandModel::repeat(int count, const Vector3 &step, const Vector3 &axis, double degrees) {
	ERR_FAIL_COND_MSG(cm_parts(model) == 0, "start with a shape");
	cm_repeat(model, MAX(count, 1), F3(step), F3(axis), Math::deg_to_rad(degrees));
}
void CommandModel::join(uint32_t how) {
	ERR_FAIL_COND_MSG(cm_parts(model) < 2, "joining takes two parts: start another shape first");
	const uint32_t wrong = cm_join(model, how);
	ERR_FAIL_COND_MSG(wrong == 1, "the second part was left out: joining takes shapes with an inside, or a sheet");
	if (wrong == 2) {
		WARN_PRINT("the joined part has cracks: move one of the two a little");
	}
}
void CommandModel::cut() { join(0); }
void CommandModel::add() { join(1); }
void CommandModel::keep() { join(2); }
void CommandModel::group() { join(3); }

void CommandModel::blend(double radius, int count) {
	ERR_FAIL_COND_MSG(count < 1 || size_t(count) > cm_parts(model), "there are not so many parts to blend");
	cm_blend(model, radius, count);
}
void CommandModel::paint(const Color &color, double roughness, double metal, double glow) {
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_albedo(color);
	material->set_roughness(roughness);
	material->set_metallic(metal);
	if (color.a < 1) {
		material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	}
	if (glow > 0) {
		material->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
		material->set_emission(color);
		material->set_emission_energy_multiplier(glow);
	}
	paint_with(material);
}
void CommandModel::paint_with(const Ref<Material> &material) {
	int64_t at = paints.find(material);
	if (at < 0) {
		at = paints.size();
		paints.push_back(material);
	}
	cm_paint(model, at + 1); // 0: none
}
void CommandModel::set_sharp_angle(double degrees) { cm_angle(model, degrees); }

void CommandModel::made() {
	if (cm_parts(model) == 0 && has_method("_make")) {
		call("_make");
	}
}

Ref<ArrayMesh> CommandModel::mesh() {
	made();
	const Ref<ArrayMesh> mesh = built(cm_draw(model));
	return has_method("_finish") ? Ref<ArrayMesh>(call("_finish", mesh)) : command_levels(mesh); // a CommandCraft's
}

std::vector<CommandModel::Piece> CommandModel::broken(int count, int seed) {
	made();
	uint32_t wrong = 0;
	std::vector<Piece> pieces(cm_break(model, count, seed, &wrong));
	if (wrong != 0) {
		WARN_PRINT(wrong == 1 ? "a solid of the model could not be cut, so some pieces are hollow: simplify the part, or move it a little off what it touches"
							  : "a piece of the model has cracks: try another seed, or move its parts a little");
	}
	for (size_t i = 0; i < pieces.size(); i++) {
		float about[7];
		const size_t paints = cm_piece(model, i, about);
		pieces[i] = { built(paints), Vector3(about[0], about[1], about[2]), Vector3(about[3], about[4], about[5]), about[6] };
	}
	return pieces;
}

Ref<ArrayMesh> CommandModel::built(size_t count) {
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	for (size_t i = 0; i < count; i++) {
		uint32_t about[3];
		cm_drawn(model, i, about);
		PackedVector3Array points, normals;
		PackedVector2Array uvs;
		PackedInt32Array corners;
		points.resize(about[1]);
		normals.resize(about[1]);
		uvs.resize(about[1]);
		corners.resize(about[2]);
		cm_read(model, i, reinterpret_cast<float *>(points.ptrw()), reinterpret_cast<float *>(normals.ptrw()), reinterpret_cast<float *>(uvs.ptrw()), corners.ptrw());
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = points;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_INDEX] = corners;
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		if (about[0] > 0) {
			mesh->surface_set_material(mesh->get_surface_count() - 1, paints[about[0] - 1]);
		}
	}
	return mesh;
}

void CommandModel::_bind_methods() {
	ClassDB::bind_method(D_METHOD("box", "size"), &CommandModel::box);
	ClassDB::bind_method(D_METHOD("ball", "radius", "sides"), &CommandModel::ball, DEFVAL(24));
	ClassDB::bind_method(D_METHOD("cylinder", "radius", "height", "sides"), &CommandModel::cylinder, DEFVAL(24));
	ClassDB::bind_method(D_METHOD("cone", "low", "high", "height", "sides"), &CommandModel::cone, DEFVAL(24));
	ClassDB::bind_method(D_METHOD("ring", "radius", "thickness", "sides"), &CommandModel::ring, DEFVAL(24));
	ClassDB::bind_method(D_METHOD("sheet", "size", "across", "along"), &CommandModel::sheet, DEFVAL(1), DEFVAL(1));
	ClassDB::bind_method(D_METHOD("prism", "outline", "height"), &CommandModel::prism);
	ClassDB::bind_method(D_METHOD("lathe", "outline", "sides"), &CommandModel::lathe, DEFVAL(24));
	ClassDB::bind_method(D_METHOD("pipe", "path", "sides"), &CommandModel::pipe, DEFVAL(12));
	ClassDB::bind_method(D_METHOD("take", "mesh"), &CommandModel::take);
	ClassDB::bind_method(D_METHOD("tidy", "faces"), &CommandModel::tidy);
	ClassDB::bind_static_method("CommandModel", D_METHOD("bake", "detailed", "simple"), &CommandModel::bake);
	ClassDB::bind_method(D_METHOD("move", "by"), &CommandModel::move);
	ClassDB::bind_method(D_METHOD("turn", "axis", "degrees"), &CommandModel::turn);
	ClassDB::bind_method(D_METHOD("scale", "by"), &CommandModel::scale);
	ClassDB::bind_method(D_METHOD("mirror", "axis"), &CommandModel::mirror);
	ClassDB::bind_method(D_METHOD("repeat", "count", "step", "axis", "degrees"), &CommandModel::repeat, DEFVAL(Vector3(0, 1, 0)), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("bevel", "width", "steps"), &CommandModel::bevel, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("smooth", "times"), &CommandModel::smooth, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("bumps", "far", "size", "seed"), &CommandModel::bumps, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("taper", "top"), &CommandModel::taper);
	ClassDB::bind_method(D_METHOD("twist", "degrees"), &CommandModel::twist);
	ClassDB::bind_method(D_METHOD("pull", "way", "far", "size"), &CommandModel::pull, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("pick", "box", "way"), &CommandModel::pick, DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("pick_all"), &CommandModel::pick_all);
	ClassDB::bind_method(D_METHOD("dye"), &CommandModel::dye);
	ClassDB::bind_method(D_METHOD("slice", "way", "far"), &CommandModel::slice);
	ClassDB::bind_method(D_METHOD("cut"), &CommandModel::cut);
	ClassDB::bind_method(D_METHOD("add"), &CommandModel::add);
	ClassDB::bind_method(D_METHOD("keep"), &CommandModel::keep);
	ClassDB::bind_method(D_METHOD("group"), &CommandModel::group);
	ClassDB::bind_method(D_METHOD("blend", "radius", "count"), &CommandModel::blend, DEFVAL(2));
	ClassDB::bind_method(D_METHOD("paint", "color", "roughness", "metal", "glow"), &CommandModel::paint, DEFVAL(0.7), DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("paint_with", "material"), &CommandModel::paint_with);
	ClassDB::bind_method(D_METHOD("set_sharp_angle", "degrees"), &CommandModel::set_sharp_angle);
	ClassDB::bind_method(D_METHOD("mesh"), &CommandModel::mesh);
}
