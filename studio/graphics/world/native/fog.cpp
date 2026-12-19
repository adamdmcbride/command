#include "fog.h"

#include "blip.gen.h"
#include "ghost.gen.h"
#include "puff.gen.h"
#include "sight.gen.h"
#include "veil.gen.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/cpu_particles3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/time.hpp>

using namespace command;

CommandFog *CommandFog::lite_fog = nullptr;
uint32_t CommandFog::lite_gen = 0;
static Ref<Shader> veil_code, ghost_code, blip_code;
static Ref<ImageTexture> cloud;
static HashMap<uint64_t, Ref<Shader>> sighted; // shaders with sight put in, by the one they came from
static std::vector<Ref<Shader>> puffs;

void CommandFog::forget() {
	veil_code.unref();
	ghost_code.unref();
	blip_code.unref();
	cloud.unref();
	sighted.clear();
	puffs.clear();
}

CommandFog::~CommandFog() {
	if (lite_fog == this) {
		lite_fog = nullptr;
		lite_gen++;
	}
	for (Ghosts &g : ghosts) {
		delete g.batch;
	}
}

static Ref<ImageTexture> make_cloud() {
	const int S = 256;
	PackedByteArray px;
	px.resize(S * S);
	for (int y = 0; y < S; y++) {
		for (int x = 0; x < S; x++) {
			float sum = 0, k = 0.5f;
			for (int o = 0; o < 5; o++) {
				int n = 4 << o;
				float fx = x * float(n) / S, fy = y * float(n) / S;
				int ix = int(fx), iy = int(fy);
				fx -= ix, fy -= iy;
				fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
				auto v = [&](int cx, int cy) { return bits(uint32_t(cx % n) * 8191u ^ uint32_t(cy % n) * 131071u ^ uint32_t(o + 9) * 524287u); };
				sum += k * Math::lerp(Math::lerp(v(ix, iy), v(ix + 1, iy), fx), Math::lerp(v(ix, iy + 1), v(ix + 1, iy + 1), fx), fy);
				k *= 0.5f;
			}
			px.set(y * S + x, uint8_t(Math::clamp((sum - 0.48f) * 1.7f + 0.5f, 0.0f, 1.0f) * 255));
		}
	}
	Ref<Image> i = Image::create_from_data(S, S, false, Image::FORMAT_R8, px);
	i->generate_mipmaps();
	return ImageTexture::create_from_image(i);
}

void CommandFog::ready_made() {
	if (sheet || lite_fog == this) {
		return;
	}
	const bool lite = lite_wanted();
	if (ghost_code.is_null()) {
		if (!lite) {
			std::string code(veil_shader);
			const std::string mark = "//SIGHT";
			veil_code = shader_of(code.replace(code.find(mark), mark.size(), sight_shader).c_str());
		}
		ghost_code = shader_of(ghost_shader);
		blip_code = shader_of(blip_shader);
		cloud = make_cloud();
	}
	veil.instantiate();
	if (lite) { // only what tells the others
		lite_fog = this;
		lite_gen++;
		return;
	}
	veil->set_shader(veil_code);
	veil->set_render_priority(100); // over the world; marks and icons go over it in turn
	Ref<QuadMesh> quad;
	quad.instantiate();
	quad->set_size(Vector2(2, 2));
	sheet = memnew(MeshInstance3D);
	sheet->set_mesh(quad);
	sheet->set_material_override(veil);
	sheet->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	sheet->set_custom_aabb(AABB(Vector3(-1e5, -1e5, -1e5), Vector3(2e5, 2e5, 2e5)));
	add_child(sheet, false, Node::INTERNAL_MODE_BACK);
}

void CommandFog::set_grid(int w, int h, double metres, const Vector2 &at) {
	ERR_FAIL_COND(w < 1 || h < 1 || metres <= 0.0);
	ready_made();
	wide = w, high = h, cell = metres, corner = at;
	sides.clear();
	known.assign(size_t(w) * h, UNSEEN);
	now.assign(size_t(w) * h * 3, 0.0f);
	sight.unref();
	send();
	tell_all();
}

void CommandFog::set_sight(int side, const PackedByteArray &cells) {
	ERR_FAIL_COND_MSG(cells.size() != int64_t(wide) * high, "sight holds one byte for each cell of the grid");
	sides[side] = cells;
	if (viewers.has(side)) {
		together();
	}
}
void CommandFog::set_viewers(const PackedInt32Array &v) {
	viewers = v;
	together();
}

void CommandFog::together() {
	std::fill(known.begin(), known.end(), uint8_t(UNSEEN));
	for (int i = 0; i < viewers.size(); i++) {
		if (!sides.has(viewers[i])) {
			continue;
		}
		const PackedByteArray &a = sides[viewers[i]];
		for (size_t c = 0; c < known.size(); c++) {
			static const uint8_t rank[4] = { 0, 1, 3, 2 };
			const uint8_t s = a[c] > DETECTED ? uint8_t(VISIBLE) : a[c];
			if (rank[s] > rank[known[c]]) {
				known[c] = s;
			}
		}
	}
	// a ghost is only a memory: once its place is in sight, what is really there shows instead
	std::vector<int> gone;
	for (const Mark &m : marks) {
		if (m.mesh.is_valid() && get_sight(m.place.origin) == VISIBLE) {
			gone.push_back(m.id);
		}
	}
	for (int id : gone) {
		remove(id);
		emit_signal("ghost_gone", id);
	}
	settling = marks_new = true;
}

int CommandFog::get_sight(const Vector3 &at) const {
	if (wide == 0) {
		return VISIBLE;
	}
	int x = int(std::floor((at.x - corner.x) / cell)), z = int(std::floor((at.z - corner.y) / cell));
	return x < 0 || z < 0 || x >= wide || z >= high ? int(UNSEEN) : int(known[size_t(z) * wide + x]);
}

void CommandFog::send() {
	PackedByteArray px;
	px.resize(int64_t(wide) * high * 4);
	uint8_t *o = px.ptrw();
	for (size_t i = 0; i < known.size(); i++) {
		for (int c = 0; c < 3; c++) {
			o[i * 4 + c] = uint8_t(now[i * 3 + c] * 255.0f + 0.5f);
		}
		o[i * 4 + 3] = 255;
	}
	Ref<Image> image = Image::create_from_data(wide, high, false, Image::FORMAT_RGBA8, px);
	if (sight.is_null()) {
		sight = ImageTexture::create_from_image(image);
	} else {
		sight->update(image);
	}
}

// ---- see-through things ------------------------------------------------------------------------------------------------

void CommandFog::tell(ShaderMaterial *m) const {
	m->set_shader_parameter("fw_sight", sight);
	m->set_shader_parameter("fw_cloud", cloud);
	m->set_shader_parameter("fw_place", Vector4(corner.x, corner.y, wide * cell, high * cell));
	m->set_shader_parameter("fw_cells", Vector2(std::max(1, wide), std::max(1, high)));
	m->set_shader_parameter("fw_ragged", ragged_by);
	m->set_shader_parameter("fw_on", wide > 0 && is_visible_in_tree() ? 1.0 : 0.0);
}
void CommandFog::tell_all() const {
	if (veil.is_valid()) {
		tell(veil.ptr());
		veil->set_shader_parameter("fw_on", 1.0);
	}
	for (const Ref<ShaderMaterial> &m : covered) {
		tell(m.ptr());
	}
	if (lite_fog == this) {
		lite_gen++;
	}
}
void CommandFog::tell_lite(ShaderMaterial *m) const {
	tell(m);
	static const char *const names[3] = { "unseen", "known", "detected" };
	for (int i = 0; i < 3; i++) {
		if (looked[i]) {
			m->set_shader_parameter(names[i], looks[i]);
		}
	}
}

// A shader's code with every comment blanked, so that looking for words and brackets finds only real ones.
static std::string bare(const std::string &code) {
	std::string s = code;
	for (size_t i = 0; i + 1 < s.size(); i++) {
		size_t end = std::string::npos;
		if (s[i] == '/' && s[i + 1] == '/') {
			end = std::min(s.find('\n', i), s.size());
		} else if (s[i] == '/' && s[i + 1] == '*') {
			end = s.find("*/", i + 2);
			end = end == std::string::npos ? s.size() : end + 2;
		}
		if (end != std::string::npos) {
			std::fill(s.begin() + i, s.begin() + end, ' ');
			i = end;
		}
	}
	return s;
}

// The shader, hidden wherever its side sees nothing; empty if it is not a see-through one.
static std::string with_sight(const std::string &code) {
	const std::string s = bare(code);
	if (s.find("fw_seen") != std::string::npos) {
		return code;
	}
	size_t at = s.find("void fragment");
	const bool adds = s.find("blend_add") != std::string::npos, times = s.find("blend_mul") != std::string::npos, ready = s.find("blend_premul_alpha") != std::string::npos;
	size_t alpha = s.find("ALPHA"); // and not ALPHA_SCISSOR_THRESHOLD alone
	while (alpha != std::string::npos && s.compare(alpha, 6, "ALPHA_") == 0) {
		alpha = s.find("ALPHA", alpha + 6);
	}
	if (at == std::string::npos || (!adds && !times && !ready && alpha == std::string::npos)) {
		return std::string();
	}
	size_t open = s.find('{', at), end = open;
	int deep = 0;
	for (; end < s.size(); end++) {
		deep += s[end] == '{' ? 1 : s[end] == '}' ? -1 : 0;
		if (deep == 0) {
			break;
		}
	}
	if (open == std::string::npos || end >= s.size()) {
		return std::string();
	}
	std::string last = "\tfloat fw_shown = fw_seen((INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz).r;\n";
	last += times ? "\tALBEDO = mix(vec3(1.0), ALBEDO, fw_shown);\n" : "\tALPHA *= fw_shown;\n";
	if (ready) {
		last += "\tALBEDO *= fw_shown;\n\tEMISSION *= fw_shown;\n";
	}
	return code.substr(0, at) + "\n" + sight_shader + "\n" + code.substr(at, end - at) + last + code.substr(end);
}

Ref<Material> CommandFog::cover(const Ref<Material> &material) {
	ERR_FAIL_COND_V(material.is_null(), material);
	ready_made();
	Ref<ShaderMaterial> m = material;
	Ref<BaseMaterial3D> b = material;
	if (b.is_valid()) {
		const BaseMaterial3D::Transparency t = b->get_transparency();
		if (t != BaseMaterial3D::TRANSPARENCY_ALPHA && t != BaseMaterial3D::TRANSPARENCY_ALPHA_DEPTH_PRE_PASS && b->get_blend_mode() == BaseMaterial3D::BLEND_MODE_MIX) {
			return material;
		}
		std::string mode = "render_mode depth_draw_never";
		switch (b->get_blend_mode()) {
			case BaseMaterial3D::BLEND_MODE_ADD: mode += ", blend_add"; break;
			case BaseMaterial3D::BLEND_MODE_SUB: mode += ", blend_sub"; break;
			case BaseMaterial3D::BLEND_MODE_MUL: mode += ", blend_mul"; break;
			case BaseMaterial3D::BLEND_MODE_PREMULT_ALPHA: mode += ", blend_premul_alpha"; break;
			default: mode += ", blend_mix"; break;
		}
		if (b->get_shading_mode() == BaseMaterial3D::SHADING_MODE_UNSHADED) {
			mode += ", unshaded";
		}
		mode += b->get_cull_mode() == BaseMaterial3D::CULL_DISABLED ? ", cull_disabled;" : b->get_cull_mode() == BaseMaterial3D::CULL_FRONT ? ", cull_front;" : ", cull_back;";
		std::string code = with_sight(std::string("shader_type spatial;\n") + mode + "\n" + std::string(puff_shader).substr(std::string(puff_shader).find(';') + 1));
		Ref<Shader> shader;
		for (const Ref<Shader> &s : puffs) {
			if (s->get_code() == String::utf8(code.c_str())) {
				shader = s;
			}
		}
		if (shader.is_null()) {
			shader.instantiate();
			shader->set_code(String::utf8(code.c_str()));
			puffs.push_back(shader);
		}
		m.instantiate();
		m->set_shader(shader);
		m->set_shader_parameter("albedo", b->get_albedo());
		if (b->get_texture(BaseMaterial3D::TEXTURE_ALBEDO).is_valid()) {
			m->set_shader_parameter("map", b->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
		}
		m->set_shader_parameter("vertex_colour", b->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR));
		if (b->get_feature(BaseMaterial3D::FEATURE_EMISSION)) {
			Color e = b->get_emission();
			float k = b->get_emission_energy_multiplier();
			m->set_shader_parameter("glow", Color(e.r * k, e.g * k, e.b * k));
		}
		m->set_shader_parameter("roughness", b->get_roughness());
		BaseMaterial3D::BillboardMode face = b->get_billboard_mode();
		m->set_shader_parameter("face", face == BaseMaterial3D::BILLBOARD_PARTICLES ? 3 : face == BaseMaterial3D::BILLBOARD_DISABLED ? 0 : face == BaseMaterial3D::BILLBOARD_FIXED_Y ? 2 : 1);
		m->set_shader_parameter("keep_size", b->get_flag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE));
		if (face == BaseMaterial3D::BILLBOARD_PARTICLES) {
			m->set_shader_parameter("frames", Vector2(b->get_particles_anim_h_frames(), b->get_particles_anim_v_frames()));
			m->set_shader_parameter("frames_loop", b->get_particles_anim_loop());
		}
		m->set_render_priority(101);
	} else if (m.is_valid()) {
		Ref<Shader> old = m->get_shader();
		ERR_FAIL_COND_V(old.is_null(), material);
		if (std::find(covered.begin(), covered.end(), m) != covered.end()) {
			return material;
		}
		uint64_t key = old->get_instance_id();
		if (!sighted.has(key)) {
			const CharString text = old->get_code().utf8();
			std::string code = with_sight(text.get_data());
			if (code.empty()) {
				return material;
			}
			Ref<Shader> shader;
			shader.instantiate();
			shader->set_code(String::utf8(code.c_str()));
			sighted[key] = shader;
		}
		m->set_shader(sighted[key]);
		m->set_render_priority(std::max(101, int(m->get_render_priority())));
	} else {
		return material;
	}
	tell(m.ptr());
	covered.push_back(m);
	return m;
}

int CommandFog::cover_all(Node *root) {
	ERR_FAIL_NULL_V(root, 0);
	int n = 0;
	auto done = [&](const Ref<Material> &old, const Ref<Material> &now) {
		Ref<ShaderMaterial> m = now;
		n += now != old || (m.is_valid() && std::find(covered.begin(), covered.end(), m) != covered.end());
		return now != old;
	};
	GeometryInstance3D *g = Object::cast_to<GeometryInstance3D>(root);
	if (g && g != sheet) {
		Ref<Material> whole = g->get_material_override();
		MeshInstance3D *m = Object::cast_to<MeshInstance3D>(root);
		Ref<Mesh> mesh;
		if (GPUParticles3D *p = Object::cast_to<GPUParticles3D>(root)) {
			mesh = p->get_draw_pass_mesh(0);
		} else if (CPUParticles3D *p = Object::cast_to<CPUParticles3D>(root)) {
			mesh = p->get_mesh();
		} else if (MultiMeshInstance3D *p = Object::cast_to<MultiMeshInstance3D>(root)) {
			mesh = p->get_multimesh().is_valid() ? p->get_multimesh()->get_mesh() : mesh;
		}
		if (whole.is_valid()) {
			Ref<Material> now = cover(whole);
			if (done(whole, now)) {
				g->set_material_override(now);
			}
		} else if (m && m->get_mesh().is_valid()) {
			for (int s = 0; s < m->get_mesh()->get_surface_count(); s++) {
				Ref<Material> old = m->get_active_material(s);
				if (old.is_valid()) {
					Ref<Material> now = cover(old);
					if (done(old, now)) {
						m->set_surface_override_material(s, now);
					}
				}
			}
		} else if (mesh.is_valid() && mesh->get_surface_count() > 0 && mesh->surface_get_material(0).is_valid()) {
			Ref<Material> old = mesh->surface_get_material(0), now = cover(old);
			if (done(old, now)) {
				g->set_material_override(now);
			}
		}
	}
	for (int i = 0; i < root->get_child_count(); i++) {
		if (root->get_child(i) != this) {
			n += cover_all(root->get_child(i));
		}
	}
	return n;
}

int CommandFog::add_blip(const Vector3 &at, const Color &colour, double pixels, double doubt) {
	Mark m;
	m.id = next_id++;
	m.place.origin = at;
	m.colour = colour.srgb_to_linear();
	m.pixels = pixels;
	m.doubt = doubt;
	marks.push_back(m);
	marks_new = true;
	return m.id;
}
int CommandFog::add_ghost(const Ref<Mesh> &mesh, const Transform3D &place, const Color &colour) {
	ERR_FAIL_COND_V(mesh.is_null(), -1);
	Mark m;
	m.id = next_id++;
	m.mesh = mesh;
	m.place = place;
	m.colour = colour.srgb_to_linear();
	marks.push_back(m);
	marks_new = true;
	return m.id;
}
void CommandFog::move_blip(int id, const Vector3 &at) {
	for (Mark &m : marks) {
		if (m.id == id) {
			m.place.origin = at;
			marks_new = true;
			return;
		}
	}
	ERR_FAIL_MSG("no such mark");
}
void CommandFog::remove(int id) {
	for (size_t i = 0; i < marks.size(); i++) {
		if (marks[i].id == id) {
			marks.erase(marks.begin() + i);
			marks_new = true;
			return;
		}
	}
}
int CommandFog::get_marks() const {
	return int(marks.size());
}

void CommandFog::draw_marks() {
	marks_new = false;
	for (Ghosts &g : ghosts) {
		g.batch->begin();
	}
	blips.begin();
	AABB around;
	bool any = false;
	for (const Mark &m : marks) {
		if (get_sight(m.place.origin) == VISIBLE) {
			continue;
		}
		Batch *b = &blips;
		if (m.mesh.is_valid()) {
			Ghosts *to = nullptr;
			for (Ghosts &g : ghosts) {
				if (g.mesh == m.mesh) {
					to = &g;
				}
			}
			if (!to) {
				if (ghost_look.is_null()) {
					ghost_look.instantiate();
					ghost_look->set_shader(ghost_code);
					ghost_look->set_render_priority(105);
				}
				ghosts.push_back({ m.mesh, new Batch });
				to = &ghosts.back();
				to->batch->make(this, m.mesh, false, true, ghost_look);
				to->batch->node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			}
			b = to->batch;
		} else if (!blips.node) {
			blip_look.instantiate();
			blip_look->set_shader(blip_code);
			blip_look->set_render_priority(106);
			Ref<QuadMesh> quad;
			quad.instantiate();
			blips.make(this, quad, false, true, blip_look);
			blips.node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		}
		float *f = b->next();
		float s = 1.0f + m.doubt; // a blip's size in the world is its doubt
		Batch::place(f, m.mesh.is_valid() ? m.place : Transform3D(Basis().scaled(Vector3(s, s, s)), m.place.origin));
		f[12] = m.colour.r, f[13] = m.colour.g, f[14] = m.colour.b, f[15] = m.mesh.is_valid() ? m.colour.a : m.pixels;
		around = any ? around.expand(m.place.origin) : AABB(m.place.origin, Vector3());
		any = true;
	}
	around = around.grow(200.0f);
	for (Ghosts &g : ghosts) {
		g.batch->end(around);
	}
	blips.end(around);
}

void CommandFog::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_process_internal(true);
		set_process_priority(1000);
	}
	if (what == NOTIFICATION_VISIBILITY_CHANGED) {
		tell_all();
	}
	if (what != NOTIFICATION_INTERNAL_PROCESS || wide == 0 || !is_visible_in_tree()) {
		return;
	}
	uint64_t began = Time::get_singleton()->get_ticks_usec();
	double dt = get_process_delta_time();
	if (!paused) {
		clock += dt;
		if (lite_fog != this) {
			veil->set_shader_parameter("drift", clock);
		}
		if (ghost_look.is_valid()) {
			ghost_look->set_shader_parameter("clock", clock);
		}
		if (blip_look.is_valid()) {
			blip_look->set_shader_parameter("clock", clock);
		}
	}
	if (settling) {
		float step = fade <= 0.0 || paused ? 1.0f : float(dt / fade);
		settling = false;
		for (size_t i = 0; i < known.size(); i++) {
			const float want[3] = { known[i] == VISIBLE ? 1.0f : 0.0f, known[i] == SEEN || known[i] == VISIBLE ? 1.0f : 0.0f, known[i] == DETECTED ? 1.0f : 0.0f };
			for (int c = 0; c < 3; c++) {
				float &v = now[i * 3 + c];
				if (v != want[c]) {
					v += Math::clamp(want[c] - v, -step, step);
					settling = settling || v != want[c];
				}
			}
		}
		send();
	}
	if (marks_new) {
		draw_marks();
	}
	cost_us = double(Time::get_singleton()->get_ticks_usec() - began);
}

void CommandFog::set_look(const Color &unseen, const Color &seen) {
	ready_made();
	veil->set_shader_parameter("unseen", unseen);
	veil->set_shader_parameter("known", seen);
	looks[0] = unseen, looks[1] = seen, looked[0] = looked[1] = true;
	lite_gen++;
}
void CommandFog::set_detected_look(const Color &v) {
	ready_made();
	veil->set_shader_parameter("detected", v);
	looks[2] = v, looked[2] = true;
	lite_gen++;
}
void CommandFog::set_edge(double ragged) {
	ready_made();
	ragged_by = ragged;
	tell_all();
}

void CommandFog::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_grid", "wide", "high", "metres", "corner"), &CommandFog::set_grid);
	ClassDB::bind_method(D_METHOD("set_sight", "side", "cells"), &CommandFog::set_sight);
	ClassDB::bind_method(D_METHOD("set_viewers", "sides"), &CommandFog::set_viewers);
	ClassDB::bind_method(D_METHOD("get_sight", "at"), &CommandFog::get_sight);
	ClassDB::bind_method(D_METHOD("set_fade", "seconds"), &CommandFog::set_fade);
	ClassDB::bind_method(D_METHOD("set_look", "unseen", "known"), &CommandFog::set_look);
	ClassDB::bind_method(D_METHOD("set_detected_look", "detected"), &CommandFog::set_detected_look);
	ClassDB::bind_method(D_METHOD("set_edge", "ragged"), &CommandFog::set_edge);
	ClassDB::bind_method(D_METHOD("cover", "material"), &CommandFog::cover);
	ClassDB::bind_method(D_METHOD("cover_all", "root"), &CommandFog::cover_all);
	ClassDB::bind_method(D_METHOD("add_blip", "at", "colour", "pixels", "doubt"), &CommandFog::add_blip, DEFVAL(30.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("add_ghost", "mesh", "place", "colour"), &CommandFog::add_ghost);
	ClassDB::bind_method(D_METHOD("move_blip", "id", "at"), &CommandFog::move_blip);
	ClassDB::bind_method(D_METHOD("remove", "id"), &CommandFog::remove);
	ClassDB::bind_method(D_METHOD("get_marks"), &CommandFog::get_marks);
	ClassDB::bind_method(D_METHOD("set_paused", "paused"), &CommandFog::set_paused);
	ClassDB::bind_method(D_METHOD("get_paused"), &CommandFog::get_paused);
	ClassDB::bind_method(D_METHOD("get_microseconds"), &CommandFog::get_microseconds);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "paused"), "set_paused", "get_paused");
	ADD_SIGNAL(MethodInfo("ghost_gone", PropertyInfo(Variant::INT, "id")));
	BIND_ENUM_CONSTANT(UNSEEN);
	BIND_ENUM_CONSTANT(SEEN);
	BIND_ENUM_CONSTANT(VISIBLE);
	BIND_ENUM_CONSTANT(DETECTED);
}
