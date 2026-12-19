// Small things the effects are made from: chance that repeats from a seed, numbered lists, and one draw of many copies.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/plane.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace fx {
using namespace godot;

inline uint64_t scramble(uint64_t x) { // SplitMix64's finisher
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
	return x ^ (x >> 31);
}

struct Chance {
	uint64_t s;
	explicit Chance(uint64_t seed) : s(scramble(seed + 0x9e3779b97f4a7c15ull)) {}
	float unit() { // 0 up to, not including, 1
		s += 0x9e3779b97f4a7c15ull;
		return float(scramble(s) >> 40) * (1.0f / 16777216.0f);
	}
	float between(float a, float b) { return a + (b - a) * unit(); }
	Vector3 way() { // any direction
		float z = between(-1, 1), t = between(0, float(godot::Math::TAU)), r = std::sqrt(std::max(0.0f, 1 - z * z));
		return Vector3(r * std::cos(t), z, r * std::sin(t));
	}
	Vector3 cone(const Vector3 &axis, float degrees) { // any direction within so many degrees of one
		if (degrees >= 180) {
			return way();
		}
		float z = between(std::cos(degrees * float(godot::Math::PI) / 180), 1), t = between(0, float(godot::Math::TAU)), r = std::sqrt(std::max(0.0f, 1 - z * z));
		Vector3 a = (std::abs(axis.y) < 0.99f ? axis.cross(Vector3(0, 1, 0)) : Vector3(1, 0, 0)).normalized();
		return a * (r * std::cos(t)) + axis.cross(a) * (r * std::sin(t)) + axis * z;
	}
};

struct Range {
	float a = 0, b = 0;
	float pick(Chance &c) const { return a == b ? a : c.between(a, b); }
};

// A list whose things keep their number until removed. Numbers are never 0 and are not used again.
template <class T>
struct Slots {
	std::vector<T> items;
	std::vector<uint32_t> turn;
	std::vector<uint8_t> live;
	std::vector<uint32_t> spare;
	size_t count = 0;
	int64_t add(const T &t) {
		uint32_t i;
		if (spare.empty()) {
			i = uint32_t(items.size());
			items.push_back(t);
			turn.push_back(1);
			live.push_back(1);
		} else {
			i = spare.back();
			spare.pop_back();
			items[i] = t;
			live[i] = 1;
		}
		count++;
		return (int64_t(turn[i]) << 24) | i;
	}
	T *get(int64_t id) {
		uint32_t i = uint32_t(id & 0xffffff);
		return i < items.size() && live[i] && turn[i] == uint32_t(id >> 24) ? &items[i] : nullptr;
	}
	int64_t id_of(size_t i) const { return (int64_t(turn[i]) << 24) | int64_t(i); }
	void remove(int64_t id) {
		if (get(id)) {
			drop(size_t(id & 0xffffff));
		}
	}
	void drop(size_t i) {
		live[i] = 0;
		turn[i]++;
		spare.push_back(uint32_t(i));
		count--;
	}
	template <class F>
	void each(F f) { // f(thing) says whether it stays
		for (size_t i = 0; i < items.size(); i++) {
			if (live[i] && !f(items[i], i)) {
				drop(i);
			}
		}
	}
	void clear() {
		for (size_t i = 0; i < items.size(); i++) {
			if (live[i]) {
				drop(i);
			}
		}
	}
};

// What the eye sees, for leaving out what it does not.
struct Eye {
	bool known = false;
	Vector3 at, ahead;
	Plane planes[6];
	int plane_count = 0;
	float pixel = 0; // metres a pixel covers a metre away
	bool sees(const Vector3 &p, float r) const {
		for (int i = 0; i < plane_count; i++) {
			if (planes[i].distance_to(p) > r) {
				return false;
			}
		}
		return true;
	}
};

// Many copies of one shape with one material: one draw. `wide` floats each: three rows (12), and for most a colour and four more (20).
struct Layer {
	Ref<Shader> shader; // a resource, because those have their #if lines worked out
	RID material, mesh, many, instance;
	PackedFloat32Array data;
	float *out = nullptr;
	int wide = 20, room = 0, used = 0, shown = -1, lean = 0;
	Vector3 low, high;
	float unit = 1;

	bool made() const { return instance.is_valid(); }

	void make(RenderingServer *rs, RID scenario, const String &code, RID p_mesh, int priority) {
		shader.instantiate();
		shader->set_code(code);
		material = rs->material_create();
		rs->material_set_shader(material, shader->get_rid());
		rs->material_set_render_priority(material, priority);
		mesh = p_mesh;
		many = rs->multimesh_create();
		rs->multimesh_set_mesh(many, mesh);
		instance = rs->instance_create2(many, scenario);
		rs->instance_geometry_set_material_override(instance, material);
		rs->instance_geometry_set_cast_shadows_setting(instance, RenderingServer::SHADOW_CASTING_SETTING_OFF);
		rs->instance_set_visible(instance, false);
		shown = 0;
	}
	void free(RenderingServer *rs) {
		for (RID *r : { &instance, &many, &mesh, &material }) {
			if (r->is_valid()) {
				rs->free_rid(*r);
			}
			*r = RID();
		}
		shader.unref();
	}
	void begin() {
		used = 0;
		out = room ? data.ptrw() : nullptr;
	}
	void make_room(int n) {
		if (n > room) {
			int r = 64;
			while (r < n) { // 64, 96, 128, 192 ...
				r = r % 3 ? r / 2 * 3 : r / 3 * 4;
			}
			room = r;
			data.resize(int64_t(room) * wide);
			out = data.ptrw();
		}
	}
	// the floats of one more copy, of things no farther than reach from at
	float *add(const Vector3 &at, float reach) {
		if (used == room) {
			make_room(used + 1);
		}
		Vector3 r(reach, reach, reach);
		if (used == 0) {
			low = at - r;
			high = at + r;
		} else {
			low = low.min(at - r);
			high = high.max(at + r);
		}
		return out + wide * used++;
	}
	void end(RenderingServer *rs) {
		if (!made()) {
			return;
		}
		if (used == 0) {
			if (shown != 0) {
				rs->instance_set_visible(instance, false);
				shown = 0;
			}
			return;
		}
		// a burst that is over gives its room back
		lean = used * 2 < room && room > 256 ? lean + 1 : 0;
		if (lean > 120) {
			int n = std::max(used, room / 2);
			room = lean = 0;
			make_room(n);
		}
		if (int(rs->multimesh_get_instance_count(many)) != room) {
			rs->multimesh_allocate_data(many, room, RenderingServer::MULTIMESH_TRANSFORM_3D, wide == 20, wide == 20);
		}
		AABB box(low * unit, (high - low) * unit);
		rs->multimesh_set_custom_aabb(many, box);
		rs->instance_set_custom_aabb(instance, box);
		rs->multimesh_set_buffer(many, data);
		rs->multimesh_set_visible_instances(many, used);
		if (shown <= 0) {
			rs->instance_set_visible(instance, true);
		}
		shown = used;
	}
};

inline void put3(float *f, const Vector3 &v, float w) {
	f[0] = v.x;
	f[1] = v.y;
	f[2] = v.z;
	f[3] = w;
}
inline void put4(float *f, float a, float b, float c, float d) {
	f[0] = a;
	f[1] = b;
	f[2] = c;
	f[3] = d;
}

inline float pack_direction(Vector3 v) { // octahedral, 11 bits each way: exact in a float
	float s = std::abs(v.x) + std::abs(v.y) + std::abs(v.z);
	if (s < 1e-9f) {
		v = Vector3(0, 1, 0);
		s = 1;
	}
	float x = v.x / s, y = v.y / s;
	if (v.z < 0) {
		float ox = x;
		x = (1 - std::abs(y)) * (ox >= 0 ? 1 : -1);
		y = (1 - std::abs(ox)) * (y >= 0 ? 1 : -1);
	}
	return std::round((x * 0.5f + 0.5f) * 2047) + std::round((y * 0.5f + 0.5f) * 2047) * 2048;
}

// Generated pictures (see pictures.cpp): width and height, RGBA, 8 bits each
std::vector<uint8_t> make_noise(int size);
std::vector<uint8_t> make_puffs(int size);

} // namespace fx
