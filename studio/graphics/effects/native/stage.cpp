#include "stage.h"

#include "../../metre.h"

#include <chrono>

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/viewport.hpp>

namespace fx {
float share = 1; // of their particles that effects make: less on a machine that is too slow (binding/command_steady.cpp)

namespace {

std::vector<Stage *> stages;

void add_square(PackedVector3Array &v, PackedVector2Array &uv, float tag) {
	const Vector3 c[4] = { { -1, -1, 0 }, { 1, -1, 0 }, { 1, 1, 0 }, { -1, 1, 0 } };
	for (int i : { 0, 2, 1, 0, 3, 2 }) {
		v.push_back(c[i]);
		uv.push_back(Vector2(tag, 0));
	}
}

void add_strip(PackedVector3Array &v, int steps) {
	for (int i = 0; i < steps; i++) {
		float a = float(i) / steps, b = float(i + 1) / steps;
		for (Vector3 p : { Vector3(-1, a, 0), Vector3(1, b, 0), Vector3(1, a, 0), Vector3(-1, a, 0), Vector3(-1, b, 0), Vector3(1, b, 0) }) {
			v.push_back(p);
		}
	}
}

// the faces of a solid about the origin, all turned outwards
void add_outward(PackedVector3Array &v, Vector3 a, Vector3 b, Vector3 c) {
	if ((b - a).cross(c - a).dot(a + b + c) > 0) { // the engine's front is clockwise
		std::swap(b, c);
	}
	v.push_back(a);
	v.push_back(b);
	v.push_back(c);
}

std::vector<Vector3> icosahedron() {
	const float t = 1.618034f;
	const Vector3 p[12] = { { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t }, { 0, -1, -t }, { 0, 1, -t },
		{ t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 } };
	const int f[20][3] = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 },
		{ 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 },
		{ 8, 6, 7 }, { 9, 8, 1 } };
	std::vector<Vector3> out;
	for (auto &i : f) {
		for (int k : i) {
			out.push_back(p[k].normalized());
		}
	}
	return out;
}

RID make_mesh(RenderingServer *rs, const PackedVector3Array &v, const PackedVector2Array &uv, bool lit) {
	Array a;
	a.resize(RenderingServer::ARRAY_MAX);
	a[RenderingServer::ARRAY_VERTEX] = v;
	if (!uv.is_empty()) {
		a[RenderingServer::ARRAY_TEX_UV] = uv;
	}
	if (lit) { // flat faces
		PackedVector3Array n;
		for (int i = 0; i < v.size(); i += 3) {
			Vector3 f = (v[i + 2] - v[i]).cross(v[i + 1] - v[i]).normalized();
			for (int k = 0; k < 3; k++) {
				n.push_back(f);
			}
		}
		a[RenderingServer::ARRAY_NORMAL] = n;
	}
	RID m = rs->mesh_create();
	rs->mesh_add_surface_from_arrays(m, RenderingServer::PRIMITIVE_TRIANGLES, a);
	return m;
}

inline Vector3 as3(const Color &c) { return Vector3(c.r, c.g, c.b); }
inline float out_ease(float a) { return 1 - (1 - a) * (1 - a); }

} // namespace

// ---- one stage for each world ----

Stage *Stage::enter(RID scenario) {
	for (Stage *s : stages) {
		if (s->scenario == scenario) {
			s->users++;
			return s;
		}
	}
	Stage *s = new Stage(scenario);
	s->users = 1;
	stages.push_back(s);
	s->set_unit(command::metre);
	if (OS::get_singleton()->get_environment("COMMAND_LIVE") != "0") { // a test's pictures are the same each time
		s->prepare(); // or the first explosion waits for its shaders
	}
	return s;
}

void Stage::leave(Stage *s) {
	if (--s->users == 0) {
		stages.erase(std::find(stages.begin(), stages.end(), s));
		delete s;
	}
}

Stage::Stage(RID p_scenario) : rs(RenderingServer::get_singleton()), scenario(p_scenario) {
	soft.wide = 12;
	// What a weak GPU is held to, by the game's project settings (`ces build pi` writes them): real lights at once, marks on the ground, the share of
	// rain and snow drawn, and whether what reads the screen or the depth (a haze, a mark) is drawn, which splits the picture's pass on a tile GPU.
	if (ProjectSettings *settings = ProjectSettings::get_singleton()) {
		auto number = [&](const char *name, double usual) { return settings->has_setting(name) ? double(settings->get_setting(name)) : usual; };
		max_lamps = std::clamp(int(number("command/limits/lamps", max_lamps)), 0, 256);
		max_scars = std::clamp(int(number("command/limits/scars", max_scars)), 0, 4096);
		fall_share = std::clamp(float(number("command/limits/weather", 1)), 0.0f, 1.0f);
		if (number("command/limits/screen_reads", 1) == 0) {
			off |= 1u << HAZE;
		}
	}
}

Stage::~Stage() {
	for (Layer *l : { &sprites, &lines, &balls, &jets, &ribbons, &bubbles, &marks, &bent, &bits }) {
		l->free(rs);
	}
	end_weather();
	for (RID *r : { &noise, &puffs, &looks.texture }) {
		if (r->is_valid()) {
			rs->free_rid(*r);
		}
	}
	for (Bulb &b : bulbs) {
		rs->free_rid(b.instance);
		rs->free_rid(b.light);
	}
}

void Stage::clear() {
	particles.clear();
	chunks.clear();
	bursts.clear();
	lamps.clear();
	trails.clear();
	shots.clear();
	shields.clear();
	orbs.clear();
	flames.clear();
	hazes.clear();
	weather = was = become = Weather();
	weather_on = false;
	flash_power = 0;
	scar_data.clear();
	scar_count = scar_next = 0;
	scars_changed = true;
}

RID Stage::picture(RID &r, std::vector<uint8_t> (*make)(int), int size) {
	if (!r.is_valid()) {
		std::vector<uint8_t> px = make(size);
		PackedByteArray b;
		b.resize(int64_t(px.size()));
		std::memcpy(b.ptrw(), px.data(), px.size());
		Ref<Image> i = Image::create_from_data(size, size, false, Image::FORMAT_RGBA8, b);
		i->generate_mipmaps();
		r = rs->texture_2d_create(i);
	}
	return r;
}

// A layer is made the first time something needs it.
Layer &Stage::need(Layer &l, const char *name) {
	if (l.made()) {
		return l;
	}
	PackedVector3Array v;
	PackedVector2Array uv;
	int priority = 0;
	bool lit = false;
	if (&l == &sprites) {
		l.wide = 12;
	}
	if (&l == &ribbons) {
		add_strip(v, 6);
		priority = -5;
	} else if (&l == &bubbles) { // a ball of 80 triangles
		std::vector<Vector3> f = icosahedron();
		for (size_t i = 0; i < f.size(); i += 3) {
			Vector3 a = f[i], b = f[i + 1], c = f[i + 2];
			Vector3 ab = (a + b).normalized(), bc = (b + c).normalized(), ca = (c + a).normalized();
			add_outward(v, a, ab, ca);
			add_outward(v, ab, b, bc);
			add_outward(v, ca, bc, c);
			add_outward(v, ab, bc, ca);
		}
		priority = 10;
	} else if (&l == &marks) {
		for (int axis = 0; axis < 3; axis++) {
			for (float s : { -1.0f, 1.0f }) {
				Vector3 c[4];
				for (int i = 0; i < 4; i++) {
					float a = i == 0 || i == 3 ? -1 : 1, b = i < 2 ? -1 : 1;
					c[i][axis] = s;
					c[i][(axis + 1) % 3] = a;
					c[i][(axis + 2) % 3] = b;
				}
				add_outward(v, c[0], c[1], c[2]);
				add_outward(v, c[0], c[2], c[3]);
			}
		}
		priority = -30;
	} else if (&l == &bits) {
		std::vector<Vector3> f = icosahedron();
		for (Vector3 &p : f) { // the same lump at the same corner, whichever face it is in
			uint64_t h = scramble(uint64_t(int64_t(std::round(p.x * 100)) * 73856093 ^ int64_t(std::round(p.y * 100)) * 19349663 ^ int64_t(std::round(p.z * 100)) * 83492791));
			p *= 0.6f + 0.55f * float(h & 0xffff) / 65536;
		}
		for (size_t i = 0; i < f.size(); i += 3) {
			add_outward(v, f[i], f[i + 1], f[i + 2]);
		}
		lit = true;
	} else {
		add_square(v, uv, 0);
		if (&l == &jets) {
			add_square(v, uv, 1);
			priority = 5;
		} else if (&l == &lines) {
			priority = 6;
		} else if (&l == &balls) {
			priority = 7;
		} else if (&l == &bent) {
			priority = -20;
		}
	}
	l.make(rs, scenario, String::utf8(shader_text(name)), make_mesh(rs, v, uv, lit), priority);
	if (lit) {
		rs->instance_geometry_set_cast_shadows_setting(l.instance, RenderingServer::SHADOW_CASTING_SETTING_ON);
	} else {
		rs->material_set_param(l.material, "noise_map", picture(noise, make_noise, 256));
	}
	if (&l == &sprites) {
		rs->material_set_param(l.material, "puff_map", picture(puffs, make_puffs, 512));
		looks.changed = true;
	}
	if (&l == &marks && scar_picture.is_valid()) {
		set_scar_picture(scar_picture);
	}
	sun_changed = true;
	if (!lit) {
		rs->material_set_param(l.material, "unit", unit);
	}
	l.unit = unit;
	l.begin();
	return l;
}

void Stage::look(Node *from) {
	eye = Eye();
	Viewport *view = from->get_viewport();
	Camera3D *cam = view ? view->get_camera_3d() : nullptr;
	if (!cam) {
		return;
	}
	eye.known = true;
	eye.at = cam->get_global_position() / unit;
	eye.ahead = -cam->get_global_transform().basis.get_column(2).normalized();
	TypedArray<Plane> f = cam->get_frustum();
	for (int i = 0; i < f.size() && i < 6; i++) {
		Plane p = f[i];
		p.d /= unit;
		eye.planes[eye.plane_count++] = p;
	}
	float height = std::max(1.0f, float(view->get_visible_rect().size.y));
	eye.pixel = 2 * std::tan(float(Math::deg_to_rad(cam->get_fov())) * 0.5f) / height;
	if (cam->get_projection() != Camera3D::PROJECTION_PERSPECTIVE) {
		eye.pixel = 0;
	}
}

void Stage::update(Node *from, double dt) {
	uint64_t f = Engine::get_singleton()->get_process_frames();
	if (f == frame) {
		return; // another of the effect classes already did it
	}
	frame = f;
	auto start = std::chrono::steady_clock::now();
	now += dt;
	look(from);
	step_weather(dt);
	for (Layer *l : { &sprites, &lines, &balls, &jets, &ribbons, &bubbles, &bent, &bits }) {
		l->begin();
	}
	soft.clear();
	cords.clear();
	sort_looks();
	step_bursts();
	maker = SHOTS;
	step_shots(dt);
	maker = BLASTS;
	draw_arcs();
	draw_particles();
	draw_chunks();
	draw_trails();

	flames.each([&](Flame &j, size_t) {
		float reach = j.length * 1.3f + j.radius * 3;
		if (shows(FLAMES) && j.power > 0.01f && eye.sees(j.at, reach)) {
			float *o = need(jets, "flame").add(j.at, reach);
			put3(o, j.at, j.radius);
			put3(o + 4, j.way * j.length, float(j.style));
			put4(o + 8, j.seed, float(std::fmod(now + j.seed * 37, 512.0)), j.power, 0);
			put4(o + 12, j.color.r, j.color.g, j.color.b, 1);
			put4(o + 16, j.outer.r, j.outer.g, j.outer.b, 0);
		}
		return true;
	});
	orbs.each([&](Orb &b, size_t) {
		if (shows(ORBS) && eye.sees(b.at, b.radius * 2.4f)) {
			float *o = need(balls, "orb").add(b.at, b.radius * 3.4f);
			put3(o, b.at, b.radius);
			put4(o + 4, 0, 0, 0, 0);
			put4(o + 8, b.seed, float(std::fmod(now - b.born, 512.0)), b.energy, 0);
			put4(o + 12, b.color.r, b.color.g, b.color.b, b.color.a);
			put4(o + 16, b.second.r, b.second.g, b.second.b, 0);
		}
		return true;
	});
	hazes.each([&](Haze &h, size_t) {
		float age = h.life > 0 ? float(now - h.born) / h.life : 0;
		if (age >= 1) {
			return false;
		}
		float size = h.style == 1 ? h.size * out_ease(age) : h.size, reach = size * 1.5f + h.way.length();
		if (shows(h.by) && shows(HAZE) && eye.sees(h.at, reach)) {
			float *o = need(bent, "haze").add(h.at, reach);
			put3(o, h.at, std::max(size, 0.01f));
			put3(o + 4, h.way, float(h.style));
			put4(o + 8, h.seed, age, h.strength, float(std::fmod(now, 512.0)));
			put4(o + 12, 1, 1, 1, 1);
			put4(o + 16, 0, 0, 0, 0);
		}
		return true;
	});
	shields.each([&](Shield &s, size_t) {
		s.open = std::clamp(s.open + float(dt) * (s.closing ? -3.0f : 2.5f), 0.0f, 1.0f);
		if (s.closing && s.open <= 0) {
			return false;
		}
		if (shows(SHIELDS) && eye.sees(s.at, s.radius * 1.2f)) {
			float *o = need(bubbles, "shield").add(s.at, s.radius * 1.2f);
			put3(o, s.at, s.radius);
			for (int i = 0; i < 4; i++) {
				float age = float(now - s.hits[i].born) / 0.9f;
				o[4 + i] = pack_direction(s.hits[i].way);
				o[8 + i] = age < 1 ? std::floor(std::clamp(s.hits[i].power, 0.0f, 4.0f) * 255) + std::clamp(age, 0.0f, 0.999f) : 0;
			}
			put4(o + 12, s.color.r, s.color.g, s.color.b, s.strength);
			put4(o + 16, s.weak.r, s.weak.g, s.weak.b, std::floor(s.seed * 100) + std::min(s.open, 0.999f));
		}
		return true;
	});
	draw_lamps();
	send(soft, sprites, "sprite");
	if (looks.changed && sprites.made()) {
		looks.changed = false;
		looks.texels.resize(Looks::MOST * 8);
		PackedByteArray b;
		b.resize(int64_t(looks.texels.size() * sizeof(float)));
		std::memcpy(b.ptrw(), looks.texels.data(), b.size());
		Ref<Image> i = Image::create_from_data(Looks::WIDE, Looks::MOST * 2 / Looks::WIDE, false, Image::FORMAT_RGBAF, b);
		if (looks.texture.is_valid()) {
			rs->texture_2d_update(looks.texture, i, 0);
		} else {
			looks.texture = rs->texture_2d_create(i);
			rs->material_set_param(sprites.material, "look_map", looks.texture);
		}
	}
	send(cords, ribbons, "trail");

	// marks on the ground are sent only when there is a new one; they fade by the clock
	if (scar_count && now > scars_until) { // those that are done are let go
		int kept = 0;
		scar_by_other.clear();
		scars_until = 1e30;
		for (int k = 0; k < scar_count; k++) {
			int i = (scar_next + 1 + k) % scar_count; // oldest first
			float ends = scar_data[i * 20 + 8] + scar_data[i * 20 + 9];
			if (ends > now) {
				scars_until = std::min(scars_until, double(ends));
				scar_other.resize((kept + 1) * 20);
				std::memcpy(&scar_other[kept++ * 20], &scar_data[i * 20], 80);
				scar_by_other.push_back(scar_by[i]);
			}
		}
		scar_other.resize(kept * 20);
		scar_data.swap(scar_other);
		scar_by.swap(scar_by_other);
		scar_count = kept;
		scar_next = std::max(kept - 1, 0);
		scars_until = std::max(scars_until, now + 0.5); // not for each one by itself
		scars_changed = true;
	}
	if (scars_changed) {
		scars_changed = false;
		marks.begin();
		for (int i = 0; i < scar_count; i++) {
			const float *s = &scar_data[i * 20];
			if (!shows(By(scar_by[i])) || !shows(SCARS)) {
				continue;
			}
			std::memcpy(need(marks, "scar").add(Vector3(s[0], s[1], s[2]), s[3] * 1.5f), s, 80);
		}
		marks.end(rs);
	}
	if (marks.made()) {
		rs->material_set_param(marks.material, "now", now);
	}
	if (bubbles.made()) {
		rs->material_set_param(bubbles.material, "now", std::fmod(now, 512.0));
	}
	if (sun_changed) {
		sun_changed = false;
		for (Layer *l : { &sprites, &ribbons, &marks }) {
			if (l->made()) {
				rs->material_set_param(l->material, "sun_direction", sun_way);
				rs->material_set_param(l->material, "sun_color", as3(sun));
				rs->material_set_param(l->material, "sky_color", as3(Color(sky.r + flash * 0.4f, sky.g + flash * 0.4f, sky.b + flash * 0.4f)));
			}
		}
	}
	for (Layer *l : { &sprites, &lines, &balls, &jets, &ribbons, &bubbles, &bent, &bits }) {
		l->end(rs);
	}
	cpu_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// ---- colours of sprites ----

int Stage::look_of(const Color &hot, const Color &cold) {
	const float v[8] = { hot.r, hot.g, hot.b, hot.a, cold.r, cold.g, cold.b, cold.a };
	std::string key(reinterpret_cast<const char *>(v), sizeof(v));
	auto it = looks.known.find(key);
	if (it != looks.known.end()) {
		return it->second;
	}
	int i = int(looks.known.size());
	if (i >= Looks::MOST) { // a game that really has thousands at once
		return Looks::MOST - 1;
	}
	looks.known.emplace(std::move(key), i);
	looks.texels.resize(std::max(looks.texels.size(), size_t(i + 1) * 8));
	std::memcpy(&looks.texels[i * 8], v, sizeof(v));
	looks.changed = true;
	return i;
}

// When the picture of colours is nearly full, only those still in use stay.
void Stage::sort_looks() {
	if (int(looks.known.size()) < Looks::MOST * 3 / 4) {
		return;
	}
	std::vector<float> was;
	was.swap(looks.texels);
	looks.known.clear();
	std::unordered_map<int, int> moved;
	for (size_t i = 0; i < particles.n; i++) {
		auto it = moved.find(particles[i].look);
		if (it == moved.end()) {
			const float *v = &was[particles[i].look * 8];
			it = moved.emplace(particles[i].look, look_of(Color(v[0], v[1], v[2], v[3]), Color(v[4], v[5], v[6], v[7]))).first;
		}
		particles[i].look = it->second;
	}
	bursts.each([](Burst &b, size_t) {
		std::fill(b.look, b.look + 16, -1);
		return true;
	});
	shots.each([](Shot &s, size_t) {
		s.look = -1;
		return true;
	});
}

// ---- far to near ----

size_t Stage::Sorted::sort() { // by 16 bits of distance, 8 at a time; what is equally far stays in order
	uint32_t count[Crew::PARTS][256];
	size_t n = keys.n;
	other.clear();
	other.grow(n);
	order.clear();
	order.grow(n);
	auto starts = [&](int parts) {
		uint32_t sum = 0;
		for (int v = 0; v < 256; v++) {
			for (int k = 0; k < parts; k++) {
				uint32_t c = count[k][v];
				count[k][v] = sum;
				sum += c;
			}
		}
		return sum;
	};
	int parts = Crew::parts(n, 4000);
	Crew::share(n, parts, [&](int k, size_t from, size_t to) {
		std::memset(count[k], 0, sizeof(count[k]));
		for (size_t i = from; i < to; i++) {
			count[k][keys[i] & 255] += keys[i] != HOLE;
		}
	});
	size_t there = starts(parts);
	Crew::share(n, parts, [&](int k, size_t from, size_t to) {
		for (size_t i = from; i < to; i++) {
			if (keys[i] != HOLE) {
				other[count[k][keys[i] & 255]++] = uint64_t(keys[i]) << 32 | i;
			}
		}
	});
	parts = Crew::parts(there, 4000);
	Crew::share(there, parts, [&](int k, size_t from, size_t to) {
		std::memset(count[k], 0, sizeof(count[k]));
		for (size_t i = from; i < to; i++) {
			count[k][other[i] >> 40 & 255]++;
		}
	});
	starts(parts);
	Crew::share(there, parts, [&](int k, size_t from, size_t to) {
		for (size_t i = from; i < to; i++) {
			order[count[k][other[i] >> 40 & 255]++] = other[i];
		}
	});
	return there;
}

void Stage::send(Sorted &s, Layer &l, const char *name) {
	size_t n = s.keys.n ? s.sort() : 0;
	if (n == 0) {
		return;
	}
	need(l, name);
	l.make_room(int(n));
	l.used = int(n);
	int parts = Crew::parts(n, 2000);
	Vector3 low[Crew::PARTS], high[Crew::PARTS];
	Crew::share(n, parts, [&](int k, size_t from, size_t to) {
		Vector3 a(1e30f, 1e30f, 1e30f), b = -a;
		for (size_t i = from; i < to; i++) {
			const float *d = &s.data[(s.order[i] & 0xffffffff) * s.wide];
			Vector3 at(d[0], d[1], d[2]);
			a = a.min(at);
			b = b.max(at);
			std::memcpy(l.out + i * s.wide, d, s.wide * sizeof(float));
		}
		low[k] = a;
		high[k] = b;
	});
	for (int k = 1; k < parts; k++) {
		low[0] = low[0].min(low[k]);
		high[0] = high[0].max(high[k]);
	}
	Vector3 r(s.reach, s.reach, s.reach);
	l.low = low[0] - r;
	l.high = high[0] + r;
}

// one sprite into 12 floats; false when there is nothing to see
bool Stage::sprite_at(float *o, uint32_t &key, float &most, const Vector3 &at, float size, const Vector3 &way, float turn, int shape, float age, float seed, float wear, int look) const {
	float far = (at - eye.at).dot(eye.ahead), long_ = shape == 2 ? way.length() : 0, reach = size + long_;
	if ((eye.known && std::max(size, (shape == 2 ? long_ : shape == 4 ? 1.0f : 0.0f) * 0.5f) < 0.12f * eye.pixel * far) || !eye.sees(at, reach)) {
		key = Sorted::HOLE;
		return false;
	}
	key = Sorted::key(far);
	most = std::max(most, reach);
	put3(o, at, size);
	put3(o + 4, way, turn);
	put4(o + 8, float(shape + 8 * look), age, seed, wear);
	return true;
}

void Stage::draw_sprite(const Vector3 &at, float size, const Vector3 &way, float turn, int shape, float age, float seed, float wear, int look) {
	size_t i = soft.keep(1);
	sprite_at(&soft.data[i * 12], soft.keys[i], soft.reach, at, size, way, turn, shape, age, seed, wear, look);
}

void Stage::draw_line(const Vector3 &a, const Vector3 &b, float w, int style, float seed, float age, float left, const Color &c) {
	Vector3 middle = (a + b) * 0.5f;
	float reach = a.distance_to(b) * 0.5f + w * 2 + eye.pixel * 4 * a.distance_to(eye.at);
	if (!eye.sees(middle, reach)) {
		return;
	}
	float *o = need(lines, "line").add(middle, reach);
	put3(o, a, w);
	put3(o + 4, b, float(style));
	put4(o + 8, seed, age, left, 0);
	put4(o + 12, c.r, c.g, c.b, c.a);
	put4(o + 16, 0, 0, 0, 0);
}

// one piece of ribbon into 20 floats; its directions are packed already
void Stage::cord_at(float *o, uint32_t &key, float &most, const Vector3 &a, const Vector3 &b, float wa, float wb, float da, float db, float aa, float ab, float fa, float fb, int style, float seed, const Color &c) const {
	put3(o, a, wa);
	put3(o + 4, b, wb);
	put4(o + 8, da, db, aa, ab);
	put4(o + 12, c.r, c.g, c.b, c.a);
	float base = std::floor(fa / 64) * 64;
	put4(o + 16, fa - base, fb - base, float(style), seed);
	cord_key(o, key, most);
}

// how far away a piece is, and whether it is seen at all
void Stage::cord_key(const float *o, uint32_t &key, float &most) const {
	Vector3 a(o[0], o[1], o[2]), b(o[4], o[5], o[6]), middle = (a + b) * 0.5f;
	float reach = a.distance_to(b) * 0.7f + std::max(o[3], o[7]) * 1.5f;
	if (!eye.sees(middle, reach)) {
		key = Sorted::HOLE;
		return;
	}
	key = Sorted::key((middle - eye.at).dot(eye.ahead));
	most = std::max(most, reach * 2);
}

// ---- described effects ----

std::string Stage::add_recipes(const std::string &text) {
	std::vector<Recipe> got;
	std::string faults = read_recipes(text, got);
	for (Recipe &r : got) {
		auto was = recipe_of.find(r.name);
		if (was != recipe_of.end()) {
			for (size_t i = 0; i < bursts.items.size(); i++) { // those going on with the old one end
				if (bursts.live[i] && bursts.items[i].recipe == was->second) {
					bursts.drop(i);
				}
			}
			recipes[was->second] = r;
		} else {
			recipe_of[r.name] = int(recipes.size());
			recipes.push_back(r);
		}
	}
	return faults;
}

int64_t Stage::play(const std::string &name, const Vector3 &at, const Vector3 &way, float scale, const Color &tint, uint64_t p_seed) {
	if (recipes.empty()) {
		std::vector<Recipe> none;
		add_recipes(BUILT_IN_RECIPES);
	}
	auto it = recipe_of.find(name);
	if (it == recipe_of.end()) {
		return 0;
	}
	Burst b;
	b.recipe = it->second;
	b.at = at;
	b.way = way.length_squared() > 1e-8f ? way.normalized() : Vector3(0, 1, 0);
	b.scale = scale;
	b.strength = 1;
	b.tint = tint;
	b.seed = p_seed ? scramble(p_seed) : next_seed();
	b.born = now;
	b.stopped = false;
	b.by = maker;
	for (int i = 0; i < 16; i++) {
		b.next[i] = 0;
		b.look[i] = -1;
	}
	return bursts.add(b);
}

void Stage::step_bursts() {
	// a fault in a game must not fill the memory
	const size_t most = 400000;
	fills.clear();
	bursts.each([&](Burst &b, size_t) {
		const Recipe &r = recipes[b.recipe];
		float age = float(now - b.born);
		bool going = false;
		for (size_t i = 0; i < r.parts.size(); i++) {
			const Part &p = r.parts[i];
			if (b.next[i] < 0) {
				continue;
			}
			uint64_t s = scramble(b.seed + i * 7919);
			if (p.rate <= 0) {
				if (age >= p.delay) {
					Chance c(s);
					int n = int(std::lround(p.count.pick(c)));
					n = share < 1 ? std::max(std::min(n, 1), int(std::lround(n * share))) : n;
					if (particles.n + n <= most) {
						spawn(b, i, b.born + p.delay, n, c);
					}
					b.next[i] = -1;
				} else {
					going = true;
				}
				continue;
			}
			float end = b.stopped ? -1 : p.during > 0 ? std::min(age, p.delay + p.during) : age;
			float step = 1 / (p.rate * share * std::max(b.strength, 0.01f));
			if (b.next[i] == 0) {
				b.next[i] = p.delay + step * 0.5f;
			}
			for (int k = 0; b.next[i] <= end && particles.size() < most; k++) {
				if (k == 500) { // after a long stop, not all that was missed
					b.next[i] = end + step;
					break;
				}
				Chance c(s ^ scramble(uint64_t(std::lround(b.next[i] * 4096))));
				spawn(b, i, b.born + b.next[i], 1, c);
				b.next[i] += step;
			}
			going = going || (!b.stopped && (p.during <= 0 || age < p.delay + p.during));
		}
		return going;
	});
	Crew::share(fills.size(), Crew::parts(fills.size(), 64), [&](int, size_t from, size_t to) {
		for (size_t i = from; i < to; i++) {
			fill(fills[i]);
		}
	});
}

// So many pieces of one part of an effect. Lights, marks and bent air are made now; what there can be thousands of is made by `fill`.
void Stage::spawn(Burst &b, size_t part, double born, int count, Chance &c) {
	const Part &p = recipes[b.recipe].parts[part];
	if (count <= 0 || !shows(b.by)) {
		return;
	}
	maker = b.by;
	if (p.make == Make::LIGHT || p.make == Make::SCAR || p.make == Make::HAZE) {
		for (int i = 0; i < count; i++) {
			float life = p.life.pick(c), scale = b.scale;
			if (p.make == Make::LIGHT) {
				add_lamp(b.at + b.way * (0.5f * scale), Color(p.color.r * b.tint.r, p.color.g * b.tint.g, p.color.b * b.tint.b), p.range * scale, p.bright, 0, life);
			} else if (p.make == Make::SCAR) {
				add_scar(b.at, b.way, p.size.pick(c) * scale, life, Color(p.smoke.r, p.smoke.g, p.smoke.b, p.opacity),
						Color(p.color.r * b.tint.r * p.bright, p.color.g * b.tint.g * p.bright, p.color.b * b.tint.b * p.bright), p.heat);
			} else {
				add_haze(b.at, Vector3(), p.size.pick(c) * scale, p.strength, 1, life);
			}
		}
		return;
	}
	Fill f{ &p, b.at, b.way, b.tint, b.scale, born, c, count, 0, b.by, 0 };
	if (p.make == Make::DEBRIS) {
		f.base = chunks.n;
		chunks.grow(count);
	} else {
		if (b.look[part] < 0) {
			b.look[part] = look_of(Color(p.color.r * b.tint.r * p.bright, p.color.g * b.tint.g * p.bright, p.color.b * b.tint.b * p.bright, p.opacity), Color(p.smoke.r, p.smoke.g, p.smoke.b, p.heat));
		}
		f.look = b.look[part];
		f.base = particles.n;
		particles.grow(count);
	}
	fills.push_back(f);
}

void Stage::fill(Fill &b) {
	const Part &p = *b.part;
	Chance &c = b.chance;
	const Vector3 at = b.at;
	const float scale = b.scale;
	const double born = b.born;
	for (int one = 0; one < b.count; one++) {
	float life = p.life.pick(c);
	Vector3 way = p.flat ? Vector3() : c.cone(b.way, p.spread);
	if (p.flat) { // along the ground
		Vector3 a = (std::abs(b.way.y) < 0.99f ? b.way.cross(Vector3(0, 1, 0)) : Vector3(1, 0, 0)).normalized(), d = b.way.cross(a);
		float t = c.between(0, float(godot::Math::TAU));
		way = a * std::cos(t) + d * std::sin(t) + b.way * c.between(0.02f, 0.2f);
	}
	// upwards of the ground it stands on
	if (p.radius > 0 || p.spread >= 180) {
		float up = way.dot(b.way);
		if (up < 0 && !p.flat) {
			way -= b.way * (2 * up);
		}
	}
	Vector3 place = at + way * (p.radius * scale * c.unit());
	Vector3 velocity = (way * p.speed.pick(c) + b.way * p.up) * scale;
	float size = p.size.pick(c) * scale;
	if (p.make == Make::DEBRIS) {
		Chunk k;
		k.at = place;
		k.velocity = velocity;
		k.axis = c.way();
		k.shape = Vector3(c.between(0.6f, 1.3f), c.between(0.4f, 1), c.between(0.6f, 1.3f)) * size;
		k.color = p.smoke;
		k.glow = Color(p.color.r, p.color.g, p.color.b, p.heat * c.unit());
		k.born = born;
		k.by = b.by;
		k.life = life;
		k.floor = at.y + size * 0.3f;
		k.spin = p.spin.pick(c);
		k.gravity = p.gravity * scale;
		chunks[b.base + one] = k;
		continue;
	}
	Particle q;
	q.at = place;
	q.velocity = velocity;
	q.plane = p.make == Make::SHOCK ? b.way : Vector3();
	q.look = b.look;
	q.by = b.by;
	q.born = born;
	q.blown = blown - wind * float(now - born);
	q.life = life;
	q.from = size;
	q.to = size * p.grow;
	q.turn = c.between(0, float(godot::Math::TAU));
	q.spin = p.spin.pick(c);
	q.gravity = p.gravity * scale;
	q.drag = p.drag;
	q.seed = c.unit();
	q.wear = p.make == Make::FIRE || p.make == Make::SMOKE || p.make == Make::DUST ? p.wear : 1; // for others, how much is left
	q.stretch = p.stretch;
	switch (p.make) {
		case Make::FLASH:
			q.shape = 1;
			break;
		case Make::SPARKS:
			q.shape = 2;
			break;
		case Make::EMBERS:
			q.shape = 3;
			break;
		case Make::SHOCK:
			q.shape = 4;
			q.at += b.way * (0.15f * scale);
			break;
		default:
			q.shape = 0;
	}
	particles[b.base + one] = q;
	}
}

// Forgets the first things whose time is over, keeping the rest in order, when that is worth it.
template <class T>
static void tidy(Pile<T> &all, double now, size_t dead) {
	if (dead == 0 || (dead < all.n && dead * 4 < all.n)) {
		return;
	}
	size_t keep = 0;
	for (size_t i = 0; i < all.n; i++) {
		if (now - all[i].born < all[i].life) {
			if (keep != i) {
				all[keep] = all[i];
			}
			keep++;
		}
	}
	all.n = keep;
}

void Stage::draw_particles() {
	size_t n = particles.n;
	if (n == 0) {
		return;
	}
	size_t base = soft.keep(n);
	int parts = Crew::parts(n, 1500);
	size_t dead[Crew::PARTS];
	float reach[Crew::PARTS];
	Crew::share(n, parts, [&](int part, size_t from, size_t to) {
		size_t gone_by = 0;
		float far = 0;
		for (size_t i = from; i < to; i++) {
			const Particle &p = particles[i];
			uint32_t &key = soft.keys[base + i];
			float t = float(now - p.born), age = t / p.life;
			if (age >= 1) {
				key = Sorted::HOLE;
				gone_by++;
				continue;
			}
			if (!shows(p.by)) {
				key = Sorted::HOLE;
				continue;
			}
			// Slowed by the air until it goes as fast as the wind; worked out from its start, so it is the same however often it is drawn.
			float k = std::max(p.drag, 0.02f), gone = std::exp(-k * t), f = (1 - gone) / k;
			Vector3 at = p.at + p.velocity * f;
			if (p.shape == 0 || p.shape == 3) {
				at += (blown - p.blown) * (t > 1e-6f ? (t - f) / t : 0);
			}
			at.y -= p.gravity * (t - f) / k;
			Vector3 way = p.plane;
			if (p.shape == 2) {
				Vector3 v = p.velocity * gone;
				v.y -= p.gravity * f;
				way = v * p.stretch;
			}
			float size = p.from + (p.to - p.from) * out_ease(age);
			sprite_at(&soft.data[(base + i) * 12], key, far, at, size, way, p.turn + p.spin * t, p.shape, std::max(age, 0.0f), p.seed, p.wear, p.look);
		}
		dead[part] = gone_by;
		reach[part] = far;
	});
	size_t all = 0;
	for (int k = 0; k < parts; k++) {
		all += dead[k];
		soft.reach = std::max(soft.reach, reach[k]);
	}
	tidy(particles, now, all);
}

void Stage::draw_chunks() {
	size_t n = chunks.n;
	if (n == 0) {
		return;
	}
	scratch.clear();
	scratch.grow(n * 20);
	seen.clear();
	seen.grow(n);
	int parts = Crew::parts(n, 500);
	size_t dead[Crew::PARTS];
	Crew::share(n, parts, [&](int part, size_t from, size_t to) {
		size_t over = 0;
		for (size_t i = from; i < to; i++) {
			const Chunk &c = chunks[i];
			float t = float(now - c.born), age = t / c.life;
			seen[i] = 0;
			if (age >= 1) {
				over++;
				continue;
			}
			if (!shows(c.by)) {
				continue;
			}
			// up to four hops on level ground
			Vector3 at = c.at, v = c.velocity;
			float g = std::max(c.gravity, 0.1f), left = t, air = 0;
			for (int hop = 0; hop < 4 && left > 0; hop++) {
				float h = std::max(at.y - c.floor, 0.0f);
				float until = (v.y + std::sqrt(std::max(v.y * v.y + 2 * g * h, 0.0f))) / g;
				float s = std::min(left, until);
				at += Vector3(v.x * s, v.y * s - 0.5f * g * s * s, v.z * s);
				left -= s;
				air += s;
				if (left > 0) {
					at.y = c.floor;
					v = Vector3(v.x * 0.55f, std::abs(v.y - g * until) * 0.38f, v.z * 0.55f);
				}
			}
			float size = 1 - std::clamp((age - 0.8f) / 0.2f, 0.0f, 1.0f), reach = c.shape.length() * 1.2f;
			if ((eye.known && reach <= 0.3f * eye.pixel * (at - eye.at).dot(eye.ahead)) || !eye.sees(at, reach)) {
				continue;
			}
			seen[i] = 1;
			Basis b = Basis(c.axis, c.spin * air) * Basis::from_scale(c.shape * std::max(size, 0.01f));
			float *o = &scratch[i * 20];
			for (int r = 0; r < 3; r++) {
				put3(o + r * 4, b.rows[r], at[r]);
			}
			float hot = c.glow.a * std::exp(-t * 2.2f) * 3;
			put4(o + 12, c.color.r, c.color.g, c.color.b, 1);
			put4(o + 16, c.glow.r * hot, c.glow.g * hot * 0.8f, c.glow.b * hot * 0.6f, 0);
		}
		dead[part] = over;
	});
	for (size_t i = 0; i < n; i++) {
		if (seen[i]) {
			const float *o = &scratch[i * 20];
			float *to = need(bits, "debris").add(Vector3(o[3], o[7], o[11]), chunks[i].shape.length() * 1.2f);
			for (int k = 0; k < 12; k++) {
				to[k] = o[k] * unit; // the engine itself places these
			}
			std::memcpy(to + 12, o + 12, 32);
		}
	}
	size_t all = 0;
	for (int k = 0; k < parts; k++) {
		all += dead[k];
	}
	tidy(chunks, now, all);
}

// ---- lights ----

int64_t Stage::add_lamp(const Vector3 &at, const Color &c, float range, float energy, float flicker, float life) {
	Lamp l;
	l.at = at;
	l.color = c;
	l.range = range;
	l.energy = energy;
	l.flicker = flicker;
	l.life = life;
	l.fade = 0.3f;
	l.by = maker;
	l.born = now;
	l.let_go = -1;
	l.seed = next_seed();
	return lamps.add(l);
}

void Stage::draw_lamps() {
	struct Wanted {
		float worth, energy;
		int64_t id;
		size_t i;
	};
	static std::vector<Wanted> wanted;
	wanted.clear();
	lamps.each([&](Lamp &l, size_t i) {
		float t = float(now - l.born), left = 1;
		if (l.life > 0) {
			left = 1 - t / l.life;
		}
		if (l.let_go >= 0) {
			left = std::min(left, 1 - float(now - l.let_go) / std::max(l.fade, 0.001f));
		}
		if (left <= 0) {
			return false;
		}
		float energy = l.energy * left * left;
		if (l.flicker > 0) { // smooth chance, 12 changes a second
			double x = now * 12 + double(l.seed & 1023);
			uint64_t a = uint64_t(x);
			float f = float(x - double(a)), u = Chance(l.seed ^ a).unit(), w = Chance(l.seed ^ (a + 1)).unit();
			f = f * f * (3 - 2 * f);
			energy *= 1 - l.flicker * (u + (w - u) * f);
		}
		if (shows(l.by) && shows(LIGHTS) && eye.sees(l.at, l.range)) {
			float d = std::max(l.at.distance_to(eye.at), 1.0f);
			wanted.push_back({ energy * l.range * l.range / (d * d), energy, lamps.id_of(i), i });
		}
		return true;
	});
	// the ones that matter most get real lights; one that has a light keeps it while it can
	auto holds = [&](const Wanted &w) {
		int k = lamps.items[w.i].bulb;
		return k >= 0 && bulbs[k].on && bulbs[k].lamp == w.id;
	};
	if (int(wanted.size()) > max_lamps) {
		for (Wanted &w : wanted) {
			if (holds(w)) {
				w.worth *= 1.3f;
			}
		}
		std::nth_element(wanted.begin(), wanted.begin() + max_lamps, wanted.end(), [](const Wanted &a, const Wanted &b) { return a.worth > b.worth; });
		wanted.resize(max_lamps);
	}
	lamps_lit = int(wanted.size());
	std::vector<uint8_t> busy(bulbs.size());
	for (const Wanted &w : wanted) {
		if (holds(w)) {
			busy[lamps.items[w.i].bulb] = 1;
		}
	}
	size_t spare = 0;
	for (const Wanted &w : wanted) {
		Lamp &l = lamps.items[w.i];
		if (!holds(w)) {
			while (spare < bulbs.size() && busy[spare]) {
				spare++;
			}
			if (spare == bulbs.size()) {
				Bulb b;
				b.light = rs->omni_light_create();
				b.instance = rs->instance_create2(b.light, scenario);
				rs->light_set_param(b.light, RenderingServer::LIGHT_PARAM_ATTENUATION, 1.4);
				rs->light_set_param(b.light, RenderingServer::LIGHT_PARAM_SPECULAR, 0.4);
				bulbs.push_back(b);
				busy.push_back(1);
			}
			busy[spare] = 1;
			l.bulb = int(spare);
			Bulb &b = bulbs[spare];
			rs->light_set_color(b.light, l.color);
			rs->light_set_param(b.light, RenderingServer::LIGHT_PARAM_RANGE, l.range * unit);
			rs->instance_set_visible(b.instance, true);
			b.on = true;
			b.lamp = w.id;
		}
		Bulb &b = bulbs[l.bulb];
		rs->light_set_param(b.light, RenderingServer::LIGHT_PARAM_ENERGY, w.energy * std::pow(unit, 1.4f)); // light fades by the distance in the world's units
		rs->instance_set_transform(b.instance, Transform3D(Basis(), l.at * unit));
	}
	for (size_t k = 0; k < bulbs.size(); k++) {
		if (!busy[k] && bulbs[k].on) {
			rs->instance_set_visible(bulbs[k].instance, false);
			bulbs[k].on = false;
		}
	}
}

// ---- marks ----

void Stage::add_scar(const Vector3 &at, const Vector3 &normal, float size, float life, const Color &soot, const Color &glow, float cooling) {
	Chance c(next_seed());
	float s[20];
	put3(s, at, size);
	put3(s + 4, normal, c.between(0, float(godot::Math::TAU)));
	put4(s + 8, float(now), life, c.unit(), std::max(size * 0.4f, 0.15f));
	put4(s + 12, soot.r, soot.g, soot.b, soot.a);
	put4(s + 16, glow.r, glow.g, glow.b, cooling);
	if (scar_count < max_scars) {
		scar_next = scar_count++;
		scar_data.resize(scar_count * 20);
		scar_by.resize(scar_count);
	} else { // the oldest makes room
		scar_next = (scar_next + 1) % scar_count;
	}
	std::memcpy(&scar_data[scar_next * 20], s, 80);
	scar_by[scar_next] = maker;
	scars_changed = true;
	scars_until = scar_count == 1 ? now + life : std::min(scars_until, now + life);
}

void Stage::set_max_scars(int n) {
	max_scars = n;
	if (scar_count > n) {
		scar_count = n;
		scar_next = n - 1;
		scar_data.resize(n * 20);
		scar_by.resize(n);
		scars_changed = true;
	}
}

void Stage::set_scar_picture(RID texture) {
	scar_picture = texture;
	if (marks.made()) {
		rs->material_set_param(marks.material, "picture", texture);
		rs->material_set_param(marks.material, "picture_used", texture.is_valid() ? 1.0 : 0.0);
	}
}

// ---- trails ----

int64_t Stage::add_trail(const Color &c, float width, float life, int style) {
	Trail t;
	t.color = c;
	t.width = width;
	t.life = std::max(life, 0.01f);
	t.style = style;
	t.seed = Chance(next_seed()).unit();
	t.done = false;
	t.by = maker;
	return trails.add(t);
}

void Stage::extend(int64_t id, const Vector3 &at) {
	Trail *t = trails.get(id);
	if (!t || t->done) {
		return;
	}
	auto &p = t->points;
	size_t n = p.size();
	// The last point is where the thing is now; it is left behind for good when far enough from the one before, at most
	// about 24 in a trail's life.
	if (n >= 2 && at.distance_to(p[n - 2].at) < t->width * 1.2f && now - p[n - 2].born < t->life / 24) {
		p[n - 1].at = at;
		p[n - 1].blown = blown;
		p[n - 1].born = now;
	} else if (n >= 2 && now - p[n - 2].born < t->life / 24 && at.distance_to(p[n - 2].at) < t->width * 12) {
		p[n - 1].at = at;
		p[n - 1].blown = blown;
		p[n - 1].born = now;
	} else {
		p.push_back({ at, blown, now, 0 });
	}
	n = p.size();
	if (n >= 2) {
		p[n - 1].far = p[n - 2].far + p[n - 1].at.distance_to(p[n - 2].at) / std::max(t->width, 0.01f);
	}
}

void Stage::draw_trails() {
	ribbons_to_do.clear();
	size_t total = 0;
	trails.each([&](Trail &t, size_t slot) {
		auto &p = t.points;
		size_t dead = 0;
		while (dead + 1 < p.size() && now - p[dead + 1].born > t.life) {
			dead++;
		}
		if (dead) {
			p.erase(p.begin(), p.begin() + dead);
		}
		if (t.done && (p.empty() || now - p.back().born > t.life)) {
			return false;
		}
		if (p.size() >= 2 && shows(t.by) && shows(TRAILS)) {
			ribbons_to_do.push_back({ slot, total });
			total += p.size() - 1;
		}
		return true;
	});
	if (total == 0) {
		return;
	}
	size_t base = cords.keep(total);
	int parts = Crew::parts(ribbons_to_do.size(), 40);
	float reach[Crew::PARTS];
	Crew::share(ribbons_to_do.size(), parts, [&](int part, size_t from, size_t to) {
		float most = 0;
		for (size_t k = from; k < to; k++) {
			const Trail &t = trails.items[ribbons_to_do[k].first];
			size_t put = base + ribbons_to_do[k].second;
			auto &p = t.points;
			size_t n = p.size();
			auto place = [&](size_t i) { return t.style == SMOKE_TRAIL ? p[i].at + (blown - p[i].blown) : p[i].at; };
			auto way = [&](size_t i) {
				Vector3 d = place(std::min(i + 1, n - 1)) - place(i ? i - 1 : 0);
				float l = d.length();
				return pack_direction(l > 1e-6f ? d / l : Vector3(0, 1, 0));
			};
			auto width = [&](float age) { return t.style == SMOKE_TRAIL ? t.width * (0.3f + 2.1f * std::sqrt(std::min(age, 1.0f))) : t.width * (1 - 0.7f * std::min(age, 1.0f)); };
			Vector3 a = place(0);
			float da = way(0), aa = float(now - p[0].born) / t.life;
			float wa = width(aa) * (p[0].far == 0 ? 0.05f : 1); // a point where it began
			for (size_t i = 1; i < n; i++, put++) {
				Vector3 b = place(i);
				float db = way(i), ab = float(now - p[i].born) / t.life, wb = width(ab);
				cord_at(&cords.data[put * 20], cords.keys[put], most, a, b, wa, wb, da, db, aa, ab, p[i - 1].far, p[i].far, t.style, t.seed, t.color);
				a = b;
				da = db;
				aa = ab;
				wa = wb;
			}
		}
		reach[part] = most;
	});
	for (int k = 0; k < parts; k++) {
		cords.reach = std::max(cords.reach, reach[k]);
	}
}

// ---- bent air ----

int64_t Stage::add_haze(const Vector3 &at, const Vector3 &way, float size, float strength, int style, float life) {
	Haze h;
	h.at = at;
	h.way = way;
	h.size = size;
	h.strength = strength;
	h.style = style;
	h.by = maker;
	h.life = life;
	h.seed = Chance(next_seed()).unit();
	h.born = now;
	return hazes.add(h);
}

// ---- shots ----

int64_t Stage::add_shot(int kind, const Vector3 &at, const Vector3 &velocity, const Vector3 &to, const Color &c, float size, float life) {
	Shot s;
	s.kind = kind;
	s.at = at;
	s.velocity = velocity;
	s.to = to;
	s.color = c;
	s.size = size;
	s.life = life;
	s.seed = Chance(next_seed()).unit();
	s.born = now;
	s.end = -1;
	s.driven = false;
	s.by = maker;
	s.moved = now;
	s.trail = s.lamp = 0;
	s.shed = 0;
	s.look = -1;
	Color lit(c.r, c.g, c.b);
	float most = std::max(c.r, std::max(c.g, c.b));
	if (most > 0) {
		lit = Color(c.r / most, c.g / most, c.b / most);
	}
	const float range[] = { 10, 8, 7, 9, 14, 20, 0 }, energy[] = { 0.8f, 2, 5, 1.6f, 2, 3, 12 };
	s.lamp = add_lamp(at, lit, kind == LIGHTNING ? 8 : kind == SKY ? 30 : std::max(range[kind] * size, 1.5f), energy[kind], kind == BOLT || kind == PLASMA ? 0.0f : 0.4f, 0);
	if (kind == MISSILE) {
		s.trail = add_trail(Color(0.62f, 0.6f, 0.58f, 0.6f), size * 0.65f, 1.5f, SMOKE_TRAIL);
	}
	return shots.add(s);
}

void Stage::end_shot(int64_t id) {
	if (Shot *s = shots.get(id)) {
		if (s->end < 0) {
			s->end = now;
		}
	}
}

// A jagged path, the same for the same numbers: halve it, push the middle sideways, and again.
static void jagged(Vector3 *&p, const Vector3 &a, const Vector3 &b, float push, int deep, float floor, Chance &c) {
	if (deep == 0) {
		*p++ = b;
		return;
	}
	Vector3 d = b - a, side = c.way();
	float l = d.length();
	d = l > 1e-6f ? d / l : Vector3(0, 1, 0);
	side = side - d * side.dot(d);
	Vector3 m = a + (b - a) * c.between(0.4f, 0.6f) + side * (push * l);
	m.y = std::max(m.y, floor); // not into the ground
	jagged(p, a, m, push, deep - 1, floor, c);
	jagged(p, m, b, push, deep - 1, floor, c);
}

static const size_t ARC_PIECES = 16 + 3 * 4, SKY_PIECES = 64 + 7 * 8;

static uint64_t arc_jump(const Shot &s, double now) { // it jumps to a new path 18 times a second; but one from the sky keeps to its path
	return uint64_t(s.seed * 1e6f) * 31 + (s.kind == SKY ? 0 : uint64_t(float(now - s.born) * 18));
}

static Chance arc_chance(const Shot &s, double now) { return Chance(arc_jump(s, now)); }

void Stage::arc_path(Shot &s) const {
	float reach = s.at.distance_to(s.to);
	Chance c = arc_chance(s, now);
	s.flick = c.between(0.65f, 1);
	s.path.resize((s.kind == SKY ? SKY_PIECES : ARC_PIECES) * 20);
	float *o = s.path.data();
	auto draw = [&](const Vector3 *p, size_t n, float w, float from, float to) {
		auto step = [&](size_t i) { return (p[i + 1] - p[i]).normalized(); };
		Vector3 in, out;
		auto way = [&](size_t i) { // asked in order
			out = i + 1 < n ? step(i) : Vector3();
			Vector3 d = out + in;
			in = out;
			return pack_direction(d.length_squared() > 1e-8f ? d.normalized() : Vector3(0, 1, 0));
		};
		float da = way(0);
		for (size_t i = 0; i + 1 < n; i++, o += 20) {
			float ka = from + (to - from) * i / (n - 1), kb = from + (to - from) * (i + 1) / (n - 1), db = way(i + 1);
			Color col(s.color.r * ka, s.color.g * ka, s.color.b * ka, 1);
			put3(o, p[i], w * ka);
			put3(o + 4, p[i + 1], w * kb);
			put4(o + 8, da, db, 0, 0);
			put4(o + 12, col.r, col.g, col.b, col.a);
			put4(o + 16, 0, 0, ARC, s.seed);
			da = db;
		}
	};
	float floor = std::min(s.at.y, s.to.y);
	if (s.kind == SKY) { // longer, with more and finer branches that reach down
		Vector3 main[65], *end = main;
		*end++ = s.at;
		jagged(end, s.at, s.to, 0.085f, 6, floor, c);
		draw(main, 65, s.size, 1, 1);
		for (int k = 0; k < 7; k++) {
			size_t i = size_t(c.between(0.08f, 0.8f) * 65);
			Vector3 to = main[i] + ((s.to - s.at) / reach + c.way() * 0.7f).normalized() * (reach * c.between(0.1f, 0.28f));
			to.y = std::max(to.y, floor + reach * 0.05f);
			Vector3 twig[9], *tip = twig;
			*tip++ = main[i];
			jagged(tip, main[i], to, 0.11f, 3, floor, c);
			draw(twig, 9, s.size * 0.6f, 0.55f, 0.05f);
		}
		return;
	}
	Vector3 main[17], *end = main;
	*end++ = s.at;
	jagged(end, s.at, s.to, 0.16f, 4, floor, c);
	draw(main, 17, s.size, 1, 1);
	for (int k = 0; k < 3; k++) {
		size_t i = size_t(c.between(0.15f, 0.8f) * 17);
		Vector3 d = ((s.to - s.at) / reach + c.way() * 0.8f).normalized();
		Vector3 to = main[i] + d * (reach * c.between(0.14f, 0.32f));
		to.y = std::max(to.y, floor);
		Vector3 twig[5], *tip = twig;
		*tip++ = main[i];
		jagged(tip, main[i], to, 0.2f, 2, floor, c);
		draw(twig, 5, s.size * 0.7f, 0.8f, 0.1f);
	}
}

void Stage::arc_at(Shot &s, float left, size_t place, float &most) {
	uint64_t jump = arc_jump(s, now);
	size_t n = s.path.size(), last = s.kind == SKY ? 63 * 20 : 15 * 20; // where it ends
	if (n == 0 || s.path_of != jump || Vector3(s.path[0], s.path[1], s.path[2]) != s.at || Vector3(s.path[last + 4], s.path[last + 5], s.path[last + 6]) != s.to) {
		s.path_of = jump;
		arc_path(s);
	}
	n = s.path.size();
	for (size_t i = 0; i < n; i += 20, place++) {
		float *o = &cords.data[place * 20];
		std::memcpy(o, &s.path[i], 80);
		o[15] = left * s.flick;
		cord_key(o, cords.keys[place], most);
	}
}

void Stage::draw_arcs() {
	size_t n = strikes.size();
	if (n == 0) {
		return;
	}
	size_t base = cords.keep(strike_pieces);
	int parts = Crew::parts(n, 16);
	float reach[Crew::PARTS];
	Crew::share(n, parts, [&](int part, size_t from, size_t to) {
		reach[part] = 0;
		for (size_t i = from; i < to; i++) {
			arc_at(shots.items[strikes[i].shot], strikes[i].left, base + strikes[i].first, reach[part]);
		}
	});
	for (int k = 0; k < parts; k++) {
		cords.reach = std::max(cords.reach, reach[k]);
	}
}

// A beam is never brighter than the limit, whatever it is asked to be.
static Color beam_color(const Stage &st, const Color &c) {
	float most = std::max(c.r, std::max(c.g, c.b)), k = st.beam_bright;
	if (most * k > st.beam_brightest) {
		k = st.beam_brightest / most;
	}
	return Color(c.r * k, c.g * k, c.b * k, c.a);
}

void Stage::step_shots(double dt) {
	strikes.clear();
	strike_pieces = 0;
	shots.each([&](Shot &s, size_t slot) {
		float age = float(now - s.born);
		bool still = s.kind == BEAM || s.kind == LIGHTNING || s.kind == SKY;
		if (still && s.look < 0) {
			Color c = s.kind == BEAM ? beam_color(*this, s.color) : s.color;
			s.look = look_of(Color(c.r, c.g, c.b, 1), Color(0, 0, 0, 0));
		}
		const float fade = s.kind == BEAM ? 0.18f : s.kind == SKY ? 0.3f : 0.12f;
		if (s.life > 0 && age >= s.life && s.end < 0) {
			s.end = still ? s.born + s.life : now;
		}
		float left = s.end < 0 ? 1 : 1 - float(now - s.end) / fade;
		if (s.end >= 0 && (!still || left <= 0)) {
			if (Trail *t = trails.get(s.trail)) {
				t->done = true;
			}
			if (Lamp *l = lamps.get(s.lamp)) {
				l->let_go = now;
				l->fade = 0.12f;
			}
			return false;
		}
		if (!still && !s.driven) {
			s.at += s.velocity * float(dt);
		}
		float speed = s.velocity.length();
		Vector3 way = speed > 1e-4f ? s.velocity / speed : Vector3();
		if (Lamp *l = lamps.get(s.lamp)) {
			l->at = s.kind == BEAM ? s.to - (s.to - s.at).normalized() * std::min(0.5f, l->range * 0.1f) : s.kind == LIGHTNING ? s.to + Vector3(0, 0.5f, 0) : s.kind == SKY ? s.to + Vector3(0, 3, 0) : s.at;
		}
		if (s.trail) {
			extend(s.trail, s.at - way * s.size);
		}
		if (!shows(s.by)) {
			return true;
		}
		// what is fast is seen as a streak along its path: as far as it goes in a twentieth of a second, some pixels at least
		float streak = std::min(std::max(speed * 0.05f, eye.pixel * 16 * s.at.distance_to(eye.at)), speed * age);
		switch (s.kind) {
			case BOLT: {
				float l = std::max(s.size * 8, streak);
				draw_line(s.at - way * l, s.at, s.size, 0, s.seed, age, 1, s.color);
				break;
			}
			case BEAM: {
				float open = std::min(1.0f, age / 0.05f + 0.3f);
				float w = std::min(s.size * beam_thick, beam_widest);
				draw_line(s.at, s.to, w * open, 1, s.seed, float(std::fmod(age, 512.0)), left, beam_color(*this, s.color));
				float beat = 0.8f + 0.2f * std::sin(age * 50 + s.seed * 9);
				draw_sprite(s.to, w * 4, Vector3(), s.seed * 6 + age * 3, 1, 0.05f, s.seed, left * beat, s.look);
				draw_sprite(s.at, w * 2.2f, Vector3(), s.seed * 4 - age * 2, 1, 0.2f, s.seed, left * beat, s.look);
				break;
			}
			case SKY:
			case LIGHTNING: {
				float reach = s.at.distance_to(s.to);
				if (reach < 1e-4f || !eye.sees((s.at + s.to) * 0.5f, reach)) {
					break;
				}
				strikes.push_back({ slot, left, strike_pieces });
				strike_pieces += s.kind == SKY ? SKY_PIECES : ARC_PIECES;
				draw_sprite(s.to, s.size * 9, Vector3(), s.seed * 6, 1, 0.1f, s.seed, 0.5f * left * arc_chance(s, now).between(0.65f, 1), s.look);
				break;
			}
			case MISSILE: {
				float reach = s.size * 8;
				if (eye.sees(s.at, reach)) {
					float *o = need(jets, "flame").add(s.at, reach);
					put3(o, s.at, s.size * 0.5f);
					put3(o + 4, -way * (s.size * 6), 1);
					put4(o + 8, s.seed, float(std::fmod(now + s.seed * 37, 512.0)), 1, 0);
					put4(o + 12, s.color.r, s.color.g, s.color.b, 1);
					put4(o + 16, s.color.r * 0.6f, s.color.g * 0.28f, s.color.b * 0.16f, 0);
				}
				break;
			}
			default: {
				float reach = s.size * 8;
				if (streak > s.size * 4) {
					draw_line(s.at - way * streak, s.at, s.size * 0.6f, 0, s.seed, age, 1, Color(s.color.r * 0.5f, s.color.g * 0.5f, s.color.b * 0.5f, s.color.a));
				}
				if (eye.sees(s.at, reach)) {
					float *o = need(balls, "orb").add(s.at, reach);
					put3(o, s.at, s.size);
					put3(o + 4, way, s.kind == BIG ? 2 : 1);
					put4(o + 8, s.seed, float(std::fmod(age, 512.0)), 1, 0);
					put4(o + 12, s.color.r, s.color.g, s.color.b, s.color.a);
					put4(o + 16, s.color.r * 0.5f, s.color.g * 0.12f, s.color.b * 0.06f, 0);
				}
				if (s.kind == BIG && shows(HAZE) && eye.sees(s.at, reach)) { // and the air around it bends
					float *o = need(bent, "haze").add(s.at, reach);
					put3(o, s.at, s.size * 2.6f);
					put4(o + 4, 0, 0, 0, 1);
					put4(o + 8, s.seed, 0.2f, 0.8f, float(std::fmod(now, 512.0)));
					put4(o + 12, 1, 1, 1, 1);
					put4(o + 16, 0, 0, 0, 0);
				}
				if (s.kind == BIG) { // bits come off it all the way
					s.shed += float(dt) * 14;
					while (s.shed >= 1) {
						s.shed -= 1;
						play("shed", s.at - way * (s.size * 0.8f), way * -1, s.size, Color(1, 1, 1), 0);
					}
				}
			}
		}
		return true;
	});
}

void take_metre() {
	for (Stage *s : stages) {
		s->set_unit(command::metre);
	}
}

void Stage::set_unit(float u) {
	if (u == unit) {
		return;
	}
	clear(); // what there is was placed by the old measure
	unit = u;
	for (Layer *l : { &sprites, &lines, &balls, &jets, &ribbons, &bubbles, &marks, &bent, &bits }) {
		l->unit = u;
		if (l->made() && l != &bits) {
			rs->material_set_param(l->material, "unit", u);
		}
	}
	for (RID m : { fall_material, ground_material }) {
		if (m.is_valid()) {
			rs->material_set_param(m, "unit", u);
		}
	}
	for (Bulb &b : bulbs) {
		rs->instance_set_visible(b.instance, false);
		b.on = false;
	}
}

void Stage::set_shown(int by, bool on) {
	if (by < 0) {
		all_on = on;
	} else {
		off = on ? off & ~(1u << by) : off | 1u << by;
	}
	scars_changed = true;
}

void Stage::set_beams(float thick, float bright, float widest, float brightest) {
	beam_thick = std::max(thick, 0.0f);
	beam_bright = std::max(bright, 0.0f);
	beam_widest = std::max(widest, 0.001f);
	beam_brightest = std::max(brightest, 0.0f);
	shots.each([](Shot &s, size_t) {
		if (s.kind == BEAM) {
			s.look = -1;
		}
		return true;
	});
}

void Stage::prepare() {
	const std::pair<const char *, Layer *> all[] = { { "sprite", &sprites }, { "line", &lines }, { "orb", &balls }, { "flame", &jets }, { "trail", &ribbons },
		{ "shield", &bubbles }, { "scar", &marks }, { "haze", &bent }, { "debris", &bits } };
	for (auto &p : all) {
		need(*p.second, p.first);
	}
}

RID Stage::material_of(const char *name) {
	const std::pair<const char *, Layer *> all[] = { { "sprite", &sprites }, { "line", &lines }, { "orb", &balls }, { "flame", &jets }, { "trail", &ribbons },
		{ "shield", &bubbles }, { "scar", &marks }, { "haze", &bent }, { "debris", &bits } };
	for (auto &p : all) {
		if (std::string(name) == p.first) {
			return need(*p.second, p.first).material;
		}
	}
	return RID();
}

Dictionary Stage::counts() const {
	Dictionary d;
	const std::pair<const char *, const Layer *> all[] = { { "sprite", &sprites }, { "line", &lines }, { "orb", &balls }, { "flame", &jets }, { "trail", &ribbons },
		{ "shield", &bubbles }, { "scar", &marks }, { "haze", &bent }, { "debris", &bits } };
	int draws = 0;
	for (auto &p : all) {
		int n = p.second->made() ? p.second->used : 0;
		d[p.first] = n;
		draws += n > 0;
	}
	d["shown"] = all_on;
	d["fall"] = fall_on;
	d["ground"] = ground_on;
	d["draws"] = draws + fall_on + ground_on;
	d["lights"] = lamps_lit;
	d["cpu_ms"] = cpu_ms;
	return d;
}

} // namespace fx

void command::effects_take_metre() { fx::take_metre(); }
