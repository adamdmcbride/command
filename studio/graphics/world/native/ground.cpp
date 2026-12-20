#include "ground.h"

#include "fog.h"

#include "../../../binding/command_surface.h"

#include "grass.gen.h"
#include "fogged.gen.h"
#include "ground.gen.h"
#include "kinds.gen.h"
#include "land.gen.h"
#include "sight.gen.h"
#include "sunlit.gen.h"
#include "water.gen.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>
#include <godot_cpp/classes/time.hpp>

using namespace command;

static Ref<Shader> ground_code, grass_code;
static Ref<Shader> water_codes[6]; // still, rolling or flowing; seen from above or from under it
static Ref<ImageTexture> grain;
static Ref<ArrayMesh> patch, coarse_water;
static uint64_t detail_view = 0;
static adaptive::GroundDetail requested_detail;
static Ref<ArrayMesh> tiles[grass_tiles::count];
static Ref<Texture2D> made_maps[5], made_bumps[5]; // the textures of a land's kinds

// Grass: a tile is TILE metres, with ALONG blades each way. The farther off, the fewer are left: these shares of them.
static constexpr float TILE = 4.0f;
static constexpr int ALONG = grass_tiles::along;
static constexpr float FULL = 8.0f; // metres: as far as all are there

// Waves are the physics' (src/physics/water.rs): the way each goes (degrees), its length and height in metres, and how sharp.
extern "C" {
const float (*cp_waves())[4];
float cp_wave(float x, float z, double time, float high, float metre, float much);
}
static constexpr int WAVES = 6;
static constexpr float HIGHEST = 1.95f; // all of them together
std::vector<CommandGround *> CommandGround::all;
static double sea_time = 0.0;
static ObjectID sea_by;

static std::string with_land(const char *text) {
	std::string s(text);
	for (auto [mark, part] : { std::pair<const char *, const char *>{ "//LAND", land_shader }, { "//KINDS", kinds_shader } }) {
		if (size_t at = s.find(mark); at != std::string::npos) {
			s.replace(at, std::strlen(mark), part);
		}
	}
	if (size_t at = s.find("//FOG"); at != std::string::npos) { // a weak GPU's fog of war is worked out here (fogged.gdshaderinc)
		s.replace(at, 5, lite_wanted() ? std::string(sight_shader) + fogged_shader + sunlit_shader : std::string());
	}
	return s;
}

static DirectionalLight3D *find_sun(Node *in) {
	if (DirectionalLight3D *light = Object::cast_to<DirectionalLight3D>(in)) {
		if (light->is_visible_in_tree() && light->get_param(Light3D::PARAM_ENERGY) > 0.01f) {
			return light;
		}
	}
	for (int i = 0; i < in->get_child_count(); i++) {
		if (DirectionalLight3D *light = find_sun(in->get_child(i))) {
			return light;
		}
	}
	return nullptr;
}

// A weak GPU's world shaders light themselves from three global uniforms (sunlit.gdshaderinc): the scene's first sun, and its ambient light. A quarter of a second old at most.
static void tell_sun(Node *from) {
	static uint64_t last = 0;
	static ObjectID sun_id;
	const uint64_t now = Time::get_singleton()->get_ticks_msec();
	if (last != 0 && now - last < 250) {
		return;
	}
	last = now;
	DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(UtilityFunctions::instance_from_id(sun_id));
	if (!sun || !sun->is_visible_in_tree() || sun->get_param(Light3D::PARAM_ENERGY) <= 0.01f) {
		SceneTree *tree = from->get_tree();
		sun = tree && tree->get_root() ? find_sun(tree->get_root()) : nullptr;
		sun_id = sun ? ObjectID(sun->get_instance_id()) : ObjectID();
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (sun) {
		const Vector3 to = sun->get_global_transform().basis.get_column(2).normalized();
		const Color c = sun->get_color().srgb_to_linear();
		const float k = sun->get_param(Light3D::PARAM_ENERGY);
		rs->global_shader_parameter_set("command_sun", Vector4(to.x, to.y, to.z, 0.0f));
		rs->global_shader_parameter_set("command_sun_light", Vector4(c.r * k, c.g * k, c.b * k, 0.0f));
	} else {
		rs->global_shader_parameter_set("command_sun_light", Vector4());
	}
	Ref<World3D> world = from->get_viewport() ? from->get_viewport()->find_world_3d() : Ref<World3D>();
	Ref<Environment> environment = world.is_valid() ? world->get_environment() : Ref<Environment>();
	if (environment.is_valid()) {
		const Color horizon = environment->get_fog_light_color().srgb_to_linear(); // the sky's, near enough, for what it lights and what the water mirrors
		Color a = environment->get_ambient_light_color().srgb_to_linear();
		if (environment->get_ambient_source() == Environment::AMBIENT_SOURCE_SKY || environment->get_ambient_source() == Environment::AMBIENT_SOURCE_BG) {
			const float sky = environment->get_ambient_light_sky_contribution();
			a = a.lerp(horizon, sky);
		}
		const float k = environment->get_ambient_light_energy();
		rs->global_shader_parameter_set("command_horizon", Vector4(horizon.r, horizon.g, horizon.b, 0.0f));
		rs->global_shader_parameter_set("command_ambient", Vector4(std::max(a.r * k, 0.05f), std::max(a.g * k, 0.05f), std::max(a.b * k, 0.05f), 0.0f)); // (never black)
	}
}

// Machines with a lesser renderer, or none but the processor's, get less of everything.
bool CommandGround::weak() {
	static const bool is = RenderingServer::get_singleton()->get_current_rendering_method() != String("forward_plus");
	return is;
}

// A tile's blades, the first this share of them: a blade is a strip that narrows to a point.
static Ref<ArrayMesh> make_tile(float share, int joints) {
	std::vector<std::pair<float, int>> order; // which go first as the eye draws off: the same for every tile
	for (int i = 0; i < ALONG * ALONG; i++) {
		order.push_back({ bits(uint32_t(i) * 8191u + 5u), i });
	}
	std::sort(order.begin(), order.end());
	PackedVector3Array v;
	PackedVector2Array uv;
	PackedInt32Array index;
	const int many = int(order.size() * share);
	for (int b = 0; b < many; b++) {
		const float x = order[b].second % ALONG, z = order[b].second / ALONG, rank = float(b) / order.size();
		const int from = v.size();
		for (int j = 0; j < joints; j++) {
			for (float side : { -1.0f, 1.0f }) {
				v.push_back(Vector3(x, float(j) / joints, z));
				uv.push_back(Vector2(side, rank));
			}
			if (j + 1 < joints) {
				const int k = from + j * 2;
				for (int i : { k, k + 1, k + 2, k + 1, k + 3, k + 2 }) {
					index.push_back(i);
				}
			}
		}
		v.push_back(Vector3(x, 1, z));
		uv.push_back(Vector2(0, rank));
		const int k = from + joints * 2 - 2;
		for (int i : { k, k + 1, k + 2 }) {
			index.push_back(i);
		}
	}
	Array a;
	a.resize(Mesh::ARRAY_MAX);
	a[Mesh::ARRAY_VERTEX] = v;
	a[Mesh::ARRAY_TEX_UV] = uv;
	a[Mesh::ARRAY_INDEX] = index;
	Ref<ArrayMesh> m;
	m.instantiate();
	m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, a);
	return m;
}

// Repeating noise with its own slope: red soft, green sharp-ridged, blue and alpha the soft one's slope.
static Ref<ImageTexture> make_grain() {
	const int S = 512;
	std::vector<float> soft(S * S), sharp(S * S);
	share_out(S, 2, [&](int y) {
		for (int x = 0; x < S; x++) {
			float a = 0.0f, b = 0.0f, k = 0.5f;
			for (int o = 0; o < 6; o++) {
				int n = 8 << o;
				float fx = x * float(n) / S, fy = y * float(n) / S;
				int ix = int(fx), iy = int(fy);
				fx -= ix, fy -= iy;
				float ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
				auto v = [&](int cx, int cy, uint32_t s) { return bits(uint32_t(cx % n) * 8191u ^ uint32_t(cy % n) * 131071u ^ (uint32_t(o) + s) * 524287u); };
				auto at = [&](uint32_t s) { return Math::lerp(Math::lerp(v(ix, iy, s), v(ix + 1, iy, s), ux), Math::lerp(v(ix, iy + 1, s), v(ix + 1, iy + 1, s), ux), uy); };
				a += at(1) * k;
				b += (1.0f - std::fabs(at(50) * 2.0f - 1.0f)) * k;
				k *= 0.5f;
			}
			soft[y * S + x] = Math::clamp((a - 0.5f) * 1.8f + 0.5f, 0.0f, 1.0f);
			sharp[y * S + x] = Math::clamp((b - 0.5f) * 1.6f + 0.5f, 0.0f, 1.0f);
		}
	});
	PackedByteArray px;
	px.resize(S * S * 4);
	uint8_t *o = px.ptrw();
	for (int y = 0; y < S; y++) {
		for (int x = 0; x < S; x++, o += 4) {
			float dx = soft[y * S + (x + 1) % S] - soft[y * S + (x + S - 1) % S], dy = soft[(y + 1) % S * S + x] - soft[(y + S - 1) % S * S + x];
			o[0] = uint8_t(soft[y * S + x] * 255);
			o[1] = uint8_t(sharp[y * S + x] * 255);
			o[2] = uint8_t(Math::clamp(dx * 4.0f + 0.5f, 0.0f, 1.0f) * 255);
			o[3] = uint8_t(Math::clamp(dy * 4.0f + 0.5f, 0.0f, 1.0f) * 255);
		}
	}
	Ref<Image> image = Image::create_from_data(S, S, false, Image::FORMAT_RGBA8, px);
	image->generate_mipmaps();
	return ImageTexture::create_from_image(image);
}

Ref<ArrayMesh> CommandGround::make_patch(int n) {
	PackedVector3Array v;
	PackedInt32Array index;
	for (int z = 0; z <= n; z++) {
		for (int x = 0; x <= n; x++) {
			v.push_back(Vector3(x, 0, z));
		}
	}
	for (int z = 0; z < n; z++) {
		for (int x = 0; x < n; x++) {
			int a = z * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
			for (int i : { a, b, d, a, d, c }) { // cut as physics cuts it, so that feet are on what is seen
				index.push_back(i);
			}
		}
	}
	Array a;
	a.resize(Mesh::ARRAY_MAX);
	a[Mesh::ARRAY_VERTEX] = v;
	a[Mesh::ARRAY_INDEX] = index;
	Ref<ArrayMesh> m;
	m.instantiate();
	m->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, a);
	return m;
}

CommandGround::~CommandGround() { all.erase(std::remove(all.begin(), all.end(), this), all.end()); }
CommandGround::CommandGround() {
	all.push_back(this);
	if (ground_code.is_null()) {
		ground_code = shader_of(with_land(ground_shader).c_str());
		grain = make_grain();
		patch = make_patch(N);
	}
	look.instantiate();
	look->set_shader(ground_code);
	look->set_shader_parameter("grain", grain);
	for (Layer &l : layers) {
		l.where = Vector4(0, 90, 1e6, 2e6); // nowhere, unless told
	}
	// grass, bare earth on slopes, rock on steeper ones, pale stone up high
	set_layer(0, Color(0.23, 0.27, 0.12), Color(0.36, 0.35, 0.18), 0.95);
	set_layer(1, Color(0.33, 0.26, 0.18), Color(0.24, 0.19, 0.14), 0.95);
	set_layer(2, Color(0.31, 0.29, 0.27), Color(0.19, 0.18, 0.17), 0.8);
	set_layer(3, Color(0.75, 0.76, 0.78), Color(0.6, 0.62, 0.65), 0.7);
	set_layer_where(0, Vector2(0, 90), Vector2(-1e6, 1e6), 1.0);
	set_layer_where(1, Vector2(17, 90), Vector2(-1e6, 1e6), 6.0);
	set_layer_where(2, Vector2(31, 90), Vector2(-1e6, 1e6), 5.0);
	set_layer_where(3, Vector2(0, 40), Vector2(1e6, 2e6), 6.0);
}

void CommandGround::forget() {
	detail_view = 0;
	requested_detail = {};
	coarse_water.unref();
	ground_code.unref();
	grass_code.unref();
	for (Ref<Shader> &one : water_codes) {
		one.unref();
	}
	for (Ref<ArrayMesh> &t : tiles) {
		t.unref();
	}
	for (int k = 0; k < 5; k++) {
		made_maps[k].unref();
		made_bumps[k].unref();
	}
	grain.unref();
	patch.unref();
}

float CommandGround::sample(float x, float z) const {
	float fx = Math::clamp(x / cell, 0.0f, float(wide - 1)), fz = Math::clamp(z / cell, 0.0f, float(high - 1));
	int ix = std::min(int(fx), wide - 2), iz = std::min(int(fz), high - 2);
	fx -= ix, fz -= iz;
	const float *a = &h[size_t(iz) * wide + ix], *b = a + wide;
	// on the two triangles physics and CommandLand have
	return fz > fx ? a[0] + (b[0] - a[0]) * fz + (b[1] - b[0]) * fx : a[0] + (a[1] - a[0]) * fx + (b[1] - a[1]) * fz;
}

double CommandGround::height_at(const Vector2 &at) const {
	ERR_FAIL_COND_V(h.empty(), 0.0);
	return sample(at.x + middle.x, at.y + middle.y);
}
Vector3 CommandGround::normal_at(const Vector2 &place) const {
	ERR_FAIL_COND_V(h.empty(), Vector3(0, 1, 0));
	const Vector2 at = place + middle;
	return Vector3(sample(at.x - cell, at.y) - sample(at.x + cell, at.y), 2 * cell, sample(at.x, at.y - cell) - sample(at.x, at.y + cell)).normalized();
}

void CommandGround::set_height_image(const Ref<Image> &image, double metres, double low, double top) {
	ERR_FAIL_COND(image.is_null());
	Ref<Image> f = image->duplicate();
	f->convert(Image::FORMAT_RF);
	if (f->has_mipmaps()) {
		f->clear_mipmaps();
	}
	PackedFloat32Array v = f->get_data().to_float32_array();
	for (int i = 0; i < v.size(); i++) {
		v.set(i, low + v[i] * (top - low));
	}
	set_heights(v, f->get_width(), f->get_height(), metres);
}

void CommandGround::use_map_tiles() {
	ClassDBSingleton *db = ClassDBSingleton::get_singleton();
	if (map_tiles.is_valid() || !db->class_exists("CommandTiles3D") ||
			db->class_get_method_argument_count("CommandTiles3D", "set_flat_heights") < 5) {
		return;
	}
	Object *object = db->instantiate("CommandTiles3D");
	Node3D *tiles = Object::cast_to<Node3D>(object);
	ERR_FAIL_NULL(tiles);
	tiles->set_name("GroundTiles3D");
	tiles->set("maximum_screen_space_error", 2.0);
	tiles->set("maximum_cached_mb", 256);
	tiles->set("cast_shadows", casts);
	Dictionary materials;
	materials["flat_ground"] = look;
	tiles->set("materials", materials);
	add_child(tiles, false, INTERNAL_MODE_BACK);
	map_tiles = ObjectID(tiles->get_instance_id());
}

void CommandGround::set_heights(const PackedFloat32Array &heights, int w, int d, double metres) {
	ERR_FAIL_COND_MSG(w < 2 || d < 2 || heights.size() != int64_t(w) * d || metres <= 0.0, "heights must hold wide * high numbers");
	if (middle != Vector2()) { // it was a land's
		set_position(get_position() + Vector3(middle.x, 0, middle.y));
		middle = Vector2();
	}
	wide = w, high = d, cell = metres;
	h.assign(heights.ptr(), heights.ptr() + heights.size());
	if (Object *tiles = ObjectDB::get_instance(map_tiles)) {
		tiles->call("close");
		tiles->call("set_flat_heights", w, d, heights, metres, true);
		open_tiles = true;
	}
	rebuild();
}

void CommandGround::rebuild() {
	// each patch's lowest and highest, then each four's
	spans.clear();
	across.clear();
	root = 1;
	levels = 1;
	while (root * N < std::max(wide, high) - 1) {
		root *= 2;
		levels++;
	}
	spans.resize(levels);
	low_all = 1e9f, high_all = -1e9f;
	for (int l = 0, n = root; l < levels; l++, n /= 2) {
		across.push_back(n);
		spans[l].assign(size_t(n) * n, Span{ 1e9f, -1e9f });
	}
	share_out(root, 4, [&](int pz) {
		for (int px = 0; px < root; px++) {
			Span &s = spans[0][size_t(pz) * root + px];
			for (int z = pz * N; z <= std::min(pz * N + N, high - 1); z++) {
				for (int x = px * N; x <= std::min(px * N + N, wide - 1); x++) {
					float v = h[size_t(z) * wide + x];
					s.low = std::min(s.low, v);
					s.high = std::max(s.high, v);
				}
			}
		}
	});
	for (int l = 1; l < levels; l++) {
		for (int z = 0; z < across[l - 1]; z++) {
			for (int x = 0; x < across[l - 1]; x++) {
				Span &s = spans[l][size_t(z / 2) * across[l] + x / 2];
				const Span &c = spans[l - 1][size_t(z) * across[l - 1] + x];
				s.low = std::min(s.low, c.low);
				s.high = std::max(s.high, c.high);
			}
		}
	}
	low_all = spans.back()[0].low, high_all = spans.back()[0].high;

	PackedByteArray raw;
	raw.resize(int64_t(wide) * high * 4);
	std::memcpy(raw.ptrw(), h.data(), raw.size());
	height_map = ImageTexture::create_from_image(Image::create_from_data(wide, high, false, Image::FORMAT_RF, raw));
	PackedByteArray n;
	n.resize(int64_t(wide) * high * 2);
	uint8_t *out = n.ptrw();
	share_out(high, 16, [&](int z) {
		for (int x = 0; x < wide; x++) {
			auto v = [&](int cx, int cz) { return h[size_t(Math::clamp(cz, 0, high - 1)) * wide + Math::clamp(cx, 0, wide - 1)]; };
			Vector3 f = Vector3(v(x - 1, z) - v(x + 1, z), 2 * cell, v(x, z - 1) - v(x, z + 1)).normalized();
			uint8_t *o = out + (size_t(z) * wide + x) * 2;
			o[0] = uint8_t(std::lround((f.x * 0.5f + 0.5f) * 255));
			o[1] = uint8_t(std::lround((f.z * 0.5f + 0.5f) * 255));
		}
	});
	Ref<Image> ni = Image::create_from_data(wide, high, false, Image::FORMAT_RG8, n);
	ni->generate_mipmaps();
	normal_map = ImageTexture::create_from_image(ni);
	both("heights", height_map);
	both("normals", normal_map);
	both("land", Vector4(wide, high, cell, 0));
	if (water_look.is_valid()) {
		water_look->set_shader_parameter("heights", height_map);
		water_look->set_shader_parameter("land", Vector4(wide, high, cell, 0));
	}
	dirty = true;
}

void CommandGround::choose(int level, int x, int z, const Vector3 &eye) {
	const Span &s = spans[level][size_t(z) * across[level] + x];
	if (s.low > s.high) { // off the land
		return;
	}
	float size = cell * N * (1 << level);
	Vector3 low(x * size, s.low, z * size), top((x + 1) * size, s.high, (z + 1) * size);
	if (level > 0) {
		// a patch is split while any of it is nearer than its quarters reach
		float range = 3.0f * reach * size * 0.5f;
		Vector3 near = eye.clamp(low, top);
		if (near.distance_to(eye) < range) {
			for (int c = 0; c < 4; c++) {
				choose(level - 1, x * 2 + (c & 1), z * 2 + (c >> 1), eye);
			}
			return;
		}
	}
	picks.push_back({ x * size, z * size, size, level });
}

void CommandGround::choose_for(const Vector3 &eye) {
	ERR_FAIL_COND(h.empty());
	picks.clear();
	choose(levels - 1, 0, 0, eye);
}

PackedFloat32Array CommandGround::get_patches() const {
	PackedFloat32Array a;
	for (const Pick &p : picks) {
		a.push_back(p.x);
		a.push_back(p.z);
		a.push_back(p.size);
	}
	return a;
}

void CommandGround::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		open_tiles = map_tiles.is_valid() && !h.empty();
		set_process_internal(true);
		set_process_priority(1000);
	}
	if (what == NOTIFICATION_INTERNAL_PROCESS) {
		refresh();
	}
}

void CommandGround::set_graph_detail(uint64_t view, adaptive::GroundDetail detail, bool reconcile) {
	if (!reconcile && detail_view == view && requested_detail == detail) return;
	const uint64_t old = detail_view;
	detail_view = view;
	requested_detail = detail;
	// Paused scenes still draw. Rebuild just the affected batches at the
	// last camera, without ticking the simulation, waves or material clocks.
	for (auto *one : all) {
		if (!one->last.valid || !one->is_inside_tree() || one->h.empty()) continue;
		const uint64_t id = one->get_viewport()->get_instance_id();
		if (id != old && id != view) continue;
		const auto next = id == view ? detail : adaptive::GroundDetail{};
		if (one->drawn.applied != next) one->draw_cover(one->last, next);
	}
}

adaptive::GroundWork CommandGround::work(Viewport *view) {
	adaptive::GroundWork result;
	for (auto *one : all) {
		if (one->is_inside_tree() && one->get_viewport() == view && one->is_visible_in_tree()) {
			result.include(one->drawn);
		}
	}
	return result;
}

void CommandGround::refresh() {
	if (h.empty() || !is_visible_in_tree()) {
		return;
	}
	Eye e = Eye::of(this);
	if (!e.valid) {
		return;
	}
	// Maps may be populated before they enter the scene. Cesium needs the actual world and camera.
	Object *tiles = ObjectDB::get_instance(map_tiles);
	if (!tiles && showing_tiles) {
		showing_tiles = false;
		look->set_shader_parameter("tiled", false);
		dirty = true;
	}
	if (tiles && (open_tiles || tile_frame != get_global_transform())) {
		if (open_tiles) {
			open_tiles = false;
			showing_tiles = false;
			dirty = true;
			look->set_shader_parameter("tiled", false);
			const String error = tiles->call("open");
			if (!error.is_empty()) {
				ERR_PRINT(String("CommandTiles3D: ") + error);
				map_tiles = ObjectID();
				tiles = nullptr;
			}
		}
		tile_frame = get_global_transform();
		look->set_shader_parameter("world_to_ground", tile_frame.affine_inverse());
	}
	// Keep drawing the height grid until Cesium has a mesh, even with a stationary camera.
	if (tiles && !showing_tiles) {
		// Select now and skip the connector's later update this frame. Otherwise the first
		// visible tiles can reach the renderer with the patch vertex layout for one frame.
		tiles->call("update_now");
		const Dictionary stats = tiles->call("get_stats");
		if (int(stats.get("shown", 0)) > 0) {
			showing_tiles = true;
			restore_mapped_materials();
			look->set_shader_parameter("tiled", true);
			dirty = true;
		}
	}
	if (painting && painting->step(e, Vector2((wide - 1) * cell, (high - 1) * cell), low_all, high_all)) {
		tell_picture();
	}
	if (layers_new) {
		send_layers();
	}
	if (textures_new) {
		textures_new = !send_textures();
	}
	if (wet && rolling > 0.0f) {
		// where in its round each wave is: worked out here, as a graphics card's clock is too coarse
		const double t = wave_clock();
		PackedVector2Array too;
		for (int i = 0; i < WAVES; i++) {
			const float *w = cp_waves()[i];
			const double k = godot::Math::TAU / w[1];
			too.push_back(Vector2(w[3] / (k * w[2] * WAVES), std::fmod(std::sqrt(4.5 * k) * t, godot::Math::TAU)));
		}
		water_look->set_shader_parameter("waves_too", too);
	}
	if (lite_wanted()) {
		tell_sun(this);
	}
	if (CommandFog *fog = CommandFog::lite_fog) { // (a weak GPU) what the fog says goes into the materials that show it
		const int have = (look.is_valid() ? 1 : 0) | (grass_look.is_valid() ? 2 : 0) | (water_look.is_valid() ? 4 : 0);
		if (fog_gen != CommandFog::lite_gen || fog_have != have) {
			fog_gen = CommandFog::lite_gen, fog_have = have;
			for (const Ref<ShaderMaterial> &m : { look, grass_look, water_look }) {
				if (m.is_valid()) {
					fog->tell_lite(m.ptr());
				}
			}
		}
	}
	adaptive::GroundDetail detail;
	if (detail_view && get_viewport()->get_instance_id() == detail_view) detail = requested_detail;
	if (!dirty && !(e != last) && drawn.applied == detail) {
		return;
	}
	uint64_t began = Time::get_singleton()->get_ticks_usec();
	last = e;
	dirty = false;
	picks.clear();
	if (!showing_tiles) {
		choose(levels - 1, 0, 0, e.at);
	}
	look->set_shader_parameter("eye", e.at);
	const size_t some = 4, all = (picks.size() + some - 1) / some;
	while (draws.size() < all) {
		draws.emplace_back();
		draws.back().make(this, patch, true, true, look);
		draws.back().node->set_cast_shadows_setting(casts ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	for (size_t i = 0; i < draws.size(); i++) {
		const size_t from = std::min(i * some, picks.size()), to = std::min(from + some, picks.size());
		AABB around;
		for (size_t k = from; k < to; k++) {
			const Pick &p = picks[k];
			const Span &s = spans[p.level][size_t(std::lround(p.z / p.size)) * across[p.level] + std::lround(p.x / p.size)];
			const AABB one(Vector3(p.x, s.low, p.z), Vector3(p.size, s.high - s.low, p.size));
			around = k == from ? one : around.merge(one);
		}
		draw_picks(draws[i], from, to, around);
	}
	draw_cover(e, detail);
	cost_us = double(Time::get_singleton()->get_ticks_usec() - began);
}

void CommandGround::draw_cover(const Eye &e, adaptive::GroundDetail detail) {
	drawn = { detail };
	if (wet) {
		std::vector<Pick> ground;
		ground.swap(picks);
		const float most = std::max(sheet.size.x, sheet.size.y);
		float root = most; // one patch is enough for still water
		const float finest = rolling > 0.0f ? N * (weak() ? 2.0f : 1.0f) * metre : most;
		if (rolling > 0.0f) {
			for (root = finest; root < most;) {
				root *= 2.0f;
			}
		}
		choose_water(sheet.position, root, finest, e);
		water_look->set_shader_parameter("eye", e.at);
		// Keep every selected patch and its waves. Halve the subdivisions
		// on both axes together so shared edges still meet at the same LOD.
		const bool coarse = rolling > 0 && detail.coarse_water;
		const int squares = coarse ? N / 2 : N;
		if (coarse && coarse_water.is_null()) coarse_water = make_patch(squares);
		const auto &mesh = coarse ? coarse_water : patch;
		if (water.many->get_mesh() != mesh) water.many->set_mesh(mesh);
		draw_picks(water, 0, picks.size(), AABB(Vector3(sheet.position.x, water_level - rolling, sheet.position.y), Vector3(sheet.size.x, rolling * 2 + 0.01f, sheet.size.y)), squares);
		if (rolling > 0) drawn.wave_vertices = int64_t(picks.size()) * (squares + 1) * (squares + 1);
		picks.swap(ground);
	}
	if (grass_high > 0.0f) {
		grow(e);
		// A shorter reach can intentionally cull every tile. Keep the
		// receipt until the feature is removed or full detail returns.
		drawn.culled_grass = detail.grass && !drawn.grass_vertices;
	}
}

void CommandGround::draw_picks(Batch &batch, size_t from, size_t to, const AABB &around, int squares) {
	batch.begin();
	for (size_t i = from; i < to; i++) {
		const Pick &p = picks[i];
		float *f = batch.next();
		Batch::place(f, Transform3D());
		float range = 3.0f * reach * p.size;
		f[12] = p.size / squares, f[13] = f[14] = f[15] = 0; // the shader works from these, not from the transform
		f[16] = range * 0.7f, f[17] = range * 0.98f, f[18] = p.x, f[19] = p.z;
	}
	batch.end(around);
}

void CommandGround::both(const StringName &name, const Variant &value) {
	look->set_shader_parameter(name, value);
	if (grass_look.is_valid()) {
		grass_look->set_shader_parameter(name, value);
	}
}

void CommandGround::send_layers() {
	layers_new = false;
	PackedColorArray colour, second;
	PackedVector4Array where, feel;
	for (const Layer &l : layers) {
		colour.push_back(l.colour);
		second.push_back(l.second);
		where.push_back(l.where);
		feel.push_back(l.feel);
	}
	both("layer_colour", colour);
	both("layer_second", second);
	both("layer_where", where);
	both("layer_feel", feel);
}

// A procedural showcase may be edited after setup. Restore map support
// before assigning textures, leaving any user-supplied shader alone.
void CommandGround::restore_mapped_materials() {
	auto restore = [](const Ref<ShaderMaterial> &material, const Ref<Shader> &source) {
		if (material.is_null()) return;
		const Ref<Shader> shader = material->get_shader();
		if (shader.is_valid() && shader != source && shader->has_meta("_flight_procedural"))
			material->set_shader(source);
	};
	restore(look, ground_code);
	restore(grass_look, grass_code);
}

// Puts the kinds' textures in two arrays. Those of different sizes or sorts are made alike. False if one is still being made.
bool CommandGround::send_textures() {
	restore_mapped_materials();
	TypedArray<Image> sets[2];
	PackedVector3Array page;
	for (const Layer &l : layers) {
		Vector3 at(-1, -1, l.turns);
		for (int i = 0; i < 2; i++) {
			const Ref<Texture2D> &t = i ? l.bumps : l.map;
			if ((l.images[i].is_valid() || t.is_valid()) && l.feel.z > 0) {
				Ref<Image> image = l.images[i].is_valid() ? l.images[i] : t->get_image();
				if (image.is_null() || image->is_empty()) {
					return false;
				}
				at[i] = sets[i].size();
				sets[i].push_back(image);
			}
		}
		page.push_back(at);
	}
	for (int i = 0; i < 2; i++) {
		TypedArray<Image> &set = sets[i];
		if (set.is_empty()) {
			continue;
		}
		bool alike = true;
		int w = 0, d = 0;
		const Ref<Image> first = set[0];
		for (int k = 0; k < set.size(); k++) {
			const Ref<Image> image = set[k];
			w = std::max(w, image->get_width()), d = std::max(d, image->get_height());
			alike = alike && image->get_size() == first->get_size() && image->get_format() == first->get_format() && image->has_mipmaps() && first->has_mipmaps();
		}
		for (int k = 0; k < set.size() && !alike; k++) {
			Ref<Image> image = Ref<Image>(set[k])->duplicate();
			if (image->is_compressed()) {
				image->decompress();
			}
			image->clear_mipmaps();
			image->convert(Image::FORMAT_RGBA8);
			image->resize(std::min(w, 2048), std::min(d, 2048), Image::INTERPOLATE_CUBIC);
			image->generate_mipmaps(i == 1);
			set[k] = image;
		}
		Ref<Texture2DArray> array;
		array.instantiate();
		array->create_from_images(set);
		if (i) {
			look->set_shader_parameter("layer_bumps", array);
		} else {
			both("layer_maps", array);
		}
	}
	both("layer_page", page);
	return true;
}

void CommandGround::set_land(const Ref<RefCounted> &land) {
	ERR_FAIL_COND_MSG(land.is_null() || !land->has_method("mask"), "set_land takes a CommandLand");
	const PackedFloat32Array heights = land->call("heights");
	const int w = land->call("get_wide");
	const double metres = land->call("get_cell");
	const int d = heights.size() / std::max(1, w);
	set_heights(heights, w, d, metres);
	middle = Vector2(w - 1, d - 1) * cell * 0.5f;
	set_position(get_position() - Vector3(middle.x, 0, middle.y));
	set_mask(ImageTexture::create_from_image(Ref<Image>(land->call("mask"))));
	both("from_land", true);

	// an island's edges are under the sea
	int under = 0, edge = 0;
	for (int i = 0; i < w * d; i++) {
		const int x = i % w, z = i / w;
		if (x == 0 || z == 0 || x == w - 1 || z == d - 1) {
			edge++;
			under += heights[i] < -0.05f * metre;
		}
	}
	const bool island = under > edge * 9 / 10;

	// grass, rock, sand, earth, snow, as CommandLand has them; and what is steep is rock, and a beach sand, by themselves
	static const struct {
		const char *surface;
		Color colour, second;
		float rough, size;
	} KIND[KINDS] = {
		{ "grass", Color(0.28, 0.43, 0.1), Color(0.43, 0.48, 0.14), 0.95f, 2.2f },
		{ "stone", Color(0.36, 0.34, 0.31), Color(0.25, 0.235, 0.22), 0.85f, 3.0f },
		{ "sand", Color(0.72, 0.6, 0.41), Color(0.62, 0.5, 0.34), 0.95f, 2.5f },
		{ "dirt", Color(0.34, 0.27, 0.185), Color(0.26, 0.2, 0.135), 0.95f, 2.5f },
		{ "snow", Color(0.86, 0.89, 0.94), Color(0.78, 0.83, 0.9), 0.75f, 3.0f },
	};
	for (int k = 0; k < KINDS; k++) {
		if (made_maps[k].is_null()) {
			const Ref<ORMMaterial3D> m = CommandSurface::made(KIND[k].surface, Color(0, 0, 0, 0), 0.0, 1, 512);
			made_maps[k] = m->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
			made_bumps[k] = m->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
		}
		set_layer(k, KIND[k].colour, KIND[k].second, KIND[k].rough);
		set_layer_textures(k, made_maps[k], made_bumps[k], KIND[k].size);
		layers[k].feel.w = 1.0f;
		layers[k].turns = k == 2 ? 0.08f : 1.0f; // sand has ripples, all one way
		set_layer_where(k, Vector2(0, 90), Vector2(1e6, 2e6), 1.0);
	}
	set_layer_where(0, Vector2(0, 90), Vector2(-1e6, 1e6), 1.0);
	set_layer_where(1, Vector2(40, 90), Vector2(-1e6, 1e6), 5.0);
	if (island) {
		set_layer_where(2, Vector2(0, 90), Vector2(-1e6, 0.9 * metre), 0.5);
		set_water_colours(Color(0.1, 0.58, 0.58), Color(0.015, 0.17, 0.33), Color(0.85, 0.9, 0.9));
		set_water(0.0, 7.0, 4.0, std::max(3000.0 * metre, 4.0 * w * cell));
	} else {
		clear_water();
	}
	set_grass(0.35);
}

void CommandGround::set_grass(double height) {
	grass_high = std::max(0.0, height);
	if (grass_high == 0) {
		drawn.grass_vertices = 0;
		drawn.culled_grass = false;
	}
	for (Batch &b : blades) {
		if (b.node && grass_high <= 0.0f) {
			b.node->set_visible(false);
		}
	}
	if (grass_high > 0.0f && grass_look.is_null()) {
		if (grass_code.is_null()) {
			grass_code = shader_of(with_land(grass_shader).c_str());
			for (int i = 0; i < THINS; i++) {
				const auto &level = grass_tiles::levels[i];
				tiles[i] = make_tile(level.share, level.joints);
			}
		}
		grass_look.instantiate();
		grass_look->set_shader(grass_code);
		for (const char *n : { "grain", "heights", "normals", "land", "mask", "masked", "from_land", "layer_maps", "layer_page", "pictured", "picture_pages", "picture_table", "picture_fit" }) {
			const Variant v = look->get_shader_parameter(n);
			if (v.get_type() != Variant::NIL) {
				grass_look->set_shader_parameter(n, v);
			}
		}
		for (int i = 0; i < THINS; i++) {
			blades[i].make(this, tiles[i], true, true, grass_look);
			blades[i].node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		}
		layers_new = true;
	}
	dirty = true;
}

void CommandGround::part_grass(const PackedVector3Array &places, double radius) {
	if (grass_look.is_null()) {
		return;
	}
	PackedVector4Array at;
	for (int i = 0; i < std::min(8, int(places.size())); i++) {
		const Vector3 p = get_global_transform().affine_inverse().xform(places[i]);
		at.push_back(Vector4(p.x, p.y, p.z, std::max(0.01, radius)));
	}
	const int many = at.size();
	at.resize(8);
	grass_look->set_shader_parameter("walkers", at);
	grass_look->set_shader_parameter("walking", many);
}

// The tiles of grass round the eye.
void CommandGround::grow(const Eye &e) {
	// The GPU already fades and widens individual blades by distance.
	// Use the same distances for tile selection so the depth and color
	// passes both skip the expensive vertices of blades that faded out.
	const int level = drawn.applied.grass;
	const float reach_limit = level == 2 ? 36.0f : level == 1 ? 60.0f : 90.0f;
	const float far = std::min(weak() ? 40.0f : 90.0f, reach_limit) * metre;
	const float size = TILE * metre, full = FULL * metre / (1 << level);
	for (Batch &b : blades) {
		b.begin();
	}
	const int x0 = std::max(0.0f, std::floor((e.at.x - far) / size)), x1 = std::min((wide - 1) * cell, e.at.x + far) / size;
	const int z0 = std::max(0.0f, std::floor((e.at.z - far) / size)), z1 = std::min((high - 1) * cell, e.at.z + far) / size;
	const float tip = grass_high * metre * 1.5f, floor = wet ? water_level : -1e9f;
	for (int z = z0; z <= z1; z++) {
		for (int x = x0; x <= x1; x++) {
			const Span &s = spans[0][size_t(std::min(int((z + 0.5f) * size / (cell * N)), root - 1)) * root + std::min(int((x + 0.5f) * size / (cell * N)), root - 1)];
			const Vector3 low(x * size - tip, s.low, z * size - tip), top((x + 1) * size + tip, s.high + tip, (z + 1) * size + tip);
			if (s.high < floor || !e.sees(low, top)) {
				continue;
			}
			const float away = e.at.clamp(low, top).distance_to(e.at);
			if (away > far) {
				continue;
			}
			// A river can fill a grass tile while the 32-cell terrain patch
			// straddles both banks. height() interpolates triangles, so no
			// root can rise above the highest sample covering the tile.
			// Leave grazing tiles and other grid spacings to the shader.
			if (wet && cell == metre && s.low < floor) {
				const int side = int(TILE);
				const int end_x = std::min((x + 1) * side, wide - 1);
				const int end_z = std::min((z + 1) * side, high - 1);
				bool submerged = true;
				for (int row = z * side; row <= end_z && submerged; ++row) {
					const float *line = h.data() + size_t(row) * wide;
					for (int col = x * side; col <= end_x; ++col) {
						if (line[col] >= floor) {
							submerged = false;
							break;
						}
					}
				}
				if (submerged) {
					continue;
				}
			}
			const float keep = std::pow(full / std::max(away, full), 1.6f);
			Batch &b = blades[grass_tiles::select(keep)];
			float *f = b.next();
			Batch::place(f, Transform3D());
			f[12] = f[13] = f[14] = f[15] = 1;
			f[16] = x * size, f[17] = z * size, f[18] = f[19] = 0;
		}
	}
	for (int i = 0; i < THINS; ++i) {
		Batch &b = blades[i];
		b.end(AABB(Vector3(0, low_all, 0), Vector3((wide - 1) * cell, high_all - low_all + tip, (high - 1) * cell)));
		if (b.count) drawn.grass_vertices += int64_t(b.count) * tiles[i]->surface_get_array_len(0);
	}
	look->set_shader_parameter("grass_reach", far);
	grass_look->set_shader_parameter("eye", e.at);
	grass_look->set_shader_parameter("reach", far);
	grass_look->set_shader_parameter("full", full);
	grass_look->set_shader_parameter("tall", grass_high * metre);
	grass_look->set_shader_parameter("spacing", size / ALONG);
	grass_look->set_shader_parameter("pixel", 1.0f / e.pixels);
	grass_look->set_shader_parameter("above", floor + 0.4f * metre);
}

void CommandGround::set_layer(int l, const Color &colour, const Color &second, double roughness) {
	ERR_FAIL_INDEX(l, KINDS);
	layers[l].colour = colour, layers[l].second = second, layers[l].feel.x = roughness;
	layers_new = true;
}
void CommandGround::set_layer_where(int l, const Vector2 &slope, const Vector2 &height, double soft) {
	ERR_FAIL_INDEX(l, KINDS);
	layers[l].where = Vector4(slope.x, slope.y, height.x, height.y);
	layers[l].feel.y = std::max(0.01, soft);
	layers_new = true;
}
void CommandGround::set_layer_textures(int l, const Ref<Texture2D> &colour, const Ref<Texture2D> &normal, double metres) {
	ERR_FAIL_INDEX(l, KINDS);
	layers[l].images[0].unref();
	layers[l].images[1].unref();
	layers[l].map = colour, layers[l].bumps = normal;
	layers[l].feel.z = colour.is_valid() ? std::max(0.01, metres) : 0.0;
	layers[l].feel.w = 0;
	layers[l].turns = 1;
	layers_new = textures_new = true;
}
void CommandGround::set_layer_images(int l, const Ref<Image> &colour, const Ref<Image> &normal, double metres) {
	ERR_FAIL_INDEX(l, KINDS);
	set_layer_textures(l, {}, {}, metres);
	layers[l].images[0] = colour;
	layers[l].images[1] = normal;
	layers[l].feel.z = colour.is_valid() ? std::max(0.01, metres) : 0.0;
}
void CommandGround::set_mask(const Ref<Texture2D> &mask) {
	restore_mapped_materials();
	both("mask", mask);
	both("masked", mask.is_valid());
	both("from_land", false);
}
void CommandGround::set_flat(const Color &colour) { look->set_shader_parameter("flat_colour", colour); }
void CommandGround::set_glow(const Ref<Texture2D> &where, double strength) {
	restore_mapped_materials();
	look->set_shader_parameter("glow", where);
	look->set_shader_parameter("glow_strength", where.is_valid() ? strength : 0.0);
}
void CommandGround::set_normal_map(const Ref<Texture2D> &map, double depth) {
	restore_mapped_materials();
	look->set_shader_parameter("land_normal", map);
	look->set_shader_parameter("land_normal_depth", map.is_valid() ? depth : 0.0);
}
void CommandGround::set_detail(double v) {
	reach = std::max(0.75, v); // less and a patch's neighbours could be two sizes apart
	dirty = true;
}
void CommandGround::set_live_shadows(bool on) {
	casts = on;
	if (Object *tiles = ObjectDB::get_instance(map_tiles)) {
		tiles->set("cast_shadows", on);
	}
	for (Batch &b : draws) {
		b.node->set_cast_shadows_setting(on ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	dirty = true;
}

void CommandGround::bake_shadow(const Vector3 &sun, double soft) {
	ERR_FAIL_COND(h.empty());
	Vector3 to = -sun.normalized();
	ERR_FAIL_COND_MSG(to.y <= 0.0, "the sun must shine downwards");
	restore_mapped_materials();
	float run = std::sqrt(to.x * to.x + to.z * to.z);
	float rise = run > 1e-4f ? to.y / run : 1e6f; // metres up for each along
	Vector2 way = run > 1e-4f ? Vector2(to.x, to.z) / run : Vector2(1, 0);
	// a texel for two or more heights: at most 1024 across
	int step = std::max(1, (std::max(wide, high) + 1023) / 1024);
	int w = (wide + step - 1) / step, d = (high + step - 1) / step;
	PackedByteArray px;
	px.resize(int64_t(w) * d * 2);
	uint8_t *out = px.ptrw();
	float wide_sun = std::tan(Math::deg_to_rad(std::max(0.1f, float(soft)))), most = high_all;
	share_out(d, 1, [&](int z) {
		for (int x = 0; x < w; x++) {
			float px0 = x * step * cell, pz0 = z * step * cell, y0 = sample(px0, pz0) + cell * 0.15f;
			float clear = 1.0f;
			for (float s = cell; ; s *= 1.06f, s += cell * 0.4f) {
				float y = y0 + rise * s, qx = px0 + way.x * s, qz = pz0 + way.y * s;
				if (y > most || qx < 0 || qz < 0 || qx > (wide - 1) * cell || qz > (high - 1) * cell) {
					break;
				}
				clear = std::min(clear, 0.5f + (y - sample(qx, qz)) / (s * wide_sun * 2.0f));
				if (clear <= 0.0f) {
					break;
				}
			}
			float shade = 0.0f;
			for (int k = 0; k < 8; k++) { // how much of the sky is open, eight ways round
				float c = std::cos(k * float(godot::Math::TAU) / 8), n = std::sin(k * float(godot::Math::TAU) / 8), steep = 0.0f;
				for (float s = cell * 2; s < cell * 70; s *= 1.7f) {
					steep = std::max(steep, (sample(px0 + c * s, pz0 + n * s) - y0) / s);
				}
				shade += 1.0f - steep / std::sqrt(1 + steep * steep);
			}
			uint8_t *o = out + (size_t(z) * w + x) * 2;
			o[0] = uint8_t(Math::clamp(clear, 0.0f, 1.0f) * 255);
			o[1] = uint8_t(Math::clamp(shade / 8, 0.0f, 1.0f) * 255);
		}
	});
	Ref<Image> image = Image::create_from_data(w, d, false, Image::FORMAT_RG8, px);
	image->generate_mipmaps();
	look->set_shader_parameter("baked", ImageTexture::create_from_image(image));
	look->set_shader_parameter("baked_on", true);
}
void CommandGround::clear_shadow() {
	look->set_shader_parameter("baked_on", false);
}

void CommandGround::tell_picture() {
	restore_mapped_materials();
	painting->tell(look.ptr());
	if (grass_look.is_valid()) {
		painting->tell(grass_look.ptr());
	}
}
bool CommandGround::set_picture(const Ref<Image> &picture, double detail) {
	clear_picture();
	painting.reset(new Picture);
	painting->set_pages(picture_pages);
	if (!painting->open(picture)) {
		painting.reset();
		return false;
	}
	tell_picture();
	set_picture_detail(detail);
	return true;
}
bool CommandGround::set_picture_folder(const String &folder, double detail) {
	clear_picture();
	painting.reset(new Picture);
	painting->set_pages(picture_pages);
	if (!painting->open(folder)) {
		painting.reset();
		return false;
	}
	tell_picture();
	set_picture_detail(detail);
	return true;
}
void CommandGround::set_picture_rock(double how_much) { look->set_shader_parameter("picture_rock", Math::clamp(how_much, 0.0, 1.0)); }
void CommandGround::set_picture_detail(double detail) { look->set_shader_parameter("picture_detail", Math::clamp(detail, 0.0, 1.0)); }
void CommandGround::set_picture_pages(int tiles) {
	picture_pages = tiles;
	if (painting) {
		painting->set_pages(tiles);
		tell_picture();
	}
}
void CommandGround::clear_picture() {
	painting.reset();
	both("pictured", false);
	both("picture_pages", Variant());
	both("picture_table", Variant());
}
static bool eye_under = false;
static Ref<Shader> water_code(int kind) {
	static const char *const ways[3] = { "", "render_mode depth_draw_always;\n#define WAVES\n", "#define FLOW\n" }; // a wave hides those behind it
	Ref<Shader> &code = water_codes[kind + (eye_under ? 3 : 0)];
	if (code.is_null()) {
		code = shader_of(with_land(water_shader).c_str(), (std::string(eye_under ? "#define UNDER\n" : "") + ways[kind]).c_str());
	}
	return code;
}
void CommandGround::see_from_under(bool under, const std::vector<Ref<ShaderMaterial>> &flows) {
	if (under == eye_under) {
		return;
	}
	eye_under = under;
	for (const CommandGround *one : all) {
		if (one->water_look.is_valid()) {
			one->water_look->set_shader(water_code(one->rolling > 0.0f));
		}
	}
	for (const Ref<ShaderMaterial> &look : flows) {
		look->set_shader(water_code(2));
	}
}
void CommandGround::ready_water() {
	if (water_look.is_valid()) {
		return;
	}
	water_look.instantiate();
	water_look->set_shader(water_code(0));
	water_look->set_shader_parameter("grain", grain);
	water_look->set_render_priority(-20); // under smoke and the like
	water.make(this, patch, true, true, water_look);
	water.node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	waves_from = Engine::get_singleton()->get_physics_frames();
}
void CommandGround::set_water(double level, double clear_to, double shore, double beyond) {
	ERR_FAIL_COND_MSG(h.empty(), "give the land its heights first");
	ready_water();
	sheet = Rect2(-beyond, -beyond, (wide - 1) * cell + beyond * 2, (high - 1) * cell + beyond * 2);
	water_level = level;
	wet = true;
	dirty = true;
	water_look->set_shader_parameter("heights", height_map);
	water_look->set_shader_parameter("land", Vector4(wide, high, cell, 0));
	water_look->set_shader_parameter("sheet", Vector4(sheet.position.x, sheet.position.y, sheet.get_end().x, sheet.get_end().y));
	water_look->set_shader_parameter("level", level);
	water_look->set_shader_parameter("clear_to", std::max(0.01, clear_to));
	water_look->set_shader_parameter("shore", std::max(0.01, shore));
	ready_waves();
}
void CommandGround::set_waves(double height) {
	waves = height < 0 ? -1.0 : height;
	if (wet) {
		ready_waves();
	}
}
void CommandGround::ready_waves() {
	rolling = waves * metre;
	if (waves < 0.0f) { // the wider the water, the more the wind lifts it: a pond none, a sea a metre
		double area = double(sheet.size.x) * sheet.size.y - double(wide - 1) * (high - 1) * cell * cell;
		for (float y : h) {
			area += y < water_level ? cell * cell : 0.0f;
		}
		const float across = std::sqrt(std::max(0.0, area)) / metre;
		rolling = Math::smoothstep(80.0f, 1500.0f, across) * 1.2f * metre;
	}
	dirty = true;
	look->set_shader_parameter("sea_line", water_level + rolling * 0.15f + 0.1f * metre);
	rolling = rolling < 0.02f * metre ? 0.0f : rolling;
	water_look->set_shader(water_code(rolling > 0.0f));
	PackedVector4Array v;
	for (int i = 0; i < WAVES; i++) {
		const float *w = cp_waves()[i];
		const float a = Math::deg_to_rad(w[0]);
		v.push_back(Vector4(std::cos(a), std::sin(a), godot::Math::TAU / (w[1] * metre), w[2] * rolling / HIGHEST));
	}
	water_look->set_shader_parameter("waves", v);
	water_look->set_shader_parameter("wave_count", weak() ? 3 : WAVES);
	water_look->set_shader_parameter("calm", rolling * 2.5f);
	water_look->set_shader_parameter("crests", std::max(0.01f, rolling));
}
// Seconds, by the physics' count of its steps: so that what floats does the same each time.
double CommandGround::wave_clock() const {
	const Engine *engine = Engine::get_singleton();
	if (ObjectDB::get_instance(sea_by)) {
		return sea_time + (engine->is_in_physics_frame() ? 0.0 : (engine->get_physics_interpolation_fraction() - 1.0) / engine->get_physics_ticks_per_second());
	}
	double steps = engine->get_physics_frames() - waves_from;
	if (!engine->is_in_physics_frame()) {
		steps += engine->get_physics_interpolation_fraction();
	}
	return steps / engine->get_physics_ticks_per_second();
}
double CommandGround::still_depth(const Vector2 &p) const {
	const Vector2 off = (p - Vector2((wide - 1) * cell, (high - 1) * cell)).max(-p).max(Vector2());
	const float y = sample(p.x, p.y);
	return water_level - (off == Vector2() ? y : std::min(y, water_level)) + off.length() * 0.08f;
}
double CommandGround::wave_at(const Vector2 &place) const {
	if (!wet || rolling <= 0.0f || h.empty()) {
		return water_level;
	}
	const Vector2 at = place + middle;
	return water_level + cp_wave(at.x, at.y, wave_clock(), rolling, metre, Math::smoothstep(0.0f, rolling * 2.5f, float(still_depth(at))));
}
CommandGround *CommandGround::with_sea() {
	for (CommandGround *one : all) {
		if (one->wet && one->is_inside_tree()) {
			return one;
		}
	}
	return nullptr;
}
bool CommandGround::tell_sea(float *out) const {
	const Vector3 at = get_global_position();
	const float all[5] = { float(at.y) + water_level, rolling, metre, float(at.x), float(at.z) };
	std::copy(all, all + 5, out);
	return true;
}
void CommandGround::set_sea_time(double seconds, Object *by) {
	sea_time = seconds;
	sea_by = ObjectID(by->get_instance_id());
}
Ref<ShaderMaterial> CommandGround::flow_look() {
	Ref<ShaderMaterial> look;
	look.instantiate();
	look->set_shader(water_code(2));
	if (grain.is_null()) {
		grain = make_grain();
	}
	look->set_shader_parameter("grain", grain);
	look->set_render_priority(-19);
	for (const CommandGround *one : all) {
		for (const char *name : { "shallow", "deep", "foam" }) {
			if (one->water_look.is_valid()) {
				look->set_shader_parameter(name, one->water_look->get_shader_parameter(name));
			}
		}
	}
	return look;
}
void CommandGround::wet_ground(const Ref<Texture2D> &map, const Vector4 &fit, const Vector2 &size) {
	for (CommandGround *one : all) {
		const Vector3 at = one->is_inside_tree() ? one->get_global_position() : Vector3(1e9, 0, 0);
		if (Math::abs(at.x - fit.x) < 0.01 && Math::abs(at.z - fit.y) < 0.01 && one->get_size().is_equal_approx((size - Vector2(1, 1)) * fit.z)) {
			one->restore_mapped_materials();
			one->look->set_shader_parameter("flow_map", map);
			one->look->set_shader_parameter("flow_fit", Vector4(size.x, size.y, fit.z, 1));
		}
	}
}
void CommandGround::set_water_colours(const Color &shallow, const Color &deep, const Color &foam) {
	ready_water();
	water_look->set_shader_parameter("shallow", shallow);
	water_look->set_shader_parameter("deep", deep);
	water_look->set_shader_parameter("foam", foam);
}
void CommandGround::clear_water() {
	wet = false;
	drawn.wave_vertices = 0;
	look->set_shader_parameter("sea_line", -1e9);
	dirty = true;
	if (water.node) {
		water.node->set_visible(false);
	}
}
double CommandGround::depth_at(const Vector2 &at) const {
	return wet && !h.empty() ? std::max(0.0, still_depth(at + middle)) : 0.0;
}

// Whether the land hides all the water of a square.
bool CommandGround::under_land(const Vector2 &at, float size) const {
	const float patch = cell * N;
	if (at.x < 0 || at.y < 0 || at.x + size > (wide - 1) * cell || at.y + size > (high - 1) * cell) {
		return false;
	}
	for (int z = at.y / patch; z * patch < at.y + size; z++) {
		for (int x = at.x / patch; x * patch < at.x + size; x++) {
			if (spans[0][size_t(z) * root + x].low <= water_level + rolling) {
				return false;
			}
		}
	}
	return true;
}

void CommandGround::choose_water(const Vector2 &at, float size, float finest, const Eye &eye) {
	const Vector3 low(at.x, water_level - rolling, at.y), top(at.x + size, water_level + rolling, at.y + size);
	if (at.x >= sheet.get_end().x || at.y >= sheet.get_end().y || !eye.sees(low, top) || under_land(at, size)) {
		return;
	}
	if (size > finest && eye.at.clamp(low, top).distance_to(eye.at) < 1.5f * reach * size) {
		for (int c = 0; c < 4; c++) {
			choose_water(at + Vector2(c & 1, c >> 1) * size * 0.5f, size * 0.5f, finest, eye);
		}
		return;
	}
	picks.push_back({ at.x, at.y, size, 0 });
}

Dictionary CommandGround::get_cost() const {
	Dictionary d;
	Object *tiles = ObjectDB::get_instance(map_tiles);
	d["backend"] = showing_tiles ? "tiles3d" : "patches";
	int64_t triangles = int64_t(picks.size()) * N * N * 2;
	double micros = cost_us;
	if (tiles) {
		const Dictionary stats = tiles->call("get_stats");
		d["tiles"] = stats;
		triangles += int64_t(stats.get("triangles", 0));
		micros += 1000.0 * double(stats.get("update_ms", 0));
	}
	d["microseconds"] = micros;
	d["patches"] = int(picks.size());
	d["triangles"] = triangles;
	return d;
}

void CommandGround::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_land", "land"), &CommandGround::set_land);
	ClassDB::bind_method(D_METHOD("set_grass", "height"), &CommandGround::set_grass, DEFVAL(0.35));
	ClassDB::bind_method(D_METHOD("part_grass", "places", "radius"), &CommandGround::part_grass, DEFVAL(0.7));
	ClassDB::bind_method(D_METHOD("set_waves", "height"), &CommandGround::set_waves);
	ClassDB::bind_method(D_METHOD("wave_at", "at"), &CommandGround::wave_at);
	ClassDB::bind_method(D_METHOD("set_heights", "heights", "wide", "high", "metres"), &CommandGround::set_heights);
	ClassDB::bind_method(D_METHOD("set_height_image", "image", "metres", "low", "high"), &CommandGround::set_height_image);
	ClassDB::bind_method(D_METHOD("height_at", "at"), &CommandGround::height_at);
	ClassDB::bind_method(D_METHOD("normal_at", "at"), &CommandGround::normal_at);
	ClassDB::bind_method(D_METHOD("get_size"), &CommandGround::get_size);
	ClassDB::bind_method(D_METHOD("get_middle"), &CommandGround::get_middle);
	ClassDB::bind_method(D_METHOD("set_layer", "layer", "colour", "second", "roughness"), &CommandGround::set_layer, DEFVAL(0.9));
	ClassDB::bind_method(D_METHOD("set_layer_where", "layer", "slope", "height", "soft"), &CommandGround::set_layer_where, DEFVAL(5.0));
	ClassDB::bind_method(D_METHOD("set_layer_textures", "layer", "colour", "normal", "metres"), &CommandGround::set_layer_textures, DEFVAL(Ref<Texture2D>()), DEFVAL(2.0));
	ClassDB::bind_method(D_METHOD("set_mask", "mask"), &CommandGround::set_mask);
	ClassDB::bind_method(D_METHOD("set_flat", "colour"), &CommandGround::set_flat);
	ClassDB::bind_method(D_METHOD("set_glow", "where", "strength"), &CommandGround::set_glow, DEFVAL(2.0));
	ClassDB::bind_method(D_METHOD("set_normal_map", "map", "depth"), &CommandGround::set_normal_map, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("set_detail", "reach"), &CommandGround::set_detail);
	ClassDB::bind_method(D_METHOD("set_live_shadows", "on"), &CommandGround::set_live_shadows);
	ClassDB::bind_method(D_METHOD("bake_shadow", "sun", "soft"), &CommandGround::bake_shadow, DEFVAL(1.5));
	ClassDB::bind_method(D_METHOD("clear_shadow"), &CommandGround::clear_shadow);
	ClassDB::bind_method(D_METHOD("get_height_texture"), &CommandGround::get_height_texture);
	ClassDB::bind_method(D_METHOD("set_picture", "picture", "detail"), &CommandGround::set_picture, DEFVAL(0.6));
	ClassDB::bind_method(D_METHOD("set_picture_folder", "folder", "detail"), &CommandGround::set_picture_folder, DEFVAL(0.6));
	ClassDB::bind_static_method("CommandGround", D_METHOD("cut_picture", "picture", "folder", "quality"), &CommandGround::cut_picture, DEFVAL(0.9));
	ClassDB::bind_method(D_METHOD("set_picture_detail", "detail"), &CommandGround::set_picture_detail);
	ClassDB::bind_method(D_METHOD("set_picture_rock", "how_much"), &CommandGround::set_picture_rock);
	ClassDB::bind_method(D_METHOD("set_picture_pages", "tiles"), &CommandGround::set_picture_pages);
	ClassDB::bind_method(D_METHOD("clear_picture"), &CommandGround::clear_picture);
	ClassDB::bind_method(D_METHOD("get_picture_waiting"), &CommandGround::get_picture_waiting);
	ClassDB::bind_method(D_METHOD("set_water", "level", "clear_to", "shore", "beyond"), &CommandGround::set_water, DEFVAL(8.0), DEFVAL(4.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_water_colours", "shallow", "deep", "foam"), &CommandGround::set_water_colours);
	ClassDB::bind_method(D_METHOD("clear_water"), &CommandGround::clear_water);
	ClassDB::bind_method(D_METHOD("depth_at", "at"), &CommandGround::depth_at);
	ClassDB::bind_method(D_METHOD("get_water_material"), &CommandGround::get_water_material);
	ClassDB::bind_method(D_METHOD("get_material"), &CommandGround::get_material);
	ClassDB::bind_method(D_METHOD("get_cost"), &CommandGround::get_cost);
	ClassDB::bind_method(D_METHOD("get_patches"), &CommandGround::get_patches);
	ClassDB::bind_method(D_METHOD("choose_for", "eye"), &CommandGround::choose_for);
}
