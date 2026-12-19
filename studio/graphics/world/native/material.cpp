#include "material.h"

#include "model.gen.h"
#include "posing.gen.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image_texture3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/templates/hash_map.hpp>

using namespace command;

static Ref<Shader> shaders[8];
static Ref<ImageTexture3D> grime;
static HashMap<String, Ref<Shader>> games; // their own shaders, posed

std::string command::posing(const char *text) {
	std::string s(text);
	const std::string mark = "//POSING";
	return s.replace(s.find(mark), mark.size(), posing_shader);
}

Ref<Shader> CommandModelMaterial::shader(int which) {
	if (shaders[which].is_null()) {
		std::string extra;
		if (which & CROWD) {
			extra += "#define CROWD\n";
		}
		if (which & PARTIAL) {
			extra += "#define PARTIAL\n";
		}
		if ((which & TWO_SIDED) && !(which & PARTIAL)) { // half-made ones have both sides already
			extra += "render_mode cull_disabled;\n";
		}
		shaders[which] = shader_of((which & CROWD) ? posing(model_shader).c_str() : model_shader, extra.c_str());
	}
	return shaders[which];
}

void CommandModelMaterial::forget() {
	for (Ref<Shader> &s : shaders) {
		s.unref();
	}
	grime.unref();
	games.clear();
}

// A box of noise that repeats: red soft patches, green cells, blue grain.
static Ref<ImageTexture3D> make_grime() {
	const int N = 48;
	auto cell = [](int x, int y, int z, int n, uint32_t s) {
		x = (x % n + n) % n, y = (y % n + n) % n, z = (z % n + n) % n;
		return bits(uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u ^ s * 2654435761u);
	};
	std::vector<uint8_t> px(N * N * N * 4);
	share_out(N, 1, [&](int z) {
		for (int y = 0; y < N; y++) {
			for (int x = 0; x < N; x++) {
				float soft = 0.0f, high = 0.5f;
				for (int o = 0; o < 4; o++) {
					int n = 3 << o;
					float p[3] = { x * float(n) / N, y * float(n) / N, z * float(n) / N };
					int i[3];
					float f[3];
					for (int a = 0; a < 3; a++) {
						i[a] = int(p[a]);
						f[a] = p[a] - i[a];
						f[a] = f[a] * f[a] * (3.0f - 2.0f * f[a]);
					}
					float v = 0.0f;
					for (int c = 0; c < 8; c++) {
						float w = ((c & 1) ? f[0] : 1 - f[0]) * ((c & 2) ? f[1] : 1 - f[1]) * ((c & 4) ? f[2] : 1 - f[2]);
						v += w * cell(i[0] + (c & 1), i[1] + ((c >> 1) & 1), i[2] + ((c >> 2) & 1), n, 11 + o);
					}
					soft += v * high;
					high *= 0.5f;
				}
				soft = Math::clamp((soft / 0.9375f - 0.5f) * 1.7f + 0.5f, 0.0f, 1.0f);
				const int n = 6;
				float px0 = x * float(n) / N, py0 = y * float(n) / N, pz0 = z * float(n) / N, best = 9.0f;
				for (int c = 0; c < 27; c++) {
					int cx = int(px0) + c % 3 - 1, cy = int(py0) + c / 3 % 3 - 1, cz = int(pz0) + c / 9 - 1;
					float dx = cx + cell(cx, cy, cz, n, 1) - px0, dy = cy + cell(cx, cy, cz, n, 2) - py0, dz = cz + cell(cx, cy, cz, n, 3) - pz0;
					best = std::min(best, dx * dx + dy * dy + dz * dz);
				}
				uint8_t *o = &px[size_t(z * N * N + y * N + x) * 4];
				o[0] = uint8_t(soft * 255.0f);
				o[1] = uint8_t(std::min(1.0f, std::sqrt(best)) * 255.0f);
				o[2] = uint8_t(cell(x, y, z, N, 5) * 255.0f);
				o[3] = 255;
			}
		}
	});
	TypedArray<Image> layers;
	for (int z = 0; z < N; z++) {
		PackedByteArray b;
		b.resize(N * N * 4);
		std::memcpy(b.ptrw(), &px[size_t(z) * N * N * 4], N * N * 4);
		layers.push_back(Image::create_from_data(N, N, false, Image::FORMAT_RGBA8, b));
	}
	Ref<ImageTexture3D> t;
	t.instantiate();
	t->create(Image::FORMAT_RGBA8, N, N, N, false, layers);
	return t;
}

CommandModelMaterial::CommandModelMaterial() {
	if (grime.is_null()) {
		grime = make_grime();
	}
	set_shader(shader(0));
	put("grime", grime);
}

void CommandModelMaterial::put(const StringName &name, const Variant &value) {
	set_shader_parameter(name, value);
}

Ref<ShaderMaterial> CommandModelMaterial::version(int which) const {
	Ref<ShaderMaterial> m;
	m.instantiate();
	m->set_shader(shader(which | (two_sided ? TWO_SIDED : 0)));
	// read back, so anything the game set on the material itself counts too
	TypedArray<Dictionary> all = shader(0)->get_shader_uniform_list();
	for (int i = 0; i < all.size(); i++) {
		StringName name = Dictionary(all[i])["name"];
		Variant v = get_shader_parameter(name);
		if (v.get_type() != Variant::NIL) {
			m->set_shader_parameter(name, v);
		}
	}
	return m;
}

Ref<ShaderMaterial> CommandModelMaterial::posed(const Ref<Material> &material, bool half) {
	Ref<ShaderMaterial> own = material, m;
	Ref<CommandModelMaterial> ours = material;
	if (own.is_null() || ours.is_valid() || own->get_shader().is_null() || !own->get_shader()->get_code().contains("//POSING")) {
		return m;
	}
	const String code = own->get_shader()->get_code(), key = (half ? "half " : "") + code;
	if (!games.has(key)) {
		games[key] = shader_of(posing(code.utf8().get_data()).c_str(), half ? "#define CROWD\n#define PARTIAL\n" : "#define CROWD\n");
	}
	m.instantiate();
	m->set_shader(games[key]);
	m->set_render_priority(own->get_render_priority());
	TypedArray<Dictionary> all = own->get_shader()->get_shader_uniform_list();
	for (int i = 0; i < all.size(); i++) {
		StringName name = Dictionary(all[i])["name"];
		Variant v = own->get_shader_parameter(name);
		if (v.get_type() != Variant::NIL) {
			m->set_shader_parameter(name, v);
		}
	}
	return m;
}

static Vector4 channel(int c) {
	return c == 4 ? Vector4(1 / 3.0f, 1 / 3.0f, 1 / 3.0f, 0) : Vector4(c == 0, c == 1, c == 2, c == 3);
}

Ref<CommandModelMaterial> CommandModelMaterial::from(const Ref<Material> &material) {
	Ref<CommandModelMaterial> m = material;
	if (m.is_valid()) {
		return m;
	}
	m.instantiate();
	Ref<BaseMaterial3D> b = material;
	if (b.is_null()) {
		Ref<ShaderMaterial> own = material; // a game's own shader: at least its thin sheets are not lost
		if (own.is_valid() && own->get_shader().is_valid() && own->get_shader()->get_code().contains("cull_disabled")) {
			m->set_two_sided(true);
		}
		return m;
	}
	m->set_two_sided(b->get_cull_mode() == BaseMaterial3D::CULL_DISABLED);
	m->put("albedo", b->get_albedo());
	m->put("vertex_colour", b->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR));
	m->put("vertex_colour_srgb", b->get_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR));
	m->put("roughness", b->get_roughness());
	m->put("metallic", b->get_metallic());
	auto map = [&](const char *name, BaseMaterial3D::TextureParam which) {
		Ref<Texture2D> t = b->get_texture(which);
		if (t.is_valid()) {
			m->put(name, t);
		}
		return t.is_valid();
	};
	map("albedo_map", BaseMaterial3D::TEXTURE_ALBEDO);
	if (map("roughness_map", BaseMaterial3D::TEXTURE_ROUGHNESS)) {
		m->put("roughness_channel", channel(b->get_roughness_texture_channel()));
	}
	if (map("metallic_map", BaseMaterial3D::TEXTURE_METALLIC)) {
		m->put("metallic_channel", channel(b->get_metallic_texture_channel()));
	}
	if (map("roughness_map", BaseMaterial3D::TEXTURE_ORM)) { // one picture: ambient, roughness, metal
		map("metallic_map", BaseMaterial3D::TEXTURE_ORM);
		map("ao_map", BaseMaterial3D::TEXTURE_ORM);
		m->put("roughness_channel", channel(1));
		m->put("metallic_channel", channel(2));
		m->put("roughness", 1.0);
		m->put("metallic", 1.0);
	}
	if (b->get_feature(BaseMaterial3D::FEATURE_AMBIENT_OCCLUSION) && map("ao_map", BaseMaterial3D::TEXTURE_AMBIENT_OCCLUSION)) {
		m->put("ao_channel", channel(b->get_ao_texture_channel()));
	}
	if (b->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING) && map("normal_map", BaseMaterial3D::TEXTURE_NORMAL)) {
		m->put("normal_depth", b->get_normal_scale());
	}
	if (b->get_feature(BaseMaterial3D::FEATURE_EMISSION)) {
		Color e = b->get_emission();
		if (map("emission_map", BaseMaterial3D::TEXTURE_EMISSION) && e.r + e.g + e.b == 0.0f) {
			e = Color(1, 1, 1);
		}
		float k = b->get_emission_energy_multiplier();
		m->put("emission", Color(e.r * k, e.g * k, e.b * k));
	}
	if (b->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR) {
		m->put("cutout", b->get_alpha_scissor_threshold());
	}
	return m;
}

static void each_mesh(Node *node, const std::function<void(MeshInstance3D *)> &work) {
	if (MeshInstance3D *m = Object::cast_to<MeshInstance3D>(node)) {
		work(m);
	}
	for (int i = 0; i < node->get_child_count(); i++) {
		each_mesh(node->get_child(i), work);
	}
}

void CommandModelMaterial::dress(Node3D *model, int mask_from, const Ref<Texture2D> &mask) {
	ERR_FAIL_NULL(model);
	HashMap<Ref<Material>, Ref<CommandModelMaterial>> made;
	auto place = [&](MeshInstance3D *m) {
		Transform3D t;
		for (Node *n = m; n && n != model; n = n->get_parent()) {
			if (Node3D *s = Object::cast_to<Node3D>(n)) {
				t = s->get_transform() * t;
			}
		}
		return t;
	};
	AABB all;
	bool any = false;
	each_mesh(model, [&](MeshInstance3D *m) {
		if (m->get_mesh().is_valid()) {
			AABB b = m->get_aabb();
			b.position += place(m).origin; // as rest_at is worked out
			all = any ? all.merge(b) : b;
			any = true;
		}
	});
	each_mesh(model, [&](MeshInstance3D *m) {
		if (m->get_mesh().is_null()) {
			return;
		}
		m->set_instance_shader_parameter("part_at", place(m).origin);
		for (int s = 0; s < m->get_mesh()->get_surface_count(); s++) {
			Ref<Material> old = m->get_active_material(s);
			Ref<CommandModelMaterial> now;
			if (made.has(old)) {
				now = made[old];
			} else {
				now = from(old);
				now->set_shader(shader(PARTIAL));
				now->set_mask(mask_from, mask, 0);
				now->put("build_span", Vector2(all.position.y, all.position.y + all.size.y));
				made[old] = now;
			}
			m->set_surface_override_material(s, now);
		}
	});
}

void CommandModelMaterial::set_look(Node3D *model, const Color &team, double damage, double built, double glow, double flash) {
	ERR_FAIL_NULL(model);
	each_mesh(model, [&](MeshInstance3D *m) {
		m->set_instance_shader_parameter("team", team);
		m->set_instance_shader_parameter("damage", damage);
		m->set_instance_shader_parameter("built", built);
		m->set_instance_shader_parameter("glow", glow);
		m->set_instance_shader_parameter("flash", flash);
	});
}

void CommandModelMaterial::set_mask(int where, const Ref<Texture2D> &texture, int which) {
	put("mask_from", where);
	if (texture.is_valid()) {
		put("mask_map", texture);
	}
	put("mask_channel", channel(which));
	if (where == MASK_VERTEX_ALPHA) {
		put("vertex_colour", true);
	}
}
void CommandModelMaterial::set_key_colour(const Color &colour, double reach) {
	put("mask_from", int(MASK_KEY_COLOUR));
	put("key_colour", colour);
	put("key_reach", reach);
}
void CommandModelMaterial::set_glow(const Ref<Texture2D> &texture, int which, const Color &colour, double strength, bool in_team_colour) {
	if (texture.is_valid()) {
		put("glow_map", texture);
	}
	put("glow_channel", channel(which));
	put("glow_colour", colour);
	put("glow_strength", strength);
	put("glow_team", in_team_colour ? 1.0 : 0.0);
}
void CommandModelMaterial::set_team_floor(double v) {
	put("team_floor", Math::clamp(v, 0.0, 1.0));
}
void CommandModelMaterial::set_two_sided(bool v) {
	two_sided = v;
	set_shader(shader(v ? TWO_SIDED : 0));
}
void CommandModelMaterial::set_wear(double amount, double metres) {
	put("wear", amount);
	put("wear_size", std::max(0.01, metres));
}
void CommandModelMaterial::set_build(const Color &colour, double metres) {
	put("build_colour", colour);
	put("build_grid", std::max(0.01, metres));
}

void CommandModelMaterial::_bind_methods() {
	ClassDB::bind_static_method("CommandModelMaterial", D_METHOD("from", "material"), &CommandModelMaterial::from);
	ClassDB::bind_static_method("CommandModelMaterial", D_METHOD("dress", "model", "mask_from", "mask"), &CommandModelMaterial::dress, DEFVAL(Ref<Texture2D>()));
	ClassDB::bind_static_method("CommandModelMaterial", D_METHOD("set_look", "model", "team", "damage", "built", "glow", "flash"), &CommandModelMaterial::set_look, DEFVAL(0.0), DEFVAL(1.0), DEFVAL(1.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_mask", "from", "texture", "channel"), &CommandModelMaterial::set_mask, DEFVAL(Ref<Texture2D>()), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_key_colour", "colour", "reach"), &CommandModelMaterial::set_key_colour, DEFVAL(0.25));
	ClassDB::bind_method(D_METHOD("set_glow", "texture", "channel", "colour", "strength", "in_team_colour"), &CommandModelMaterial::set_glow, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("set_team_floor", "amount"), &CommandModelMaterial::set_team_floor);
	ClassDB::bind_method(D_METHOD("set_two_sided", "on"), &CommandModelMaterial::set_two_sided);
	ClassDB::bind_method(D_METHOD("set_wear", "amount", "metres"), &CommandModelMaterial::set_wear, DEFVAL(1.5));
	ClassDB::bind_method(D_METHOD("set_build", "colour", "metres"), &CommandModelMaterial::set_build, DEFVAL(0.35));
	BIND_ENUM_CONSTANT(MASK_NONE);
	BIND_ENUM_CONSTANT(MASK_TEXTURE);
	BIND_ENUM_CONSTANT(MASK_VERTEX_ALPHA);
	BIND_ENUM_CONSTANT(MASK_KEY_COLOUR);
}
