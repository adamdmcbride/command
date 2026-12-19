#include "command_finish.h"
#include "../graphics/world/native/simplify.h"
#include "command_surface.h"
#include "finish.gen.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numeric>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace godot;

Ref<ArrayMesh> command_levels(const Ref<ArrayMesh> &mesh, const Array &pose = Array());

namespace {
const struct Stuff {
	const char *name, *surface;
	float metres;
	bool grain; // runs along a part, whichever way that lies
	float strange; // how unlike two parts of it are
} STUFFS[] = {
	{ "plain", "plaster", 2.0f, false, 0.05f }, { "wood", "wood", 0.9f, true, 0.2f }, { "planks", "planks", 1.6f, false, 0.12f },
	{ "blocks", "blocks", 2.2f, false, 0.14f }, { "cobbles", "cobbles", 1.8f, false, 0.12f }, { "brick", "brick", 1.4f, false, 0.1f },
	{ "shingles", "shingles", 1.5f, false, 0.1f }, { "thatch", "thatch", 1.6f, false, 0.1f }, { "bark", "bark", 1.0f, false, 0.1f },
	{ "cloth", "plaster", 0.9f, false, 0.06f }, { "metal", "metal", 0.8f, true, 0.1f }, { "rock", "crag", 2.5f, false, 0.12f },
};
const int MANY = sizeof(STUFFS) / sizeof(STUFFS[0]);

uint32_t mixed(uint32_t h) {
	h = (h ^ (h >> 15)) * 0x2c1b3c6d;
	h = (h ^ (h >> 12)) * 0x297a2d39;
	return h ^ (h >> 15);
}
struct Chance {
	uint32_t at;
	float next() { return (mixed(at += 0x9e3779b9) & 0xffffff) / float(0x1000000); }
	float about() { return next() * 2 - 1; } // -1 to 1
};

float lattice(int x, int y, int z, uint32_t seed) {
	return (mixed(uint32_t(x) * 0x9e3779b1 ^ uint32_t(y) * 0x85ebca77 ^ uint32_t(z) * 0xc2b2ae3d ^ seed) & 0xffff) / 32768.0f - 1;
}
float noise(const Vector3 &p, uint32_t seed) {
	const Vector3 low = p.floor();
	Vector3 f = p - low;
	f = f * f * (Vector3(3, 3, 3) - f * 2);
	const int x = low.x, y = low.y, z = low.z;
	float sum = 0;
	for (int k = 0; k < 8; k++) {
		const int a = k & 1, b = (k >> 1) & 1, c = k >> 2;
		sum += lattice(x + a, y + b, z + c, seed) * (a ? f.x : 1 - f.x) * (b ? f.y : 1 - f.y) * (c ? f.z : 1 - f.z);
	}
	return sum;
}

struct Tip {
	Vector3 at, normal;
	Vector3 edge = Vector3(9, 9, 9); // how far to each of its triangle's three sides, of those that are worn
	Vector2 uv;
};
struct Three {
	Tip c[3];
	int part, paint;
};
struct Paint {
	Color color;
	int stuff;
	float glow;
};
struct Frame {
	Vector3 along = Vector3(0, 1, 0), side = Vector3(1, 0, 0), out = Vector3(0, 0, 1), middle;
	float u = 0, v = 0, light = 1, warm = 0;
	float turn = 0;
	Vector3 axis;
};

// Triangles in boxes in boxes: is anything on the way?
struct Boxes {
	struct Box {
		Vector3 low = Vector3(1e9, 1e9, 1e9), high = -Vector3(1e9, 1e9, 1e9);
		int first, count;
	};
	const std::vector<Three> &of;
	std::vector<int> order;
	std::vector<Box> boxes;
	explicit Boxes(const std::vector<Three> &from) : of(from), order(from.size()) {
		for (size_t i = 0; i < order.size(); i++) {
			order[i] = i;
		}
		split(0, order.size());
	}
	void split(int first, int count) {
		const size_t here = boxes.size();
		Box box;
		box.first = first;
		box.count = count;
		for (int i = first; i < first + count; i++) {
			for (const Tip &c : of[order[i]].c) {
				box.low = box.low.min(c.at);
				box.high = box.high.max(c.at);
			}
		}
		boxes.push_back(box);
		if (count <= 4) {
			return;
		}
		const int axis = (box.high - box.low).max_axis_index(), half = count / 2;
		const auto where = [&](int i) { return of[i].c[0].at[axis] + of[i].c[1].at[axis] + of[i].c[2].at[axis]; };
		std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count, [&](int a, int b) {
			const float x = where(a), y = where(b);
			return x != y ? x < y : a < b;
		});
		split(first, half);
		boxes[here].first = boxes.size();
		boxes[here].count = 0;
		split(first + half, count - half);
	}
	// How far to the first thing, or `far`.
	float ray(const Vector3 &p, const Vector3 &way, float far) const {
		int waiting[64], left = 0;
		if (!boxes.empty()) {
			waiting[left++] = 0;
		}
		const Vector3 one(1 / (way.x ? way.x : 1e-9f), 1 / (way.y ? way.y : 1e-9f), 1 / (way.z ? way.z : 1e-9f));
		while (left > 0) {
			const int at = waiting[--left];
			const Box &box = boxes[at];
			const Vector3 a = (box.low - p) * one, b = (box.high - p) * one, low = a.min(b), high = a.max(b);
			if (std::max({ low.x, low.y, low.z, real_t(0) }) > std::min({ high.x, high.y, high.z, real_t(far) })) {
				continue;
			}
			if (box.count == 0) {
				waiting[left++] = box.first;
				waiting[left++] = at + 1;
				continue;
			}
			for (int i = box.first; i < box.first + box.count; i++) {
				const Tip *c = of[order[i]].c;
				const Vector3 u = c[1].at - c[0].at, v = c[2].at - c[0].at, h = way.cross(v);
				const float d = u.dot(h);
				if (std::abs(d) < 1e-12f) {
					continue;
				}
				const Vector3 s = p - c[0].at, q = s.cross(u);
				const float y = s.dot(h) / d, z = way.dot(q) / d, t = v.dot(q) / d;
				if (y >= 0 && z >= 0 && y + z <= 1 && t > 0 && t < far) {
					far = t;
				}
			}
		}
		return far;
	}
};

struct Spot {
	int32_t x, y, z;
	bool operator==(const Spot &o) const { return x == o.x && y == o.y && z == o.z; }
};
struct Hash {
	size_t operator()(const Spot &k) const { return mixed(k.x * 0x9e3779b1u ^ k.y * 0x85ebca77u ^ k.z * 0xc2b2ae3du); }
};
Spot key(const Vector3 &p) { return { int32_t(std::lround(p.x * 2000)), int32_t(std::lround(p.y * 2000)), int32_t(std::lround(p.z * 2000)) }; }

Vector3 facing(const Three &t) { return (t.c[2].at - t.c[0].at).cross(t.c[1].at - t.c[0].at).normalized(); } // Godot's go clockwise

// Which way its longest side lies; nothing if it has none.
Vector3 longest(const std::vector<Vector3> &points, const Vector3 &middle) {
	float m[6] = {};
	Vector3 far;
	for (const Vector3 &p : points) {
		const Vector3 d = p - middle;
		m[0] += d.x * d.x, m[1] += d.y * d.y, m[2] += d.z * d.z, m[3] += d.x * d.y, m[4] += d.y * d.z, m[5] += d.x * d.z;
		if (d.length_squared() > far.length_squared()) {
			far = d;
		}
	}
	Vector3 way = far.normalized();
	float much = 0;
	for (int i = 0; i < 24 && way != Vector3(); i++) {
		const Vector3 next(m[0] * way.x + m[3] * way.y + m[5] * way.z, m[3] * way.x + m[1] * way.y + m[4] * way.z, m[5] * way.x + m[4] * way.y + m[2] * way.z);
		much = next.length();
		way = next.normalized();
	}
	return much > 0.6f * (m[0] + m[1] + m[2]) ? way : Vector3();
}

// The triangles of one mesh, cut no longer than `most`, so that shade and bends show.
void cut(const Three &t, float most, std::vector<Three> &out, int deep = 0) {
	int longest = 0;
	float far = 0;
	for (int k = 0; k < 3; k++) {
		const float d = t.c[k].at.distance_squared_to(t.c[(k + 1) % 3].at);
		if (d > far * 1.0001f) {
			far = d;
			longest = k;
		}
	}
	if (far <= most * most || deep > 14) {
		out.push_back(t);
		return;
	}
	const Tip &a = t.c[longest], &b = t.c[(longest + 1) % 3];
	Tip m;
	m.at = (a.at + b.at) * 0.5f;
	m.normal = (a.normal + b.normal).normalized();
	m.edge = (a.edge + b.edge) * 0.5f;
	Three one = t, two = t;
	one.c[(longest + 1) % 3] = m;
	two.c[longest] = m;
	cut(one, most, out, deep + 1);
	cut(two, most, out, deep + 1);
}

template <typename F>
void on_all(int count, const F &work) {
	std::atomic<int> next{ 0 };
	std::vector<std::thread> threads;
	for (unsigned k = std::min(8u, std::max(1u, std::thread::hardware_concurrency())); k > 0; k--) {
		threads.emplace_back([&] {
			for (int i; (i = next.fetch_add(64)) < count;) {
				for (int n = i; n < std::min(count, i + 64); n++) {
					work(n);
				}
			}
		});
	}
	for (std::thread &one : threads) {
		one.join();
	}
}

Ref<ShaderMaterial> made[2];
Ref<ShaderMaterial> cutout_material;
Ref<Texture2DArray> pictures[3];

// A vertex as it is drawn.
const int EACH = 23; // place 3, normal 3, colour 4, uv 2, uv2 2, tangent 4, edge 4, side
struct Drawn {
	std::vector<float> rows;
	void put(const Vector3 &p, const Vector3 &n, const Color &c, float shade, const Vector2 &uv, float stuff, float sway, const Vector3 &along, float hand, const Vector3 &edge, float worn) {
		const float row[EACH] = { float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z), c.r, c.g, c.b, shade, float(uv.x), float(uv.y), stuff, sway,
			float(along.x), float(along.y), float(along.z), hand, float(edge.x), float(edge.y), float(edge.z), worn, 0 };
		rows.insert(rows.end(), row, row + EACH);
	}
	void give(const Ref<ArrayMesh> &mesh, bool leaves) {
		if (rows.empty()) {
			return;
		}
		std::vector<unsigned int> index(rows.size() / EACH);
		std::iota(index.begin(), index.end(), 0u);
		const size_t many = command::weld(rows, EACH, index);
		PackedVector3Array at, normal;
		PackedColorArray color;
		PackedVector2Array uv, uv2;
		PackedFloat32Array tangent;
		PackedByteArray edge;
		PackedInt32Array order;
		at.resize(many), normal.resize(many), color.resize(many), uv.resize(many), uv2.resize(many), tangent.resize(many * 4), edge.resize(many * 4), order.resize(index.size());
		Vector3 *a = at.ptrw(), *n = normal.ptrw();
		Color *c = color.ptrw();
		Vector2 *u = uv.ptrw(), *w = uv2.ptrw();
		float *t = tangent.ptrw();
		uint8_t *e = edge.ptrw();
		for (size_t i = 0; i < many; i++) {
			const float *r = rows.data() + i * EACH;
			a[i] = Vector3(r[0], r[1], r[2]), n[i] = Vector3(r[3], r[4], r[5]), c[i] = Color(r[6], r[7], r[8], r[9]);
			u[i] = Vector2(r[10], r[11]), w[i] = Vector2(r[12], r[13]);
			std::copy(r + 14, r + 18, t + i * 4);
			for (int k = 0; k < 4; k++) {
				e[i * 4 + k] = std::clamp(r[18 + k] * 255 + 0.5f, 0.0f, 255.0f);
			}
		}
		std::copy(index.begin(), index.end(), order.ptrw());
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = at, arrays[Mesh::ARRAY_NORMAL] = normal, arrays[Mesh::ARRAY_COLOR] = color, arrays[Mesh::ARRAY_TEX_UV] = uv, arrays[Mesh::ARRAY_TEX_UV2] = uv2;
		arrays[Mesh::ARRAY_TANGENT] = tangent, arrays[Mesh::ARRAY_CUSTOM0] = edge, arrays[Mesh::ARRAY_INDEX] = order;
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		mesh->surface_set_material(mesh->get_surface_count() - 1, CommandFinish::material(leaves));
	}
};

double number(const Dictionary &how, const char *name, double usual) { return how.get(name, usual); }
Color packed(const Color &c, float light) { // half is as it is: it may be up to twice as light
	const auto one = [&](float x) { return std::pow(std::clamp(std::pow(std::max(x, 0.0f), 2.2f) * light * 0.5f, 0.0f, 1.0f), 1 / 2.2f); };
	return Color(one(c.r), one(c.g), one(c.b));
}
} // namespace

PackedStringArray CommandFinish::stuffs() {
	PackedStringArray names;
	for (const Stuff &s : STUFFS) {
		names.push_back(s.name);
	}
	return names;
}

Ref<ShaderMaterial> CommandFinish::material(bool leaves) {
	if (made[0].is_null()) {
		const BaseMaterial3D::TextureParam is[3] = { BaseMaterial3D::TEXTURE_ALBEDO, BaseMaterial3D::TEXTURE_NORMAL, BaseMaterial3D::TEXTURE_ORM };
		TypedArray<Image> images[3];
		for (const Stuff &s : STUFFS) {
			const bool metal = String(s.name) == "metal";
			const Ref<ORMMaterial3D> m = CommandSurface::made(s.surface, Color(0.6, 0.6, 0.6), metal ? 0.0 : 0.12, 1, 512);
			for (int k = 0; k < 3; k++) {
				images[k].push_back(m->get_texture(is[k])->get_image());
			}
		}
		const char *names[3] = { "colours", "bumps", "shines" };
		for (int k = 0; k < 2; k++) {
			Ref<Shader> shader;
			shader.instantiate();
			shader->set_code(String(finish_shader).replace("//SIDES", k ? "render_mode cull_disabled;" : "render_mode cull_back;"));
			made[k].instantiate();
			made[k]->set_shader(shader);
		}
		for (int k = 0; k < 3; k++) {
			pictures[k].instantiate();
			pictures[k]->create_from_images(images[k]);
			made[0]->set_shader_parameter(names[k], pictures[k]);
			made[1]->set_shader_parameter(names[k], pictures[k]);
		}
		evening(0.15);
	}
	return made[leaves];
}

// Broad and needle masks occupy the left and right halves.
static Ref<ImageTexture> twigs() {
	const int size = 128;
	Ref<Image> image = Image::create_empty(size * 2, size, false, Image::FORMAT_L8);
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size * 2; x++) {
			const bool needles = x >= size;
			const float u = std::abs((x % size + 0.5f) / size - 0.5f), v = (y + 0.5f) / size;
			float in = v < 0.8f ? 0.014f - u : -1;
			const int pairs = needles ? 8 : 4;
			for (int i = 0; i < pairs; i++) { // the last is the one at the end
				const float at = needles ? 0.02f + 0.1f * i : i == 3 ? 0.56f : 0.06f + 0.19f * i;
				const float turn = i == pairs - 1 ? 0 : needles ? 0.95f : 0.9f - 0.06f * i;
				const float far = needles ? 0.52f - 0.05f * i : i == 3 ? 0.43f : 0.5f - 0.03f * i, wide = needles ? 0.036f : 0.13f;
				const float along = (v - at) * std::cos(turn) + u * std::sin(turn), off = std::abs(u * std::cos(turn) - (v - at) * std::sin(turn));
				if (along > 0 && along < far) {
					in = std::max(in, wide * std::pow(std::sin(float(godot::Math::PI) * std::pow(along / far, 0.8f)), 0.8f) - off);
				}
			}
			const float l = std::clamp(0.5f + in * 7, 0.0f, 1.0f);
			image->set_pixel(x, y, Color(l, l, l));
		}
	}
	image->generate_mipmaps();
	return ImageTexture::create_from_image(image);
}

// Keep cached crafts and ordinary leaves on the original shader and UV contract.
static Ref<ShaderMaterial> twig_material() {
	if (cutout_material.is_null()) {
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(String(finish_shader).replace("//SIDES", "render_mode cull_disabled;\n#define TWIG_CUTOUTS"));
		cutout_material.instantiate();
		cutout_material->set_shader(shader);
		for (const char *name : { "colours", "bumps", "shines", "evening", "snow" }) {
			cutout_material->set_shader_parameter(name, made[1]->get_shader_parameter(name));
		}
		cutout_material->set_shader_parameter("twigs", twigs());
	}
	return cutout_material;
}

void CommandFinish::forget() {
	cutout_material.unref();
	for (Ref<ShaderMaterial> &one : made) {
		one.unref();
	}
	for (Ref<Texture2DArray> &one : pictures) {
		one.unref();
	}
}

void CommandFinish::evening(double much) {
	material(false)->set_shader_parameter("evening", much);
	made[1]->set_shader_parameter("evening", much);
	if (cutout_material.is_valid()) {
		cutout_material->set_shader_parameter("evening", much);
	}
}
void CommandFinish::snow(double much) {
	for (int k = 0; k < 2; k++) {
		material(k)->set_shader_parameter("snow", Color(0.9, 0.93, 1.0, much));
	}
	if (cutout_material.is_valid()) {
		cutout_material->set_shader_parameter("snow", Color(0.9, 0.93, 1.0, much));
	}
}

// how: worn (0.5), crooked (0.5), moss (0), seed (1), fine (metres: 1), shade (true), leaves
Ref<ArrayMesh> CommandFinish::mesh(const Ref<Mesh> &from, const Dictionary &how) {
	ERR_FAIL_COND_V_MSG(from.is_null(), Ref<ArrayMesh>(), "finish needs a mesh");
	const float worn = number(how, "worn", 0.5), crooked = number(how, "crooked", 0.5), moss = number(how, "moss", 0), fine = std::max(0.05, number(how, "fine", 1.0));
	const uint32_t seed = number(how, "seed", 1);
	std::vector<Paint> paints;
	std::vector<Three> threes;
	std::vector<Vector3> points; // each place once for each paint
	std::vector<int> root;
	const auto find = [&](int i) {
		while (root[i] != i) {
			i = root[i] = root[root[i]];
		}
		return i;
	};
	for (int s = 0; s < from->get_surface_count(); s++) {
		const Array arrays = from->surface_get_arrays(s);
		const PackedVector3Array at = arrays[Mesh::ARRAY_VERTEX], normal = arrays[Mesh::ARRAY_NORMAL];
		const PackedInt32Array order = arrays[Mesh::ARRAY_INDEX];
		const Ref<Material> material = from->surface_get_material(s);
		Paint paint{ Color(0.8, 0.8, 0.8), 0, 0 };
		if (material.is_valid()) {
			const String name = material->get_meta("stuff", "plain");
			for (int k = 0; k < MANY; k++) {
				if (name == STUFFS[k].name) {
					paint.stuff = k;
				}
			}
			const Ref<BaseMaterial3D> base = material;
			if (base.is_valid()) {
				paint.color = base->get_albedo();
				paint.glow = base->get_feature(BaseMaterial3D::FEATURE_EMISSION) ? base->get_emission_energy_multiplier() : 0;
				if (paint.stuff == 0 && base->get_metallic() > 0.5f) {
					paint.stuff = 10;
				}
			}
		}
		paints.push_back(paint);
		std::unordered_map<Spot, int, Hash> known;
		std::vector<int> id(at.size());
		for (int i = 0; i < at.size(); i++) {
			const auto [it, fresh] = known.try_emplace(key(at[i]), int(points.size()));
			if (fresh) {
				points.push_back(at[i]);
				root.push_back(points.size() - 1);
			}
			id[i] = it->second;
		}
		const int count = order.size() ? order.size() : at.size();
		for (int i = 0; i + 2 < count; i += 3) {
			Three t;
			t.paint = s;
			for (int k = 0; k < 3; k++) {
				const int v = order.size() ? order[i + k] : i + k;
				t.c[k].at = at[v];
				t.c[k].normal = normal.size() ? normal[v] : Vector3();
			}
			const int a = id[order.size() ? order[i] : i], b = id[order.size() ? order[i + 1] : i + 1], c = id[order.size() ? order[i + 2] : i + 2];
			if (a == b || b == c || a == c) {
				continue;
			}
			t.part = a;
			threes.push_back(t);
			root[find(a)] = find(b);
			root[find(b)] = find(c);
		}
	}

	// the sides that are worn: those that stand out, sharply
	struct Side {
		int first = -1, second = -1;
	};
	std::unordered_map<Spot, int, Hash> at_key;
	const auto number_of = [&](const Vector3 &p) { return at_key.try_emplace(key(p), int(at_key.size())).first->second; };
	std::unordered_map<uint64_t, Side> sides;
	const auto side_of = [&](const Three &t, int k) -> uint64_t {
		const uint64_t a = number_of(t.c[k].at), b = number_of(t.c[(k + 1) % 3].at);
		return a < b ? a << 32 | b : b << 32 | a;
	};
	for (size_t i = 0; i < threes.size(); i++) {
		for (int k = 0; k < 3; k++) {
			Side &s = sides[side_of(threes[i], k)];
			(s.first < 0 ? s.first : s.second) = i;
		}
	}
	for (size_t i = 0; i < threes.size(); i++) {
		Three &t = threes[i];
		const Vector3 n = facing(t), middle = (t.c[0].at + t.c[1].at + t.c[2].at) / 3;
		for (int k = 0; k < 3; k++) {
			const Side &s = sides[side_of(t, k)];
			if (s.second >= 0) {
				const Three &o = threes[s.first == int(i) ? s.second : s.first];
				const Vector3 there = (o.c[0].at + o.c[1].at + o.c[2].at) / 3;
				if (facing(o).dot(n) > 0.82f || (there - middle).dot(n) > 0) {
					continue;
				}
			}
			const Vector3 a = t.c[k].at, b = t.c[(k + 1) % 3].at;
			const Tip &c = t.c[(k + 2) % 3];
			const float far = (c.at - a).cross(b - a).length() / std::max(1e-6f, float((b - a).length()));
			t.c[k].edge[k] = t.c[(k + 1) % 3].edge[k] = 0;
			t.c[(k + 2) % 3].edge[k] = far;
		}
	}

	// each part its own way: a little turned, lighter or darker, its grain along it
	std::unordered_map<int, std::vector<Vector3>> groups;
	for (size_t i = 0; i < points.size(); i++) {
		groups[find(i)].push_back(points[i]);
	}
	std::unordered_map<int, int> paint_of;
	for (Three &t : threes) {
		t.part = find(t.part);
		paint_of[t.part] = t.paint;
	}
	std::unordered_map<int, Frame> frames;
	for (const auto &[part, those] : groups) {
		Frame f;
		Vector3 low = those[0], high = those[0];
		for (const Vector3 &p : those) {
			low = low.min(p), high = high.max(p);
		}
		f.middle = (low + high) * 0.5f;
		const Spot k = key(f.middle);
		Chance chance{ mixed(uint32_t(k.x) * 31u ^ uint32_t(k.y) * 1009u ^ uint32_t(k.z) * 9176u ^ seed * 77u) };
		const Stuff &stuff = STUFFS[paints[paint_of[part]].stuff];
		f.light = 1 + stuff.strange * chance.about();
		f.warm = 0.3f * stuff.strange * chance.about();
		f.u = chance.next(), f.v = chance.next();
		const float size = (high - low).length();
		if (size < 4 && paints[paint_of[part]].stuff != 7) {
			f.axis = Vector3(chance.about(), chance.about(), chance.about()).normalized();
			f.turn = crooked * 0.05f * chance.about() / std::max(1.0f, size);
		}
		const Vector3 along = stuff.grain ? longest(those, f.middle) : Vector3();
		if (along != Vector3()) {
			f.along = along;
			f.side = along.cross(std::abs(along.y) > 0.9f ? Vector3(0, 0, 1) : Vector3(0, 1, 0)).normalized();
			f.out = f.side.cross(along);
		}
		frames[part] = f;
	}

	std::vector<Three> all;
	for (const Three &t : threes) {
		cut(t, fine, all);
	}
	const auto bend = [&](Vector3 p) {
		const float h = std::max<float>(0, p.y);
		const Vector3 q = p * 0.33f, r = p * 1.1f;
		const float much = crooked * 0.16f * std::min(1.0f, 0.25f + h * 0.25f);
		p.x += much * noise(q, seed) + crooked * 0.025f * noise(r, seed + 5);
		p.y += much * 0.6f * noise(q, seed + 1) + crooked * 0.02f * noise(r, seed + 6);
		p.z += much * noise(q, seed + 2) + crooked * 0.025f * noise(r, seed + 7);
		return p;
	};
	for (Three &t : all) {
		const Frame &f = frames[t.part];
		const Stuff &stuff = STUFFS[paints[t.paint].stuff];
		// the picture is laid on from the side it looks to most, of 26
		Vector3 n = facing(t);
		Vector3 m(n.dot(f.side), n.dot(f.along), n.dot(f.out));
		Vector3 to(std::abs(m.x) > 0.38f ? (m.x > 0 ? 1 : -1) : 0, std::abs(m.y) > 0.38f ? (m.y > 0 ? 1 : -1) : 0, std::abs(m.z) > 0.38f ? (m.z > 0 ? 1 : -1) : 0);
		to = to.normalized();
		const Vector3 up = std::abs(to.y) > 0.95f ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
		const Vector3 u = up.cross(to).normalized(), v = to.cross(u);
		for (Tip &c : t.c) {
			const Vector3 d = c.at - f.middle, q(d.dot(f.side), d.dot(f.along), d.dot(f.out));
			c.uv = Vector2(q.dot(u), -q.dot(v)) / stuff.metres + (f.along.y == 1 && stuff.strange < 0.15f && !stuff.grain ? Vector2(f.middle.dot(u), -f.middle.dot(v)) / stuff.metres : Vector2(f.u, f.v));
			if (f.turn != 0) {
				c.at = f.middle + (c.at - f.middle).rotated(f.axis, f.turn);
				c.normal = c.normal.rotated(f.axis, f.turn);
			}
			c.at = bend(c.at);
		}
	}

	// the shade of corners
	std::vector<float> shade(all.size() * 3, 1.0f);
	if (bool(how.get("shade", true))) {
		const Boxes boxes(all);
		std::unordered_map<Spot, int, Hash> known;
		std::vector<int> first, which(all.size() * 3);
		for (size_t i = 0; i < which.size(); i++) {
			const Tip &c = all[i / 3].c[i % 3];
			Spot k = key(c.at);
			k.x = k.x * 8 + std::lround(c.normal.x * 3), k.y = k.y * 8 + std::lround(c.normal.y * 3), k.z = k.z * 8 + std::lround(c.normal.z * 3);
			const auto [it, fresh] = known.try_emplace(k, int(first.size()));
			if (fresh) {
				first.push_back(i);
			}
			which[i] = it->second;
		}
		std::vector<float> found(first.size());
		on_all(first.size(), [&](int i) {
			const Tip &c = all[first[i] / 3].c[first[i] % 3];
			const Vector3 n = c.normal;
			const Vector3 u = (std::abs(n.y) > 0.9f ? Vector3(1, 0, 0) : Vector3(0, 1, 0)).cross(n).normalized(), v = n.cross(u);
			const float far = 1.6f;
			float light = 0;
			for (int k = 0; k < 24; k++) {
				const float r = std::sqrt((k + 0.5f) / 24), a = k * 2.399963f;
				const Vector3 way = (u * (r * std::cos(a)) + v * (r * std::sin(a)) + n * std::sqrt(1 - r * r)).normalized();
				const Vector3 p = c.at + n * 0.015f;
				float t = boxes.ray(p, way, far);
				if (way.y < 0 && p.y > 0) {
					t = std::min(t, float(-p.y / way.y) + 0.35f); // the land
				}
				light += std::min(1.0f, t / far);
			}
			found[i] = light / 24;
		});
		for (size_t i = 0; i < which.size(); i++) {
			shade[i] = std::min(1.0f, found[which[i]] * 1.12f);
		}
	}

	Drawn solid, leafy;
	for (size_t i = 0; i < all.size(); i++) {
		const Three &t = all[i];
		const Frame &f = frames[t.part];
		const Paint &paint = paints[t.paint];
		const Vector3 n = facing(t);
		Vector3 m(n.dot(f.side), n.dot(f.along), n.dot(f.out));
		Vector3 to(std::abs(m.x) > 0.38f ? (m.x > 0 ? 1 : -1) : 0, std::abs(m.y) > 0.38f ? (m.y > 0 ? 1 : -1) : 0, std::abs(m.z) > 0.38f ? (m.z > 0 ? 1 : -1) : 0);
		const Vector3 up = std::abs(to.normalized().y) > 0.95f ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
		const Vector3 q = up.cross(to).normalized();
		const Vector3 along = f.side * q.x + f.along * q.y + f.out * q.z;
		for (int k = 0; k < 3; k++) {
			const Tip &c = t.c[k];
			const float patch = noise(c.at * 0.9f, seed + 11) * 0.6f + noise(c.at * 2.7f, seed + 12) * 0.4f;
			Color colour = paint.color;
			colour.r *= 1 + f.warm, colour.b *= 1 - f.warm;
			float light = f.light * (1 + 0.1f * patch) * (0.94f + 0.025f * std::min<float>(5, std::max<float>(0, c.at.y)));
			if (paint.glow == 0) {
				const float dirt = worn * std::clamp(1 - float(c.at.y) / (0.7f + 0.5f * patch), 0.0f, 1.0f);
				colour = colour.lerp(Color(colour.r * 0.5f + 0.02f, colour.g * 0.46f + 0.02f, colour.b * 0.36f + 0.01f), dirt * 0.75f);
				const float green = moss * std::clamp((float(c.normal.y) - 0.1f) * 1.2f + patch - 0.1f + (c.at.y < 0.6f ? 0.5f : 0.0f), 0.0f, 1.0f);
				colour = colour.lerp(Color(0.3, 0.38, 0.14), std::min(0.85f, green));
			}
			Vector3 edge = c.edge;
			solid.put(c.at, c.normal, packed(colour, light), shade[i * 3 + k], c.uv, paint.stuff, -paint.glow, (along - c.normal * along.dot(c.normal)).normalized(), 1, edge.min(Vector3(1, 1, 1)), paint.glow > 0 ? 0 : std::min(1.0f, worn * 1.5f));
		}
	}

	// leaves: 16 numbers a clump: middle, half its size, how many, length, width, hang (1: down, -1: up), colour, sway, how round (1: all over; 0: the top), tips' lightness
	const Variant option = how.get("twig_cutouts", false);
	const bool cutouts = option.get_type() == Variant::BOOL && bool(option);
	bool has_twigs = false;
	const PackedFloat32Array clumps = how.get("leaves", PackedFloat32Array());
	for (int i = 0; i + 15 < clumps.size(); i += 16) {
		const float *a = clumps.ptr() + i;
		const Vector3 middle(a[0], a[1], a[2]), half(a[3], a[4], a[5]);
		Chance chance{ mixed(seed * 131u + i * 7u + 3) };
		for (int n = 0; n < int(a[6]); n++) {
			// even over a ball, nearer its skin than its heart
			const float y = a[14] > 0.5f ? 1 - 2 * (n + 0.5f) / a[6] : 1 - (n + 0.5f) / a[6], turn = n * 2.399963f + chance.next(), deep = std::pow(chance.next(), 0.4f) * 0.35f + 0.65f;
			const float r = std::sqrt(std::max(0.0f, 1 - y * y));
			const Vector3 out(r * std::cos(turn), y, r * std::sin(turn));
			Vector3 foot = middle + out * half * deep;
			Vector3 way = (out + Vector3(chance.about(), chance.about(), chance.about()) * 0.55f).normalized();
			way.y -= a[9];
			way = way.normalized();
			const Vector3 across = way.cross(out + Vector3(chance.about(), chance.about(), chance.about()) * 0.5f).normalized();
			const float length = a[7] * (0.7f + 0.6f * chance.next()), wide = a[8] * (0.7f + 0.6f * chance.next()) * 0.5f;
			const Vector3 tip = foot + way * length, mid = foot + way * (length * 0.45f) + out * (length * 0.1f);
			const Vector3 look = (out + Vector3(0, 0.25f, 0)).normalized();
			const float light = (0.62f + 0.38f * deep) * (0.82f + 0.36f * chance.next()) * (0.78f + 0.22f * (out.y * 0.5f + 0.5f) * 2);
			Color colour(a[10], a[11], a[12]);
			const float warm = 0.1f * chance.about();
			colour.r *= 1 + warm, colour.b *= 1 - warm;
			const float shaded = std::clamp(0.35f + 0.4f * deep + 0.3f * out.y, 0.3f, 1.0f);
			const float sway = a[13];
			// a leaf of a tree is a twig of them, cut out of its square; a petal or a blade is as it is
			const bool twig = cutouts && a[7] >= 0.3f && a[8] >= 0.2f;
			has_twigs |= twig;
			const float broad = wide * 1.5f, offset = a[9] > 0.6f ? 0.5f : 0;
			const Vector3 at[4] = { twig ? foot - across * broad : foot - across * (wide * 0.4f), twig ? foot + across * broad : mid - across * wide,
				twig ? tip - across * broad : mid + across * wide, twig ? tip + across * broad : tip };
			const auto put = [&](int k) {
				const bool low = twig ? k < 2 : k == 0, end = twig ? k > 1 : k == 3;
				leafy.put(at[k], look, packed(colour, light * (end ? 1 + a[15] : 1)), low ? shaded * 0.75f : shaded, twig ? Vector2(2.0f + offset + 0.5f * (k & 1), low ? 0 : 1) : Vector2(0.5, 0.5), 0, sway * (low ? 0.5f : 1), across, 1, Vector3(1, 1, 1), 0);
			};
			for (const int k : { 0, 1, 2, 1, 3, 2 }) {
				put(k);
			}
		}
	}

	Ref<ArrayMesh> out;
	out.instantiate();
	solid.give(out, false);
	const int leaf_surface = out->get_surface_count();
	leafy.give(out, true);
	if (has_twigs && out->get_surface_count() > leaf_surface) {
		out->surface_set_material(leaf_surface, twig_material());
	}
	return command_levels(out);
}

// Many things as few meshes: meshes[i] stands at places[i], and is part of mesh number into[i]. What is drawn for one of them goes by the
// nearest of its things, as each has its own simpler shapes.
TypedArray<ArrayMesh> CommandFinish::gathered(const TypedArray<ArrayMesh> &meshes, const TypedArray<Transform3D> &places, const PackedInt32Array &into, int count) {
	ERR_FAIL_COND_V_MSG(places.size() != meshes.size() || into.size() != meshes.size(), TypedArray<ArrayMesh>(), "as many meshes as places");
	const std::array<float, 6> FINE = { 0, 0.015f, 0.04f, 0.1f, 0.25f, 0.6f }; // metres a shape may be off
	struct Level {
		float off = 0;
		PackedInt32Array corners;
	};
	struct Source {
		PackedVector3Array at, normal;
		PackedColorArray color;
		PackedVector2Array uv, uv2;
		PackedFloat32Array along;
		PackedByteArray edge;
		std::vector<Level> levels;
	};
	struct Whole {
		PackedVector3Array at, normal;
		PackedColorArray color;
		PackedVector2Array uv, uv2;
		PackedFloat32Array along;
		PackedByteArray edge;
		std::array<PackedInt32Array, 6> corners;
	};
	std::unordered_map<uint64_t, std::array<Source, 3>> read; // solid, leaves, leaves cut out of twig cards
	std::vector<std::array<Whole, 3>> made(count);
	for (int i = 0; i < meshes.size(); i++) {
		const Ref<ArrayMesh> mesh = meshes[i];
		ERR_FAIL_INDEX_V(into[i], count, TypedArray<ArrayMesh>());
		const auto [found, fresh] = read.try_emplace(mesh->get_instance_id());
		for (int k = 0; fresh && k < mesh->get_surface_count(); k++) {
			const Ref<Material> is = mesh->surface_get_material(k);
			Source &s = found->second[is == material(true) ? 1 : is == twig_material() ? 2 : 0];
			const Array arrays = mesh->surface_get_arrays(k);
			s.at = arrays[Mesh::ARRAY_VERTEX], s.normal = arrays[Mesh::ARRAY_NORMAL], s.color = arrays[Mesh::ARRAY_COLOR], s.uv = arrays[Mesh::ARRAY_TEX_UV], s.uv2 = arrays[Mesh::ARRAY_TEX_UV2];
			s.along = arrays[Mesh::ARRAY_TANGENT], s.edge = arrays[Mesh::ARRAY_CUSTOM0];
			s.levels.push_back({ 0, arrays[Mesh::ARRAY_INDEX] });
			const Array simpler = RenderingServer::get_singleton()->mesh_get_surface(mesh->get_rid(), k).get("lods", Array());
			for (int n = 0; n < simpler.size(); n++) {
				const Dictionary one = simpler[n];
				const PackedByteArray bytes = one["index_data"];
				const bool small = s.at.size() <= 65536;
				Level level{ float(double(one["edge_length"])), PackedInt32Array() };
				level.corners.resize(bytes.size() / (small ? 2 : 4));
				for (int c = 0; c < level.corners.size(); c++) {
					level.corners.set(c, small ? bytes.decode_u16(c * 2) : bytes.decode_u32(c * 4));
				}
				s.levels.push_back(level);
			}
		}
		const Transform3D to = places[i];
		const float size = to.basis.get_column(0).length();
		const float light = std::pow(0.96f + 0.1f * Chance{ mixed(i) }.next(), 1 / 2.2f); // no two of a kind quite alike
		for (int k = 0; k < 3; k++) {
			const Source &s = found->second[k];
			Whole &w = made[into[i]][k];
			const int base = w.at.size(), many = s.at.size();
			if (many == 0) {
				continue;
			}
			w.at.resize(base + many), w.normal.resize(base + many), w.color.resize(base + many), w.along.resize((base + many) * 4);
			for (int c = 0; c < many; c++) {
				const Vector3 normal = to.basis.xform(s.normal[c]).normalized();
				const float *t = s.along.ptr() + c * 4;
				Vector3 along = to.basis.xform(Vector3(t[0], t[1], t[2]));
				along = (along - normal * along.dot(normal)).normalized();
				if (along.length_squared() < 0.5f) {
					along = normal.cross(std::abs(normal.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized();
				}
				w.at.ptrw()[base + c] = to.xform(s.at[c]), w.normal.ptrw()[base + c] = normal;
				const Color &color = s.color[c];
				w.color.ptrw()[base + c] = Color(color.r * light, color.g * light, color.b * light, color.a);
				float *out = w.along.ptrw() + (base + c) * 4;
				out[0] = along.x, out[1] = along.y, out[2] = along.z, out[3] = t[3];
			}
			w.uv.append_array(s.uv), w.uv2.append_array(s.uv2), w.edge.append_array(s.edge);
			for (size_t f = 0; f < FINE.size(); f++) {
				const Level *best = &s.levels[0];
				for (const Level &level : s.levels) {
					if (level.off * size <= FINE[f] && level.off >= best->off) {
						best = &level;
					}
				}
				const int first = w.corners[f].size();
				w.corners[f].resize(first + best->corners.size());
				int32_t *out = w.corners[f].ptrw() + first;
				for (int c = 0; c < best->corners.size(); c++) {
					out[c] = best->corners[c] + base;
				}
			}
		}
	}
	TypedArray<ArrayMesh> all;
	for (std::array<Whole, 3> &two : made) {
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		for (int k = 0; k < 3; k++) {
			Whole &w = two[k];
			if (w.at.is_empty()) {
				continue;
			}
			Array arrays;
			arrays.resize(Mesh::ARRAY_MAX);
			arrays[Mesh::ARRAY_VERTEX] = w.at, arrays[Mesh::ARRAY_NORMAL] = w.normal, arrays[Mesh::ARRAY_COLOR] = w.color, arrays[Mesh::ARRAY_TEX_UV] = w.uv, arrays[Mesh::ARRAY_TEX_UV2] = w.uv2;
			arrays[Mesh::ARRAY_TANGENT] = w.along, arrays[Mesh::ARRAY_CUSTOM0] = w.edge, arrays[Mesh::ARRAY_INDEX] = w.corners[0];
			Dictionary simpler;
			int before = w.corners[0].size();
			for (size_t f = 1; f < FINE.size(); f++) {
				if (w.corners[f].size() < before * 0.85) {
					simpler[FINE[f]] = w.corners[f];
					before = w.corners[f].size();
				}
			}
			mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), simpler, Mesh::ARRAY_FLAG_COMPRESS_ATTRIBUTES);
			mesh->surface_set_material(mesh->get_surface_count() - 1, k == 2 ? twig_material() : material(k == 1));
		}
		all.push_back(mesh);
	}
	return all;
}

void CommandFinish::_bind_methods() {
	ClassDB::bind_static_method("CommandFinish", D_METHOD("gathered", "meshes", "places", "into", "count"), &CommandFinish::gathered);
	ClassDB::bind_static_method("CommandFinish", D_METHOD("mesh", "from", "how"), &CommandFinish::mesh, DEFVAL(Dictionary()));
	ClassDB::bind_static_method("CommandFinish", D_METHOD("material", "leaves"), &CommandFinish::material, DEFVAL(false));
	ClassDB::bind_static_method("CommandFinish", D_METHOD("evening", "much"), &CommandFinish::evening);
	ClassDB::bind_static_method("CommandFinish", D_METHOD("snow", "much"), &CommandFinish::snow);
	ClassDB::bind_static_method("CommandFinish", D_METHOD("stuffs"), &CommandFinish::stuffs);
}
