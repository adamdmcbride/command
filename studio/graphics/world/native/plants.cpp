#include "plants.h"

#include "plant.gen.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/time.hpp>

using namespace command;

static Ref<Shader> shaders[4];
static std::vector<CommandPlantMaterial *> all;
static bool air_set = false;
static Vector3 air;
static bool blown_set = false;
static Vector2 blown_by;
static Ref<ImageTexture> gusts;

// Soft noise that repeats, for where the gusts are.
static Ref<ImageTexture> make_gusts() {
	const int N = 128;
	PackedByteArray px;
	px.resize(N * N);
	for (int y = 0; y < N; y++) {
		for (int x = 0; x < N; x++) {
			float sum = 0.0f, high = 0.6f;
			for (int o = 0; o < 3; o++) {
				int n = 4 << o;
				float fx = x * float(n) / N, fy = y * float(n) / N;
				int ix = int(fx), iy = int(fy);
				fx -= ix, fy -= iy;
				fx = fx * fx * fx * (fx * (fx * 6 - 15) + 10);
				fy = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
				auto v = [&](int cx, int cy) { return bits(uint32_t(cx % n) * 8191u ^ uint32_t(cy % n) * 131071u ^ uint32_t(o) * 524287u ^ 77u); };
				sum += high * Math::lerp(Math::lerp(v(ix, iy), v(ix + 1, iy), fx), Math::lerp(v(ix, iy + 1), v(ix + 1, iy + 1), fx), fy);
				high *= 0.5f;
			}
			px.set(y * N + x, uint8_t(Math::clamp(sum / 1.05f, 0.0f, 1.0f) * 255.0f));
		}
	}
	return ImageTexture::create_from_image(Image::create_from_data(N, N, false, Image::FORMAT_R8, px));
}

static Ref<Shader> plant(bool two_sided, bool still) {
	Ref<Shader> &s = shaders[int(two_sided) + 2 * int(still)];
	if (s.is_null()) {
		s = shader_of(plant_shader, (std::string(two_sided ? "render_mode cull_disabled;\n" : "") + (still ? "#define STILL\n" : "")).c_str());
	}
	return s;
}

CommandPlantMaterial::CommandPlantMaterial() {
	if (gusts.is_null()) {
		gusts = make_gusts();
	}
	pick();
	set_shader_parameter("gusts", gusts);
	all.push_back(this);
	if (blown_set) {
		blow(air, blown_by);
	} else if (air_set) {
		set_air(air);
	}
}

CommandPlantMaterial::~CommandPlantMaterial() {
	all.erase(std::find(all.begin(), all.end(), this));
}

void CommandPlantMaterial::pick() {
	Ref<Shader> want = plant(two_sided, strength <= 0.0);
	if (get_shader() != want) {
		set_shader(want);
	}
}

void CommandPlantMaterial::forget() {
	for (Ref<Shader> &s : shaders) {
		s.unref();
	}
	gusts.unref();
}

Ref<CommandPlantMaterial> CommandPlantMaterial::from(const Ref<Material> &material) {
	Ref<CommandPlantMaterial> m = material;
	if (m.is_valid()) {
		return m;
	}
	m.instantiate();
	Ref<BaseMaterial3D> b = material;
	if (b.is_null()) {
		return m;
	}
	m->set_shader_parameter("albedo", b->get_albedo());
	m->set_shader_parameter("roughness", b->get_roughness());
	m->set_shader_parameter("vertex_colour", b->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR));
	if (b->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_valid()) {
		m->set_shader_parameter("albedo_map", b->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
	}
	if (b->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING)) {
		m->set_shader_parameter("normal_map", b->get_texture(BaseMaterial3D::TEXTURE_NORMAL));
		m->set_shader_parameter("normal_depth", b->get_normal_scale());
	}
	if (b->get_transparency() != BaseMaterial3D::TRANSPARENCY_DISABLED) {
		m->set_shader_parameter("cutout", b->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR ? double(b->get_alpha_scissor_threshold()) : 0.5);
	}
	if (b->get_feature(BaseMaterial3D::FEATURE_BACKLIGHT)) {
		m->set_shader_parameter("through_light", b->get_backlight());
	}
	m->set_two_sided(b->get_cull_mode() == BaseMaterial3D::CULL_DISABLED);
	return m;
}

void CommandPlantMaterial::set_two_sided(bool v) {
	two_sided = v;
	pick();
}

// The gusts go on from where they are, at their new pace.
void CommandPlantMaterial::change(const Vector2 &to, double speed) {
	double now = clock >= 0.0 ? clock : Time::get_singleton()->get_ticks_usec() * 1e-6;
	Vector2 w = to.length_squared() > 1e-8f ? to.normalized() : way;
	if (w != way || speed != gust_speed) {
		gone += way * float(gust_speed * now) - w * float(speed * now);
		way = w;
		gust_speed = speed;
		set_shader_parameter("gone", gone);
	}
	set_shader_parameter("wind_way", way);
	set_shader_parameter("gust_speed", gust_speed);
}
void CommandPlantMaterial::set_wind(const Vector2 &to, double v) {
	strength = std::max(0.0, v);
	change(to, gust_speed);
	set_shader_parameter("wind_strength", strength);
	pick();
}
void CommandPlantMaterial::set_air(const Vector3 &wind) {
	Vector2 flat(wind.x, wind.z);
	strength = flat.length() / 20.0;
	change(flat, std::max(2.0f, float(flat.length())));
	set_shader_parameter("wind_strength", strength);
	pick();
}
void CommandPlantMaterial::blow(const Vector3 &wind, const Vector2 &blown) {
	Vector2 flat(wind.x, wind.z);
	strength = flat.length() / 20.0;
	way = strength > 1e-4 ? flat.normalized() : way;
	gust_speed = 0.0;
	gone = blown;
	set_shader_parameter("gone", gone);
	set_shader_parameter("wind_way", way);
	set_shader_parameter("gust_speed", gust_speed);
	set_shader_parameter("wind_strength", strength);
	pick();
}
// The weather's wind, each frame: every plant goes by it.
void command::plants_in_wind(const Vector3 &wind, const Vector3 &blown) {
	air = wind;
	air_set = blown_set = wind != Vector3();
	blown_by = Vector2(blown.x, blown.z);
	for (CommandPlantMaterial *m : all) {
		m->blow(wind, blown_by);
	}
}
Vector3 command::wind_now() { return air_set ? air : Vector3(); }
void CommandPlantMaterial::set_air_everywhere(const Vector3 &wind) {
	blown_set = false;
	air = wind;
	air_set = true;
	RenderingServer::get_singleton()->global_shader_parameter_set("command_wind", Vector4(wind.x * metre, wind.y * metre, wind.z * metre, 0)); // for the grass
	for (CommandPlantMaterial *m : all) {
		m->set_air(wind);
	}
}
void CommandPlantMaterial::set_gusts(double metres, double speed, double amount) {
	set_shader_parameter("gust_size", std::max(0.1, metres));
	change(way, speed);
	set_shader_parameter("gust_amount", Math::clamp(amount, 0.0, 1.0));
}
void CommandPlantMaterial::set_plant(double height, double stiffness, double flutter) {
	set_shader_parameter("plant_height", std::max(0.01, height));
	set_shader_parameter("stiffness", std::max(0.05, stiffness));
	set_shader_parameter("flutter", flutter);
}
void CommandPlantMaterial::set_clock(double seconds) {
	clock = seconds;
	set_shader_parameter("clock", seconds);
}

void CommandPlantMaterial::_bind_methods() {
	ClassDB::bind_static_method("CommandPlantMaterial", D_METHOD("from", "material"), &CommandPlantMaterial::from);
	ClassDB::bind_method(D_METHOD("set_wind", "way", "strength"), &CommandPlantMaterial::set_wind);
	ClassDB::bind_method(D_METHOD("set_air", "wind"), &CommandPlantMaterial::set_air);
	ClassDB::bind_static_method("CommandPlantMaterial", D_METHOD("set_air_everywhere", "wind"), &CommandPlantMaterial::set_air_everywhere);
	ClassDB::bind_method(D_METHOD("set_gusts", "metres", "speed", "amount"), &CommandPlantMaterial::set_gusts);
	ClassDB::bind_method(D_METHOD("set_plant", "height", "stiffness", "flutter"), &CommandPlantMaterial::set_plant, DEFVAL(1.0), DEFVAL(0.3));
	ClassDB::bind_method(D_METHOD("set_two_sided", "on"), &CommandPlantMaterial::set_two_sided);
	ClassDB::bind_method(D_METHOD("set_clock", "seconds"), &CommandPlantMaterial::set_clock);
}
