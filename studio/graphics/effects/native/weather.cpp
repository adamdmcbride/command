// Rain, snow, wind, wet ground and lightning. One weather for a world; it turns into another bit by bit.
#include "stage.h"

namespace command {
void plants_in_wind(const godot::Vector3 &wind, const godot::Vector3 &blown); // world/native/plants.cpp
}

#include <sstream>

#include <godot_cpp/classes/mesh.hpp>

namespace fx {

extern const char *const BUILT_IN_WEATHER;

std::string read_weathers(const std::string &text, std::unordered_map<std::string, Weather> &into) {
	std::string faults, line;
	std::istringstream lines(text);
	Weather *now = nullptr;
	for (int at = 1; std::getline(lines, line); at++) {
		auto fault = [&](const std::string &what) { faults += "line " + std::to_string(at) + ": " + what + "\n"; };
		std::istringstream in(line);
		std::vector<std::string> w;
		for (std::string s; in >> s && s != "#" && (s[0] != '#' || !w.empty());) {
			w.push_back(s);
		}
		if (w.empty()) {
			continue;
		}
		if (w[0] == "weather") {
			now = nullptr;
			if (w.size() != 2) {
				fault("a weather has one name: weather NAME");
			} else {
				now = &(into[w[1]] = Weather());
			}
			continue;
		}
		if (w[0] != "rain" && w[0] != "snow" && w[0] != "wind" && w[0] != "ground" && w[0] != "lightning") {
			fault("no '" + w[0] + "'; there is rain snow wind ground lightning");
			continue;
		}
		if (!now) {
			fault("'" + w[0] + "' comes after a line 'weather NAME'");
			continue;
		}
		struct {
			const char *of, *key;
			float *f, least, most;
			Range *r;
			Color *c;
		} const known[] = {
			{ "rain", "amount", &now->rain, 0, 1 }, { "rain", "speed", &now->rain_speed, 0.5f, 60 }, { "rain", "color", nullptr, 0, 0, nullptr, &now->rain_color },
			{ "snow", "amount", &now->snow, 0, 1 }, { "snow", "speed", &now->snow_speed, 0.1f, 30 }, { "snow", "color", nullptr, 0, 0, nullptr, &now->snow_color },
			{ "wind", "speed", &now->wind, 0, 80 }, { "wind", "way", &now->way, -360, 360 }, { "wind", "gust", &now->gust, 0, 1 },
			{ "ground", "wet", &now->wet, 0, 1 }, { "ground", "puddles", &now->puddles, 0, 1 }, { "ground", "snow", &now->lying, 0, 1 },
			{ "lightning", "every", nullptr, 0, 0, &now->every }, { "lightning", "range", nullptr, 0, 0, &now->range },
			{ "lightning", "bright", &now->bright, 0, 50 }, { "lightning", "color", nullptr, 0, 0, nullptr, &now->bolt },
		};
		if (w[0] == "rain") {
			now->rain = 1;
		} else if (w[0] == "snow") {
			now->snow = 1;
		} else if (w[0] == "wind") {
			now->wind = 6;
		} else if (w[0] == "lightning") {
			now->every = { 4, 9 };
		}
		if (w.size() % 2 == 0) {
			fault("'" + w.back() + "' has no value");
		}
		for (size_t i = 1; i + 1 < w.size(); i += 2) {
			bool found = false;
			std::string all;
			for (auto &k : known) {
				if (w[0] != k.of) {
					continue;
				}
				all += std::string(" ") + k.key;
				if (w[i] != k.key) {
					continue;
				}
				found = true;
				bool ok = k.c ? read_color(w[i + 1], *k.c) : k.r ? read_range(w[i + 1], *k.r) : read_number(w[i + 1], *k.f);
				if (!ok) {
					fault("'" + w[i + 1] + "' is not a " + (k.c ? "colour like #ff8030" : k.r ? "number or a range like 1..2" : "number"));
				} else if (k.f) {
					*k.f = std::clamp(*k.f, k.least, k.most);
				}
			}
			if (!found) {
				fault("no '" + w[i] + "'; " + w[0] + " has" + all);
			}
		}
		if (now->every.b > 0) {
			now->every.a = std::max(now->every.a, 0.05f);
			now->every.b = std::max(now->every.b, 0.05f);
		}
	}
	return faults;
}

std::string Stage::add_weathers(const std::string &text) {
	if (weathers.empty()) {
		read_weathers(BUILT_IN_WEATHER, weathers);
	}
	return read_weathers(text, weathers);
}

bool Stage::turn_weather(const std::string &name, float seconds) { // "" ends it
	Weather to;
	if (!name.empty()) {
		add_weathers("");
		auto it = weathers.find(name);
		if (it == weathers.end()) {
			return false;
		}
		to = it->second;
	}
	// what goes away or comes keeps its looks
	auto same = [](Weather &a, const Weather &b) {
		if (a.rain <= 0) {
			a.rain_speed = b.rain_speed;
			a.rain_color = b.rain_color;
		}
		if (a.snow <= 0) {
			a.snow_speed = b.snow_speed;
			a.snow_color = b.snow_color;
		}
		if (a.wind <= 0) {
			a.way = b.way;
			a.gust = b.gust;
		}
	};
	was = weather;
	same(was, to);
	same(to, was);
	become = to;
	turning = std::max(seconds, 0.0f);
	turned = 0;
	weather_on = true;
	weather_chance = Chance(next_seed());
	if (to.every.b > 0) {
		next_bolt = now + to.every.pick(weather_chance) * 0.5f;
	}
	return true;
}

void Stage::strike_sky(const Vector3 &at, float bright, const Color &c) {
	By was_maker = maker;
	maker = WEATHER;
	Chance k(next_seed());
	Vector3 from = at + Vector3(k.between(-18, 18), k.between(70, 90), k.between(-18, 18));
	float most = std::max(c.r, std::max(c.g, c.b));
	Color hot(c.r / most * bright * 4, c.g / most * bright * 4, c.b / most * bright * 4);
	add_shot(SKY, from, Vector3(), at, hot, 0.22f, 0.4f);
	play("lightning_strike", at, Vector3(0, 1, 0), 1, Color(1, 1, 1), 0);
	flash_color = Color(c.r / most, c.g / most, c.b / most);
	flash_power = std::max(flash_power, bright);
	flash_born = now;
	struck.push_back(at);
	maker = was_maker;
}

// How bright a flash still is: a stroke, and weaker ones down the same path.
static float flicker(float t) {
	auto stroke = [&](float at, float power, float fade) { return t < at ? 0 : power * std::exp(-(t - at) / fade); };
	return t > 0.7f ? 0 : stroke(0, 1, 0.05f) + stroke(0.11f, 0.55f, 0.06f) + stroke(0.24f, 0.35f, 0.09f);
}

void Stage::step_weather(double dt) {
	if (weather_on) {
		turned += float(dt);
		float k = turning > 0 ? std::min(turned / turning, 1.0f) : 1;
		k = k * k * (3 - 2 * k);
		Weather &w = weather;
		auto mix = [&](float a, float b) { return a + (b - a) * k; };
		w.rain = mix(was.rain, become.rain);
		w.snow = mix(was.snow, become.snow);
		w.rain_speed = mix(was.rain_speed, become.rain_speed);
		w.snow_speed = mix(was.snow_speed, become.snow_speed);
		w.rain_color = was.rain_color.lerp(become.rain_color, k);
		w.snow_color = was.snow_color.lerp(become.snow_color, k);
		w.wind = mix(was.wind, become.wind);
		w.way = mix(was.way, become.way);
		w.gust = mix(was.gust, become.gust);
		w.wet = mix(was.wet, become.wet);
		w.puddles = mix(was.puddles, become.puddles);
		w.lying = mix(was.lying, become.lying);
		w.every = become.every;
		w.range = become.range;
		w.bright = become.bright;
		w.bolt = become.bolt;
		if (w.every.b > 0 && now >= next_bolt && eye.known) {
			next_bolt = now + w.every.pick(weather_chance);
			// about the place the eye looks at
			float h = std::max(eye.at.y - floor_height, 0.0f), down = -eye.ahead.y;
			Vector3 seen_at = down > 0.15f ? eye.at + eye.ahead * (h / down) : eye.at + eye.ahead * 80;
			float a = weather_chance.between(0, float(godot::Math::TAU)), r = w.range.pick(weather_chance);
			strike_sky(Vector3(seen_at.x + std::cos(a) * r, floor_height, seen_at.z + std::sin(a) * r), w.bright, w.bolt);
		}
		if (k >= 1 && become.nothing()) {
			weather_on = false;
		}
	}

	// the wind: what the game set and what the weather brings, uneven in strength and way
	Vector3 blow;
	if (weather_on && weather.wind > 0 && shows(WEATHER)) {
		float t = float(std::fmod(now, 4096.0));
		float g = std::sin(t * 0.61f) * 0.5f + std::sin(t * 1.37f + 2) * 0.3f + std::sin(t * 2.9f + 4) * 0.2f;
		float turn = float(Math::deg_to_rad(weather.way)) + weather.gust * 0.25f * std::sin(t * 0.23f + 1);
		blow = Vector3(std::cos(turn), 0, std::sin(turn)) * (weather.wind * (1 + 0.55f * weather.gust * g));
	}
	wind = steady_wind + blow;
	blown += wind * float(dt);
	if (weather_on || wind_told || wind != Vector3()) { // one wind for smoke, plants and the game's own shaders
		wind_told = weather_on || wind != Vector3();
		command::plants_in_wind(wind, blown);
		rs->global_shader_parameter_set("command_wind", Vector4(wind.x * unit, wind.y * unit, wind.z * unit, 0));
		rs->global_shader_parameter_set("command_blown", Vector4(std::fmod(blown.x * unit, 4096.0f), std::fmod(blown.y * unit, 4096.0f), std::fmod(blown.z * unit, 4096.0f), 0));
		rs->global_shader_parameter_set("command_ground", Vector4(weather.wet, weather.puddles, weather.lying, 0));
	}

	// lightning's flash: a sun of its own for a moment
	flash = flash_power > 0 && shows(WEATHER) ? flash_power * flicker(float(now - flash_born)) : 0;
	if (flash_power > 0 && now - flash_born > 0.7) {
		flash_power = 0;
	}
	if (flash > 0.01f) {
		if (!flash_instance.is_valid()) {
			flash_light = rs->directional_light_create();
			flash_instance = rs->instance_create2(flash_light, scenario);
			Basis b;
			b.rows[0] = Vector3(1, 0, 0);
			b.rows[1] = Vector3(0, 0.35f, 0.94f);
			b.rows[2] = Vector3(0, -0.94f, 0.35f);
			rs->instance_set_transform(flash_instance, Transform3D(b, Vector3()));
			rs->light_set_param(flash_light, RenderingServer::LIGHT_PARAM_SPECULAR, 0.3);
		}
		rs->light_set_color(flash_light, flash_color);
		rs->light_set_param(flash_light, RenderingServer::LIGHT_PARAM_ENERGY, flash * 0.9f);
	}
	if (flash_instance.is_valid() && flash_on != (flash > 0.01f)) {
		rs->instance_set_visible(flash_instance, flash > 0.01f);
	}
	if (flash > 0.01f || flash_on) {
		sun_changed = true; // smoke too
	}
	flash_on = flash > 0.01f;

	bool falls = weather_on && shows(WEATHER) && (weather.rain > 0.001f || weather.snow > 0.001f) && eye.known;
	if (falls) {
		make_fall();
		Vector3 rain_way = wind + Vector3(0, -weather.rain_speed, 0), snow_way = wind + Vector3(0, -weather.snow_speed, 0);
		auto on = [&](Vector3 &m, const Vector3 &v) {
			m += v * float(dt);
			for (int i = 0; i < 3; i++) {
				m[i] = std::fmod(m[i], 256.0f);
			}
		};
		on(rain_moved, rain_way);
		on(snow_moved, snow_way);
		rs->multimesh_set_visible_instances(fall_many, int(FALL * fall_share * std::max(weather.rain, weather.snow)));
		auto set = [&](const char *n, const Variant &v) { rs->material_set_param(fall_material, n, v); };
		auto lit = [&](const Color &c) { return Vector3(c.r * (sky.r * 1.4f + sun.r * 0.25f + flash), c.g * (sky.g * 1.4f + sun.g * 0.25f + flash), c.b * (sky.b * 1.4f + sun.b * 0.25f + flash)); };
		set("rain_moved", rain_moved);
		set("snow_moved", snow_moved);
		set("rain_way", rain_way);
		set("rain_color", lit(weather.rain_color));
		set("snow_color", lit(weather.snow_color) * 1.4f);
		set("rain", weather.rain);
		set("snow", weather.snow);
		set("now", std::fmod(now, 512.0));
	}
	if (fall_instance.is_valid() && falls != fall_on) {
		rs->instance_set_visible(fall_instance, falls);
	}
	fall_on = falls;

	bool lies = weather_on && shows(WEATHER) && (weather.wet > 0.001f || weather.lying > 0.001f);
	if (lies) {
		make_ground();
		auto set = [&](const char *n, const Variant &v) { rs->material_set_param(ground_material, n, v); };
		set("wet", weather.wet);
		set("puddles", weather.puddles);
		set("snow", weather.lying);
		set("rain", weather.rain);
		set("sky_color", Vector3(sky.r + flash * 0.1f, sky.g + flash * 0.1f, sky.b + flash * 0.12f));
		set("now", std::fmod(now, 512.0));
	}
	if (ground_instance.is_valid() && lies != ground_on) {
		rs->instance_set_visible(ground_instance, lies);
	}
	ground_on = lies;
}

static RID square(RenderingServer *rs) {
	PackedVector3Array v;
	for (Vector2 c : { Vector2(-1, -1), Vector2(1, -1), Vector2(1, 1), Vector2(-1, -1), Vector2(1, 1), Vector2(-1, 1) }) {
		v.push_back(Vector3(c.x, c.y, 0));
	}
	Array a;
	a.resize(Mesh::ARRAY_MAX);
	a[Mesh::ARRAY_VERTEX] = v;
	RID m = rs->mesh_create();
	rs->mesh_add_surface_from_arrays(m, RenderingServer::PRIMITIVE_TRIANGLES, a);
	return m;
}

// Always in the picture, wherever the eye is.
static void everywhere(RenderingServer *rs, RID instance, RID material) {
	rs->instance_geometry_set_material_override(instance, material);
	rs->instance_geometry_set_cast_shadows_setting(instance, RenderingServer::SHADOW_CASTING_SETTING_OFF);
	rs->instance_set_ignore_culling(instance, true);
	rs->instance_set_custom_aabb(instance, AABB(Vector3(-1e5f, -1e5f, -1e5f), Vector3(2e5f, 2e5f, 2e5f)));
	rs->instance_set_visible(instance, false);
}

void Stage::make_fall() {
	if (fall_instance.is_valid()) {
		return;
	}
	fall_shader.instantiate();
	fall_shader->set_code(String::utf8(shader_text("fall")));
	fall_material = rs->material_create();
	rs->material_set_shader(fall_material, fall_shader->get_rid());
	rs->material_set_render_priority(fall_material, 8);
	rs->material_set_param(fall_material, "unit", unit);
	fall_mesh = square(rs);
	fall_many = rs->multimesh_create();
	rs->multimesh_set_mesh(fall_many, fall_mesh);
	rs->multimesh_allocate_data(fall_many, FALL, RenderingServer::MULTIMESH_TRANSFORM_3D, false, false);
	PackedFloat32Array data;
	data.resize(FALL * 12);
	float *o = data.ptrw();
	Chance c(17);
	for (int i = 0; i < FALL; i++, o += 12) {
		float x = c.unit(), y = c.unit(), z = c.unit();
		put4(o, x, y, z, i % 8 == 0 ? 0 : i % 8 < 4 ? 1 : 2);
		x = c.unit(), y = c.unit(), z = c.unit();
		put4(o + 4, x, 0, y, z);
		put4(o + 8, 0, 0, 0, 0);
	}
	rs->multimesh_set_buffer(fall_many, data);
	rs->multimesh_set_custom_aabb(fall_many, AABB(Vector3(-1e5f, -1e5f, -1e5f), Vector3(2e5f, 2e5f, 2e5f)));
	fall_instance = rs->instance_create2(fall_many, scenario);
	everywhere(rs, fall_instance, fall_material);
}

void Stage::make_ground() {
	if (ground_instance.is_valid()) {
		return;
	}
	ground_shader.instantiate();
	ground_shader->set_code(String::utf8(shader_text("ground")));
	ground_material = rs->material_create();
	rs->material_set_shader(ground_material, ground_shader->get_rid());
	rs->material_set_render_priority(ground_material, -40); // under marks and all else see-through
	rs->material_set_param(ground_material, "unit", unit);
	rs->material_set_param(ground_material, "noise_map", picture(noise, make_noise, 256));
	ground_mesh = square(rs);
	ground_instance = rs->instance_create2(ground_mesh, scenario);
	everywhere(rs, ground_instance, ground_material);
}

void Stage::end_weather() {
	if (wind_told) { // whoever uses it is left in still, dry air
		for (const char *n : { "command_wind", "command_blown", "command_ground" }) {
			rs->global_shader_parameter_set(n, Vector4());
		}
		command::plants_in_wind(Vector3(), Vector3());
	}
	for (RID *r : { &fall_instance, &fall_many, &fall_mesh, &fall_material, &ground_instance, &ground_mesh, &ground_material, &flash_instance, &flash_light }) {
		if (r->is_valid()) {
			rs->free_rid(*r);
		}
		*r = RID();
	}
	fall_shader.unref();
	ground_shader.unref();
}

} // namespace fx
