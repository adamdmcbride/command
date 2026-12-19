// The looks of a detailed model put on a simple one: its colours, roughness, metal and glow as pictures, and its small shapes as bumps.
#include "command_model.h"
#include "../xatlas/xatlas.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image.hpp>

#include <godot_cpp/classes/orm_material3d.hpp>
#include <godot_cpp/classes/portable_compressed_texture2d.hpp>
#include <godot_cpp/classes/surface_tool.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <thread>

using namespace godot;

Ref<ArrayMesh> command_levels(const Ref<ArrayMesh> &mesh, const Array &pose = Array());

// A picture to look things up in from many threads.
struct Seen {
	PackedByteArray held;
	const uint8_t *data = nullptr;
	int wide = 0, high = 0;

	void read(const Ref<Texture2D> &texture) {
		if (texture.is_null()) {
			return;
		}
		Ref<Image> image = texture->get_image();
		if (image.is_null() || image->is_empty()) {
			return;
		}
		image = image->duplicate();
		if (image->is_compressed()) {
			image->decompress();
		}
		image->clear_mipmaps();
		image->convert(Image::FORMAT_RGBA8);
		held = image->get_data();
		data = held.ptr();
		wide = image->get_width();
		high = image->get_height();
	}
	Color at(Vector2 uv) const {
		const float x = uv.x * wide - 0.5f, y = uv.y * high - 0.5f;
		const int left = std::floor(x), top = std::floor(y);
		Color all(0, 0, 0, 0);
		for (int k = 0; k < 4; k++) {
			const int i = left + (k & 1), j = top + (k >> 1);
			const float much = (1 - std::abs(x - i)) * (1 - std::abs(y - j));
			const uint8_t *dot = data + 4 * (size_t(Math::posmod(j, high)) * wide + Math::posmod(i, wide));
			all += Color(dot[0], dot[1], dot[2], dot[3]) * (much / 255.0f);
		}
		return all;
	}
};

struct Look {
	Color color = Color(1, 1, 1), glow = Color(0, 0, 0);
	float rough = 1, metal = 0, bump = 1, see_through = -1;
	int rough_channel = 0, metal_channel = 0;
	bool painted = false, painted_srgb = false;
	Vector3 uv_scale = Vector3(1, 1, 1), uv_offset;
	Seen picture, roughs, metals, bumps, glows;

	explicit Look(const Ref<Material> &material) {
		const Ref<BaseMaterial3D> from = material;
		if (from.is_null()) {
			if (material.is_valid()) {
				WARN_PRINT("a shader's looks cannot be baked, so that part comes out white");
			}
			return;
		}
		color = from->get_albedo().srgb_to_linear();
		picture.read(from->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
		painted = from->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR);
		painted_srgb = from->get_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR);
		uv_scale = from->get_uv1_scale();
		uv_offset = from->get_uv1_offset();
		if (from->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR) {
			see_through = from->get_alpha_scissor_threshold();
		}
		if (Object::cast_to<ORMMaterial3D>(*from)) {
			roughs.read(from->get_texture(BaseMaterial3D::TEXTURE_ORM));
			metals = roughs;
			rough_channel = 1;
			metal_channel = 2;
			metal = 1;
		} else {
			rough = from->get_roughness();
			metal = from->get_metallic();
			roughs.read(from->get_texture(BaseMaterial3D::TEXTURE_ROUGHNESS));
			metals.read(from->get_texture(BaseMaterial3D::TEXTURE_METALLIC));
			rough_channel = from->get_roughness_texture_channel();
			metal_channel = from->get_metallic_texture_channel();
		}
		if (from->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING)) {
			bumps.read(from->get_texture(BaseMaterial3D::TEXTURE_NORMAL));
			bump = from->get_normal_scale();
		}
		if (from->get_feature(BaseMaterial3D::FEATURE_EMISSION)) {
			glow = from->get_emission().srgb_to_linear() * from->get_emission_energy_multiplier();
			glows.read(from->get_texture(BaseMaterial3D::TEXTURE_EMISSION));
			if (glows.data && from->get_emission_operator() == BaseMaterial3D::EMISSION_OP_ADD && glow.get_luminance() == 0) {
				const float much = from->get_emission_energy_multiplier();
				glow = Color(much, much, much);
			}
		}
	}
};

static float channel(const Color &dot, int which) {
	return which < 4 ? dot[which] : (dot.r + dot.g + dot.b) / 3;
}

// One surface's, all that bumps need with it.
struct Skin {
	PackedVector3Array points, normals;
	PackedFloat32Array tangents;
	PackedVector2Array uvs;
	PackedColorArray colors;
	PackedInt32Array corners;

	explicit Skin(Array arrays) {
		const bool has_uvs = PackedVector2Array(arrays[Mesh::ARRAY_TEX_UV]).size() > 0;
		const bool has_normals = PackedVector3Array(arrays[Mesh::ARRAY_NORMAL]).size() > 0;
		if (!has_normals || (has_uvs && PackedFloat32Array(arrays[Mesh::ARRAY_TANGENT]).is_empty())) {
			Ref<SurfaceTool> tool;
			tool.instantiate();
			tool->create_from_arrays(arrays);
			if (!has_normals) {
				tool->generate_normals();
			}
			if (has_uvs) {
				tool->generate_tangents(); // MikkTSpace's, as bumps from other programs are
			}
			arrays = tool->commit_to_arrays();
		}
		points = arrays[Mesh::ARRAY_VERTEX];
		normals = arrays[Mesh::ARRAY_NORMAL];
		tangents = arrays[Mesh::ARRAY_TANGENT];
		uvs = arrays[Mesh::ARRAY_TEX_UV];
		colors = arrays[Mesh::ARRAY_COLOR];
		corners = arrays[Mesh::ARRAY_INDEX];
		if (corners.is_empty()) {
			for (int i = 0; i < points.size() / 3 * 3; i++) {
				corners.push_back(i);
			}
		}
	}
	template <typename T>
	T mix(const T *from, const int *at, const Vector3 &part) const {
		return from[at[0]] * float(part.x) + from[at[1]] * float(part.y) + from[at[2]] * float(part.z);
	}
	// The three ways at a place: along, across and out.
	void frame(const int *at, const Vector3 &part, Vector3 way[3]) const {
		way[2] = mix(normals.ptr(), at, part).normalized();
		const float *t = tangents.ptr();
		Vector3 along;
		for (int k = 0; k < 3; k++) {
			along += Vector3(t[at[k] * 4], t[at[k] * 4 + 1], t[at[k] * 4 + 2]) * part[k];
		}
		way[0] = along.normalized();
		way[1] = way[2].cross(way[0]) * t[at[0] * 4 + 3];
	}
};

static Vector3 parts_of(const Vector3 &p, const Vector3 &a, const Vector3 &b, const Vector3 &c) {
	const Vector3 u = b - a, w = c - a, q = p - a;
	const double uu = u.dot(u), uw = u.dot(w), ww = w.dot(w), qu = q.dot(u), qw = q.dot(w), under = uu * ww - uw * uw;
	if (std::abs(under) < 1e-20) {
		return Vector3(1, 0, 0);
	}
	const double y = (ww * qu - uw * qw) / under, z = (uu * qw - uw * qu) / under;
	return Vector3(1 - y - z, y, z);
}

// Triangles in boxes in boxes, to find those that a short line goes through.
struct Tree {
	struct Box {
		Vector3 low = Vector3(1, 1, 1) * 1e30f, high = Vector3(1, 1, 1) * -1e30f;
		int first = 0, count = 0; // of `order`; or with count 0, `first` is where the second half is: the first half is next
	};
	const Vector3 *places;
	std::vector<int> order;
	std::vector<Box> boxes;

	explicit Tree(const PackedVector3Array &from) :
			places(from.ptr()) {
		for (int i = 0; i < from.size() / 3; i++) {
			order.push_back(i);
		}
		split(0, order.size());
	}
	void split(int first, int count) {
		const size_t here = boxes.size();
		Box box;
		Vector3 low = box.low, high = box.high;
		for (int i = first; i < first + count; i++) {
			const Vector3 *at = places + order[i] * 3;
			for (int n = 0; n < 3; n++) {
				box.low = box.low.min(at[n]);
				box.high = box.high.max(at[n]);
			}
			low = low.min(at[0] + at[1] + at[2]);
			high = high.max(at[0] + at[1] + at[2]);
		}
		box.first = first;
		box.count = count;
		boxes.push_back(box);
		if (count <= 4) {
			return;
		}
		const int axis = (high - low).max_axis_index();
		const auto where = [&](int i) { return places[i * 3][axis] + places[i * 3 + 1][axis] + places[i * 3 + 2][axis]; };
		const int half = count / 2;
		std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count, [&](int a, int b) {
			const float x = where(a), y = where(b);
			return x != y ? x < y : a < b;
		});
		split(first, half);
		boxes[here].first = boxes.size();
		boxes[here].count = 0;
		split(first + half, count - half);
	}
	// Calls does(triangle, how far along, shares of its corners) for each between -far and far of p.
	template <typename F>
	void along(const Vector3 &p, const Vector3 &way, float far, const F &does) const {
		int waiting[64], left = 0;
		waiting[left++] = 0;
		const Vector3 one = Vector3(1, 1, 1) / way;
		while (left > 0) {
			const int at = waiting[--left];
			const Box &box = boxes[at];
			float low = -far, high = far;
			for (int n = 0; n < 3; n++) {
				if (way[n] == 0) {
					if (p[n] < box.low[n] || p[n] > box.high[n]) {
						high = low - 1;
					}
					continue;
				}
				const float a = (box.low[n] - p[n]) * one[n], b = (box.high[n] - p[n]) * one[n];
				low = std::max(low, std::min(a, b));
				high = std::min(high, std::max(a, b));
			}
			if (low > high + far * 1e-4f) {
				continue;
			}
			if (box.count == 0) {
				waiting[left++] = box.first;
				waiting[left++] = at + 1;
				continue;
			}
			for (int i = box.first; i < box.first + box.count; i++) {
				const Vector3 *c = places + order[i] * 3;
				const Vector3 u = c[1] - c[0], v = c[2] - c[0], h = way.cross(v);
				const float a = u.dot(h);
				if (a == 0) {
					continue;
				}
				const Vector3 s = p - c[0], q = s.cross(u);
				const float y = s.dot(h) / a, z = way.dot(q) / a, t = v.dot(q) / a;
				if (y >= -1e-4f && z >= -1e-4f && y + z <= 1 + 1e-4f && std::abs(t) < far) {
					does(order[i], t, Vector3(1 - y - z, y, z));
				}
			}
		}
	}
};

template <typename F>
static void on_all_cores(int count, const F &work) {
	std::atomic<int> next{ 0 };
	std::vector<std::thread> threads;
	for (unsigned k = std::max(1u, std::thread::hardware_concurrency()); k > 0; k--) {
		threads.emplace_back([&] {
			for (int i; (i = next++) < count;) {
				work(i);
			}
		});
	}
	for (std::thread &one : threads) {
		one.join();
	}
}

// Its triangles laid out flat, none on another: uvs of their own.
static Array laid_out(const Ref<Mesh> &mesh, int size) {
	xatlas::Atlas *atlas = xatlas::Create();
	std::vector<PackedVector3Array> points, normals;
	for (int i = 0; i < mesh->get_surface_count(); i++) {
		const Skin skin(mesh->surface_get_arrays(i));
		points.push_back(skin.points);
		normals.push_back(skin.normals);
		xatlas::MeshDecl decl;
		decl.vertexCount = skin.points.size();
		decl.vertexPositionData = skin.points.ptr();
		decl.vertexPositionStride = sizeof(Vector3);
		decl.vertexNormalData = skin.normals.ptr();
		decl.vertexNormalStride = sizeof(Vector3);
		decl.indexCount = skin.corners.size();
		decl.indexData = skin.corners.ptr();
		decl.indexFormat = xatlas::IndexFormat::UInt32;
		if (xatlas::AddMesh(atlas, decl) != xatlas::AddMeshError::Success) {
			xatlas::Destroy(atlas);
			return Array();
		}
	}
	xatlas::PackOptions pack;
	pack.resolution = size;
	pack.padding = std::max(2, size / 256);
	xatlas::Generate(atlas, xatlas::ChartOptions(), pack);
	for (int i = 0; i < 40 && atlas->atlasCount > 1; i++) { // all in one picture
		pack.texelsPerUnit = atlas->texelsPerUnit * 0.93f;
		xatlas::PackCharts(atlas, pack);
	}
	PackedVector3Array all_points, all_normals;
	PackedVector2Array uvs;
	PackedInt32Array corners;
	for (uint32_t i = 0; atlas->atlasCount == 1 && i < atlas->meshCount; i++) {
		const xatlas::Mesh &one = atlas->meshes[i];
		const int first = all_points.size();
		for (uint32_t k = 0; k < one.vertexCount; k++) {
			const xatlas::Vertex &v = one.vertexArray[k];
			all_points.push_back(points[i][v.xref]);
			all_normals.push_back(normals[i][v.xref]);
			uvs.push_back(Vector2(v.uv[0] / atlas->width, v.uv[1] / atlas->height));
		}
		for (uint32_t k = 0; k < one.indexCount; k++) {
			corners.push_back(first + one.indexArray[k]);
		}
	}
	xatlas::Destroy(atlas);
	if (corners.is_empty()) {
		return Array();
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = all_points;
	arrays[Mesh::ARRAY_NORMAL] = all_normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = corners;
	Ref<SurfaceTool> tool;
	tool.instantiate();
	tool->create_from_arrays(arrays);
	tool->generate_tangents();
	return tool->commit_to_arrays();
}

struct Dot {
	uint8_t color[3], orm[3], bump[3];
	float glow[3];
};

Ref<ArrayMesh> CommandModel::bake(const Ref<Mesh> &detailed, const Ref<Mesh> &simple) {
	ERR_FAIL_COND_V_MSG(detailed.is_null() || simple.is_null(), simple, "bake needs two meshes");
	std::vector<Skin> skins;
	std::vector<Look> looks;
	std::vector<std::pair<int, int>> faces; // surface, and where its corners begin
	PackedVector3Array places;
	const double big = detailed->get_aabb().get_longest_axis_size();
	ERR_FAIL_COND_V_MSG(!(big > 0), simple, "the detailed mesh is empty");
	for (int i = 0; i < detailed->get_surface_count(); i++) {
		skins.emplace_back(detailed->surface_get_arrays(i));
		looks.emplace_back(detailed->surface_get_material(i));
		const Skin &skin = skins.back();
		for (int k = 0; k + 2 < skin.corners.size(); k += 3) {
			faces.push_back({ i, k });
			for (int n = 0; n < 3; n++) {
				places.push_back(skin.points[skin.corners[k + n]]);
			}
		}
	}
	ERR_FAIL_COND_V_MSG(faces.empty(), simple, "the detailed mesh has no triangles");
	const Tree tree(places);

	int size = 1024;
	for (const Look &look : looks) {
		size = std::max(size, std::min(2048, std::max(look.picture.wide, look.bumps.wide)));
	}
	const int fine = 2048;
	const Array arrays = laid_out(simple, size);
	ERR_FAIL_COND_V_MSG(arrays.is_empty(), simple, "the simple mesh could not be laid out flat: is it closed, and of real triangles?");
	const Skin to(arrays);

	std::vector<int> whose(size_t(fine) * fine, -1);
	for (int k = 0; k + 2 < to.corners.size(); k += 3) {
		Vector2 at[3];
		for (int n = 0; n < 3; n++) {
			at[n] = to.uvs[to.corners[k + n]] * fine;
		}
		const double area = (at[1] - at[0]).cross(at[2] - at[0]);
		if (std::abs(area) < 1e-12) {
			continue;
		}
		const Vector2 low = at[0].min(at[1]).min(at[2]), high = at[0].max(at[1]).max(at[2]);
		for (int y = std::max(0, int(low.y)); y <= std::min(fine - 1, int(high.y)); y++) {
			for (int x = std::max(0, int(low.x)); x <= std::min(fine - 1, int(high.x)); x++) {
				const Vector2 p(x + 0.5f, y + 0.5f);
				if ((at[1] - at[0]).cross(p - at[0]) / area >= 0 && (at[2] - at[1]).cross(p - at[1]) / area >= 0 && (at[0] - at[2]).cross(p - at[2]) / area >= 0) {
					whose[size_t(y) * fine + x] = k;
				}
			}
		}
	}

	std::vector<Dot> dots(whose.size());
	const float far = big * 0.03; // what is further from the simple one is something else
	on_all_cores(fine, [&](int y) {
		for (int x = 0; x < fine; x++) {
			int &k = whose[size_t(y) * fine + x];
			if (k < 0) {
				continue;
			}
			const int *low = to.corners.ptr() + k;
			Vector3 uv[3];
			for (int n = 0; n < 3; n++) {
				uv[n] = Vector3(to.uvs[low[n]].x, to.uvs[low[n]].y, 0);
			}
			const Vector3 part = parts_of(Vector3((x + 0.5) / fine, (y + 0.5) / fine, 0), uv[0], uv[1], uv[2]);
			const Vector3 p = to.mix(to.points.ptr(), low, part);
			const Vector3 out = to.mix(to.normals.ptr(), low, part).normalized();
			// the nearest of all that is along that line, and looks the same way
			float best = far;
			int found = -1;
			Vector3 found_part;
			tree.along(p, out, far, [&](int face, float off, const Vector3 &share) {
				const Skin &skin = skins[faces[face].first];
				const int *at = skin.corners.ptr() + faces[face].second;
				const Look &look = looks[faces[face].first];
				if (std::abs(off) >= best || skin.mix(skin.normals.ptr(), at, share).dot(out) <= 0) {
					return;
				}
				if (look.see_through >= 0 && look.picture.data && !skin.uvs.is_empty() && look.picture.at(skin.mix(skin.uvs.ptr(), at, share)).a < look.see_through) {
					return;
				}
				best = std::abs(off);
				found = face;
				found_part = share;
			});
			if (found < 0) {
				k = -1;
				continue;
			}
			const Skin &skin = skins[faces[found].first];
			const Look &look = looks[faces[found].first];
			const int *at = skin.corners.ptr() + faces[found].second;
			Vector2 place;
			if (!skin.uvs.is_empty()) {
				place = skin.mix(skin.uvs.ptr(), at, found_part) * Vector2(look.uv_scale.x, look.uv_scale.y) + Vector2(look.uv_offset.x, look.uv_offset.y);
			}
			Color color = look.color, glow = look.glow;
			if (look.picture.data) {
				color *= look.picture.at(place).srgb_to_linear();
			}
			if (look.painted && !skin.colors.is_empty()) {
				const Color paint = skin.mix(skin.colors.ptr(), at, found_part);
				color *= look.painted_srgb ? paint.srgb_to_linear() : paint;
			}
			if (look.glows.data) {
				glow *= look.glows.at(place).srgb_to_linear();
			}
			Vector3 normal = skin.mix(skin.normals.ptr(), at, found_part).normalized();
			if (look.bumps.data && !skin.tangents.is_empty()) {
				Vector3 way[3];
				skin.frame(at, found_part, way);
				const Color dot = look.bumps.at(place);
				const float a = (dot.r * 2 - 1) * look.bump, b = (dot.g * 2 - 1) * look.bump;
				const float up = std::sqrt(std::max(0.0f, 1 - a * a - b * b));
				normal = (way[0] * a + way[1] * b + way[2] * up).normalized();
			}
			Vector3 way[3];
			to.frame(low, part, way);
			const Vector3 bump = Vector3(normal.dot(way[0]), normal.dot(way[1]), std::max(0.0, double(normal.dot(way[2])))).normalized();
			Dot &dot = dots[size_t(y) * fine + x];
			color = color.linear_to_srgb();
			const float rough = look.rough * (look.roughs.data ? channel(look.roughs.at(place), look.rough_channel) : 1);
			const float metal = look.metal * (look.metals.data ? channel(look.metals.at(place), look.metal_channel) : 1);
			const float orm[3] = { 1, rough, metal };
			for (int n = 0; n < 3; n++) {
				dot.color[n] = Math::clamp(int(color[n] * 255 + 0.5f), 0, 255);
				dot.orm[n] = Math::clamp(int(orm[n] * 255 + 0.5f), 0, 255);
				dot.bump[n] = Math::clamp(int((bump[n] * 0.5 + 0.5) * 255 + 0.5), 0, 255);
				dot.glow[n] = glow[n];
			}
		}
	});

	// What is round each island is like its edge, so that no seam shows
	std::vector<size_t> edge;
	std::vector<char> filled(whose.size());
	for (size_t i = 0; i < whose.size(); i++) {
		filled[i] = whose[i] >= 0;
	}
	const auto next_to = [&](size_t i, const auto &does) {
		const int x = i % fine, y = i / fine;
		if (x > 0) { does(i - 1); }
		if (x < fine - 1) { does(i + 1); }
		if (y > 0) { does(i - fine); }
		if (y < fine - 1) { does(i + fine); }
	};
	for (size_t i = 0; i < filled.size(); i++) {
		if (filled[i]) {
			edge.push_back(i);
		}
	}
	while (!edge.empty()) {
		std::vector<size_t> grown_to;
		for (const size_t i : edge) {
			next_to(i, [&](size_t k) {
				if (!filled[k]) {
					filled[k] = 1;
					dots[k] = dots[i];
					grown_to.push_back(k);
				}
			});
		}
		edge.swap(grown_to);
	}

	float brightest = 0;
	for (const Dot &dot : dots) {
		brightest = std::max({ brightest, dot.glow[0], dot.glow[1], dot.glow[2] });
	}
	const int each = fine / size;
	PackedByteArray pictures[4];
	for (PackedByteArray &picture : pictures) {
		picture.resize(int64_t(size) * size * 3);
	}
	uint8_t *into[4] = { pictures[0].ptrw(), pictures[1].ptrw(), pictures[2].ptrw(), pictures[3].ptrw() };
	on_all_cores(size, [&](int y) {
		for (int x = 0; x < size; x++) {
			float color[3] = {}, orm[3] = {}, bump[3] = {}, glow[3] = {};
			for (int k = 0; k < each * each; k++) {
				const Dot &dot = dots[size_t(y * each + k / each) * fine + x * each + k % each];
				for (int n = 0; n < 3; n++) {
					color[n] += dot.color[n], orm[n] += dot.orm[n], bump[n] += dot.bump[n] - 127.5f, glow[n] += dot.glow[n];
				}
			}
			const float many = each * each, length = std::max(1e-6f, std::sqrt(bump[0] * bump[0] + bump[1] * bump[1] + bump[2] * bump[2]));
			const Color shine = brightest > 0 ? (Color(glow[0], glow[1], glow[2]) / (many * brightest)).linear_to_srgb() : Color();
			for (int n = 0; n < 3; n++) {
				const size_t i = (size_t(y) * size + x) * 3 + n;
				into[0][i] = color[n] / many + 0.5f;
				into[1][i] = orm[n] / many + 0.5f;
				into[2][i] = (bump[n] / length * 0.5f + 0.5f) * 255 + 0.5f;
				into[3][i] = Math::clamp(shine[n], 0.0f, 1.0f) * 255 + 0.5f;
			}
		}
	});
	Ref<ORMMaterial3D> material;
	material.instantiate();
	const BaseMaterial3D::TextureParam is[4] = { BaseMaterial3D::TEXTURE_ALBEDO, BaseMaterial3D::TEXTURE_ORM, BaseMaterial3D::TEXTURE_NORMAL, BaseMaterial3D::TEXTURE_EMISSION };
	for (int i = 0; i < (brightest > 0 ? 4 : 3); i++) {
		Ref<Image> image = Image::create_from_data(size, size, false, Image::FORMAT_RGB8, pictures[i]);
		image->generate_mipmaps(i == 2);
		Ref<PortableCompressedTexture2D> texture; // a small file, when it is saved
		texture.instantiate();
		texture->set_keep_compressed_buffer(true); // else it is not in the file
		texture->create_from_image(image, PortableCompressedTexture2D::COMPRESSION_MODE_LOSSLESS, i == 2);
		material->set_texture(is[i], texture);
	}
	material->set_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING, true);
	if (brightest > 0) {
		material->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
		material->set_emission(Color(0, 0, 0));
		material->set_emission_energy_multiplier(brightest);
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	mesh->surface_set_material(0, material);
	return command_levels(mesh);
}
