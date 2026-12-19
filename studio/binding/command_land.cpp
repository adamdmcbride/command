// Making land in games, from calls.
#include <algorithm>
#include <limits>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

using namespace godot;

struct Land;
extern "C" {
Land *cl_new(float wide, float deep, float cell);
void cl_free(Land *);
void cl_size(const Land *, size_t *out);
void cl_shape(Land *, uint32_t what, float a, float b, uint32_t seed);
float cl_touch(Land *, uint32_t what, float x, float z, float radius, float by);
void cl_path(Land *, const float *path, size_t count, float width, float depth, int32_t paint);
void cl_paint_where(Land *, uint32_t kind, const float *slope, const float *height);
float cl_height(const Land *, float x, float z);
void cl_read(const Land *, float *heights, float *normals, uint8_t *kinds);
size_t cl_scatter(const Land *, size_t count, float apart, int32_t paint, float steepest, const float *height, uint32_t seed, float *out);
}

class CommandLand : public RefCounted {
	GDCLASS(CommandLand, RefCounted);

	Land *land = cl_new(128, 128, 1);
	double cell = 1;
	Color colours[256];

	size_t wide() const {
		size_t size[2];
		cl_size(land, size);
		return size[0];
	}
	size_t deep() const {
		size_t size[2];
		cl_size(land, size);
		return size[1];
	}

public:
	CommandLand() {
		colours[0] = Color(0.28, 0.45, 0.18); // grass
		colours[1] = Color(0.42, 0.38, 0.34); // rock
		colours[2] = Color(0.76, 0.68, 0.48); // sand
		colours[3] = Color(0.46, 0.35, 0.23); // earth
		colours[4] = Color(0.92, 0.94, 0.97); // snow
		for (int i = 5; i < 256; i++) {
			colours[i] = colours[0];
		}
	}
	~CommandLand() { cl_free(land); }

	void start(const Vector2 &size, double metres) {
		ERR_FAIL_COND_MSG(size.x <= 0 || size.y <= 0 || metres <= 0, "a land has a size and metres between its points above 0");
		ERR_FAIL_COND_MSG(size.x * size.y / (metres * metres) > 5e6, "over 5 million points: put them further apart");
		cl_free(land);
		land = cl_new(size.x, size.y, metres);
		cell = metres;
	}
	void hills(double height, double size, int seed) { cl_shape(land, 0, height, size, seed); }
	void ridges(double height, double size, int seed) { cl_shape(land, 1, height, size, seed); }
	void island(double beach, double depth) { cl_shape(land, 2, beach, depth, 0); }
	void terrace(double step) { cl_shape(land, 3, step, 0, 0); }
	void erode(double rain, int seed) { cl_shape(land, 4, rain, 0, seed); }
	void raise(const Vector2 &at, double radius, double by) { cl_touch(land, 0, at.x, at.y, radius, by); }
	double flatten(const Vector2 &at, double radius) { return cl_touch(land, 1, at.x, at.y, radius, 0); }
	void smooth(const Vector2 &at, double radius, int times) { cl_touch(land, 2, at.x, at.y, radius, times); }
	void paint(const Vector2 &at, double radius, int kind) { cl_touch(land, 3, at.x, at.y, radius, kind); }
	void path(const PackedVector2Array &places, double width, double depth, int kind) {
		ERR_FAIL_COND_MSG(places.size() < 2, "a road or river has 2 places or more");
		cl_path(land, reinterpret_cast<const float *>(places.ptr()), places.size(), width, depth, kind);
	}
	void road(const PackedVector2Array &places, double width, int kind) { path(places, width, 0, kind); }
	void river(const PackedVector2Array &places, double width, double depth, int kind) { path(places, width, MAX(depth, 0.01), kind); }
	void paint_where(int kind, const Vector2 &slope, const Vector2 &height) {
		const float s[] = { float(slope.x), float(slope.y) }, h[] = { float(height.x), float(height.y) };
		cl_paint_where(land, kind, s, h);
	}
	void colour(int kind, const Color &colour) {
		ERR_FAIL_INDEX(kind, 256);
		colours[kind] = colour;
	}
	PackedVector3Array scatter(int count, double apart, int kind, double steepest, const Vector2 &height, int seed) const {
		PackedVector3Array places;
		places.resize(CLAMP(count, 0, 1000000));
		const float h[] = { float(height.x), float(height.y) };
		places.resize(cl_scatter(land, places.size(), apart, kind, steepest, h, seed, reinterpret_cast<float *>(places.ptrw())));
		return places;
	}
	double height(const Vector2 &at) const { return cl_height(land, at.x, at.y); }
	double nearest_sample(const Vector2 &at, const PackedVector2Array &line, int stride) const {
		ERR_FAIL_COND_V(stride < 1, 0.0);
		double least = std::numeric_limits<double>::infinity();
		const int64_t count = line.size();
		const Vector2 *points = line.ptr();
		for (int64_t i = 0; i < count; i += stride) {
			least = std::min(least, double(at.distance_to(points[i])));
		}
		return least;
	}
	PackedFloat32Array heights() const {
		PackedFloat32Array heights;
		heights.resize(wide() * deep());
		cl_read(land, heights.ptrw(), nullptr, nullptr);
		return heights;
	}
	int get_wide() const { return wide(); }
	double get_cell() const { return cell; }
	// Kinds 0 to 3 as red, green, blue and alpha; where it is all 0, kind 4 (snow).
	Ref<Image> mask() const {
		PackedByteArray kinds, pixels;
		kinds.resize(wide() * deep());
		cl_read(land, nullptr, nullptr, kinds.ptrw());
		pixels.resize(kinds.size() * 4);
		pixels.fill(0);
		for (int64_t i = 0; i < kinds.size(); i++) {
			if (kinds[i] != 4) {
				pixels[i * 4 + (kinds[i] < 4 ? kinds[i] : 0)] = 255;
			}
		}
		return Image::create_from_data(wide(), deep(), false, Image::FORMAT_RGBA8, pixels);
	}
	Ref<ArrayMesh> mesh() const {
		PackedFloat32Array heights;
		PackedVector3Array normals;
		PackedByteArray kinds;
		const int w = wide(), d = deep();
		heights.resize(w * d);
		normals.resize(w * d);
		kinds.resize(w * d);
		cl_read(land, heights.ptrw(), reinterpret_cast<float *>(normals.ptrw()), kinds.ptrw());
		PackedVector3Array points;
		PackedColorArray tints;
		PackedInt32Array corners;
		points.resize(w * d);
		tints.resize(w * d);
		corners.resize((w - 1) * (d - 1) * 6);
		Vector3 *point = points.ptrw();
		Color *tint = tints.ptrw();
		int32_t *corner = corners.ptrw();
		for (int z = 0; z < d; z++) {
			for (int x = 0; x < w; x++) {
				const int i = z * w + x;
				point[i] = Vector3((x - (w - 1) * 0.5) * cell, heights[i], (z - (d - 1) * 0.5) * cell);
				// no two places quite alike
				const uint32_t mixed = uint32_t(i) * 2654435761u;
				const float shade = 0.94f + float(mixed >> 20) / 4096.0f * 0.12f;
				const Color c = colours[kinds[i]];
				tint[i] = Color(c.r * shade, c.g * shade, c.b * shade);
				if (x + 1 < w && z + 1 < d) {
					for (const int k : { i, i + w + 1, i + w, i, i + 1, i + w + 1 }) {
						*corner++ = k;
					}
				}
			}
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = points;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_COLOR] = tints;
		arrays[Mesh::ARRAY_INDEX] = corners;
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		material->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
		material->set_roughness(0.95);
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		mesh->surface_set_material(0, material);
		return mesh;
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("start", "size", "metres"), &CommandLand::start, DEFVAL(1.0));
		ClassDB::bind_method(D_METHOD("hills", "height", "size", "seed"), &CommandLand::hills, DEFVAL(1));
		ClassDB::bind_method(D_METHOD("ridges", "height", "size", "seed"), &CommandLand::ridges, DEFVAL(1));
		ClassDB::bind_method(D_METHOD("island", "beach", "depth"), &CommandLand::island);
		ClassDB::bind_method(D_METHOD("terrace", "step"), &CommandLand::terrace);
		ClassDB::bind_method(D_METHOD("erode", "rain", "seed"), &CommandLand::erode, DEFVAL(1.0), DEFVAL(1));
		ClassDB::bind_method(D_METHOD("raise", "at", "radius", "by"), &CommandLand::raise);
		ClassDB::bind_method(D_METHOD("flatten", "at", "radius"), &CommandLand::flatten);
		ClassDB::bind_method(D_METHOD("smooth", "at", "radius", "times"), &CommandLand::smooth, DEFVAL(3));
		ClassDB::bind_method(D_METHOD("road", "places", "width", "kind"), &CommandLand::road, DEFVAL(3));
		ClassDB::bind_method(D_METHOD("river", "places", "width", "depth", "kind"), &CommandLand::river, DEFVAL(2));
		ClassDB::bind_method(D_METHOD("paint", "at", "radius", "kind"), &CommandLand::paint);
		ClassDB::bind_method(D_METHOD("paint_where", "kind", "slope", "height"), &CommandLand::paint_where, DEFVAL(Vector2(0, 90)), DEFVAL(Vector2(-1e6, 1e6)));
		ClassDB::bind_method(D_METHOD("colour", "kind", "colour"), &CommandLand::colour);
		ClassDB::bind_method(D_METHOD("scatter", "count", "apart", "kind", "steepest", "height", "seed"), &CommandLand::scatter, DEFVAL(-1), DEFVAL(90.0), DEFVAL(Vector2(-1e6, 1e6)), DEFVAL(1));
		ClassDB::bind_method(D_METHOD("height", "at"), &CommandLand::height);
		ClassDB::bind_method(D_METHOD("nearest_sample", "at", "line", "stride"), &CommandLand::nearest_sample, DEFVAL(1));
		ClassDB::bind_method(D_METHOD("heights"), &CommandLand::heights);
		ClassDB::bind_method(D_METHOD("get_wide"), &CommandLand::get_wide);
		ClassDB::bind_method(D_METHOD("get_cell"), &CommandLand::get_cell);
		ClassDB::bind_method(D_METHOD("mask"), &CommandLand::mask);
		ClassDB::bind_method(D_METHOD("mesh"), &CommandLand::mesh);
	}
};

void register_command_land() {
	GDREGISTER_CLASS(CommandLand);
}
