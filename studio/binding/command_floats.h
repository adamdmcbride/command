#pragma once
#include <godot_cpp/variant/quaternion.hpp>
#include <godot_cpp/variant/vector3.hpp>

// For the duration of one call into Rust. Its ABI always uses 32-bit components.
struct F3 {
	float f[3];
	F3(const godot::Vector3 &v) : f{ float(v.x), float(v.y), float(v.z) } {}
	operator const float *() const { return f; }
};

struct F4 {
	float f[4];
	F4(const godot::Quaternion &q) : f{ float(q.x), float(q.y), float(q.z), float(q.w) } {}
	operator const float *() const { return f; }
};
