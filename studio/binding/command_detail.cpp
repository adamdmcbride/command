#include "command_detail.h"

#include <godot_cpp/classes/importer_mesh.hpp>
#include "../graphics/world/native/simplify.h"
#include "detail_file.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/orm_material3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

#include <algorithm>
#include <cmath>
#include <map>

using namespace godot;

static const int EACH = 12; // numbers a point: place, normal, place on a picture, colour, and how its bumps lie
static const int ACROSS = 4092; // points' picture: three dots a point
static const int ROW = 10; // clusters in a row of the corners' picture
static const int CORNERS = command::CLUSTER * 3;
static const int LIST = 256; // width of the list of what is drawn
static const size_t SHADE = 20000; // triangles rays are tried against
static const double SEEN = 1.0, UNSEEN = 8.0; // how far off a part may be, in dots of the screen; and when only its shadow shows

struct CommandDetail::Surface {
	command::Clusters made;
	std::shared_ptr<std::vector<float>> balls; // round each cluster
	std::vector<uint8_t> coarse; // each group: too coarse to draw what was made from it
	std::vector<int> order, from; // the groups, those furthest off first; and each one's first cluster
	std::vector<int> above, above_from; // the groups each was made into, and where in `above` those are
	std::vector<int> now; // those that are too coarse
	float reach = 0; // from the middle of its box to the end of its furthest group
	Ref<ImageTexture> points, corners;
	Ref<Material> material;
	Ref<ArrayMesh> shade; // for rays
	AABB box;
	int64_t triangles = 0;
	bool bumps = false;
	std::shared_ptr<command::Pages> pages; // of one in a file
};

// Rays meet a mesh as it is made, not as its shader moves it, so they would miss the clusters. They are given a plain one that is drawn
// only into shadows.
bool command_rays() {
	// only the sun's rays bring the rest; and without the hardware it casts plain shadows
	static const bool on = [] {
		Object *device = RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus" ? RenderingServer::get_singleton()->call("get_rendering_device").operator Object *() : nullptr;
		const int64_t hardware = ClassDBSingleton::get_singleton()->class_get_integer_constant("RenderingDevice", "SUPPORTS_RAY_QUERY_HARDWARE");
		return device != nullptr && bool(device->call("has_feature", hardware)) && bool(ProjectSettings::get_singleton()->get_setting_with_override("rendering/lights_and_shadows/directional_shadow/ray_traced"));
	}();
	return on;
}
static Ref<ShaderMaterial> unseen(const Ref<Material> &as) {
	static Ref<Shader> shader;
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_code("shader_type spatial;\nuniform vec4 albedo : source_color = vec4(1.0);\nvoid vertex() {\n\tif (!IN_SHADOW_PASS) {\n\t\tVERTEX = vec3(0.0);\n\t}\n}\nvoid fragment() {\n\tALBEDO = albedo.rgb;\n}\n");
	}
	Ref<ShaderMaterial> out;
	out.instantiate();
	out->set_shader(shader);
	const Ref<BaseMaterial3D> b = as;
	if (b.is_valid()) {
		out->set_shader_parameter("albedo", b->get_albedo());
	}
	return out;
}

// One cluster's corners, with no places: the shader finds them. All clusters are copies of it.
static Ref<ArrayMesh> stamp() {
	PackedVector3Array at;
	at.resize(CORNERS);
	at.fill(Vector3());
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = at;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

static Ref<ImageTexture> picture(const std::vector<float> &numbers, int wide, int each) {
	PackedByteArray data;
	data.resize(numbers.size() * 4);
	memcpy(data.ptrw(), numbers.data(), numbers.size() * 4);
	return ImageTexture::create_from_image(Image::create_from_data(wide, numbers.size() / each / wide, false, each == 4 ? Image::FORMAT_RGBAF : Image::FORMAT_RF, data));
}

// What every surface has, once its clusters are known.
static void arrange(CommandDetail::Surface &out) {
	const auto &groups = out.made.groups;
	out.coarse.resize(groups.size());
	const Vector3 middle = out.box.get_center();
	for (size_t i = 0; i < groups.size(); i++) {
		out.order.push_back(i);
		out.reach = MAX(out.reach, middle.distance_to(Vector3(groups[i].middle[0], groups[i].middle[1], groups[i].middle[2])) + groups[i].radius);
	}
	// those made of others come after them in `groups`, and before them here
	std::stable_sort(out.order.begin(), out.order.end(), [&groups](int a, int b) { return groups[a].off != groups[b].off ? groups[a].off > groups[b].off : a > b; });
	for (size_t i = 0; i < out.made.clusters.size(); i++) {
		while (int(out.from.size()) <= out.made.clusters[i].group) {
			out.from.push_back(i);
		}
	}
	while (out.from.size() <= groups.size()) {
		out.from.push_back(out.made.clusters.size());
	}
	std::vector<std::vector<int>> above(groups.size());
	for (const auto &c : out.made.clusters) {
		if (c.finer >= 0 && std::find(above[c.finer].begin(), above[c.finer].end(), c.group) == above[c.finer].end()) {
			above[c.finer].push_back(c.group);
		}
	}
	for (const auto &some : above) {
		out.above_from.push_back(out.above.size());
		out.above.insert(out.above.end(), some.begin(), some.end());
	}
	out.above_from.push_back(out.above.size());
}
static std::vector<float> balls_of(const command::Clusters &made, const std::vector<float> &points) {
	std::vector<float> out;
	for (size_t i = 0; i < made.clusters.size(); i++) {
		const auto point = [&](int j) {
			const float *p = &points[made.corners[i * CORNERS + j] * EACH];
			return Vector3(p[0], p[1], p[2]);
		};
		const int many = made.clusters[i].triangles * 3;
		AABB box(point(0), Vector3());
		for (int j = 1; j < many; j++) {
			box.expand_to(point(j));
		}
		float far = 0;
		for (int j = 0; j < many; j++) {
			far = MAX(far, box.get_center().distance_to(point(j)));
		}
		out.insert(out.end(), { float(box.get_center().x), float(box.get_center().y), float(box.get_center().z), far });
	}
	return out;
}
static Ref<ArrayMesh> shade_of(const std::vector<float> &shade) {
	PackedVector3Array corner;
	corner.resize(shade.size() / 3);
	memcpy(corner.ptrw(), shade.data(), shade.size() * 4);
	Array shape;
	shape.resize(Mesh::ARRAY_MAX);
	shape[Mesh::ARRAY_VERTEX] = corner;
	Ref<ArrayMesh> out;
	out.instantiate();
	out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, shape);
	return out;
}

// A mesh's points, and what is made of them.
static size_t cluster(const Ref<Mesh> &mesh, int which, std::vector<float> &points, CommandDetail::Surface *out) {
	const Array arrays = mesh->surface_get_arrays(which);
	const PackedVector3Array at = arrays[Mesh::ARRAY_VERTEX], normal = arrays[Mesh::ARRAY_NORMAL];
	const PackedVector2Array uv = arrays[Mesh::ARRAY_TEX_UV];
	const PackedColorArray colour = arrays[Mesh::ARRAY_COLOR];
	const PackedFloat32Array tangent = arrays[Mesh::ARRAY_TANGENT];
	const PackedInt32Array order = arrays[Mesh::ARRAY_INDEX];
	const size_t many = at.size();
	points.assign(many * EACH, 0);
	for (size_t i = 0; i < many; i++) {
		float *p = &points[i * EACH];
		const Vector3 n = normal.size() > int64_t(i) ? normal[i] : Vector3(0, 1, 0);
		const Vector2 t = uv.size() > int64_t(i) ? uv[i] : Vector2();
		const Color c = colour.size() > int64_t(i) ? colour[i] : Color(1, 1, 1);
		p[0] = at[i].x, p[1] = at[i].y, p[2] = at[i].z;
		p[3] = n.x, p[4] = n.y, p[5] = n.z;
		p[6] = t.x, p[7] = t.y;
		p[8] = c.r, p[9] = c.g, p[10] = c.b;
		p[11] = 0;
		if (tangent.size() >= int64_t(i + 1) * 4) { // an angle about the normal; its sign is which way the picture's other side goes
			const Vector3 along(tangent[i * 4], tangent[i * 4 + 1], tangent[i * 4 + 2]);
			const Vector3 side = (std::abs(n.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).cross(n).normalized();
			const float angle = std::atan2(along.dot(n.cross(side)), along.dot(side)) + 4.0f; // always above 0
			p[11] = tangent[i * 4 + 3] < 0 ? -angle : angle;
		}
	}
	std::vector<unsigned int> index(order.size() ? order.size() : many);
	for (size_t i = 0; i < index.size(); i++) {
		index[i] = order.size() ? order[i] : int(i);
	}
	index.resize(index.size() / 3 * 3);
	const size_t left = command::weld(points, EACH, index);

	out->material = mesh->surface_get_material(which);
	out->triangles = index.size() / 3;
	out->bumps = tangent.size() > 0;
	for (size_t i = 0; i < left; i++) {
		const Vector3 p(points[i * EACH], points[i * EACH + 1], points[i * EACH + 2]);
		i ? out->box.expand_to(p) : (void)(out->box = AABB(p, Vector3()));
	}
	out->made = command::clusters(points, EACH, index);
	return left;
}

static std::shared_ptr<CommandDetail::Surface> make_surface(const Ref<Mesh> &mesh, int which) {
	auto out = std::make_shared<CommandDetail::Surface>();
	std::vector<float> points;
	const size_t left = cluster(mesh, which, points, out.get());
	arrange(*out);
	if (command::can_hide()) {
		out->balls = std::make_shared<std::vector<float>>(balls_of(out->made, points));
	}
	std::vector<float> dots(((left * 3 + ACROSS - 1) / ACROSS) * ACROSS * 4);
	for (size_t i = 0; i < left; i++) {
		std::copy_n(&points[i * EACH], EACH, &dots[i * EACH]);
	}
	out->points = picture(dots, ACROSS, 4);
	std::vector<float> corners((out->made.clusters.size() + ROW - 1) / ROW * ROW * CORNERS);
	std::copy(out->made.corners.begin(), out->made.corners.end(), corners.begin()); // a float holds 16 million exactly
	out->corners = picture(corners, ROW * CORNERS, 1);
	if (command_rays()) {
		out->shade = shade_of(command::stand_in(out->made, points, EACH, SHADE));
	}
	out->made.corners = {};
	return out;
}

// The copies of a mesh share what is made of it.
static std::shared_ptr<CommandDetail::Surface> surface_of(const Ref<Mesh> &mesh, int which) {
	static std::map<std::pair<uint64_t, int>, std::weak_ptr<CommandDetail::Surface>> known;
	auto &at = known[{ mesh->get_instance_id(), which }];
	auto out = at.lock();
	if (!out) {
		at = out = make_surface(mesh, which);
	}
	return out;
}

// Those of a file. One that cannot be read has none.
static std::vector<std::shared_ptr<CommandDetail::Surface>> surfaces_of(const String &file) {
	static std::map<String, std::vector<std::weak_ptr<CommandDetail::Surface>>> known;
	std::vector<std::shared_ptr<CommandDetail::Surface>> out;
	for (const auto &one : known[file]) {
		if (auto s = one.lock()) {
			out.push_back(s);
		}
	}
	if (!out.empty() && out.size() == known[file].size()) {
		return out;
	}
	out.clear();
	known[file].clear();
	std::vector<command::Outline> outlines;
	std::vector<std::shared_ptr<command::Pages>> pages;
	if (!command::load_detail(file, outlines, pages)) {
		return out;
	}
	for (size_t i = 0; i < outlines.size(); i++) {
		command::Outline &o = outlines[i];
		if (!pages[i]) {
			continue;
		}
		auto s = std::make_shared<CommandDetail::Surface>();
		s->made = std::move(o.made);
		s->pages = pages[i];
		s->box = o.box;
		s->triangles = o.triangles;
		s->bumps = o.bumps;
		if (!o.material.is_empty() && ResourceLoader::get_singleton()->exists(o.material)) {
			s->material = ResourceLoader::get_singleton()->load(o.material);
		}
		if (command::can_hide()) {
			s->balls = std::make_shared<std::vector<float>>(std::move(o.balls));
		}
		if (command_rays()) {
			s->shade = shade_of(o.shade);
		}
		arrange(*s);
		out.push_back(s);
		known[file].push_back(s);
	}
	return out;
}

bool CommandDetail::save(const Ref<Mesh> &mesh, const String &file) {
	ERR_FAIL_COND_V(mesh.is_null(), false);
	std::vector<command::Whole> all;
	for (int i = 0; i < mesh->get_surface_count(); i++) {
		command::Whole w;
		Surface s;
		cluster(mesh, i, w.points, &s);
		w.outline.balls = balls_of(s.made, w.points);
		w.outline.shade = command::stand_in(s.made, w.points, EACH, SHADE);
		w.outline.made = std::move(s.made);
		w.outline.box = s.box;
		w.outline.triangles = s.triangles;
		w.outline.bumps = s.bumps;
		if (s.material.is_valid() && s.material->get_path().begins_with("res://") && s.material->get_path().find("::") < 0) {
			w.outline.material = s.material->get_path();
		}
		all.push_back(std::move(w));
	}
	return command::save_detail(file, all);
}

static const char *FETCH = R"(
uniform highp sampler2D detail_points : filter_nearest, repeat_disable;
uniform highp sampler2D detail_corners : filter_nearest, repeat_disable;
uniform highp sampler2D detail_shown : filter_nearest, repeat_disable;
)";
static const char *POINT = R"(
	int detail_c = int(texelFetch(detail_shown, ivec2(INSTANCE_ID % 256, INSTANCE_ID / 256), 0).r);
	int detail_p = int(texelFetch(detail_corners, ivec2(detail_c % 10 * 384 + VERTEX_ID, detail_c / 10), 0).r) * 3;
	ivec2 detail_at = ivec2(detail_p % 4092, detail_p / 4092);
	vec4 detail_a = texelFetch(detail_points, detail_at, 0), detail_b = texelFetch(detail_points, detail_at + ivec2(1, 0), 0), detail_d = texelFetch(detail_points, detail_at + ivec2(2, 0), 0);
)";
static const char *PLACE = R"(
	VERTEX = detail_a.xyz;
	NORMAL = normalize(vec3(detail_a.w, detail_b.xy));
	UV = detail_b.zw;
	COLOR = vec4(detail_d.rgb, 1.0);
	float detail_angle = abs(detail_d.w) - 4.0;
	vec3 detail_side = normalize(cross(abs(NORMAL.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), NORMAL));
	TANGENT = detail_side * cos(detail_angle) + cross(NORMAL, detail_side) * sin(detail_angle);
	BINORMAL = cross(NORMAL, TANGENT) * (detail_d.w < 0.0 ? -1.0 : 1.0);
)";
// The same of a piece of a file: a layer each, a row a cluster.
static const char *FETCH_PAGES = R"(
uniform highp sampler2DArray detail_points : filter_nearest, repeat_disable;
uniform highp sampler2DArray detail_corners : filter_nearest, repeat_disable;
uniform highp sampler2D detail_shown : filter_nearest, repeat_disable;
uniform int detail_rows = 1;
)";
static const char *POINT_PAGES = R"(
	int detail_c = int(texelFetch(detail_shown, ivec2(INSTANCE_ID % 256, INSTANCE_ID / 256), 0).r);
	ivec3 detail_at = ivec3(VERTEX_ID, detail_c % detail_rows, detail_c / detail_rows);
	detail_at.x = int(texelFetch(detail_corners, detail_at, 0).r * 255.0 + 0.5) * 3;
	vec4 detail_a = texelFetch(detail_points, detail_at, 0), detail_b = texelFetch(detail_points, detail_at + ivec3(1, 0, 0), 0), detail_d = texelFetch(detail_points, detail_at + ivec3(2, 0, 0), 0);
)";

static const char *LOOK = R"(
uniform vec4 tint : source_color = vec4(1.0);
uniform sampler2D colour_map : source_color, hint_default_white, filter_linear_mipmap_anisotropic;
uniform sampler2D rough_map : hint_default_white, filter_linear_mipmap_anisotropic;
uniform sampler2D metal_map : hint_default_white, filter_linear_mipmap_anisotropic;
uniform sampler2D dark_map : hint_default_white, filter_linear_mipmap_anisotropic;
uniform sampler2D normal_map : hint_normal, filter_linear_mipmap_anisotropic;
uniform sampler2D glow_map : source_color, hint_default_white, filter_linear_mipmap_anisotropic;
uniform vec4 rough_of = vec4(0.0, 1.0, 0.0, 0.0);
uniform vec4 metal_of = vec4(0.0, 0.0, 1.0, 0.0);
uniform vec4 dark_of = vec4(1.0, 0.0, 0.0, 0.0);
uniform float rough = 1.0;
uniform float metal = 0.0;
uniform float shine = 0.5;
uniform float normal_depth = 1.0;
uniform vec4 glow : source_color = vec4(0.0);
uniform float cutout = 0.0;
uniform vec3 scale = vec3(1.0);
uniform vec3 move = vec3(0.0);
uniform float sharp = 1.0;
#ifdef SIDES
// Triplanar mapping can use UV for two weights. Keep UV2 for lightmaps.
varying vec4 detail_point;
#endif
vec4 look_at(sampler2D map, vec2 uv) {
#ifdef SIDES
	vec3 place = detail_point.xyz;
	vec3 sides = vec3(uv, detail_point.w);
	return texture(map, place.xy) * sides.z + texture(map, place.xz) * sides.y + texture(map, place.zy * vec2(-1.0, 1.0)) * sides.x;
#else
	return texture(map, uv);
#endif
}
void vertex() {
#ifdef SIDES
#ifdef WORLD
	vec3 n = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	vec3 place = ((MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz * scale + move) * vec3(1.0, -1.0, 1.0);
#else
	vec3 n = NORMAL;
	vec3 place = (VERTEX * scale + move) * vec3(1.0, -1.0, 1.0);
#endif
	vec3 sides = pow(abs(n), vec3(sharp));
	sides /= dot(sides, vec3(1.0));
	detail_point = vec4(place, sides.z);
	UV = sides.xy;
	TANGENT = normalize(vec3(0.0, 0.0, -1.0) * abs(NORMAL.x) + vec3(1.0, 0.0, 0.0) * abs(NORMAL.y) + vec3(1.0, 0.0, 0.0) * abs(NORMAL.z));
	BINORMAL = normalize(vec3(0.0, 1.0, 0.0) * abs(NORMAL.x) + vec3(0.0, 0.0, -1.0) * abs(NORMAL.y) + vec3(0.0, 1.0, 0.0) * abs(NORMAL.z));
#else
	UV = UV * scale.xy + move.xy;
#endif
}
void fragment() {
	vec4 c = tint * look_at(colour_map, UV);
#ifdef COLOURED
	c.rgb *= COLOR.rgb;
#endif
	ALBEDO = c.rgb;
#ifdef CUT
	if (c.a < cutout) {
		discard;
	}
#endif
	ROUGHNESS = rough * dot(look_at(rough_map, UV), rough_of);
	METALLIC = metal * dot(look_at(metal_map, UV), metal_of);
	SPECULAR = shine;
#ifdef DARK
	AO = dot(look_at(dark_map, UV), dark_of);
#endif
#ifdef BUMPS
	NORMAL_MAP = look_at(normal_map, UV).rgb;
	NORMAL_MAP_DEPTH = normal_depth;
#endif
#ifdef GLOW
	EMISSION = glow.rgb * look_at(glow_map, UV).rgb;
#endif
}
)";

static Vector4 channel(BaseMaterial3D::TextureChannel which) {
	return which == BaseMaterial3D::TEXTURE_CHANNEL_GRAYSCALE ? Vector4(0.333f, 0.333f, 0.333f, 0) : Vector4(which == 0, which == 1, which == 2, which == 3);
}

// A material that draws clusters and looks as another does. Shaders are shared by those alike.
static Ref<ShaderMaterial> cluster_material(const Ref<Material> &from, bool tangents, bool paged) {
	static std::map<String, Ref<Shader>> shaders;
	String code;
	Ref<ShaderMaterial> out;
	out.instantiate();
	const Ref<ShaderMaterial> own = from;
	const Ref<BaseMaterial3D> b = from;
	if (own.is_valid() && own->get_shader().is_valid()) {
		code = own->get_shader()->get_code();
		const Array names = own->get_shader()->get_shader_uniform_list();
		for (int i = 0; i < names.size(); i++) {
			const String name = Dictionary(names[i])["name"];
			const Variant value = own->get_shader_parameter(name);
			if (value.get_type() != Variant::NIL) {
				out->set_shader_parameter(name, value);
			}
		}
	} else {
		code = "shader_type spatial;\n";
		if (b.is_valid()) {
			String modes;
			const auto mode = [&modes](bool on, const char *name) {
				if (on) {
					modes += (modes.is_empty() ? "" : ", ") + String(name);
				}
			};
			mode(b->get_cull_mode() == BaseMaterial3D::CULL_DISABLED, "cull_disabled");
			mode(b->get_cull_mode() == BaseMaterial3D::CULL_FRONT, "cull_front");
			mode(b->get_shading_mode() == BaseMaterial3D::SHADING_MODE_UNSHADED, "unshaded");
			if (!modes.is_empty()) {
				code += "render_mode " + modes + ";\n";
			}
			const auto map = [&](const char *name, BaseMaterial3D::TextureParam which) {
				const Ref<Texture2D> t = b->get_texture(which);
				if (t.is_valid()) {
					out->set_shader_parameter(name, t);
				}
				return t.is_valid();
			};
			const auto define = [&code](bool on, const char *name) {
				if (on) {
					code += "#define " + String(name) + "\n";
				}
			};
			const bool sides = b->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR);
			define(sides, "SIDES");
			define(b->get_flag(BaseMaterial3D::FLAG_UV1_USE_WORLD_TRIPLANAR), "WORLD");
			define(b->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR), "COLOURED");
			out->set_shader_parameter("scale", b->get_uv1_scale());
			out->set_shader_parameter("move", b->get_uv1_offset());
			out->set_shader_parameter("sharp", b->get_uv1_triplanar_blend_sharpness());
			out->set_shader_parameter("tint", b->get_albedo());
			map("colour_map", BaseMaterial3D::TEXTURE_ALBEDO);
			out->set_shader_parameter("shine", b->get_specular());
			const bool orm = Object::cast_to<ORMMaterial3D>(*b) != nullptr;
			if (orm && map("rough_map", BaseMaterial3D::TEXTURE_ORM)) {
				map("metal_map", BaseMaterial3D::TEXTURE_ORM);
				map("dark_map", BaseMaterial3D::TEXTURE_ORM);
				define(true, "DARK");
				out->set_shader_parameter("rough", 1.0);
				out->set_shader_parameter("metal", 1.0);
			} else {
				out->set_shader_parameter("rough", b->get_roughness());
				out->set_shader_parameter("metal", b->get_metallic());
				map("rough_map", BaseMaterial3D::TEXTURE_ROUGHNESS);
				map("metal_map", BaseMaterial3D::TEXTURE_METALLIC);
				out->set_shader_parameter("rough_of", channel(b->get_roughness_texture_channel()));
				out->set_shader_parameter("metal_of", channel(b->get_metallic_texture_channel()));
				if (b->get_feature(BaseMaterial3D::FEATURE_AMBIENT_OCCLUSION) && map("dark_map", BaseMaterial3D::TEXTURE_AMBIENT_OCCLUSION)) {
					define(true, "DARK");
					out->set_shader_parameter("dark_of", channel(b->get_ao_texture_channel()));
				}
			}
			if (b->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING) && (tangents || sides) && map("normal_map", BaseMaterial3D::TEXTURE_NORMAL)) {
				define(true, "BUMPS");
				out->set_shader_parameter("normal_depth", b->get_normal_scale());
			}
			if (b->get_feature(BaseMaterial3D::FEATURE_EMISSION)) {
				define(true, "GLOW");
				map("glow_map", BaseMaterial3D::TEXTURE_EMISSION);
				// with no glow colour, the picture's own
				Color light = b->get_emission();
				if (b->get_texture(BaseMaterial3D::TEXTURE_EMISSION).is_valid() && b->get_emission_operator() == BaseMaterial3D::EMISSION_OP_ADD && light == Color(0, 0, 0)) {
					light = Color(1, 1, 1);
				}
				out->set_shader_parameter("glow", Vector4(light.r, light.g, light.b, 1) * b->get_emission_energy_multiplier());
			}
			if (b->get_transparency() != BaseMaterial3D::TRANSPARENCY_DISABLED) {
				define(true, "CUT");
				out->set_shader_parameter("cutout", b->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR ? double(b->get_alpha_scissor_threshold()) : 0.5);
			}
		}
		code += LOOK;
	}
	// its points are found before its own vertex() has its say
	int64_t start = code.find("void vertex()");
	if (start < 0) {
		code += String("\nvoid vertex() {\n}\n");
		start = code.find("void vertex()");
	}
	const int64_t open = code.find("{", start) + 1;
	code = code.substr(0, start) + (paged ? FETCH_PAGES : FETCH) + code.substr(start, open - start) + (paged ? POINT_PAGES : POINT) + PLACE + code.substr(open);
	Ref<Shader> &shader = shaders[code];
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_code(code);
	}
	out->set_shader(shader);
	return out;
}

CommandDetail::~CommandDetail() {
	drop();
}

// What it held of files.
void CommandDetail::drop() {
	for (Part &part : parts) {
		for (int g : part.held) {
			part.surface->pages->let_go(g);
		}
		part.held.clear();
	}
}

// Whether the model is drawn as a plain mesh with LODs (a tile GPU's way: no vertex pulling, no compute). `ces build pi` sets the project setting.
static bool plain_wanted() {
	ProjectSettings *settings = ProjectSettings::get_singleton();
	return settings->has_setting("command/detail/plain") && bool(settings->get_setting("command/detail/plain"));
}

void CommandDetail::make() {
	drop();
	if (plain) {
		plain->queue_free();
		plain = nullptr;
	}
	if (mesh.is_valid() && plain_wanted()) {
		Ref<ImporterMesh> lods;
		lods.instantiate();
		for (int i = 0; i < mesh->get_surface_count(); i++) {
			lods->add_surface(Mesh::PRIMITIVE_TRIANGLES, mesh->surface_get_arrays(i), Array(), Dictionary(), mesh->surface_get_material(i), String());
		}
		lods->generate_lods(25.0, 60.0, Array());
		plain = memnew(MeshInstance3D);
		plain->set_mesh(lods->get_mesh());
		if (material.is_valid()) {
			plain->set_material_override(material);
		}
		add_child(plain, false, INTERNAL_MODE_BACK);
		return;
	}
	for (Part &part : parts) {
		part.node->queue_free();
		if (part.shade) {
			part.shade->queue_free();
		}
		if (part.front) {
			part.front->queue_free();
		}
	}
	parts.clear();
	seen_by = Vector4();
	std::vector<std::shared_ptr<Surface>> all;
	if (mesh.is_valid()) {
		for (int i = 0; i < mesh->get_surface_count(); i++) {
			all.push_back(surface_of(mesh, i));
		}
	} else if (!file.is_empty()) {
		all = surfaces_of(file);
	}
	if (all.empty()) {
		return;
	}
	static Ref<ArrayMesh> all_are = stamp();
	for (const auto &one : all) {
		Part part;
		part.surface = one;
		Surface &s = *part.surface;
		if (s.made.clusters.empty()) {
			continue;
		}
		part.copies.instantiate();
		part.copies->set_transform_format(MultiMesh::TRANSFORM_3D);
		part.copies->set_mesh(all_are);
		part.copies->set_custom_aabb(s.box);
		Ref<ShaderMaterial> m = cluster_material(material.is_valid() ? material : s.material, s.bumps, s.pages != nullptr);
		if (s.pages) {
			m->set_shader_parameter("detail_points", s.pages->points);
			m->set_shader_parameter("detail_corners", s.pages->corners);
			m->set_shader_parameter("detail_rows", s.pages->rows);
		} else {
			m->set_shader_parameter("detail_points", s.points);
			m->set_shader_parameter("detail_corners", s.corners);
		}
		part.node = memnew(MultiMeshInstance3D);
		part.node->set_multimesh(part.copies);
		part.node->set_material_override(m);
		part.node->set_custom_aabb(s.box);
		add_child(part.node, false, INTERNAL_MODE_BACK);
		if (s.shade.is_valid()) {
			part.node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			part.shade = memnew(MeshInstance3D);
			part.shade->set_mesh(s.shade);
			part.shade->set_material_override(unseen(material.is_valid() ? material : s.material));
			add_child(part.shade, false, INTERNAL_MODE_BACK);
		}
		if (s.balls && s.made.clusters.size() >= 16) {
			part.hidden = std::make_shared<command::Hidden>();
			part.hidden->balls = s.balls;
			part.hidden->copies.instantiate();
			part.hidden->copies->set_transform_format(MultiMesh::TRANSFORM_3D);
			part.hidden->copies->set_mesh(all_are);
			part.hidden->copies->set_custom_aabb(s.box);
			part.hidden->shown.instantiate();
			Ref<ShaderMaterial> seen = m->duplicate();
			seen->set_shader_parameter("detail_shown", part.hidden->shown);
			part.front = memnew(MultiMeshInstance3D);
			part.front->set_multimesh(part.hidden->copies);
			part.front->set_material_override(seen);
			part.front->set_custom_aabb(s.box);
			part.front->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			add_child(part.front, false, INTERNAL_MODE_BACK);
			mirrors = true;
		}
		parts.push_back(std::move(part));
	}
}

// Draws the clusters in its list.
void CommandDetail::look(Part &part) {
	const size_t many = part.cut.size();
	size_t room = part.list.is_valid() ? size_t(part.list->get_height()) * LIST : 0;
	if (many > room) {
		room = LIST;
		while (room < many) {
			room *= 2;
		}
		PackedFloat32Array still; // every copy where the node is
		still.resize(room * 12);
		float *t = still.ptrw();
		for (size_t i = 0; i < room * 12; i++) {
			t[i] = (i % 12) % 5 == 0 && i % 12 < 11 ? 1.0f : 0.0f;
		}
		part.copies->set_instance_count(room);
		part.copies->set_buffer(still);
		part.list = Image::create_empty(LIST, room / LIST, false, Image::FORMAT_RF);
		part.shown = ImageTexture::create_from_image(part.list);
		Ref<ShaderMaterial>(part.node->get_material_override())->set_shader_parameter("detail_shown", part.shown);
	}
	if (many > 0) {
		memcpy(part.list->ptrw(), part.cut.data(), many * 4);
		part.shown->update(part.list);
	}
	part.copies->set_visible_instance_count(many);
	part.node->set_visible(many > 0 && (!part.hidden || mirrors || !part.shade));
	if (part.hidden) {
		part.front->set_visible(many > 0 && !mirrors);
		part.hidden->off = mirrors;
		part.hidden->draw(part.ids.empty() ? part.cut : part.ids, part.cut, get_global_transform());
	}
}

// Whether what hides from the camera may be left out: a mirror, or another camera, might see it.
void CommandDetail::watch() {
	static std::map<uint64_t, std::pair<uint64_t, bool>> known; // by view: when it was looked into, and what was found
	Viewport *view = get_viewport();
	auto &[when, others] = known[view->get_instance_id()];
	const uint64_t now = Engine::get_singleton()->get_process_frames();
	if (when == 0 || now >= when + 30) {
		when = now;
		others = !view->find_children("*", "ReflectionProbe", true, false).is_empty();
		const TypedArray<Node> views = get_tree()->get_root()->find_children("*", "SubViewport", true, false);
		for (int i = 0; i < views.size(); i++) {
			Viewport *other = Object::cast_to<Viewport>(views[i]);
			others = others || (other != view && other->get_camera_3d() != nullptr && other->find_world_3d() == view->find_world_3d());
		}
	}
	if (others == mirrors) {
		return;
	}
	mirrors = others;
	for (Part &part : parts) {
		if (part.hidden) {
			if (!part.shade) {
				part.node->set_cast_shadows_setting(mirrors ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY);
			}
			look(part);
		}
	}
}

void CommandDetail::_process(double) {
	Camera3D *camera = is_inside_tree() && is_visible_in_tree() ? get_viewport()->get_camera_3d() : nullptr;
	if (camera == nullptr || parts.empty()) {
		return;
	}
	if (command::can_hide()) {
		watch();
		const Ref<CommandDetailHider> hider = CommandDetailHider::of(camera);
		for (Part &part : parts) {
			if (part.hidden && part.hidden->by != hider->get_instance_id()) {
				part.hidden->by = hider->get_instance_id();
				hider->add(part.hidden);
			}
		}
	}
	const Transform3D from = camera->get_camera_transform(), at = get_global_transform();
	const Projection lens = camera->get_camera_projection();
	const Ref<ViewportTexture> screen = get_viewport()->get_texture();
	const double tall = screen.is_valid() ? screen->get_height() : 1080;
	const Vector4 by(lens.columns[0][0], lens.columns[1][1], lens.columns[2][3], tall);
	bool hungry = false;
	for (Part &part : parts) {
		if (part.surface->pages) {
			part.surface->pages->step(Engine::get_singleton()->get_process_frames());
			hungry = hungry || part.hungry;
		}
	}
	if (from == seen_from && at == seen_at && by == seen_by && !hungry) {
		return;
	}
	seen_from = from, seen_at = at, seen_by = by;
	const Vector3 scales = at.basis.get_scale().abs();
	const float scale = MAX(scales.x, MAX(scales.y, scales.z)), dots = std::abs(lens.columns[1][1]) * tall / 2 * scale;
	const bool flat = lens.columns[2][3] == 0;
	const float near = MAX(camera->get_near(), 1e-3);
	std::vector<Plane> sides;
	const TypedArray<Plane> planes = camera->get_frustum();
	for (int i = 0; i < planes.size(); i++) {
		sides.push_back(planes[i]);
	}
	for (Part &part : parts) {
		Surface &s = *part.surface;
		const auto &groups = s.made.groups;
		// what is nearer than any of it: groups less far off than that, and all after them, are fine enough
		const float nearest = flat ? 1.0f : MAX(at.xform(s.box.get_center()).distance_to(from.origin) - s.reach * scale, near);
		for (int i : s.now) {
			s.coarse[i] = false;
		}
		s.now.clear();
		part.hungry = false;
		for (int i : s.order) {
			const auto &g = groups[i];
			if (g.off < 1e30f) { // else nothing is coarser
				if (g.off * dots <= nearest * SEEN) {
					break;
				}
				const Vector3 middle = at.xform(Vector3(g.middle[0], g.middle[1], g.middle[2]));
				const float radius = g.radius * scale, away = flat ? 1.0f : MAX(middle.distance_to(from.origin) - radius, near);
				if (g.off * dots <= away * SEEN) {
					continue;
				}
				bool in = true;
				for (const Plane &side : sides) {
					in = in && side.distance_to(middle) <= radius;
				}
				if (!in && g.off * dots <= away * UNSEEN) {
					continue;
				}
			}
			if (s.pages) { // only over what is drawn already, and only what is read
				bool whole = true;
				for (int j = s.above_from[i]; j < s.above_from[i + 1]; j++) {
					whole = whole && s.coarse[s.above[j]];
				}
				if (!whole) {
					continue;
				}
				if (s.pages->layer(i) < 0) {
					const float away = flat ? 1.0f : MAX(at.xform(Vector3(g.middle[0], g.middle[1], g.middle[2])).distance_to(from.origin) - g.radius * scale, near);
					s.pages->want(i, g.off * dots / away);
					part.hungry = true;
					continue;
				}
			}
			s.coarse[i] = true;
			s.now.push_back(i);
		}
		if (s.pages) {
			for (int i : s.now) {
				s.pages->hold(i);
			}
			for (int i : part.held) {
				s.pages->let_go(i);
			}
			part.held = s.now;
		}
		part.cut.clear();
		part.ids.clear();
		part.triangles = 0;
		for (int i : s.now) {
			for (int j = s.from[i]; j < s.from[i + 1]; j++) {
				const auto &c = s.made.clusters[j];
				if (c.finer < 0 || !s.coarse[c.finer]) {
					part.cut.push_back(s.pages ? s.pages->layer(i) * s.pages->rows + j - s.from[i] : j);
					if (s.pages) {
						part.ids.push_back(j);
					}
					part.triangles += c.triangles;
				}
			}
		}
		look(part);
	}
}

void CommandDetail::_ready() {
	set_process_priority(1000); // after the camera has moved
}

void CommandDetail::set_mesh(const Ref<Mesh> &to) {
	mesh = to;
	make();
}

void CommandDetail::set_file(const String &to) {
	file = to;
	make();
}

void CommandDetail::set_material(const Ref<Material> &to) {
	material = to;
	make();
}

int64_t CommandDetail::drawn() const {
	int64_t sum = 0;
	for (const Part &part : parts) {
		sum += part.triangles;
	}
	return sum;
}

int64_t CommandDetail::whole() const {
	int64_t sum = 0;
	for (const Part &part : parts) {
		sum += part.surface->triangles;
	}
	return sum;
}

int64_t CommandDetail::all(Node *under) {
	ERR_FAIL_NULL_V(under, 0);
	int64_t many = 0;
	const TypedArray<Node> below = under->get_children();
	for (int i = 0; i < below.size(); i++) {
		many += all(Object::cast_to<Node>(below[i]));
	}
	MeshInstance3D *node = Object::cast_to<MeshInstance3D>(under);
	if (node == nullptr || node->get_mesh().is_null() || node->get_skin().is_valid()) {
		return many;
	}
	int64_t triangles = 0;
	const Ref<Mesh> mesh = node->get_mesh();
	for (int i = 0; i < mesh->get_surface_count(); i++) {
		const Array arrays = mesh->surface_get_arrays(i);
		const int64_t order = PackedInt32Array(arrays[Mesh::ARRAY_INDEX]).size();
		triangles += (order ? order : PackedVector3Array(arrays[Mesh::ARRAY_VERTEX]).size()) / 3;
	}
	if (triangles < 5000) {
		return many;
	}
	CommandDetail *fine = memnew(CommandDetail);
	fine->set_material(node->get_material_override());
	fine->set_mesh(mesh);
	node->set_mesh(Ref<Mesh>());
	node->add_child(fine);
	return many + 1;
}

void CommandDetail::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mesh", "mesh"), &CommandDetail::set_mesh);
	ClassDB::bind_method(D_METHOD("get_mesh"), &CommandDetail::get_mesh);
	ClassDB::bind_method(D_METHOD("set_file", "file"), &CommandDetail::set_file);
	ClassDB::bind_method(D_METHOD("get_file"), &CommandDetail::get_file);
	ClassDB::bind_static_method("CommandDetail", D_METHOD("save", "mesh", "file"), &CommandDetail::save);
	ClassDB::bind_method(D_METHOD("set_material", "material"), &CommandDetail::set_material);
	ClassDB::bind_method(D_METHOD("get_material"), &CommandDetail::get_material);
	ClassDB::bind_method(D_METHOD("drawn"), &CommandDetail::drawn);
	ClassDB::bind_method(D_METHOD("whole"), &CommandDetail::whole);
	ClassDB::bind_static_method("CommandDetail", D_METHOD("all", "under"), &CommandDetail::all);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_mesh", "get_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "file", PROPERTY_HINT_FILE, "*.detail"), "set_file", "get_file");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_material", "get_material");
}
