#include "command_map.h"

#include "../graphics/world/native/plants.h"

#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/gltf_document.hpp>
#include <godot_cpp/classes/gltf_state.hpp>
#include <godot_cpp/classes/importer_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>

using namespace godot;

// What a kind of land lies under. Colours are numbers: the engine's own are not ready when this is.
struct Air {
	const char *land;
	uint32_t top, low, sun, sea, deep, earth;
	double light, shade;
};
static const Air AIRS[] = {
	{ "temperate", 0x6ea6ddff, 0xdbe8f1ff, 0xfff1d9ff, 0x6fc4e4ff, 0x2f83bdff, 0x6b5f4dff, 1.25, 1.0 },
	{ "jungle", 0x58a2e4ff, 0xd3ebf5ff, 0xfff3dcff, 0x4fd0e6ff, 0x1184cfff, 0x7a6a4cff, 1.3, 1.0 },
	{ "autumn", 0x8fb2d6ff, 0xf0e4d4ff, 0xffe3b8ff, 0x6db7cfff, 0x2f6f9bff, 0x6b553dff, 1.25, 1.0 },
	{ "desert", 0x4f97deff, 0xdfe9eeff, 0xffedcdff, 0x5cc9d6ff, 0x2188aeff, 0xa5764cff, 1.3, 0.95 },
	{ "arctic", 0x7fb2e2ff, 0xeef2f5ff, 0xfff6eaff, 0xa9d3eeff, 0x5c9fd0ff, 0x8d949cff, 1.35, 1.15 },
	{ "volcanic", 0x7a6a70ff, 0xe0a27cff, 0xffd9b8ff, 0xff8a2aff, 0xb63a0cff, 0x34313aff, 1.15, 1.0 },
	{ "alien", 0x8d8ad8ff, 0xe7dcf0ff, 0xfff0f4ff, 0x7fd8d8ff, 0x4a6fc0ff, 0x6a5a78ff, 1.2, 1.0 },
};
static const double PART = 96; // metres: copies this far apart are drawn and left out apart

static const Air &air_of(const String &land) {
	for (const Air &air : AIRS) {
		if (land == air.land) {
			return air;
		}
	}
	return AIRS[0];
}

static Node *first(Node *from, const StringName &kind) {
	if (from->is_class(kind)) {
		return from;
	}
	for (int i = 0; i < from->get_child_count(); i++) {
		if (Node *found = first(from->get_child(i), kind)) {
			return found;
		}
	}
	return nullptr;
}

// 0 to 1, the same everywhere it is asked for.
static float chance(int x, int z) {
	uint32_t n = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u;
	n = (n ^ (n >> 13)) * 1274126177u;
	return float((n ^ (n >> 16)) & 0xffff) / 65535.0f;
}
static float rolling(float x, float z) {
	const int i = int(std::floor(x)), j = int(std::floor(z));
	float u = x - i, v = z - j;
	u = u * u * (3 - 2 * u), v = v * v * (3 - 2 * v);
	const float a = chance(i, j) * (1 - u) + chance(i + 1, j) * u, b = chance(i, j + 1) * (1 - u) + chance(i + 1, j + 1) * u;
	return a * (1 - v) + b * v;
}

// How near a crack of broken rock is: 0 on it, 1 well inside a piece.
static float cracked(float x, float z) {
	const int i = int(std::floor(x)), j = int(std::floor(z));
	float nearest = 9, next = 9;
	for (int b = j - 1; b <= j + 1; b++) {
		for (int a = i - 1; a <= i + 1; a++) {
			const float dx = a + chance(a, b) - x, dz = b + chance(a + 57, b - 31) - z, far = std::sqrt(dx * dx + dz * dz);
			next = std::min(next, std::max(nearest, far));
			nearest = std::min(nearest, far);
		}
	}
	return std::min(1.0f, (next - nearest) * 2.2f);
}

// The same land twice as fine, its steep sides fluted and broken as rock is: heights told apart by a metre or more look like wax.
// ledges: how far they stand in steps, as sandstone does.
static PackedFloat32Array craggy(const PackedFloat32Array &from, int wide, double cell, float ledges) {
	const int fine = (wide - 1) * 2 + 1;
	PackedFloat32Array out;
	out.resize(int64_t(fine) * fine);
	float *to = out.ptrw();
	const float *h = from.ptr();
	const auto at = [&](int i, int j) { return h[CLAMP(j, 0, wide - 1) * wide + CLAMP(i, 0, wide - 1)]; };
	// between four points in a row, smoothly
	const auto half = [](float a, float b, float c, float d) { return (b + c) * 0.5625f - (a + d) * 0.0625f; };
	const auto column = [&](int x, int j) { return x % 2 ? half(at(x / 2 - 1, j), at(x / 2, j), at(x / 2 + 1, j), at(x / 2 + 2, j)) : at(x / 2, j); };
	for (int z = 0; z < fine; z++) {
		for (int x = 0; x < fine; x++) {
			const int j = z / 2;
			to[z * fine + x] = z % 2 ? half(column(x, j - 1), column(x, j), column(x, j + 1), column(x, j + 2)) : column(x, j);
		}
	}
	const std::vector<float> smooth(to, to + out.size());
	const float step = float(cell / 2);
	for (int z = 1; z + 1 < fine; z++) {
		for (int x = 1; x + 1 < fine; x++) {
			const float dx = (smooth[z * fine + x + 1] - smooth[z * fine + x - 1]) / (2 * step), dz = (smooth[(z + 1) * fine + x] - smooth[(z - 1) * fine + x]) / (2 * step);
			const float steep = std::sqrt(dx * dx + dz * dz);
			float rock = std::min(1.0f, std::max(0.0f, (steep - 0.65f) / 0.5f));
			if (rock <= 0) {
				continue;
			}
			// (turned and bent, so that no line of it runs along the land's own rows)
			const float tx = 0.8f * x * step - 0.6f * z * step, tz = 0.6f * x * step + 0.8f * z * step;
			const float mx = tx + 4 * rolling(tx / 11, tz / 11 + 5), mz = tz + 4 * rolling(tx / 11 + 40, tz / 11);
			const float big = 1 - std::abs(2 * rolling(mx / 5.5f + 31, mz / 5.5f) - 1), small = cracked(mx / 3.6f, mz / 3.6f + 17);
			float h0 = to[z * fine + x] + rock * (1 - 0.6f * ledges) * ((big * big - 0.4f) * 1.9f + (small - 0.5f) * 0.9f);
			// a bed every couple of metres, some twice as thick, rolling slowly: level on top, then straight down
			const float bed = (h0 + 1.4f * rolling(mx / 30, mz / 30 + 9)) / 3.6f, under = std::floor(bed), part = bed - under;
			const float lip = std::min(1.0f, std::max(0.0f, (part - 0.55f) / 0.45f));
			h0 += rock * ledges * ((under + lip * lip * (3 - 2 * lip)) - bed) * 3.6f;
			to[z * fine + x] = h0;
		}
	}
	return out;
}

// A world from anywhere may say anything: a number that is one, and no list or dictionary where there is none.
static double number(const Variant &v, double otherwise = 0) {
	const bool is = v.get_type() == Variant::FLOAT || v.get_type() == Variant::INT || v.get_type() == Variant::BOOL;
	const double n = is ? double(v) : otherwise;
	return std::isfinite(n) && std::abs(n) < 1e6 ? n : otherwise;
}
static Dictionary told(const Variant &v) {
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}
static Array listed(const Variant &v) {
	return v.get_type() == Variant::ARRAY ? Array(v) : Array();
}

static int64_t written(const String &file) {
	return FileAccess::file_exists(file) ? int64_t(FileAccess::get_modified_time(file)) : 0;
}

// The generator publishes whole manifests and a short revision after each batch.
// A completed folder replaces the preview in one rename, even within a clock tick.
void CommandMap::watch(const String &folder) {
	// The playtest owns nodes under this map until leave_match releases them.
	if (!corridor.empty() || touring) return;
	watched = folder.trim_suffix("/");
	if (!is_in_group("_command_world_watchers")) {
		add_to_group("_command_world_watchers");
	}
	land_made = world_made = 0;
	revision = "";
	looked = 1;
	set_process(true);
}

void CommandMap::_process(double delta) {
	if (!corridor.empty() || touring) return;
	looked += delta;
	if (watched.is_empty() || (!pending && looked < 0.05)) {
		return;
	}
	update_watch(false);
}

void CommandMap::update_watch(bool initial) {
	looked = 0;
	String folder = watched;
	const String marker = watched.get_base_dir().path_join(String(".") + watched.get_file() + ".live");
	if (FileAccess::file_exists(marker)) {
		const String work = FileAccess::get_file_as_string(marker);
		const String stage = watched.get_base_dir().path_join(".generating").path_join(work);
		// The maker can run independently of the player. Expire abandoned previews.
		const int64_t last = work.begins_with("ces-bench-") && work.is_valid_filename() ? written(stage.path_join("world.rev")) : 0;
		if (last > 0 && std::time(nullptr) - last < 30 && FileAccess::file_exists(stage.path_join("world.json"))) {
			folder = stage;
		}
	}
	const String manifest = folder.path_join("world.json");
	const String stamp = folder.path_join("world.rev");
	const String next = FileAccess::file_exists(stamp) ? FileAccess::get_file_as_string(stamp) : String();
	const int64_t world_now = written(manifest);
	if (!FileAccess::file_exists(manifest)) {
		if (preview && folder == watched) {
			clear_world();
		}
		return;
	}
	const int64_t land_now = written(folder.path_join("heights.f32")) * 31 + written(folder.path_join("ground.png")) * 7;
	if (!pending && opened == folder && next == revision && land_now == land_made && world_now == world_made) {
		return;
	}
	const bool finishing = preview && folder == watched && !next.is_empty() && next.get_slice("-", 0) == revision.get_slice("-", 0);
	const bool new_land = !finishing && (opened != folder || land_now != land_made || next.get_slice("-", 0) != revision.get_slice("-", 0));
	if (new_land) {
		if (!load_world(folder, !initial || folder != watched)) {
			return;
		}
	} else {
		const String text = FileAccess::get_file_as_string(manifest);
		const Dictionary now = told(JSON::parse_string(text));
		if (now.get("schema", "") != Variant("command.world.v1")) {
			return;
		}
		manifest_text = text;
		about = now;
		opened = folder;
		stand(folder, true);
	}
	preview = folder != watched;
	if (preview && (!FileAccess::file_exists(marker) || FileAccess::get_file_as_string(marker) != folder.get_file() ||
			!FileAccess::file_exists(stamp) || FileAccess::get_file_as_string(stamp).get_slice("-", 0) != next.get_slice("-", 0))) {
		// The publisher moved the folder while we were reading its files.
		// Reopen the committed terrain before announcing a coherent view.
		revision = "";
		opened = "";
		return;
	}
	revision = next;
	land_made = land_now;
	world_made = world_now;
	emit_signal("changed");
	// A ground inserted during process otherwise misses this frame. Let the viewer place its camera first.
	if (new_land && ground && ground->is_inside_tree()) {
		ground->refresh();
	}
}

void CommandMap::clear_world() {
	while (get_child_count()) {
		Node *old = get_child(0);
		remove_child(old);
		old->queue_free();
	}
	ground = nullptr;
	over = nullptr;
	shown = "";
	opened = "";
	manifest_text = "";
	about = Dictionary();
	preview = pending = incomplete = false;
	models.clear();
	grains.clear();
	heights.clear();
	metres.clear();
	original_heights.clear();
	original_ground.unref();
	original_mask.unref();
	corridor.clear();
	wide = 0;
	side = 0;
}

// From the game's own files, which a finished game has packed.
static Ref<Image> picture_of(const String &file) {
	Ref<Image> picture;
	picture.instantiate();
	return picture->load_png_from_buffer(FileAccess::get_file_as_bytes(file)) == OK ? picture : Ref<Image>();
}

bool CommandMap::open(const String &folder) {
	return !touring && corridor.empty() && load_world(folder, false);
}

bool CommandMap::load_world(const String &folder, bool streaming) {
	const String text = FileAccess::get_file_as_string(folder.path_join("world.json"));
	const Dictionary now = told(JSON::parse_string(text));
	ERR_FAIL_COND_V_MSG(now.get("schema", "") != Variant("command.world.v1"), false, String("no world in ") + folder + String(": a folder with a world.json, as the Asset Studio makes"));
	const double across = number(now.get("metres", 0)), points = number(now.get("points", 0));
	PackedFloat32Array read = FileAccess::get_file_as_bytes(folder.path_join("heights.f32")).to_float32_array();
	ERR_FAIL_COND_V_MSG(across < 1 || points < 2 || points > 8193 || read.size() != int64_t(points) * int64_t(points), false, folder + String(": heights.f32 is not the size world.json says"));
	for (int64_t i = 0; i < read.size(); i++) {
		ERR_FAIL_COND_V_MSG(!std::isfinite(read[i]) || std::abs(read[i]) > 1e5f, false, folder + String(": heights.f32 has a height that is none"));
	}
	clear_world();
	manifest_text = text;
	about = now;
	opened = folder;
	side = across;
	original_heights = read;
	original_ground = picture_of(opened.path_join("ground.png"));
	original_mask = picture_of(opened.path_join("kinds.png"));
	if (!landscape(read, listed(about.get("strokes", Array())))) {
		clear_world();
		return false;
	}
	// Include the completed scene's materials in renderer warm-up. Preserve
	// incremental imports during generation and on subsequent publications.
	stand(folder, streaming);
	sky();
	return true;
}

extern "C" bool command_world_land(const char *, float *, uint8_t *, uint8_t *);

bool CommandMap::redraw(const Array &strokes) {
	if (side != 256 || wide != 513 || !ground) {
		return false;
	}
	const auto &read = original_heights;
	if (read.size() != 257 * 257) {
		return false;
	}
	// Work in ground-relative offsets across a rebuild. Boats stay at sea level.
	std::vector<double> offsets;
	for (auto &[_, model] : models) {
		for (const auto &p : model.places) {
			offsets.push_back(p.origin.y - height(Vector2(p.origin.x, p.origin.z)));
		}
	}
	if (!landscape(read, strokes)) {
		return false;
	}
	size_t index = 0;
	for (auto &[_, model] : models) {
		bool moved = false;
		for (size_t i = 0; i < model.places.size(); ++i, ++index) {
			if (!model.floats[i]) {
				auto &p = model.places[i].origin;
				const float y = height(Vector2(p.x, p.z)) + offsets[index];
				moved |= p.y != y;
				p.y = y;
			}
		}
		if (moved)
			dress(model);
	}
	ground->refresh();
	return true;
}

bool CommandMap::landscape(const PackedFloat32Array &read, const Array &strokes) {
	const int points = int(number(about.get("points", 0)));
	if (points < 2 || points > 8193 || int64_t(points) * points != read.size())
		return false;
	Ref<Image> picture = original_ground;
	Ref<Image> kinds = original_mask;
	PackedFloat32Array edited = read;
	if (!strokes.is_empty()) {
		if (side != 256 || read.size() != 257 * 257 || picture.is_null() || kinds.is_null() || picture->get_size() != Vector2i(1025, 1025) ||
			kinds->get_size() != Vector2i(1025, 1025))
			return false;
		picture = Image::create_from_data(1025, 1025, false, original_ground->get_format(), original_ground->get_data());
		kinds = Image::create_from_data(1025, 1025, false, original_mask->get_format(), original_mask->get_data());
		picture->convert(Image::FORMAT_RGB8);
		kinds->convert(Image::FORMAT_RGBA8);
		auto rgb = picture->get_data(), mask = kinds->get_data();
		if (rgb.size() != 1025 * 1025 * 3 || mask.size() != 1025 * 1025 * 4 ||
			!command_world_land(JSON::stringify(strokes, "", true, true).utf8().get_data(), edited.ptrw(), rgb.ptrw(), mask.ptrw()))
			return false;
		picture->set_data(1025, 1025, false, Image::FORMAT_RGB8, rgb);
		kinds->set_data(1025, 1025, false, Image::FORMAT_RGBA8, mask);
	}
	if (ground) {
		if (auto *wall = get_node_or_null(NodePath("Edge"))) {
			remove_child(wall);
			wall->queue_free();
		}
		remove_child(ground);
		ground->queue_free();
	}
	if (!strokes.is_empty() || about.has("strokes")) {
		const auto limits = std::minmax_element(edited.ptr(), edited.ptr() + edited.size());
		about["low"] = *limits.first;
		about["high"] = *limits.second;
		about["water"] = *limits.first < 0;
		about["strokes"] = strokes;
	}
	wide = points;
	heights = edited;
	metres = edited;
	cell = side / (wide - 1);
	const String lies = about.get("sky", "");
	heights = craggy(heights, wide, cell, lies == "desert" ? 0.95f : lies == "volcanic" ? 0.8f : lies == "arctic" ? 0.45f : 0.55f);
	wide = (wide - 1) * 2 + 1;
	cell /= 2;
	if (bool(about.get("sea", false))) { // its floor goes down before the land ends, or the end shows through the water as a straight line
		float *h = heights.ptrw();
		for (int z = 0; z < wide; z++) {
			for (int x = 0; x < wide; x++) {
				float &at = h[z * wide + x];
				const float a = 2.0f * x / (wide - 1) - 1, b = 2.0f * z / (wide - 1) - 1;
				const float out = std::pow(a * a * a * a + b * b * b * b, 0.25f) + 0.12f * (rolling(a * 4 + 9, b * 4) - 0.5f);
				const float far = std::min(1.0f, std::max(0.0f, (out - 0.7f) / 0.25f));
				at = at < 0 ? at * (1 + 24 * far * far * (3 - 2 * far)) - 14 * far * std::min(1.0f, -at) : at;
			}
		}
	}
	land(opened, picture, kinds);
	return true;
}

void CommandMap::land(const String &folder, const Ref<Image> &picture, const Ref<Image> &kinds) {
	const Air &air = air_of(about.get("sky", ""));
	ground = memnew(command::CommandGround);
	ground->set_name("Ground");
	ground->set_position(Vector3(-side / 2, 0, -side / 2));
	add_child(ground);
	ground->use_map_tiles();
	ground->set_heights(heights, wide, wide, cell);
	ground->set_detail(std::min(4.0, 1200.0 / side)); // a small world is seen whole, ledges and all
	if (picture.is_valid()) {
		// what it is made of, seen from near: each kind's own grain over the painting
		const Array surfaces = listed(about.get("surfaces", Array()));
		const bool grained = kinds.is_valid() && surfaces.size() == 4;
		if (grained) {
			ground->set_mask(ImageTexture::create_from_image(kinds));
			// Strokes replace the mask and heights, never the surface grains.
			for (int i = 0; i < 4; i++) {
				auto &one = grains[surfaces[i]];
				if (one.colour.is_null())
					one = CommandSurface::grain(surfaces[i]);
				ground->set_layer_images(i, one.colour, one.normal, 3.0);
			}
		}
		ground->set_picture(picture, grained ? 0.7 : 0.08);
		ground->set_picture_rock(1.0);
	}
	if (bool(about.get("lava", false))) {
		const Ref<Image> shines = picture_of(folder.path_join("lava.png"));
		if (shines.is_valid()) {
			ground->set_glow(ImageTexture::create_from_image(shines), 1.2);
		}
	}
	if (bool(about.get("water", false))) {
		ground->set_water(0, 4.5, 1.2, bool(about.get("sea", false)) ? 6000 : 0);
		ground->set_water_colours(Color::hex(air.sea), Color::hex(air.deep), Color::hex(0xf4fbffff));
		if (bool(about.get("sea", false))) { // a floor under all of it, that the land's own goes down through
			Ref<PlaneMesh> floor;
			floor.instantiate();
			floor->set_size(Vector2(1, 1) * (side + 12000));
			Ref<StandardMaterial3D> dark;
			dark.instantiate();
			dark->set_albedo(Color::hex(air.deep));
			dark->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
			floor->set_material(dark);
			MeshInstance3D *node = memnew(MeshInstance3D);
			node->set_mesh(floor);
			node->set_position(Vector3(side / 2, -9, side / 2));
			node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			ground->add_child(node);
		}
	}
	if (!bool(about.get("sea", false))) {
		edge(number(about.get("low", 0)));
	}
}

// The cut sides of the land, down to its lowest.
void CommandMap::edge(double low) {
	const double foot = low - side * 0.03;
	PackedVector3Array points, normals;
	PackedVector2Array down;
	const auto corner = [&](int i, int j) { return Vector3(i * cell - side / 2, heights[j * wide + i], j * cell - side / 2); };
	const auto wall = [&](Vector3 a, Vector3 b, const Vector3 &out) {
		const Vector3 c(b.x, foot, b.z), d(a.x, foot, a.z);
		for (const Vector3 &p : { a, b, c, a, c, d }) {
			points.push_back(p);
			normals.push_back(out);
			// the beds of earth roll a little along the side
			down.push_back(Vector2(0.5, (p.y + 5.0 * rolling((p.x + side) / 22.0, (p.z + side) / 22.0)) / 26.0));
		}
	};
	for (int k = 0; k + 1 < wide; k++) {
		const int last = wide - 1;
		wall(corner(k + 1, 0), corner(k, 0), Vector3(0, 0, -1));
		wall(corner(k, last), corner(k + 1, last), Vector3(0, 0, 1));
		wall(corner(0, k), corner(0, k + 1), Vector3(-1, 0, 0));
		wall(corner(last, k + 1), corner(last, k), Vector3(1, 0, 0));
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = points;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = down;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	Ref<StandardMaterial3D> earth;
	earth.instantiate();
	const Color soil = Color::hex(air_of(about.get("sky", "")).earth);
	const Ref<Image> beds = Image::create_empty(1, 32, false, Image::FORMAT_RGB8);
	for (int y = 0; y < 32; y++) {
		beds->set_pixel(0, y, soil * float(0.82 + 0.28 * chance(y / 3, 7) + 0.08 * chance(y, 3)));
	}
	earth->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, ImageTexture::create_from_image(beds));
	earth->set_roughness(1);
	earth->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
	mesh->surface_set_material(0, earth);
	MeshInstance3D *node = memnew(MeshInstance3D);
	node->set_name("Edge");
	node->set_mesh(mesh);
	add_child(node);
}

void CommandMap::stand(const String &folder, bool streaming) {
	pending = false;
	bool imported = false;
	const Dictionary kinds = told(about.get("models", Variant()));
	std::map<String, size_t> which;
	const Array names = kinds.keys();
	for (int64_t i = 0; i < names.size(); i++) {
		const Dictionary row = told(kinds[names[i]]);
		const String file = folder.path_join(String(row.get("file", "")));
		const int64_t made = row.has("revision") ? int64_t(row["revision"]) : written(file);
		size_t own = 0;
		while (own < models.size() && models[own].first != String(names[i])) {
			own++;
		}
		if (own < models.size() && models[own].second.made == made) { // read already
			which[names[i]] = own;
			continue;
		}
		// Let a frame through between expensive mesh imports, even if generation has finished.
		if (streaming && imported) {
			pending = true;
			continue;
		}
		Ref<GLTFDocument> document;
		Ref<GLTFState> state;
		document.instantiate();
		state.instantiate();
		if (document->append_from_file(file, state) != OK) {
			ERR_PRINT(String("cannot read ") + file);
			continue;
		}
		Node *root = document->generate_scene(state);
		MeshInstance3D *shown = root ? Object::cast_to<MeshInstance3D>(first(root, "MeshInstance3D")) : nullptr;
		Model model;
		if (shown && shown->get_mesh().is_valid() && shown->get_mesh()->get_surface_count() > 0) {
			imported = true;
			model.mesh = shown->get_mesh();
			// its picture too has smaller ones for far off: without, it sparkles there
			const Ref<BaseMaterial3D> skin = model.mesh->surface_get_material(0);
			const Ref<Texture2D> painted = skin.is_valid() ? skin->get_texture(BaseMaterial3D::TEXTURE_ALBEDO) : Ref<Texture2D>();
			const Ref<Image> picture = painted.is_valid() ? painted->get_image() : Ref<Image>();
			if (picture.is_valid()) {
				if (!picture->has_mipmaps() && !picture->is_compressed()) {
					picture->generate_mipmaps();
					skin->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, ImageTexture::create_from_image(picture));
				}
				skin->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
			}
			// with fewer faces from further off
			const Ref<ImporterMesh> thinner = ImporterMesh::from_mesh(model.mesh);
			if (thinner.is_valid()) {
				thinner->generate_lods(25, 60, Array());
				model.mesh = thinner->get_mesh();
			}
			model.kind = row.get("kind", "thing");
			model.tall = number(row.get("tall", Variant()), model.mesh->get_aabb().size.y);
			if (model.kind == "plant" && model.mesh->surface_get_material(0).is_valid()) {
				const Ref<command::CommandPlantMaterial> leaf = command::CommandPlantMaterial::from(model.mesh->surface_get_material(0));
				leaf->set_plant(model.tall, 2.0, 0.15);
				leaf->set_wind(Vector2(0.8, 0.6), 0.18);
				model.mesh->surface_set_material(0, leaf);
			}
			model.made = made;
			which[names[i]] = own;
			if (own < models.size()) {
				model.nodes = models[own].second.nodes; // (the model it was till now goes as this one is stood)
				models[own].second = model;
			} else {
				models.push_back({ names[i], model });
			}
		}
		if (root) {
			memdelete(root);
		}
	}
	incomplete = which.size() != size_t(names.size());
	// Keep already drawn batches intact as the next mesh arrives.
	std::vector<std::vector<Transform3D>> before;
	before.reserve(models.size());
	for (auto &[_, model] : models) {
		before.push_back(std::move(model.places));
		model.places.clear();
		model.floats.clear();
	}
	const Array places = listed(about.get("places", Variant()));
	for (int64_t i = 0; i < places.size(); i++) {
		const Array row = listed(places[i]); // model, x, z, turn, 1 if it floats, how deep it is set in, how many times its size
		if (row.size() < 5) {
			incomplete = true;
			continue;
		}
		const auto found = which.find(String(row[0]));
		if (found == which.end()) {
			incomplete = true;
			continue;
		}
		const Vector2 at(number(row[1]), number(row[2]));
		const bool floats = number(row[4]) != 0;
		const double up = (floats ? 0.0 : height(at)) - (row.size() > 5 ? number(row[5]) : 0.0);
		Model &model = models[found->second].second;
		model.places.push_back(Transform3D(Basis(Vector3(0, 1, 0), number(row[3])).scaled(Vector3(1, 1, 1) * (row.size() > 6 ? std::max(0.001, number(row[6], 1)) : 1.0)), Vector3(at.x, up, at.y)));
		model.floats.push_back(floats);
	}
	for (size_t i = 0; i < models.size(); i++) {
		Model &model = models[i].second;
		if (before[i] != model.places || (model.places.empty() && !model.nodes.empty())) {
			dress(model);
		}
	}
}

// Draws every copy of a model, in parts that are drawn and left out apart.
void CommandMap::dress(Model &model) {
	for (MultiMeshInstance3D *node : model.nodes) {
		remove_child(node);
		node->queue_free();
	}
	model.nodes.clear();
	std::map<std::pair<int, int>, std::vector<Transform3D>> parts;
	for (const Transform3D &at : model.places) {
		if (!corridor.empty()) {
			const Vector2 p(at.origin.x, at.origin.z);
			const auto size = model.mesh->get_aabb().size;
			const double margin = 11 + 0.5 * std::max(size.x,size.z) * at.basis.get_scale().x;
			if (std::any_of(corridor.begin(), corridor.end(), [&](Vector2 goal) {return p.distance_squared_to(goal) < margin*margin;})) continue;
		}
		parts[{ int(Math::floor(at.origin.x / PART)), int(Math::floor(at.origin.z / PART)) }].push_back(at);
	}
	for (const auto &[_, part] : parts) {
		Ref<MultiMesh> copies;
		copies.instantiate();
		copies->set_transform_format(MultiMesh::TRANSFORM_3D);
		copies->set_mesh(model.mesh);
		copies->set_instance_count(part.size());
		for (size_t i = 0; i < part.size(); i++) {
			copies->set_instance_transform(i, part[i]);
		}
		MultiMeshInstance3D *node = memnew(MultiMeshInstance3D);
		node->set_multimesh(copies);
		add_child(node);
		model.nodes.push_back(node);
	}
	if (shown == "instance") {
		show_as(shown);
	}
}

CommandMap::Model *CommandMap::find(const String &name) {
	for (auto &[own, model] : models) {
		if (own == name) {
			return &model;
		}
	}
	return nullptr;
}

PackedStringArray CommandMap::things() const {
	PackedStringArray names;
	for (const auto &[name, model] : models) {
		names.push_back(name);
	}
	return names;
}

int CommandMap::add(const String &thing, const Transform3D &at) {
	Model *model = find(thing);
	ERR_FAIL_NULL_V_MSG(model, -1, thing + String(" is not one of things()"));
	model->places.push_back(at);
	model->floats.push_back(false);
	dress(*model);
	return int(model->places.size()) - 1;
}

void CommandMap::move(const String &thing, int which, const Transform3D &at) {
	Model *model = find(thing);
	ERR_FAIL_COND_MSG(!model || which < 0 || which >= int(model->places.size()), "no such thing to move");
	model->places[which] = at;
	dress(*model);
}

void CommandMap::remove(const String &thing, int which) {
	Model *model = find(thing);
	ERR_FAIL_COND_MSG(!model || which < 0 || which >= int(model->places.size()), "no such thing to take away");
	model->places.erase(model->places.begin() + which);
	model->floats.erase(model->floats.begin() + which);
	dress(*model);
}

// Keeps what was moved, added and taken away, in the world's own folder.
Array CommandMap::placements() const {
	Array places;
	for (const auto &[name, model] : models) {
		for (size_t i = 0; i < model.places.size(); i++) {
			const Transform3D &at = model.places[i];
			const double deep = (model.floats[i] ? 0.0 : height(Vector2(at.origin.x, at.origin.z))) - at.origin.y;
			Array row;
			row.append(name);
			row.append(Math::snapped(double(at.origin.x), 0.001));
			row.append(Math::snapped(double(at.origin.z), 0.001));
			row.append(Math::snapped(double(at.basis.get_euler().y), 0.0001));
			row.append(model.floats[i] ? 1 : 0);
			row.append(Math::snapped(deep, 0.001));
			row.append(Math::snapped(double(at.basis.get_scale().x), 0.001));
			places.append(row);
		}
	}
	return places;
}

bool CommandMap::save() {
	ERR_FAIL_COND_V_MSG(opened.is_empty() || preview || pending, false, "wait for the world to finish before saving");
	ERR_FAIL_COND_V_MSG(incomplete, false, "a model or placement could not be loaded, keeping the saved world");
	about["places"] = placements();
	about.erase("geometry");
	about["edited"] = true;
	const Ref<FileAccess> file = FileAccess::open(opened.path_join("world.json"), FileAccess::WRITE);
	ERR_FAIL_COND_V_MSG(file.is_null(), false, String("cannot write in ") + opened);
	return file->store_string(JSON::stringify(about));
}

// "" as it is; "instance": each thing a flat colour of its own; "normal": which way everything faces; "depth": how far it is.
void CommandMap::show_as(const String &what) {
	ERR_FAIL_COND_MSG(what != "" && what != "instance" && what != "normal" && what != "depth", "instance, normal, depth, or nothing");
	shown = what;
	if (over) {
		remove_child(over);
		over->queue_free();
		over = nullptr;
	}
	if (ground) {
		ground->set_flat(what == "instance" ? Color(0.13, 0.13, 0.15, 1) : Color(0, 0, 0, 0));
	}
	int at = 0;
	for (auto &[name, model] : models) {
		Ref<ShaderMaterial> flat;
		if (what == "instance") {
			Ref<Shader> code;
			code.instantiate();
			code->set_code("shader_type spatial; render_mode unshaded; uniform float own; varying vec3 c; void vertex() { float k = fract(own * 0.618 + float(INSTANCE_ID) * 0.381966); "
						   "c = 0.35 + 0.6 * clamp(abs(mod(k * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0); } void fragment() { ALBEDO = c; }");
			flat.instantiate();
			flat->set_shader(code);
			flat->set_shader_parameter("own", double(at++));
		}
		for (MultiMeshInstance3D *node : model.nodes) {
			node->set_material_override(flat);
		}
	}
	if (what == "normal" || what == "depth") {
		Ref<Shader> code;
		code.instantiate();
		code->set_code(what == "depth" ?
						"shader_type spatial; render_mode unshaded, fog_disabled, depth_test_disabled, cull_disabled; uniform sampler2D d : hint_depth_texture; uniform float side; void vertex() { POSITION = vec4(VERTEX.xy, 1.0, 1.0); } "
						"void fragment() { float z = texture(d, SCREEN_UV).r; vec4 v = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, z, 1.0); ALBEDO = vec3(pow(1.0 - clamp(-v.z / v.w / side * 1.3, 0.0, 1.0), 2.2)); }" :
						"shader_type spatial; render_mode unshaded, fog_disabled, depth_test_disabled, cull_disabled; uniform sampler2D n : hint_normal_roughness_texture; void vertex() { POSITION = vec4(VERTEX.xy, 1.0, 1.0); } "
						"void fragment() { vec3 v = texture(n, SCREEN_UV).xyz; ALBEDO = pow(v, vec3(2.2)); }");
		Ref<ShaderMaterial> seen;
		seen.instantiate();
		seen->set_shader(code);
		seen->set_shader_parameter("side", side);
		seen->set_render_priority(100);
		Ref<QuadMesh> sheet;
		sheet.instantiate();
		sheet->set_size(Vector2(2, 2));
		sheet->set_material(seen);
		over = memnew(MeshInstance3D);
		over->set_mesh(sheet);
		over->set_extra_cull_margin(16384);
		add_child(over);
	}
}

// The hour and the weather: how high the sun stands and round which way, and what each does to the land's own sky.
struct Hour {
	const char *name;
	double up, round, sun, sky;
	uint32_t warm, top, low;
	double much; // of those colours
};
static const Hour HOURS[] = {
	{ "day", -48, -38, 1, 1, 0xffffffff, 0xffffffff, 0xffffffff, 0 },
	{ "morning", -24, 50, 0.9, 0.9, 0xffd2a0ff, 0x7fb0e8ff, 0xffe6c8ff, 0.6 },
	{ "sunset", -14, -62, 1.0, 0.75, 0xff9a52ff, 0x5a6fae00, 0xffb27cff, 0.8 },
	{ "night", -40, 30, 0.22, 0.35, 0x9fc0ffff, 0x0b1430ff, 0x22345cff, 0.95 },
	{ "overcast", -60, -20, 0.45, 1.1, 0xe6ebf0ff, 0x9aa6b0ff, 0xc2c9cfff, 0.8 },
};

void CommandMap::sky() {
	const Air &air = air_of(about.get("sky", ""));
	const Hour *hour = HOURS;
	for (const Hour &one : HOURS) {
		hour = String(about.get("light", "day")) == one.name ? &one : hour;
	}
	const auto lit = [&](uint32_t own, uint32_t then) { Color c = Color::hex(own).lerp(Color::hex(then), hour->much); c.a = 1; return c; };
	DirectionalLight3D *sun = memnew(DirectionalLight3D);
	sun->set_name("Sun");
	sun->set_rotation_degrees(Vector3(hour->up, hour->round, 0));
	sun->set_color(lit(air.sun, hour->warm));
	sun->set_param(Light3D::PARAM_ENERGY, air.light * 1.3 * hour->sun);
	sun->set_param(Light3D::PARAM_SPECULAR, 0.12); // a glint on the water, not a blaze
	sun->set_shadow(true);
	sun->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, MIN(side * 1.6, 500.0));
	sun->set_param(Light3D::PARAM_SHADOW_BLUR, 1.6);
	sun->set_param(Light3D::PARAM_SIZE, 1.0);
	sun->set_param(Light3D::PARAM_SHADOW_OPACITY, 0.8);
	add_child(sun);
	// its own two colours, soft clouds over the far half of it, and pale below where a model of a land stands on nothing
	Ref<Shader> code;
	code.instantiate();
	code->set_code(R"(shader_type sky;
uniform vec3 top; uniform vec3 low; uniform vec3 under; uniform vec3 cloud; uniform float clouds = 0.5;
float chance(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float rolling(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
	return mix(mix(chance(i), chance(i + vec2(1, 0)), f.x), mix(chance(i + vec2(0, 1)), chance(i + vec2(1, 1)), f.x), f.y); }
float puffs(vec2 p) { float v = 0.0, a = 0.5; for (int k = 0; k < 5; k++) { v += a * rolling(p); p = p * 2.03 + 7.1; a *= 0.5; } return v; }
void sky() {
	float up = EYEDIR.y;
	vec3 c = mix(low, top, pow(clamp(up, 0.0, 1.0), 0.36));
	if (up > 0.0) {
		vec2 p = EYEDIR.xz / (up + 0.16) * 1.3;
		float here = smoothstep(0.62 - clouds * 0.2, 0.8 - clouds * 0.2, puffs(p));
		float lit = clamp(0.75 + 1.2 * (puffs(p) - puffs(p + vec2(0.12, 0.08))), 0.6, 1.1);
		c = mix(c, cloud * lit, here * smoothstep(0.0, 0.12, up) * 0.85);
	} else {
		c = mix(low, under, smoothstep(0.0, -0.5, up));
	}
	COLOR = c * 1.1;
})");
	Ref<ShaderMaterial> paint;
	paint.instantiate();
	paint->set_shader(code);
	const Color low = lit(air.low, hour->low).lerp(lit(air.top, hour->top), 0.22);
	const auto shade = [](const Color &c) { const Color l = c.srgb_to_linear(); return Vector3(l.r, l.g, l.b); };
	paint->set_shader_parameter("top", shade(lit(air.top, hour->top)));
	paint->set_shader_parameter("low", shade(low));
	paint->set_shader_parameter("under", shade(low.lerp(Color::hex(air.earth), 0.12)));
	paint->set_shader_parameter("cloud", shade(low.lerp(Color(1, 1, 1), 0.7)));
	paint->set_shader_parameter("clouds", String(about.get("light", "day")) == "overcast" ? 1.2 : String(about.get("light", "day")) == "night" ? 0.1 : 0.4);
	Ref<Sky> dome;
	dome.instantiate();
	dome->set_material(paint);
	Ref<Environment> look;
	look.instantiate();
	look->set_background(Environment::BG_SKY);
	look->set_sky(dome);
	look->set_ambient_source(Environment::AMBIENT_SOURCE_SKY);
	look->set_ambient_light_energy(air.shade * 0.55 * hour->sky);
	look->set_tonemapper(Environment::TONE_MAPPER_FILMIC);
	look->set_tonemap_white(5.0);
	look->set_tonemap_exposure(1.0);
	look->set_ssao_enabled(true);
	look->set_ssao_radius(2.0);
	look->set_ssao_intensity(1.6);
	look->set_adjustment_enabled(true);
	look->set_adjustment_saturation(1.15);
	look->set_adjustment_contrast(1.1);
	look->set_glow_enabled(true);
	look->set_glow_hdr_bleed_threshold(1.3);
	look->set_glow_hdr_luminance_cap(2.0);
	look->set_glow_intensity(0.5);
	WorldEnvironment *node = memnew(WorldEnvironment);
	node->set_name("Air");
	node->set_environment(look);
	add_child(node);
}

double CommandMap::height(const Vector2 &at) const {
	return ground ? ground->height_at(at + Vector2(side / 2, side / 2)) : 0.0;
}

TypedArray<Transform3D> CommandMap::places(const String &kind) const {
	TypedArray<Transform3D> found;
	for (const auto &[name, model] : models) {
		if (model.kind == kind || name == kind) {
			for (const Transform3D &at : model.places) {
				found.push_back(at);
			}
		}
	}
	return found;
}

// The land, for a CommandPhysics' bodies to stand on.
int64_t CommandMap::add_to(const Ref<RefCounted> &physics) const {
	ERR_FAIL_COND_V_MSG(physics.is_null() || wide < 2, -1, "open a world first, and give a CommandPhysics");
	return physics->call("add_ground", heights, wide, cell, get_position(), true);
}

void CommandMap::_bind_methods() {
	ClassDB::bind_method(D_METHOD("open", "folder"), &CommandMap::open);
	ClassDB::bind_method(D_METHOD("height", "at"), &CommandMap::height);
	ClassDB::bind_method(D_METHOD("get_about"), &CommandMap::get_about);
	ClassDB::bind_method(D_METHOD("get_ground"), &CommandMap::get_ground);
	ClassDB::bind_method(D_METHOD("places", "kind"), &CommandMap::places);
	ClassDB::bind_method(D_METHOD("watch", "folder"), &CommandMap::watch);
	ADD_SIGNAL(MethodInfo("changed"));
	ClassDB::bind_method(D_METHOD("things"), &CommandMap::things);
	ClassDB::bind_method(D_METHOD("add", "thing", "at"), &CommandMap::add);
	ClassDB::bind_method(D_METHOD("move", "thing", "which", "at"), &CommandMap::move);
	ClassDB::bind_method(D_METHOD("remove", "thing", "which"), &CommandMap::remove);
	ClassDB::bind_method(D_METHOD("save"), &CommandMap::save);
	ClassDB::bind_method(D_METHOD("show_as", "what"), &CommandMap::show_as);
	ClassDB::bind_method(D_METHOD("add_to", "physics"), &CommandMap::add_to);
}
