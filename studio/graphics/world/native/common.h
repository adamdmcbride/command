// Small shared pieces: rotation+move+scale sums, half floats, threads, shaders from text.
#pragma once
#include <godot_cpp/classes/project_settings.hpp>
#include <cstring>
#include <cctype>
#include "../../metre.h"
#include "../../threads.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace command {
using namespace godot;

// A turn, a move and one scale: what a posed part does to the model's resting shape.
struct Pose {
	Quaternion turn;
	Vector3 move;
	float scale = 1.0f;

	Pose operator*(const Pose &b) const {
		return { turn * b.turn, turn.xform(b.move) * scale + move, scale * b.scale };
	}
	Pose inverse() const {
		Quaternion t = turn.inverse();
		float s = scale != 0.0f ? 1.0f / scale : 0.0f;
		return { t, t.xform(move) * -s, s };
	}
	static Pose from(const Transform3D &t) {
		Pose p;
		float d = t.basis.determinant();
		p.scale = std::cbrt(std::fabs(d));
		Basis b = t.basis.orthonormalized();
		if (d < 0.0f) {
			b = b * -1.0f;
		}
		p.turn = b.get_quaternion().normalized();
		p.move = t.origin;
		return p;
	}
	Transform3D transform() const { return Transform3D(Basis(turn).scaled(Vector3(scale, scale, scale)), move); }
};

inline Pose mix(const Pose &a, Pose b, float t) {
	float sign = a.turn.dot(b.turn) < 0.0f ? -1.0f : 1.0f;
	Quaternion q(Math::lerp(a.turn.x, b.turn.x * sign, t), Math::lerp(a.turn.y, b.turn.y * sign, t),
			Math::lerp(a.turn.z, b.turn.z * sign, t), Math::lerp(a.turn.w, b.turn.w * sign, t));
	return { q.normalized(), a.move.lerp(b.move, t), Math::lerp(a.scale, b.scale, t) };
}

inline uint16_t to_half(float value) {
	uint32_t f;
	std::memcpy(&f, &value, 4);
	uint32_t sign = (f >> 16) & 0x8000;
	int e = int((f >> 23) & 0xff) - 112;
	uint32_t m = f & 0x7fffff;
	if (e <= 0) {
		if (e < -10) {
			return sign;
		}
		m |= 0x800000;
		return sign | ((m + (1u << (13 - e))) >> (14 - e));
	}
	if (e >= 31) {
		return sign | 0x7bff;
	}
	return uint16_t((sign | (e << 10) | (m >> 13)) + ((m >> 12) & 1));
}
inline float from_half(uint16_t h) {
	int e = (h >> 10) & 31;
	float m = h & 1023;
	float v = e == 0 ? std::ldexp(m, -24) : std::ldexp(m + 1024.0f, e - 25);
	return (h & 0x8000) ? -v : v;
}

inline void write_half(uint16_t *out, const Pose &p) {
	const float v[8] = { p.turn.x, p.turn.y, p.turn.z, p.turn.w, p.move.x, p.move.y, p.move.z, p.scale };
	for (int i = 0; i < 8; i++) {
		out[i] = to_half(v[i]);
	}
}
inline void write_float(float *out, const Pose &p) {
	const float v[8] = { p.turn.x, p.turn.y, p.turn.z, p.turn.w, p.move.x, p.move.y, p.move.z, p.scale };
	std::memcpy(out, v, 32);
}

// The shaders that use the metre (as METRE). Patterns, grain, gusts and water go by it.
struct Scale {
	struct Made {
		uint64_t id;
		std::string text;
	};
	std::vector<Made> made;

	static Scale &get() {
		static Scale one;
		return one;
	}
	std::string code(const std::string &text) const {
		std::string s(text);
		s.insert(s.find(';') + 1, "\n#define METRE " + std::to_string(metre));
		return s;
	}
	void changed() {
		for (const Made &m : made) {
			if (Shader *s = Object::cast_to<Shader>(ObjectDB::get_instance(m.id))) {
				s->set_code(String::utf8(code(m.text).c_str()));
			}
		}
	}
};


// A weak GPU's shader (the project setting command/shaders/lite, which `ces build pi` sets): the light worked out at the corners, no highlights,
// and half precision for the colours a shader passes on. A shader with its own light(), or unshaded, is left as it is. (pi.rs has the same.)
inline bool lite_wanted() {
	static const bool on = [] {
		godot::ProjectSettings *settings = godot::ProjectSettings::get_singleton();
		return settings && settings->has_setting("command/shaders/lite") && bool(settings->get_setting("command/shaders/lite"));
	}();
	return on;
}

inline std::string lite_shader(std::string code) {
	if (code.find("shader_type spatial") == std::string::npos || code.find("void light(") != std::string::npos || code.find("unshaded") != std::string::npos) {
		return code;
	}
	const char *modes = "vertex_lighting, specular_disabled, diffuse_lambert";
	// every render_mode statement (a shader may have several, some behind #ifdef) loses the light modes; one statement after the
	// shader_type gives the weak ones (two of the same kind are an error)
	size_t at = code.find("render_mode");
	while (at != std::string::npos) {
		const size_t end = code.find(';', at);
		if (end == std::string::npos) {
			return code;
		}
		std::string kept;
		const std::string list = code.substr(at + 11, end - at - 11);
		size_t from = 0;
		while (from <= list.size()) {
			size_t comma = list.find(',', from);
			std::string mode = list.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
			mode.erase(0, mode.find_first_not_of(" \t\r\n"));
			mode.erase(mode.find_last_not_of(" \t\r\n") + 1);
			if (!mode.empty() && mode.rfind("specular_", 0) != 0 && mode.rfind("diffuse_", 0) != 0 && mode != "vertex_lighting") {
				kept += (kept.empty() ? "" : ", ") + mode;
			}
			if (comma == std::string::npos) {
				break;
			}
			from = comma + 1;
		}
		const std::string now = kept.empty() ? std::string() : "render_mode " + kept + ";";
		code = code.substr(0, at) + now + code.substr(end + 1);
		at = code.find("render_mode", at + now.size());
	}
	const size_t head = code.find(';', code.find("shader_type spatial"));
	if (head == std::string::npos) {
		return code;
	}
	code.insert(head + 1, std::string("\nrender_mode ") + modes + ";");
	// colours and coordinates, passed on in half precision
	const char *safe[] = { "color", "colour", "uv", "tint", "fade", "glow", "flash", "alpha" };
	std::string out;
	size_t line_start = 0;
	while (line_start < code.size()) {
		size_t line_end = code.find('\n', line_start);
		std::string line = code.substr(line_start, line_end == std::string::npos ? std::string::npos : line_end - line_start);
		const size_t v = line.find("varying ");
		if (v != std::string::npos && line.find("//") == std::string::npos) {
			size_t p = v + 8;
			for (const char *q : { "flat ", "smooth " }) {
				if (line.compare(p, strlen(q), q) == 0) {
					p += strlen(q);
				}
			}
			for (const char *kind : { "float ", "vec2 ", "vec3 ", "vec4 " }) {
				if (line.compare(p, strlen(kind), kind) == 0) {
					std::string name = line.substr(p + strlen(kind));
					for (char &c : name) {
						c = (char)tolower((unsigned char)c);
					}
					bool colourful = false;
					for (const char *word : safe) {
						colourful = colourful || name.find(word) != std::string::npos;
					}
					if (colourful && name.find("pos") == std::string::npos) {
						line.insert(p, "mediump ");
					}
					break;
				}
			}
		}
		out += line;
		if (line_end == std::string::npos) {
			break;
		}
		out += '\n';
		line_start = line_end + 1;
	}
	return out;
}

// The shader with extra lines put after its first one (shader_type ...).
inline Ref<Shader> shader_of(const char *text, const char *extra = "") {
	std::string s(text);
	// a weak GPU's variant (the shaders have `#ifdef LITE` parts: fewer reads, light at the corners, no screen or depth reads)
	s.insert(s.find(';') + 1, std::string("\n") + extra + (lite_wanted() ? "\n#define LITE\n" : "\n"));
	if (lite_wanted()) {
		s = lite_shader(s);
	}
	Ref<Shader> shader;
	shader.instantiate();
	if (s.find("METRE") != std::string::npos) {
		Scale::get().made.push_back({ shader->get_instance_id(), s });
		s = Scale::get().code(s);
	}
	shader->set_code(String::utf8(s.c_str()));
	return shader;
}

inline float bits(uint32_t x) {
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return float(x >> 8) / 16777216.0f;
}

// The camera that is drawing this node, as numbers, in the node's own space (so a moved or scaled node is seen rightly too).
struct Eye {
	bool valid = false;
	Vector3 at, ahead;
	float pixels = 1.0f; // pixels per metre at one metre (or everywhere if flat)
	bool flat = false;
	std::vector<Plane> sides;

	static Eye of(const Node3D *node) {
		Eye e;
		Viewport *view = node->get_viewport();
		Camera3D *cam = view ? view->get_camera_3d() : nullptr;
		if (!cam) {
			return e;
		}
		const Transform3D own = node->get_global_transform().affine_inverse(), t = own * cam->get_camera_transform();
		e.valid = true;
		e.at = t.origin;
		e.ahead = -t.basis.get_column(2).normalized();
		float high = std::max(1.0f, float(view->get_visible_rect().size.y));
		e.flat = cam->get_projection() == Camera3D::PROJECTION_ORTHOGONAL;
		e.pixels = std::fabs(float(cam->get_camera_projection().columns[1].y)) * high * 0.5f;
		if (e.flat) {
			e.pixels /= std::cbrt(std::fabs(own.basis.determinant()));
		}
		TypedArray<Plane> f = cam->get_frustum();
		for (int i = 0; i < f.size(); i++) {
			e.sides.push_back(own.xform(Plane(f[i])));
		}
		return e;
	}
	bool operator!=(const Eye &b) const { return at != b.at || pixels != b.pixels || sides != b.sides; }
	bool sees(const Vector3 &p, float r) const {
		for (const Plane &s : sides) {
			if (s.distance_to(p) > r) {
				return false;
			}
		}
		return true;
	}
	bool sees(const Vector3 &low, const Vector3 &high) const {
		Vector3 c = (low + high) * 0.5f, h = (high - low) * 0.5f;
		for (const Plane &s : sides) {
			if (s.distance_to(c) > std::fabs(s.normal.x) * h.x + std::fabs(s.normal.y) * h.y + std::fabs(s.normal.z) * h.z) {
				return false;
			}
		}
		return true;
	}
	float size_in_pixels(const Vector3 &p, float across) const {
		return across * pixels / (flat ? 1.0f : std::max(0.01f, at.distance_to(p)));
	}
};

// A MultiMesh filled from a plain float array each time its contents change.
struct Batch {
	MultiMeshInstance3D *node = nullptr;
	Ref<MultiMesh> many;
	PackedFloat32Array data;
	int stride = 16, count = 0;

	void make(Node3D *parent, const Ref<Mesh> &mesh, bool colours, bool custom, const Ref<Material> &material = Ref<Material>()) {
		many.instantiate();
		many->set_transform_format(MultiMesh::TRANSFORM_3D);
		many->set_use_colors(colours);
		many->set_use_custom_data(custom);
		many->set_mesh(mesh);
		stride = 12 + (colours ? 4 : 0) + (custom ? 4 : 0);
		node = memnew(MultiMeshInstance3D);
		node->set_multimesh(many);
		node->set_visible(false);
		if (material.is_valid()) {
			node->set_material_override(material);
		}
		parent->add_child(node, false, Node::INTERNAL_MODE_BACK);
	}
	void begin() { count = 0; }
	float *next() {
		int need = (count + 1) * stride;
		if (data.size() < need) {
			data.resize(std::max(need, std::max(16 * stride, int(data.size()) * 2)));
		}
		return data.ptrw() + stride * count++;
	}
	void end(const AABB &around) {
		if (!node) {
			return;
		}
		node->set_visible(count > 0);
		if (count == 0) {
			return;
		}
		int room = data.size() / stride;
		if (many->get_instance_count() != room) {
			many->set_instance_count(room);
		}
		many->set_visible_instance_count(count);
		many->set_custom_aabb(around);
		RenderingServer::get_singleton()->multimesh_set_buffer(many->get_rid(), data);
	}
	// The Compatibility renderer gives points no colour of their own where copies have numbers but no colours; so there they get white.
	static bool needs_colours() { return RenderingServer::get_singleton()->get_current_rendering_method() == String("gl_compatibility"); }
	// A copy's four numbers, after its place (and its colour, made white).
	float *custom(float *f) const {
		if (stride == 16) {
			return f + 12;
		}
		f[12] = f[13] = f[14] = f[15] = 1.0f;
		return f + 16;
	}
	static void place(float *out, const Transform3D &t) {
		for (int r = 0; r < 3; r++) {
			out[r * 4] = t.basis.rows[r].x;
			out[r * 4 + 1] = t.basis.rows[r].y;
			out[r * 4 + 2] = t.basis.rows[r].z;
			out[r * 4 + 3] = t.origin[r];
		}
	}
};

// Numbers for a shader, 1024 texels wide.
struct Numbers {
	static constexpr int WIDE = 1024;
	Ref<ImageTexture> texture;
	PackedByteArray bytes;
	int texels = 0, high = 0;
	bool half = false;

	void size(int want) {
		int rows = std::max(1, (want + WIDE - 1) / WIDE);
		if (rows > high) {
			high = std::max(rows, high * 2);
			bytes.resize(int64_t(high) * WIDE * (half ? 8 : 16));
		}
		texels = want;
	}
	float *floats() { return (float *)bytes.ptrw(); }
	uint16_t *halves() { return (uint16_t *)bytes.ptrw(); }
	void send() {
		if (high == 0) {
			size(1);
		}
		Ref<Image> image = Image::create_from_data(WIDE, high, false, half ? Image::FORMAT_RGBAH : Image::FORMAT_RGBAF, bytes);
		if (texture.is_null()) {
			texture = ImageTexture::create_from_image(image);
		} else if (texture->get_height() != high) {
			texture->set_image(image);
		} else {
			texture->update(image);
		}
	}
};
} // namespace command
