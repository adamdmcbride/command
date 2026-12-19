#include "flow.h"

#include "under.gen.h"

#include "ground.h"
#include "../../../binding/command_again.h"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>

using namespace command;

World *command_world(Object *physics);
extern "C" {
void cp_sea(World *, float level, float high, float metre, float x, float z);
void cp_no_sea(World *);
double cp_sea_time(const World *);
bool cp_water(const World *, float x, float z, float *out5);
size_t cp_flows(const World *);
bool cp_flow_size(const World *, size_t which, float *out5);
void cp_flow_read(const World *, size_t which, float *out, uint8_t *tiles);
size_t cp_floating(const World *, float *out, size_t most);
size_t cp_splashes(const World *, float *out, size_t most);
}

static constexpr int TILE = 16; // as water.rs has it
static Ref<ArrayMesh> tile;
static Ref<Shader> veil_code;

void CommandFlow::forget() {
	tile.unref();
	veil_code.unref();
}

void Water::before(World *world) {
	float s[5];
	CommandGround *ground = CommandGround::with_sea();
	if (ground && ground->tell_sea(s)) {
		cp_sea(world, s[0], s[1], s[2], s[3], s[4]);
		sea = true;
	} else if (sea) {
		cp_no_sea(world);
		sea = false;
	}
}
void Water::after(World *world, Object *physics) {
	if (!sea && cp_flows(world) == 0 && cp_sea_time(world) == 0.0) {
		return;
	}
	const CommandOnlyDrawn drawing;
	if (sea) {
		CommandGround::set_sea_time(cp_sea_time(world), physics);
	}
	CommandFlow *node = Object::cast_to<CommandFlow>(ObjectDB::get_instance(flow));
	if (node == nullptr && DisplayServer::get_singleton()->get_name() != String("headless")) {
		SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
		ERR_FAIL_COND(tree == nullptr);
		node = memnew(CommandFlow);
		node->begin(physics);
		flow = ObjectID(node->get_instance_id());
		tree->get_root()->call_deferred("add_child", node, false, int(Node::INTERNAL_MODE_BACK));
	}
	if (node && !command_in_step_again()) {
		node->stepped(world);
	}
}

void CommandFlow::_process(double) {
	set_process_priority(1100); // where the camera is now
	World *world = command_world(ObjectDB::get_instance(physics));
	if (world == nullptr) {
		queue_free();
		return;
	}
	for (size_t i = 0; fresh && i < cp_flows(world); i++) {
		draw(world, i);
	}
	fresh = false;
	Viewport *view = get_viewport();
	Camera3D *camera = view ? view->get_camera_3d() : nullptr;
	if (camera == nullptr) {
		return;
	}
	const Vector3 eye = camera->get_global_position(), ahead = -camera->get_global_basis().get_column(2);
	float w[5];
	const bool here = cp_water(world, eye.x, eye.z, w);
	const float level = here ? w[0] : 0.0f;
	const float far = std::max(0.0f, eye.y - level);
	looks = eye + Vector3(ahead.x, 0, ahead.z) * (ahead.y < -0.05f ? std::min(far / -ahead.y, 40.0f * metre) : 15.0f * metre);
	if (changed) {
		changed = false;
		const Ref<Image> image = Image::create_from_data(across, across, false, Image::FORMAT_RGH, dots);
		if (ripples.is_null()) {
			ripples = ImageTexture::create_from_image(image);
		} else {
			ripples->update(image);
		}
		const Vector4 fit(left * apart, top * apart, 1.0f / (across * apart), lively > 0 ? 1.0f : 0.0f);
		auto tell = [&](const Ref<ShaderMaterial> &look) {
			if (look.is_valid()) {
				look->set_shader_parameter("ripples", ripples);
				look->set_shader_parameter("ripple_fit", fit);
			}
		};
		for (const Sheet &sheet : sheets) {
			tell(sheet.look);
		}
		if (CommandGround *ground = CommandGround::with_sea()) {
			tell(ground->get_water_material());
		}
	}

	const bool under = here && eye.y < level && w[1] > 0.3f;
	std::vector<Ref<ShaderMaterial>> flows;
	for (const Sheet &sheet : sheets) {
		if (sheet.look.is_valid()) {
			flows.push_back(sheet.look);
		}
	}
	CommandGround::see_from_under(under, flows);
	if (under && veil == nullptr) {
		if (veil_code.is_null()) {
			veil_code = shader_of(under_shader);
		}
		veil_look.instantiate();
		veil_look->set_shader(veil_code);
		veil_look->set_render_priority(100);
		Ref<QuadMesh> quad;
		quad.instantiate();
		quad->set_size(Vector2(2, 2));
		veil = memnew(MeshInstance3D);
		veil->set_mesh(quad);
		veil->set_material_override(veil_look);
		veil->set_extra_cull_margin(16384);
		veil->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(veil, false, INTERNAL_MODE_BACK);
	}
	if (veil) {
		veil->set_visible(under);
	}
	if (under) {
		const CommandGround *ground = CommandGround::with_sea();
		const Ref<ShaderMaterial> from = ground ? ground->get_water_material() : sheets.empty() ? Ref<ShaderMaterial>() : sheets[0].look;
		for (const char *name : { "shallow", "deep", "clear_to" }) {
			const Variant value = from.is_valid() ? from->get_shader_parameter(name) : Variant();
			if (value.get_type() != Variant::NIL) {
				veil_look->set_shader_parameter(name, value);
			}
		}
		if (from.is_null()) {
			veil_look->set_shader_parameter("shallow", Color(0.1, 0.36, 0.36));
			veil_look->set_shader_parameter("deep", Color(0.012, 0.06, 0.1));
		}
		veil_look->set_shader_parameter("top", level);
	}
}

void CommandFlow::draw(World *world, size_t which) {
	float s[5];
	const bool moves = cp_flow_size(world, which, s);
	if (which >= sheets.size()) {
		sheets.emplace_back();
	}
	Sheet &sheet = sheets[which];
	const int wide = s[0], deep = s[1];
	if (sheet.still && !moves && sheet.image->get_width() == wide) {
		return;
	}
	if (CommandGround::weak() && moves && (Engine::get_singleton()->get_process_frames() & 1)) {
		return;
	}
	if (sheet.look.is_null()) {
		sheet.look = CommandGround::flow_look();
		if (tile.is_null()) {
			tile = CommandGround::make_patch(TILE);
		}
		sheet.tiles.make(this, tile, true, true, sheet.look);
		sheet.tiles.node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	PackedByteArray bytes;
	bytes.resize(int64_t(wide) * deep * 16);
	const int tiles_wide = (wide + TILE - 1) / TILE, tiles_deep = (deep + TILE - 1) / TILE;
	std::vector<uint8_t> wet(tiles_wide * tiles_deep);
	float *cells = reinterpret_cast<float *>(bytes.ptrw());
	cp_flow_read(world, which, cells, wet.data());
	sheet.still = !moves;
	const bool first = sheet.image.is_null() || sheet.image->get_width() != wide || sheet.image->get_height() != deep;
	sheet.image = Image::create_from_data(wide, deep, false, Image::FORMAT_RGBAF, bytes);
	if (first) {
		sheet.map = ImageTexture::create_from_image(sheet.image);
		sheet.look->set_shader_parameter("flow_map", sheet.map);
		sheet.look->set_shader_parameter("flow_fit", Vector4(s[3], s[4], s[2], 1));
	} else {
		sheet.map->update(sheet.image);
	}
	CommandGround::wet_ground(sheet.map, Vector4(s[3], s[4], s[2], 1), Vector2(wide, deep));
	sheet.tiles.begin();
	float low = 1e9f, high = -1e9f;
	for (int t = 0; t < int(wet.size()); t++) {
		if (!wet[t]) {
			continue;
		}
		const int x = t % tiles_wide * TILE, z = t / tiles_wide * TILE;
		for (int j = z; j < std::min(z + TILE, deep); j++) {
			for (int i = x; i < std::min(x + TILE, wide); i++) {
				const float *cell = cells + (size_t(j) * wide + i) * 4;
				if (cell[1] > -40.0f) {
					low = std::min(low, cell[0]);
					high = std::max(high, cell[0]);
				}
			}
		}
		float *f = sheet.tiles.next();
		Batch::place(f, Transform3D());
		f[12] = f[13] = f[14] = f[15] = 1.0f;
		f[16] = x, f[17] = z, f[18] = f[19] = 0.0f;
	}
	sheet.tiles.end(AABB(Vector3(s[3], low - 1, s[4]), Vector3(wide * s[2], std::max(0.0f, high - low) + 2, deep * s[2])));

	// spray where it falls
	if (moves && Engine::get_singleton()->get_process_frames() % 8 == which % 8) {
		const float cell = s[2];
		std::vector<std::pair<float, Vector3>> falls;
		for (int j = 1; j + 1 < deep; j++) {
			for (int i = 1; i + 1 < wide; i++) {
				const float *c = cells + (size_t(j) * wide + i) * 4;
				const float fast = std::fabs(c[2]) + std::fabs(c[3]);
				if (c[1] < 0.05f || fast < 2.0f * metre) {
					continue;
				}
				const int on = std::fabs(c[2]) > std::fabs(c[3]) ? (c[2] > 0 ? 1 : -1) : (c[3] > 0 ? wide : -wide);
				const float *next = c + on * 4;
				const float drop = c[0] - next[0];
				if (next[1] > -0.5f && drop > std::max(0.9f * metre, cell)) {
					const Vector3 at(s[3] + (i + (on == 1 ? 1 : on == -1 ? -1 : 0)) * cell, next[0], s[4] + (j + (on == wide ? 1 : on == -wide ? -1 : 0)) * cell);
					falls.push_back({ at.distance_squared_to(looks), at });
				}
			}
		}
		const size_t most = std::min<size_t>(falls.size(), 6);
		std::partial_sort(falls.begin(), falls.begin() + most, falls.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		for (size_t i = 0; i < most; i++) {
			splash("mist", falls[i].second, 1.5f);
		}
	}
}

void CommandFlow::splash(const char *what, const Vector3 &at, float size) {
	if (!is_inside_tree()) {
		return;
	}
	if (blasts == nullptr) {
		const Variant made = ClassDBSingleton::get_singleton()->instantiate("CommandBlasts");
		blasts = Object::cast_to<Node>(made);
		ERR_FAIL_COND(blasts == nullptr);
		add_child(blasts, false, INTERNAL_MODE_BACK);
	}
	blasts->call("play", what, at, Vector3(0, 1, 0), size);
}

void CommandFlow::stepped(World *world) {
	fresh = true;
	float f[4 * 32];
	const size_t count = std::min<size_t>(cp_splashes(world, f, 32), 32);
	for (size_t i = 0; i < count; i++) {
		float w[5];
		const float *one = f + i * 4;
		if (cp_water(world, one[0], one[2], w)) {
			splash("splash", Vector3(one[0], w[0], one[2]), Math::clamp(std::sqrt(one[3] / metre) * 0.45f, 0.4f, 3.0f));
		}
	}
	ripple(world);
}

void CommandFlow::ripple(World *world) {
	if (across == 0) {
		across = CommandGround::weak() ? 96 : 192;
		apart = (CommandGround::weak() ? 1.0f : 0.5f) * metre;
		high.assign(size_t(across) * across, 0.0f);
		rise = white = high;
		dots.resize(int64_t(across) * across * 4);
	}
	const size_t count = cp_floating(world, nullptr, 0);
	std::vector<float> floating(count * 7);
	cp_floating(world, floating.data(), count);
	const int N = across;
	const float reach = N * apart * 0.5f;
	bool near = false;
	for (size_t i = 0; i < count && !near; i++) {
		const float *one = floating.data() + i * 7;
		near = std::fabs(one[0] - looks.x) < reach && std::fabs(one[2] - looks.z) < reach;
	}
	lively = near ? 480 : lively - 1;
	if (lively <= 0) {
		changed = lively == 0;
		return;
	}
	// the square goes along with the camera, in steps
	const int x = std::lround((looks.x - reach) / apart), z = std::lround((looks.z - reach) / apart);
	if (std::abs(x - left) > 8 || std::abs(z - top) > 8) {
		for (std::vector<float> *all : { &high, &rise, &white }) {
			std::vector<float> moved(all->size(), 0.0f);
			for (int j = 0; j < N; j++) {
				for (int i = 0; i < N; i++) {
					const int a = i + x - left, b = j + z - top;
					if (a >= 0 && b >= 0 && a < N && b < N) {
						moved[size_t(j) * N + i] = (*all)[size_t(b) * N + a];
					}
				}
			}
			all->swap(moved);
		}
		left = x;
		top = z;
	}
	const auto stream = [&](const float *one) { // what goes with the water leaves no wake
		float w[5];
		return cp_water(world, one[0], one[2], w) ? Vector3(w[2], 0, w[4]) : Vector3();
	};
	const float dt = 1.0f / 60.0f, spring = 0.07f;
	for (size_t k = 0; k < count; k++) {
		const float *one = floating.data() + k * 7;
		const Vector3 v = Vector3(one[3], one[4], one[5]) - stream(one);
		const float radius = std::max(one[6] * 1.4f, apart * 1.6f), fast = std::sqrt(v.x * v.x + v.z * v.z);
		const float cx = one[0] / apart - left, cz = one[2] / apart - top, r = radius / apart;
		for (int j = std::max(1, int(cz - r)); j <= std::min(N - 2, int(cz + r) + 1); j++) {
			for (int i = std::max(1, int(cx - r)); i <= std::min(N - 2, int(cx + r) + 1); i++) {
				const float dx = (i - cx) / r, dz = (j - cz) / r, d = dx * dx + dz * dz;
				if (d >= 1.0f) {
					continue;
				}
				const float w = (1.0f - d) * (1.0f - d);
				const size_t at = size_t(j) * N + i;
				rise[at] += dt * w * Math::clamp((v.x * dx + v.z * dz) * 1.2f + v.y * -0.6f, -6.0f, 6.0f) * 0.6f;
				white[at] = std::max(white[at], w * Math::clamp((fast / metre - 0.8f) * 0.3f, 0.0f, 1.0f));
			}
		}
	}
	for (int j = 1; j < N - 1; j++) {
		const float *h = high.data() + size_t(j) * N;
		float *u = rise.data() + size_t(j) * N;
		for (int i = 1; i < N - 1; i++) {
			u[i] = (u[i] + spring * (h[i - 1] + h[i + 1] + h[i - N] + h[i + N] - 4.0f * h[i])) * 0.99f;
		}
	}
	uint16_t *out = reinterpret_cast<uint16_t *>(dots.ptrw());
	for (size_t i = 0; i < high.size(); i++) {
		high[i] = (high[i] + rise[i]) * 0.995f;
		white[i] *= 0.992f;
		out[i * 2] = to_half(high[i]);
		out[i * 2 + 1] = to_half(white[i]);
	}
	changed = true;
}
